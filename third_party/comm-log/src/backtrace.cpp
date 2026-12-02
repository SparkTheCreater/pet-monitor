#include "internal/backtrace.h"
#include "comm_log_api.h"

#ifdef COMM_LOG_HAVE_EXECINFO
#include <execinfo.h>
#include <dlfcn.h>
#include <cxxabi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <csignal>
#include <fcntl.h>
#include <sys/stat.h>

// 用于避免在信号处理中使用非async-signal-safe函数
static sig_atomic_t g_backtrace_written = 0;
static sig_atomic_t g_crash_handled = 0;
static char g_log_dir[512] = {0}; // 存储日志目录，供信号处理器使用

// 异步信号安全的写入函数
static void write_async_safe(int fd, const char* msg, size_t len)
{
    if (msg && len > 0 && !g_backtrace_written)
    {
        write(fd, msg, len);
    }
}

// 异步信号安全的十六进制写入函数
static void write_hex_async_safe(int fd, uintptr_t addr)
{
    char hex_buf[18]; // "0x" + 16 hex chars + '\0'
    hex_buf[0] = '0';
    hex_buf[1] = 'x';
    hex_buf[17] = '\0';
    
    // 将地址转换为十六进制字符串（反向）
    for (int i = 15; i >= 2; i--)
    {
        int digit = addr & 0xF;
        hex_buf[i] = (digit < 10) ? ('0' + digit) : ('a' + digit - 10);
        addr >>= 4;
    }
    
    write_async_safe(fd, hex_buf, 17);
}

// 异步信号安全的字符串写入函数
static void write_str_async_safe(int fd, const char* str)
{
    if (str)
    {
        size_t len = strlen(str);
        write_async_safe(fd, str, len);
    }
}

int32 comm_log_capture_backtrace(char* buf, uint32 buf_size, uint32 max_frames, uint32 skip_frames)
{
    if (!buf || buf_size == 0 || max_frames == 0)
    {
        return 0;
    }

    // 确保缓冲区以空字符结尾
    buf[0] = '\0';

    // 跳过至少1个帧（本函数本身）
    skip_frames += 1;

    void* stack[128];
    int frame_count = backtrace(stack, sizeof(stack)/sizeof(stack[0]));
    if (frame_count <= 0)
    {
        return 0;
    }

    // 跳过指定的帧数
    int actual_skip = skip_frames;
    if (actual_skip >= frame_count)
    {
        return 0;
    }

    int frames_to_capture = max_frames;
    if (frames_to_capture > frame_count - actual_skip)
    {
        frames_to_capture = frame_count - actual_skip;
    }

    // 如果没有帧可捕获，返回0
    if (frames_to_capture <= 0)
    {
        return 0;
    }

    // 构建结果字符串（使用异步安全方式）
    uint32 written = 0;
    for (int i = 0; i < frames_to_capture; ++i)
    {
        if (written >= buf_size - 1)
        {
            break;
        }

        // 尝试解析函数名
        Dl_info info;
        if (dladdr(stack[actual_skip + i], &info) && info.dli_sname)
        {
            // 尝试解码C++符号名称
            int status = 0;
            char* demangled = abi::__cxa_demangle(info.dli_sname, NULL, 0, &status);
            if (status == 0 && demangled)
            {
                int len = snprintf(buf + written, buf_size - written, "#%d %s (%p)\n", i, demangled, stack[actual_skip + i]);
                free(demangled);
                if (len > 0 && len < (int)(buf_size - written))
                {
                    written += len;
                }
                continue;
            }
        }

        // 如果解析失败，使用原始格式
        int len = snprintf(buf + written, buf_size - written, "#%d %p\n", i, stack[actual_skip + i]);
        if (len > 0 && len < (int)(buf_size - written))
        {
            written += len;
        }
    }

    // 确保字符串以空字符结尾
    if (written < buf_size)
    {
        buf[written] = '\0';
    }
    else if (buf_size > 0)
    {
        buf[buf_size - 1] = '\0';
    }

    return frames_to_capture;
}

#else

int32 comm_log_capture_backtrace(char* buf, uint32 buf_size, uint32 max_frames, uint32 skip_frames)
{
    (void)buf;
    (void)buf_size;
    (void)max_frames;
    (void)skip_frames;
    return 0;
}

#endif

// 崩溃处理相关
#ifdef COMM_LOG_HAVE_EXECINFO

static struct sigaction g_old_sigsegv;
static struct sigaction g_old_sigabrt;
static struct sigaction g_old_sigfpe;
static struct sigaction g_old_sigill;
static struct sigaction g_old_sigbus;

static void crash_handler(int sig)
{
    // 避免重入
    if (g_crash_handled)
    {
        signal(sig, SIG_DFL);
        raise(sig);
        return;
    }
    g_crash_handled = 1;

    // 写入stderr
    char msg[256];
    int len = snprintf(msg, sizeof(msg), "Signal %d received\n", sig);
    if (len > 0 && len < (int)sizeof(msg))
    {
        write(STDERR_FILENO, msg, len);
    }

    // 捕获backtrace（使用异步安全方式）
    void* stack[64];
    int frame_count = backtrace(stack, sizeof(stack)/sizeof(stack[0]));
    
    // 写入stderr
    for (int i = 0; i < frame_count && i < 32; ++i)
    {
        char line[128];
        len = snprintf(line, sizeof(line), "#%d %p\n", i, stack[i]);
        if (len > 0 && len < (int)sizeof(line))
        {
            write(STDERR_FILENO, line, len);
        }
    }

    // 写入文件
    if (g_log_dir[0] != '\0')
    {
        char path[512];
        int path_len = snprintf(path, sizeof(path), "%s/crash.log", g_log_dir);
        if (path_len > 0 && path_len < (int)sizeof(path))
        {
            int fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0644);
            if (fd >= 0)
            {
                // 写入信号信息
                write_async_safe(fd, msg, len);
                
                // 写入backtrace
                for (int i = 0; i < frame_count && i < 32; ++i)
                {
                    char line[128];
                    int line_len = snprintf(line, sizeof(line), "#%d %p\n", i, stack[i]);
                    if (line_len > 0 && line_len < (int)sizeof(line))
                    {
                        write_async_safe(fd, line, line_len);
                    }
                }
                
                fsync(fd);
                close(fd);
            }
        }
    }

    // 恢复默认处理并重新抛出信号
    signal(sig, SIG_DFL);
    raise(sig);
}

void comm_log_install_crash_handlers(void)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = crash_handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESETHAND;

    sigaction(SIGSEGV, &sa, &g_old_sigsegv);
    sigaction(SIGABRT, &sa, &g_old_sigabrt);
    sigaction(SIGFPE, &sa, &g_old_sigfpe);
    sigaction(SIGILL, &sa, &g_old_sigill);
    sigaction(SIGBUS, &sa, &g_old_sigbus);
}

void comm_log_uninstall_crash_handlers(void)
{
    sigaction(SIGSEGV, &g_old_sigsegv, NULL);
    sigaction(SIGABRT, &g_old_sigabrt, NULL);
    sigaction(SIGFPE, &g_old_sigfpe, NULL);
    sigaction(SIGILL, &g_old_sigill, NULL);
    sigaction(SIGBUS, &g_old_sigbus, NULL);
}

#else

void comm_log_install_crash_handlers(void)
{
    // 不支持时什么都不做
}

void comm_log_uninstall_crash_handlers(void)
{
    // 不支持时什么都不做
}

#endif

// 供外部调用的初始化函数，用于设置log_dir
void comm_log_set_crash_log_dir(const char* log_dir)
{
    if (log_dir && log_dir[0] != '\0')
    {
        strncpy(g_log_dir, log_dir, sizeof(g_log_dir) - 1);
        g_log_dir[sizeof(g_log_dir) - 1] = '\0';
    }
    else
    {
        g_log_dir[0] = '\0';
    }
}
