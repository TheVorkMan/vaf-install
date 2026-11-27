#ifndef VAF_HTTP_H
#define VAF_HTTP_H

#include <stddef.h>

/* Downloads `url` into a malloc'ed buffer the caller frees. 3xx answers are
   followed, up to five hops with a fresh connection and request each. Returns 0
   on a 200 or 206 answer with the whole body read, -1 otherwise with a one-line
   reason in `err`. The body is capped at VAF_HTTP_MAX bytes. */
int vafi_http_get(const char *url, unsigned char **data, size_t *size,
                 char *err, size_t err_size);

#endif
