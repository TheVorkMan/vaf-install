/* Only the formatting the payload uses: there are no streams in here, the
   payload has no terminal. */
#ifndef VAF_STDIO_H
#define VAF_STDIO_H

#include <stdarg.h>
#include <stddef.h>

int snprintf(char *buf, size_t size, const char *fmt, ...)
  __attribute__((format(printf, 3, 4)));

int vsnprintf(char *buf, size_t size, const char *fmt, va_list args)
  __attribute__((format(printf, 3, 0)));

#endif
