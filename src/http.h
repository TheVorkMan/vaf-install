/* One HTTPS GET into memory, through the console's own network stack.
 *
 * The payload is freestanding and carries no TLS, so the download goes through
 * libSceNet/libSceSsl/libSceHttp -- the same libraries the console's store uses.
 * They are resolved at run time (dlsym over the loaded modules, then a load by
 * path), and every failure is a line in the report instead of a crash.
 */
#ifndef VAF_HTTP_H
#define VAF_HTTP_H

#include <stddef.h>

/* Downloads `url` into a malloc'ed buffer the caller frees. Returns 0 on a 200
   or 206 answer with the whole body read, -1 otherwise with a one-line reason
   in `err`. The body is capped at VAF_HTTP_MAX bytes. */
int vaf_http_get(const char *url, unsigned char **data, size_t *size,
                 char *err, size_t err_size);

#endif
