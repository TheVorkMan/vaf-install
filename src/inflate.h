/* Raw DEFLATE (RFC 1951), no zlib header, no allocation of its own. */
#ifndef INFLATE_H
#define INFLATE_H

#include <stddef.h>

/* Decompressed output, one piece at a time. The decoder keeps the last 32 KB as
   its window, so the pieces may be any size; the caller writes them wherever
   they go (a file, a buffer, a test). Return 0 to continue, anything else to
   stop the decoding. */
typedef int (*inflate_sink_fn)(void *user, const unsigned char *data,
                               size_t len);

/* Decompress one deflate stream from src, handing the result to sink, and
   expect exactly `expected` bytes -- the size the zip's central directory
   records. Nothing is buffered beyond the window, so a 256 MB image costs a
   few kilobytes here. Returns 0 on success and stores the number of bytes in
   *out (may be NULL), -1 on any malformed input or a size that does not match. */
int inflate_stream(const unsigned char *src, size_t src_size,
                   inflate_sink_fn sink, void *user,
                   size_t expected, size_t *out);

/* The same decoder into one buffer. dst_size is the expected length: the
   decoder fails rather than growing the buffer. Kept for the callers that
   already hold a whole entry (the zip reader and its host test). */
int inflate_buffer(const unsigned char *src, size_t src_size,
                   unsigned char *dst, size_t dst_size, size_t *out);

#endif
