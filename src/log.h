#ifndef LOG_H
#define LOG_H

#ifdef __cplusplus
extern "C" {
#endif

#define LOG_ERROR 1
#define LOG_WARN  2
#define LOG_INFO  3
#define LOG_DEBUG 4

/* Initialize logging: console always, optional file if file_path non-empty.
 * level: only messages at or below this level are printed (lower number = more severe). */
void log_init(const char *file_path, int level);

/* Shutdown logging (close file handle). */
void log_shutdown(void);

/* Printf-style logging. level must be one of LOG_* above. */
void log_printf(int level, const char *fmt, ...);

#ifdef __cplusplus
}
#endif

#endif /* LOG_H */
