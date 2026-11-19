/* The string functions the decoder leans on. Written plainly: the payload is
   built with -ffreestanding, so the compiler does not turn these loops into
   calls to themselves. */
#include <stddef.h>
#include <string.h>

void *memcpy(void *dst, const void *src, size_t len)
{
  unsigned char *to = (unsigned char *)dst;
  const unsigned char *from = (const unsigned char *)src;
  size_t i;

  for (i = 0; i < len; i++) to[i] = from[i];

  return dst;
}

void *memmove(void *dst, const void *src, size_t len)
{
  unsigned char *to = (unsigned char *)dst;
  const unsigned char *from = (const unsigned char *)src;

  if (to < from) {
    size_t i;
    for (i = 0; i < len; i++) to[i] = from[i];
  } else if (to > from) {
    while (len > 0) {
      len--;
      to[len] = from[len];
    }
  }

  return dst;
}

void *memset(void *dst, int value, size_t len)
{
  unsigned char *to = (unsigned char *)dst;
  size_t i;

  for (i = 0; i < len; i++) to[i] = (unsigned char)value;

  return dst;
}

int memcmp(const void *a, const void *b, size_t len)
{
  const unsigned char *left = (const unsigned char *)a;
  const unsigned char *right = (const unsigned char *)b;
  size_t i;

  for (i = 0; i < len; i++) {
    if (left[i] != right[i]) return (int)left[i] - (int)right[i];
  }

  return 0;
}

size_t strlen(const char *text)
{
  size_t len = 0;

  while (text[len] != '\0') len++;

  return len;
}

int strcmp(const char *a, const char *b)
{
  while (*a != '\0' && *a == *b) {
    a++;
    b++;
  }

  return (int)(unsigned char)*a - (int)(unsigned char)*b;
}
