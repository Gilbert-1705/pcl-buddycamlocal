/* Logging. Each line goes to the file descriptor with one write(), so it
 * reaches the log on the card at once, from any thread, and is never held in
 * a stdio buffer (on the camera, stdout to a file stayed fully buffered and
 * camd's lines were lost). Never log secrets (passwords, tokens). */
#ifndef BCL_LOG_H
#define BCL_LOG_H

const char *log_clock(void);
void log_line(int fd, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

#define LOG(fmt, ...) log_line(1, "%s camd: " fmt "\n", log_clock(), ##__VA_ARGS__)
#define ERR(fmt, ...) log_line(2, "%s camd: error: " fmt "\n", log_clock(), ##__VA_ARGS__)

#endif
