/* klog, which is where a payload's output is read: the same `syscall(0x259, 7,
 * ...)` the SDK's klog.h uses (crt/klog.c in ps4-payload-dev/sdk). The text is
 * expected to start with a syslog priority marker; the other payloads write
 * "<118>".
 */
#include <ps4/klog.h>
#include <stdarg.h>
#include <stdio.h>

#include "syscall.h"

static int send(const char *text)
{
  char line[640];

  snprintf(line, sizeof(line), "<118>%s", text);

  return (int)vaf_syscall(VAF_SYS_klog, 7, (long)line, 0, 0, 0, 0);
}

int klog_printf(const char *fmt, ...)
{
  char text[512];
  va_list args;

  va_start(args, fmt);
  vsnprintf(text, sizeof(text), fmt, args);
  va_end(args);

  return send(text);
}

int klog_puts(const char *text)
{
  return send(text);
}
