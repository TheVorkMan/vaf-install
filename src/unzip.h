/* Reading a zip archive: central directory, local headers, stored and deflated
 * entries. Portable C -- the file system is the caller's business, which is what
 * lets the same code run in the payload and in a test on the PC.
 */
#ifndef UNZIP_H
#define UNZIP_H

#include <stddef.h>

#include "inflate.h"

/* One file out of the archive, with its whole contents in memory. `name` is the
   path as stored in the zip, already normalized (forward slashes, no "." or ".."
   component, no leading slash). Return 0 to continue, anything else to stop. */
typedef int (*zip_write_fn)(void *user, const char *name,
                           const unsigned char *data, size_t len);

/* One line about what happened: an unsupported entry, a skipped directory.
   May be NULL. */
typedef void (*zip_log_fn)(void *user, const char *line);

typedef struct {
  zip_write_fn write;
  zip_log_fn log;
  void *user;

  /* Filled in by zip_extract. */
  unsigned files;
  unsigned long long bytes;
} zip_ctx;

#define ZIP_ERR_LEN 256

/* Extract every file of the archive. Returns 0 when all of them were written,
   -1 on the first failure with a one-line reason in `err`. */
int zip_extract(const unsigned char *zip, size_t zip_size, zip_ctx *ctx,
                char *err, size_t err_size);

/* Extract one entry, in pieces, without holding it in memory: `name` is matched
   against the entry's full path and against its last component, so an archive
   made with "zip download0.zip download0.dat" and one that kept a directory in
   front both work. The chunks go to `write` in order. Returns 0 when the entry
   was found and written, -1 otherwise (missing entry, bad data, sink refused).
   `out_size` receives the uncompressed length and may be NULL. */
int zip_extract_file(const unsigned char *zip, size_t zip_size,
                     const char *name, inflate_sink_fn write, void *user,
                     unsigned long long *out_size, char *err, size_t err_size);

#endif
