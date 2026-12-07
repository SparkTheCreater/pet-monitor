#include "internal/backtrace.h"
#include "comm_log_api.h"

#ifdef COMM_LOG_HAVE_EXECINFO
#include <execinfo.h>
#include <dlfcn.h>
#include <cxxabi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <csignal>
#include <fcntl.h>
#include <sys/stat.h>

static sig_atomic_t g_crash_handled = 0;
static char g_log_dir[512] = {0};

static void write_all(int fd, const char* msg, size_t len)
{
    while (len > 0)
    {
        ssize_t n = write(fd, msg, len);
        if (n <= 0)
        {
            return;
        }
        msg += n;
        len -= (size_t)n;
    }
}

static void write_uint_async_safe(int fd, unsigned value)
{
    char buf[10];
    size_t n = 0;
    if (value == 0)
    {
        write_all(fd, "0", 1);
        return;
    }
    while (value > 0)
    {
        buf[n] = (char)('0' + (value % 10));
        value /= 10;
        n += 1;
    }
    while (n > 0)
    {
        n -= 1;
        write_all(fd, &buf[n], 1);
    }
}

static void write_hex_async_safe(int fd, uintptr_t addr)
{
    char hex_buf[2 + sizeof(uintptr_t) * 2];
    size_t i = sizeof(hex_buf);
    while (i > 2)
    {
        unsigned digit = (unsigned)(addr & 0xFu);
        i -= 1;
        hex_buf[i] = (char)((digit < 10) ? ('0' + digit) : ('a' + digit - 10));
        addr >>= 4;
    }
    hex_buf[0] = '0';
    hex_buf[1] = 'x';
    write_all(fd, hex_buf, sizeof(hex_buf));
}

static void write_signal_line(int fd, int sig)
{
    write_all(fd, "Signal ", 7);
    write_uint_async_safe(fd, (unsigned)sig);
    write_all(fd, " received\n", 10);
}

static void write_frame_line(int fd, unsigned index, uintptr_t addr)
{
    write_all(fd, "#", 1);
    write_uint_async_safe(fd, index);
    write_all(fd, " ", 1);
    write_hex_async_safe(fd, addr);
    write_all(fd, "\n", 1);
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

static int crash_log_path(char* path, size_t cap)
{
    size_t n = 0;
    size_t t = 0;
    size_t i = 0;
    const char* tail = "/crash.log";
    while (g_log_dir[n] != '\0')
    {
        n += 1;
    }
    while (tail[t] != '\0')
    {
        t += 1;
    }
    if (n == 0 || n + t + 1 > cap)
    {
        return -1;
    }
    for (i = 0; i < n; i++)
    {
        path[i] = g_log_dir[i];
    }
    for (i = 0; i < t; i++)
    {
        path[n + i] = tail[i];
    }
    path[n + t] = '\0';
    return 0;
}

static void crash_handler(int sig)
{
    void* stack[64];
    int frame_count = 0;
    int i = 0;
    char path[512 + 16];
    int fd = -1;
    if (g_crash_handled)
    {
        return;
    }
    g_crash_handled = 1;

    write_signal_line(STDERR_FILENO, sig);
    frame_count = backtrace(stack, (int)(sizeof(stack) / sizeof(stack[0])));
    if (frame_count > 32)
    {
        frame_count = 32;
    }
    for (i = 0; i < frame_count; i++)
    {
        write_frame_line(STDERR_FILENO, (unsigned)i, (uintptr_t)stack[i]);
    }

    if (crash_log_path(path, sizeof(path)) == 0)
    {
        fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (fd >= 0)
        {
            write_signal_line(fd, sig);
            for (i = 0; i < frame_count; i++)
            {
                write_frame_line(fd, (unsigned)i, (uintptr_t)stack[i]);
            }
            fsync(fd);
            close(fd);
        }
    }

    raise(sig);
}

void comm_log_install_crash_handlers(void)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = crash_handler;
    sigemptyset(&sa.sa_mask);
    sigaddset(&sa.sa_mask, SIGSEGV);
    sigaddset(&sa.sa_mask, SIGABRT);
    sigaddset(&sa.sa_mask, SIGFPE);
    sigaddset(&sa.sa_mask, SIGILL);
    sigaddset(&sa.sa_mask, SIGBUS);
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

void comm_log_set_crash_log_dir(const char* log_dir)
{
#ifdef COMM_LOG_HAVE_EXECINFO
    if (log_dir && log_dir[0] != '\0')
    {
        strncpy(g_log_dir, log_dir, sizeof(g_log_dir) - 1);
        g_log_dir[sizeof(g_log_dir) - 1] = '\0';
    }
    else
    {
        g_log_dir[0] = '\0';
    }
#else
    (void)log_dir;
#endif
}
