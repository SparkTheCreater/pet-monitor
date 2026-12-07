#include "comm_log.h"
#include "internal/backtrace.h"

#include <stdio.h>
#include <string>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <signal.h>
#include <sys/wait.h>
#include <time.h>
#include <fcntl.h>
#include <dirent.h>

namespace comm_log
{
void SetFatalAbortHook(void (*fn)());
}

static int g_failed = 0;

#define CHECK(cond)                                                          \
    do                                                                       \
    {                                                                        \
        if (!(cond))                                                         \
        {                                                                    \
            fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); \
            g_failed++;                                                      \
        }                                                                    \
    } while (0)

// 前向声明以解决函数调用链的编译问题
void test_func_2();
void test_func_3();

// 用于测试函数调用链
__attribute__((noinline)) void test_func_1() { test_func_2(); }
__attribute__((noinline)) void test_func_2() { test_func_3(); }

static char g_backtrace_buffer[1024];

__attribute__((noinline)) void test_func_3() 
{ 
    // 在函数内部捕获backtrace，确保函数名在栈上
    char buf[1024];
    int32 count = comm_log_capture_backtrace(buf, sizeof(buf), 10, 0);
    CHECK(count >= 1); // 至少应该捕获到一个帧

    // 测试函数名包含在输出中
    CHECK(strstr(buf, "test_func_3") != NULL); // 应该包含当前函数名
    
    // Store the buffer for later use in main test
    strncpy(g_backtrace_buffer, buf, sizeof(g_backtrace_buffer) - 1);
    g_backtrace_buffer[sizeof(g_backtrace_buffer) - 1] = '\0';
}

static void TestCaptureBacktrace()
{
    char buf[1024];
    int32 count = comm_log_capture_backtrace(buf, sizeof(buf), 10, 0);
    CHECK(count >= 1); // 至少应该捕获到一个帧

    // 测试边界条件
    count = comm_log_capture_backtrace(NULL, 100, 10, 0);
    CHECK(count == 0);

    count = comm_log_capture_backtrace(buf, 0, 10, 0);
    CHECK(count == 0);

    count = comm_log_capture_backtrace(buf, sizeof(buf), 0, 0);
    CHECK(count == 0);

    // 测试缓冲区太小的情况
    char small_buf[1];
    count = comm_log_capture_backtrace(small_buf, sizeof(small_buf), 10, 0);
    CHECK(count >= 1); // 应该至少返回一个帧数，即使缓冲区很小
    CHECK(small_buf[0] == '\0'); // 确保NUL终止

    // 测试跳过帧
    count = comm_log_capture_backtrace(buf, sizeof(buf), 5, 2);
    CHECK(count >= 1);

    // 测试跳过帧数超过栈大小的情况
    count = comm_log_capture_backtrace(buf, sizeof(buf), 5, 100);
    CHECK(count == 0); // 应该返回0

    // 测试函数名包含在输出中（需要实际调用链）
    test_func_1();
    count = comm_log_capture_backtrace(buf, sizeof(buf), 10, 0);
    CHECK(count >= 1);
    // Only check for names that were captured inside the call chain
    CHECK(strstr(g_backtrace_buffer, "test_func_3") != NULL); // Should contain current function name
}

static void TestBacktraceMacros()
{
    // 先初始化再测试宏
    CommLogConfig cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.log_dir = "/tmp";
    cfg.queue_capacity = 16;
    cfg.level = LOG_LEVEL_INFO;
    cfg.console_level = LOG_LEVEL_INFO;
    cfg.file_level = LOG_LEVEL_INFO;
    cfg.install_crash_handler = 0;

    int32 result = comm_log_init(&cfg);
    CHECK(result == 0);

    // 这些宏应该能编译通过且不崩溃
    LOG_ERROR_BT("Test error with backtrace");
    LOG_BACKTRACE("Test backtrace only");
    LOG_BACKTRACE(""); // 测试空字符串

    comm_log_fini();
}

static void TestInitWithNullLogDir()
{
    CommLogConfig cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.log_dir = NULL;
    cfg.queue_capacity = 16;
    cfg.level = LOG_LEVEL_INFO;
    cfg.console_level = LOG_LEVEL_INFO;
    cfg.file_level = LOG_LEVEL_INFO;

    int32 result = comm_log_init(&cfg);
    CHECK(result == 0); // 应该成功初始化，因为log_dir为NULL

    // 超过队列容量仍须返回。没有写文件线程时不能把记录堆在队列里。
    alarm(3);
    for (int i = 0; i < 64; i++)
    {
        LOG_INFO("Console only test");
    }
    LOG_ERROR_BT("Error with backtrace");
    comm_log_flush();
    alarm(0);

    comm_log_fini();
}

static void TestInitWithEmptyLogDir()
{
    CommLogConfig cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.log_dir = "";
    cfg.queue_capacity = 16;
    cfg.level = LOG_LEVEL_INFO;
    cfg.console_level = LOG_LEVEL_INFO;
    cfg.file_level = LOG_LEVEL_INFO;

    int32 result = comm_log_init(&cfg);
    CHECK(result == 0); // 应该成功初始化，因为log_dir为空字符串

    // 测试写入控制台日志。没有写文件线程时 flush 必须返回。
    LOG_INFO("Console only test");
    LOG_ERROR_BT("Error with backtrace");
    alarm(3);
    comm_log_flush();
    alarm(0);

    comm_log_fini();
}

static void TestCrashHandler()
{
    // 创建一个子进程来测试崩溃处理
    pid_t pid = fork();
    if (pid == 0)
    {
        // 子进程
        CommLogConfig cfg;
        memset(&cfg, 0, sizeof(cfg));
        cfg.log_dir = "/tmp";
        cfg.queue_capacity = 16;
        cfg.level = LOG_LEVEL_INFO;
        cfg.console_level = LOG_LEVEL_INFO;
        cfg.file_level = LOG_LEVEL_INFO;
        cfg.install_crash_handler = 1;

        int32 result = comm_log_init(&cfg);
        CHECK(result == 0);

        // 触发SIGSEGV
        volatile int* p = NULL;
        *p = 42; // 这将导致段错误

        comm_log_fini();
        exit(0); // 不应该到达这里
    }
    else if (pid > 0)
    {
        // 父进程等待子进程结束
        int status;
        pid_t wait_result = waitpid(pid, &status, 0);
        CHECK(wait_result == pid);
        CHECK(WIFSIGNALED(status)); // 子进程应该因信号而终止
        CHECK(WTERMSIG(status) == SIGSEGV); // 应该是SIGSEGV
    }
    else
    {
        CHECK(false); // fork失败
    }
}

static void TestSignalHandlersNotChanged()
{
    // 保存原始信号处理程序
    struct sigaction old_sigint, old_sigterm;
    sigaction(SIGINT, NULL, &old_sigint);
    sigaction(SIGTERM, NULL, &old_sigterm);

    // 初始化日志系统
    CommLogConfig cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.log_dir = "/tmp";
    cfg.queue_capacity = 16;
    cfg.level = LOG_LEVEL_INFO;
    cfg.console_level = LOG_LEVEL_INFO;
    cfg.file_level = LOG_LEVEL_INFO;
    cfg.install_crash_handler = 1;

    int32 result = comm_log_init(&cfg);
    CHECK(result == 0);

    // 检查SIGINT和SIGTERM是否未被修改
    struct sigaction new_sigint, new_sigterm;
    sigaction(SIGINT, NULL, &new_sigint);
    sigaction(SIGTERM, NULL, &new_sigterm);

    // 简单检查：如果处理程序不同，说明被改变了
    CHECK(old_sigint.sa_handler == new_sigint.sa_handler);
    CHECK(old_sigterm.sa_handler == new_sigterm.sa_handler);

    comm_log_fini();
}

static void TestBacktraceInFile()
{
    // 创建临时目录进行测试
    char dir[256];
    snprintf(dir, sizeof(dir), "/tmp/comm-log-backtrace-test-%d", (int)getpid());
    mkdir(dir, 0755);

    CommLogConfig cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.log_dir = dir;
    cfg.queue_capacity = 16;
    cfg.level = LOG_LEVEL_INFO;
    cfg.console_level = LOG_LEVEL_INFO;
    cfg.file_level = LOG_LEVEL_INFO;
    cfg.error_backtrace = 1; // 启用自动backtrace

    int32 result = comm_log_init(&cfg);
    CHECK(result == 0);

    LOG_ERROR("Test error with backtrace");
    comm_log_flush();

    // 获取当前日期
    time_t now = time(NULL);
    struct tm* local_tm = localtime(&now);
    char date_str[12];
    strftime(date_str, sizeof(date_str), "%Y-%m-%d", local_tm);

    // 检查日志文件是否包含backtrace
    char log_file[512];
    snprintf(log_file, sizeof(log_file), "%s/%s.log", dir, date_str);

    // 简单检查文件是否存在
    struct stat st;
    CHECK(stat(log_file, &st) == 0);
    
    // 检查内容是否包含backtrace信息
    FILE* fp = fopen(log_file, "r");
    if (fp)
    {
        char buffer[4096];
        size_t bytes_read = fread(buffer, 1, sizeof(buffer)-1, fp);
        buffer[bytes_read] = '\0';
        fclose(fp);
        
        // 检查是否包含backtrace
        CHECK(strstr(buffer, "Backtrace:") != NULL || 
              strstr(buffer, "#") != NULL); // 至少包含一个帧信息
    }

    comm_log_fini();
}

static void TestCrashHandlerWithLogDir()
{
    // 创建临时目录进行测试
    char dir[256];
    snprintf(dir, sizeof(dir), "/tmp/comm-log-crash-test-%d", (int)getpid());
    mkdir(dir, 0755);

    // 创建一个子进程来测试崩溃处理
    pid_t pid = fork();
    if (pid == 0)
    {
        // 子进程
        CommLogConfig cfg;
        memset(&cfg, 0, sizeof(cfg));
        cfg.log_dir = dir;
        cfg.queue_capacity = 16;
        cfg.level = LOG_LEVEL_INFO;
        cfg.console_level = LOG_LEVEL_INFO;
        cfg.file_level = LOG_LEVEL_INFO;
        cfg.install_crash_handler = 1;

        int32 result = comm_log_init(&cfg);
        CHECK(result == 0);

        // 触发SIGSEGV
        volatile int* p = NULL;
        *p = 42; // 这将导致段错误

        comm_log_fini();
        exit(0); // 不应该到达这里
    }
    else if (pid > 0)
    {
        // 父进程等待子进程结束
        int status;
        pid_t wait_result = waitpid(pid, &status, 0);
        CHECK(wait_result == pid);
        CHECK(WIFSIGNALED(status)); // 子进程应该因信号而终止
        CHECK(WTERMSIG(status) == SIGSEGV); // 应该是SIGSEGV

        // 检查崩溃日志文件是否存在
        char crash_file[512];
        snprintf(crash_file, sizeof(crash_file), "%s/crash.log", dir);
        struct stat st;
        CHECK(stat(crash_file, &st) == 0);

        // 检查内容是否包含信号信息和backtrace
        FILE* fp = fopen(crash_file, "r");
        if (fp)
        {
            char buffer[4096];
            size_t bytes_read = fread(buffer, 1, sizeof(buffer)-1, fp);
            buffer[bytes_read] = '\0';
            fclose(fp);

            // 检查是否包含信号信息
            CHECK(strstr(buffer, "Signal") != NULL);
            
            // 检查是否包含backtrace帧（至少一个）
            CHECK(strstr(buffer, "#") != NULL);
        }
    }
    else
    {
        CHECK(false); // fork失败
    }
}

static void TestEmptyMessage()
{
    char dir[256];
    snprintf(dir, sizeof(dir), "/tmp/comm-log-empty-message-test-%d", (int)getpid());
    mkdir(dir, 0755);

    CommLogConfig cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.log_dir = dir;
    cfg.queue_capacity = 16;
    cfg.level = LOG_LEVEL_INFO;
    cfg.console_level = LOG_LEVEL_INFO;
    cfg.file_level = LOG_LEVEL_INFO;

    int32 result = comm_log_init(&cfg);
    CHECK(result == 0);

    // 测试空格式字符串
    LOG_BACKTRACE(""); // 应该记录backtrace，即使消息为空
    
    // 测试NULL格式字符串（通过API调用）
    comm_log_backtrace(__FILE__, __FUNCTION__, __LINE__, NULL);
    
    // Flush to ensure log is written
    comm_log_flush();

    // Read today's log file and check for backtrace content
    time_t now = time(NULL);
    struct tm* local_tm = localtime(&now);
    char date_str[12];
    strftime(date_str, sizeof(date_str), "%Y-%m-%d", local_tm);

    char log_file[512];
    snprintf(log_file, sizeof(log_file), "%s/%s.log", dir, date_str);

    FILE* fp = fopen(log_file, "r");
    if (fp)
    {
        char buffer[4096];
        size_t bytes_read = fread(buffer, 1, sizeof(buffer)-1, fp);
        buffer[bytes_read] = '\0';
        fclose(fp);
        
        // Check that backtrace information is present
        CHECK(strstr(buffer, "#") != NULL); // At least one frame should be present
    }

    comm_log_fini();
}

int main()
{
    TestCaptureBacktrace();
    TestBacktraceMacros();
    TestInitWithNullLogDir();
    TestInitWithEmptyLogDir();
    TestCrashHandler();
    TestSignalHandlersNotChanged();
    TestBacktraceInFile();
    TestCrashHandlerWithLogDir();
    TestEmptyMessage();

    if (g_failed)
    {
        fprintf(stderr, "comm_log_backtrace_test failed=%d\n", g_failed);
        return 1;
    }
    printf("comm_log_backtrace_test passed\n");
    return 0;
}
