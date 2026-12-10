/* Port replacement: log to stderr, no colours. */
#include <stdio.h>
#include <stdarg.h>
#include "Vlogging.h"

static int s_out = 1, s_debug = 0, s_info = 1, s_warn = 1, s_error = 1;

void vlog_init(void) {}
void vlog_toggle_output(int e) { s_out = e; }
void vlog_toggle_color(int e) { (void)e; }
void vlog_toggle_debug(int e) { s_debug = e; }
void vlog_toggle_info(int e) { s_info = e; }
void vlog_toggle_warn(int e) { s_warn = e; }
void vlog_toggle_error(int e) { s_error = e; }

static void vlog(int en, const char *tag, const char *text, va_list ap)
{
    if (!s_out || !en) return;
    fprintf(stderr, "[%s] ", tag);
    vfprintf(stderr, text, ap);
    fputc('\n', stderr);
}
void vlog_debug(const char *text, ...) { va_list a; va_start(a, text); vlog(s_debug, "DEBUG", text, a); va_end(a); }
void vlog_info(const char *text, ...) { va_list a; va_start(a, text); vlog(s_info, "INFO", text, a); va_end(a); }
void vlog_warn(const char *text, ...) { va_list a; va_start(a, text); vlog(s_warn, "WARN", text, a); va_end(a); }
void vlog_error(const char *text, ...) { va_list a; va_start(a, text); vlog(s_error, "ERROR", text, a); va_end(a); }
