#include "comm_log_api.h"
#include "internal/logger_facade.h"
#include "internal/backtrace.h"

#include <stdarg.h>

using namespace comm_log;

int32 comm_log_init(const CommLogConfig* config)
{
    if (!config)
    {
        return RET_ERROR;
    }
    
    // 检查log_dir是否为空或NULL
    if (!config->log_dir || config->log_dir[0] == 0)
    {
        // 允许log_dir为NULL/空字符串，表示不使用文件日志
        // 但仍然需要检查其他配置项
        if (config->queue_capacity == 0)
        {
            return RET_ERROR;
        }
    }

    int32 result = LoggerFacade::Instance().Init(*config);
    
    // 如果初始化成功且启用了崩溃处理，则安装信号处理器
    if (result == RET_OK && config->install_crash_handler)
    {
        // 设置崩溃日志目录
        comm_log_set_crash_log_dir(config->log_dir);
    }
    
    return result;
}

void comm_log_fini(void)
{
    // 卸载信号处理器
    comm_log_uninstall_crash_handlers();
    LoggerFacade::Instance().Fini();
}

void comm_log_set_level(LogLevel level)
{
    LoggerFacade::Instance().SetLevel(level);
}

LogLevel comm_log_get_level(void)
{
    return LoggerFacade::Instance().GetLevel();
}

void comm_log_set_console_level(LogLevel level)
{
    LoggerFacade::Instance().SetConsoleLevel(level);
}

LogLevel comm_log_get_console_level(void)
{
    return LoggerFacade::Instance().GetConsoleLevel();
}

void comm_log_set_file_level(LogLevel level)
{
    LoggerFacade::Instance().SetFileLevel(level);
}

LogLevel comm_log_get_file_level(void)
{
    return LoggerFacade::Instance().GetFileLevel();
}

void comm_log_flush(void)
{
    LoggerFacade::Instance().Flush();
}

int32 comm_log_get_last_io_error(void)
{
    return LoggerFacade::Instance().LastIoError();
}

void comm_log_write(LogLevel level,
                    const char* file,
                    const char* func,
                    int line,
                    const char* format,
                    ...)
{
    va_list args;
    va_start(args, format);
    comm_log_write_v(level, file, func, line, format, args);
    va_end(args);
}

void comm_log_write_v(LogLevel level,
                      const char* file,
                      const char* func,
                      int line,
                      const char* format,
                      va_list args)
{
    LoggerFacade::Instance().Write(level, file, func, line, format, args);
}

void comm_log_write_bt(LogLevel level,
                       const char* file,
                       const char* func,
                       int line,
                       const char* format,
                       ...)
{
    va_list args;
    va_start(args, format);
    comm_log_write_bt_v(level, file, func, line, format, args);
    va_end(args);
}

void comm_log_write_bt_v(LogLevel level,
                         const char* file,
                         const char* func,
                         int line,
                         const char* format,
                         va_list args)
{
    LoggerFacade::Instance().WriteWithBacktrace(level, file, func, line, format, args);
}

void comm_log_backtrace(const char* file,
                        const char* func,
                        int line,
                        const char* format,
                        ...)
{
    va_list args;
    va_start(args, format);
    comm_log_backtrace_v(file, func, line, format, args);
    va_end(args);
}

void comm_log_backtrace_v(const char* file,
                          const char* func,
                          int line,
                          const char* format,
                          va_list args)
{
    // 允许空格式字符串
    LoggerFacade::Instance().WriteBacktraceOnly(file, func, line, format, args);
}

void comm_log_fatal(const char* file,
                    const char* func,
                    int line,
                    const char* format,
                    ...)
{
    va_list args;
    va_start(args, format);
    comm_log_fatal_v(file, func, line, format, args);
    va_end(args);
}

void comm_log_fatal_v(const char* file,
                      const char* func,
                      int line,
                      const char* format,
                      va_list args)
{
    LoggerFacade::Instance().FatalAndAbort(file, func, line, format, args);
}
