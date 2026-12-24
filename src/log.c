#include "log.h"

#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <time.h>

#if defined(_WIN32)
#include <windows.h>
#endif

static FILE *g_log_file = 0;
static int g_log_level = LOG_INFO;
static int g_log_initialized = 0;

#if defined(_WIN32)
static CRITICAL_SECTION g_log_cs;
static int g_log_cs_ready = 0;
#endif

static const char *level_name(int level) {
    switch (level) {
        case LOG_ERROR: return "ERROR";
        case LOG_WARN:  return "WARN ";
        case LOG_INFO:  return "INFO ";
        case LOG_DEBUG: return "DEBUG";
        default:        return "???? ";
    }
}

static void print_timestamp(FILE *f) {
#if defined(_WIN32)
    SYSTEMTIME st;
    GetLocalTime(&st);
    fprintf(f, "%04d-%02d-%02d %02d:%02d:%02d.%03d",
            st.wYear, st.wMonth, st.wDay,
            st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
#else
    time_t now = time(0);
    struct tm *tm = localtime(&now);
    if (tm != 0) {
        fprintf(f, "%04d-%02d-%02d %02d:%02d:%02d",
                tm->tm_year + 1900, tm->tm_mon + 1, tm->tm_mday,
                tm->tm_hour, tm->tm_min, tm->tm_sec);
    }
#endif
}

void log_init(const char *file_path, int level) {
    g_log_level = level;
    g_log_initialized = 1;

#if defined(_WIN32)
    if (!g_log_cs_ready) {
        InitializeCriticalSection(&g_log_cs);
        g_log_cs_ready = 1;
    }
#endif

    if (file_path && file_path[0] != '\0') {
#if defined(_WIN32)
        errno_t err = fopen_s(&g_log_file, file_path, "a");
        if (err != 0) g_log_file = 0;
#else
        g_log_file = fopen(file_path, "a");
#endif
    }
}

void log_shutdown(void) {
#if defined(_WIN32)
    if (g_log_cs_ready) {
        DeleteCriticalSection(&g_log_cs);
        g_log_cs_ready = 0;
    }
#endif
    if (g_log_file) {
        fclose(g_log_file);
        g_log_file = 0;
    }
    g_log_initialized = 0;
}

void log_printf(int level, const char *fmt, ...) {
    if (!g_log_initialized) return;
    if (level > g_log_level) return;

    va_list args;
    va_start(args, fmt);

#if defined(_WIN32)
    if (g_log_cs_ready) EnterCriticalSection(&g_log_cs);
#endif

    /* Console output */
    printf("[%s] ", level_name(level));
    vprintf(fmt, args);
    printf("\n");
    fflush(stdout);

    /* File output — va_list is single-use, so we need a copy for the second pass */
    if (g_log_file) {
        va_list args_copy;
        va_copy(args_copy, args);
        print_timestamp(g_log_file);
        fprintf(g_log_file, " [%s] ", level_name(level));
        vfprintf(g_log_file, fmt, args_copy);
        fprintf(g_log_file, "\n");
        fflush(g_log_file);
        va_end(args_copy);
    }

#if defined(_WIN32)
    if (g_log_cs_ready) LeaveCriticalSection(&g_log_cs);
#endif

    va_end(args);
}
