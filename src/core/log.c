#include "core/common.h"
#include "core/config.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#ifdef __ANDROID__
#include <android/log.h>
#endif

static char g_log_tag[64] = ZX_PROJECT_NAME;

void zx_log_init(const char *tag) {
    if (tag != NULL && tag[0] != '\0') {
        snprintf(g_log_tag, sizeof(g_log_tag), "%s", tag);
    }
}

void zx_log_write(zx_log_level_t level, const char *fmt, ...) {
    if (fmt == NULL) {
        return;
    }

#ifndef ZX_DEBUG
    if (level == ZX_LOG_DEBUG) {
        return;
    }
#endif

    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);

#ifdef __ANDROID__
    int prio = ANDROID_LOG_INFO;
    switch (level) {
        case ZX_LOG_DEBUG:
            prio = ANDROID_LOG_DEBUG;
            break;
        case ZX_LOG_INFO:
            prio = ANDROID_LOG_INFO;
            break;
        case ZX_LOG_WARN:
            prio = ANDROID_LOG_WARN;
            break;
        case ZX_LOG_ERROR:
            prio = ANDROID_LOG_ERROR;
            break;
    }
    __android_log_write(prio, g_log_tag, buf);
#else
    const char *lvl_str = "INFO";
    switch (level) {
        case ZX_LOG_DEBUG:
            lvl_str = "DEBUG";
            break;
        case ZX_LOG_INFO:
            lvl_str = "INFO";
            break;
        case ZX_LOG_WARN:
            lvl_str = "WARN";
            break;
        case ZX_LOG_ERROR:
            lvl_str = "ERROR";
            break;
    }
    fprintf(stderr, "[%s][%s] %s\n", lvl_str, g_log_tag, buf);
#endif
}
