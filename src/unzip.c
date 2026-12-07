/* A zip reader, small enough to live in a payload.
 *
 * The archive comes in as one buffer: the zip is a few megabytes, and the
 * console is not asked to page anything. The walk is the format's own: end of
 * central directory at the tail, one central record per file (that is where the
 * real sizes are, and where the local header is), then the local header for the
 * offset of the data.
 *
 * Only the two methods a zip of this size ever uses are handled -- 0 (stored)
 * and 8 (deflate). Anything else is reported and skipped, not guessed at.
 *
 * Names are sanitized before the caller sees them: a zip is a file from
 * somewhere else, and a name with ".." or a leading "/" would write outside the
 * image.
 */

#include "unzip.h"
#include "inflate.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define EOCD_SIG 0x06054b50UL     /* end of central directory */
#define CENTRAL_SIG 0x02014b50UL  /* central directory record */
#define LOCAL_SIG 0x04034b50UL    /* local file header */

#define EOCD_SIZE 22
#define MAX_COMMENT 65535
#define NAME_MAX_LEN 512
/* One entry of zip_extract cannot be larger than this; the whole archive is
   capped by the caller, which reads it into memory first. zip_extract_file has
   no such limit -- it never holds the entry. */
#define MAX_ENTRY (64UL * 1024UL * 1024UL)

static unsigned rd16(const unsigned char *p)
{
  return (unsigned)p[0] | ((unsigned)p[1] << 8);
}

static unsigned long rd32(const unsigned char *p)
{
  return (unsigned long)p[0] | ((unsigned long)p[1] << 8) |
         ((unsigned long)p[2] << 16) | ((unsigned long)p[3] << 24);
}

static void say(zip_ctx *ctx, const char *text)
{
  if (ctx->log) ctx->log(ctx->user, text);
}

static int fail(char *err, size_t err_size, const char *why)
{
  if (err && err_size > 0) snprintf(err, err_size, "%s", why);
  return -1;
}

/* Same name, safe to join onto a directory. A leading "./" is dropped (some
   zips store it), backslashes become slashes, and a ".." component rejects the
   entry outright. */
static int clean_name(char *name)
{
  size_t len = strlen(name);
  size_t start = 0;
  size_t i;

  while (len > 2 && name[0] == '.' && name[1] == '/') {
    memmove(name, name + 2, len - 1);
    len -= 2;
  }

  if (len == 0 || name[0] == '/' || name[0] == '\\') return -1;

  for (i = 0; i < len; i++) {
    if (name[i] == '\\') name[i] = '/';
  }

  for (i = 0; ; i++) {
    if (name[i] == '/' || name[i] == '\0') {
      size_t part = i - start;
      if (part == 2 && name[start] == '.' && name[start + 1] == '.') return -1;
      if (name[i] == '\0') break;
      start = i + 1;
    }
  }

  return 0;
}

static const char *base_name(const char *name)
{
  const char *base = name;
  const char *p;

  for (p = name; *p != '\0'; p++) {
    if (*p == '/') base = p + 1;
  }

  return base;
}

/* The end of central directory: the only record whose position is not written
   down anywhere, so it is found by looking back from the tail over the comment
   space the format allows. */
static int find_eocd(const unsigned char *zip, size_t zip_size, size_t *at)
{
  size_t last;
  size_t stop;
  size_t pos;

  if (zip_size < EOCD_SIZE) return -1;

  last = zip_size - EOCD_SIZE;
  stop = (zip_size > EOCD_SIZE + MAX_COMMENT) ? zip_size - EOCD_SIZE - MAX_COMMENT : 0;

  for (pos = last; ; pos--) {
    if (rd32(zip + pos) == EOCD_SIG) {
      *at = pos;
      return 0;
    }
    if (pos == stop) break;
  }

  return -1;
}

int zip_extract(const unsigned char *zip, size_t zip_size, zip_ctx *ctx,
                char *err, size_t err_size)
{
  size_t eocd;
  size_t cd;
  size_t count;
  size_t index;
  unsigned char *out = NULL;

  if (ctx == NULL || ctx->write == NULL) return fail(err, err_size, "no writer");
  if (zip == NULL || zip_size < EOCD_SIZE) return fail(err, err_size, "the archive is too small to be a zip");

  ctx->files = 0;
  ctx->bytes = 0;

  if (find_eocd(zip, zip_size, &eocd) != 0) {
    return fail(err, err_size, "no end of central directory: not a zip");
  }

  count = rd16(zip + eocd + 10);
  cd = (size_t)rd32(zip + eocd + 16);

  if (cd > zip_size) return fail(err, err_size, "the central directory starts past the archive");
  if (count == 0) return 0;

  for (index = 0; index < count; index++) {
    const unsigned char *record;
    unsigned method;
    unsigned long csize;
    unsigned long usize;
    unsigned long local_off;
    unsigned name_len;
    unsigned extra_len;
    unsigned comment_len;
    size_t data_at;
    char name[NAME_MAX_LEN];

    if (cd + 46 > zip_size) return fail(err, err_size, "the central directory is cut short");
    record = zip + cd;

    if (rd32(record) != CENTRAL_SIG) return fail(err, err_size, "a central directory record has the wrong signature");

    method = rd16(record + 10);
    csize = rd32(record + 20);
    usize = rd32(record + 24);
    name_len = rd16(record + 28);
    extra_len = rd16(record + 30);
    comment_len = rd16(record + 32);

    if (name_len == 0 || name_len >= NAME_MAX_LEN) return fail(err, err_size, "an entry has an unusable name length");
    if (cd + 46 + name_len > zip_size) return fail(err, err_size, "an entry name runs past the archive");

    memcpy(name, record + 46, name_len);
    name[name_len] = '\0';

    local_off = rd32(record + 42);
    cd += 46 + name_len + extra_len + comment_len;

    if (clean_name(name) != 0) {
      say(ctx, "skipped an entry with an unsafe path");
      continue;
    }

    /* A directory entry: the parents of every file are made on the way to the
       file, so there is nothing to do with it. */
    if (name[strlen(name) - 1] == '/') continue;

    if (local_off > zip_size || zip_size - (size_t)local_off < 30) {
      return fail(err, err_size, "an entry's local header is past the archive");
    }

    if (rd32(zip + local_off) != LOCAL_SIG) {
      return fail(err, err_size, "an entry has no local header where the directory says it is");
    }

    data_at = (size_t)local_off + 30 +
      rd16(zip + local_off + 26) + rd16(zip + local_off + 28);

    if (data_at + csize > zip_size) return fail(err, err_size, "an entry's data runs past the archive");
    if (usize > MAX_ENTRY) return fail(err, err_size, "an entry is larger than this payload accepts");

    out = (unsigned char *)malloc(usize > 0 ? (size_t)usize : 1);
    if (out == NULL) return fail(err, err_size, "out of memory");

    if (method == 0) {
      if (csize != usize) {
        free(out);
        out = NULL;
        return fail(err, err_size, "a stored entry has two different sizes");
      }
      if (usize > 0) memcpy(out, zip + data_at, (size_t)usize);
    } else if (method == 8) {
      size_t got = 0;
      if (inflate_buffer(zip + data_at, (size_t)csize, out, (size_t)usize, &got) != 0 ||
          got != (size_t)usize) {
        free(out);
        out = NULL;
        return fail(err, err_size, "an entry did not decompress to its recorded size");
      }
    } else {
      free(out);
      out = NULL;
      say(ctx, "skipped an entry that is not stored or deflated");
      continue;
    }

    if (ctx->write(ctx->user, name, out, (size_t)usize) != 0) {
      free(out);
      out = NULL;
      return fail(err, err_size, "an entry could not be written");
    }

    free(out);
    out = NULL;

    ctx->files++;
    ctx->bytes += (unsigned long long)usize;
  }

  return 0;
}

int zip_extract_file(const unsigned char *zip, size_t zip_size, const char *lookup,
                     inflate_sink_fn write, void *user,
                     unsigned long long *out_size, char *err, size_t err_size)
{
  size_t eocd;
  size_t cd;
  size_t count;
  size_t index;

  if (write == NULL || lookup == NULL) return fail(err, err_size, "no writer");
  if (zip == NULL || zip_size < EOCD_SIZE) return fail(err, err_size, "the archive is too small to be a zip");

  if (find_eocd(zip, zip_size, &eocd) != 0) {
    return fail(err, err_size, "no end of central directory: not a zip");
  }

  count = rd16(zip + eocd + 10);
  cd = (size_t)rd32(zip + eocd + 16);

  if (cd > zip_size) return fail(err, err_size, "the central directory starts past the archive");

  for (index = 0; index < count; index++) {
    const unsigned char *record;
    unsigned method;
    unsigned long csize;
    unsigned long usize;
    unsigned long local_off;
    unsigned name_len;
    unsigned extra_len;
    unsigned comment_len;
    size_t data_at;
    char name[NAME_MAX_LEN];

    if (cd + 46 > zip_size) return fail(err, err_size, "the central directory is cut short");
    record = zip + cd;

    if (rd32(record) != CENTRAL_SIG) return fail(err, err_size, "a central directory record has the wrong signature");

    method = rd16(record + 10);
    csize = rd32(record + 20);
    usize = rd32(record + 24);
    name_len = rd16(record + 28);
    extra_len = rd16(record + 30);
    comment_len = rd16(record + 32);

    if (name_len == 0 || name_len >= NAME_MAX_LEN) return fail(err, err_size, "an entry has an unusable name length");
    if (cd + 46 + name_len > zip_size) return fail(err, err_size, "an entry name runs past the archive");

    memcpy(name, record + 46, name_len);
    name[name_len] = '\0';

    local_off = rd32(record + 42);
    cd += 46 + name_len + extra_len + comment_len;

    if (clean_name(name) != 0) continue;
    if (name[strlen(name) - 1] == '/') continue;
    if (strcmp(name, lookup) != 0 && strcmp(base_name(name), lookup) != 0) continue;

    if (local_off > zip_size || zip_size - (size_t)local_off < 30) {
      return fail(err, err_size, "the entry's local header is past the archive");
    }

    if (rd32(zip + local_off) != LOCAL_SIG) {
      return fail(err, err_size, "the entry has no local header where the directory says it is");
    }

    data_at = (size_t)local_off + 30 +
      rd16(zip + local_off + 26) + rd16(zip + local_off + 28);

    if (data_at + csize > zip_size) return fail(err, err_size, "the entry's data runs past the archive");

    if (method == 0) {
      if (csize != usize) return fail(err, err_size, "a stored entry has two different sizes");
      if (usize > 0 && write(user, zip + data_at, (size_t)usize) != 0) {
        return fail(err, err_size, "the destination refused the data");
      }
    } else if (method == 8) {
      size_t got = 0;
      if (inflate_stream(zip + data_at, (size_t)csize, write, user,
                            (size_t)usize, &got) != 0 ||
          got != (size_t)usize) {
        return fail(err, err_size, "the entry did not decompress to its recorded size");
      }
    } else {
      return fail(err, err_size, "the entry is not stored or deflated");
    }

    if (out_size != NULL) *out_size = (unsigned long long)usize;
    return 0;
  }

  return fail(err, err_size, "the archive has no such entry");
}
