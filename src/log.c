/* The report file and the kernel log, one line at a time. */
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <ps4/klog.h>

#include "log.h"

static int log_fd = -1;

int vafi_log_open(const char *path, int append)
{
  log_fd = open(path, O_WRONLY | O_CREAT | (append ? O_APPEND : O_TRUNC), 0666);
  return log_fd >= 0 ? 0 : -1;
}

void vafi_log(const char *tag, const char *fmt, ...)
{
  char body[448];
  char line[512];
  va_list ap;

  va_start(ap, fmt);
  vsnprintf(body, sizeof(body), fmt, ap);
  va_end(ap);

  snprintf(line, sizeof(line), "[%s] %s\n", tag, body);

  klog_printf("%s", line);

  if (log_fd >= 0) {
    /* A log that cannot be written is not worth stopping for. */
    (void)write(log_fd, line, strlen(line));
  }
}

void vafi_log_close(void)
{
  if (log_fd >= 0) close(log_fd);
  log_fd = -1;
}
