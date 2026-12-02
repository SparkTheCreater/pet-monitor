#ifndef COMM_LOG_BACKTRACE_H
#define COMM_LOG_BACKTRACE_H

#include "comm_types.h"

#ifdef __cplusplus
extern "C"
{
#endif

int32 comm_log_capture_backtrace(char* buf, uint32 buf_size, uint32 max_frames, uint32 skip_frames);
void comm_log_install_crash_handlers(void);
void comm_log_uninstall_crash_handlers(void);
void comm_log_set_crash_log_dir(const char* log_dir);

#ifdef __cplusplus
}
#endif

#endif
