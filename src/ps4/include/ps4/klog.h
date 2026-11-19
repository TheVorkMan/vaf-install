/* The kernel log, which is where a payload's output is read. Same header name
   as the SDK's so main.c does not have to care which runtime is behind it. */
#ifndef VAF_PS4_KLOG_H
#define VAF_PS4_KLOG_H

int klog_printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
int klog_puts(const char *text);

#endif
