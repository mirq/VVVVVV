/* Amiga Vlogging: log lines go to ACE's log (a no-op in release builds). */
#include <ace/managers/log.h>
#include <stdarg.h>
#include <stdio.h>
#include "Vlogging.h"

void vlog_init(void) {}
void vlog_toggle_output(int e) { (void)e; }
void vlog_toggle_color(int e) { (void)e; }
void vlog_toggle_debug(int e) { (void)e; }
void vlog_toggle_info(int e) { (void)e; }
void vlog_toggle_warn(int e) { (void)e; }
void vlog_toggle_error(int e) { (void)e; }

static void vlog(const char *tag, const char *text, va_list ap) {
	char line[160];
	vsnprintf(line, sizeof(line), text, ap);
	logWrite("[%s] %s\n", tag, line);
}
void vlog_debug(const char *text, ...) { va_list a; va_start(a, text); vlog("D", text, a); va_end(a); }
void vlog_info(const char *text, ...) { va_list a; va_start(a, text); vlog("I", text, a); va_end(a); }
void vlog_warn(const char *text, ...) { va_list a; va_start(a, text); vlog("W", text, a); va_end(a); }
void vlog_error(const char *text, ...) { va_list a; va_start(a, text); vlog("E", text, a); va_end(a); }
