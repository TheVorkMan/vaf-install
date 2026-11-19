/* The archive is read with the same zip reader the image step uses; all this
 * adds is the choice of entries and keeping them in memory.
 */
#include <stdlib.h>
#include <string.h>

#include "archive.h"
#include "unzip.h"

static const char *base_name(const char *name)
{
  const char *base = name;
  const char *p;

  for (p = name; *p != '\0'; p++) {
    if (*p == '/') base = p + 1;
  }

  return base;
}

struct picker {
  vaf_entry *entries;
  size_t count;
};

static int take_entry(void *user, const char *name, const unsigned char *data, size_t len)
{
  struct picker *picker = (struct picker *)user;
  const char *base = base_name(name);
  size_t i;

  for (i = 0; i < picker->count; i++) {
    vaf_entry *entry = &picker->entries[i];

    if (entry->data != NULL) continue;
    if (strcmp(name, entry->name) != 0 && strcmp(base, entry->name) != 0) continue;

    entry->data = (unsigned char *)malloc(len > 0 ? len : 1);
    if (entry->data == NULL) return -1;

    if (len > 0) memcpy(entry->data, data, len);
    entry->size = len;
    return 0;
  }

  return 0;
}

static void report(void *user, const char *line)
{
  (void)user;
  (void)line;
}

int vaf_archive_pick(const unsigned char *zip, size_t zip_size,
                     vaf_entry *entries, size_t count,
                     char *err, size_t err_size)
{
  struct picker picker;
  vz_ctx ctx;
  size_t i;

  for (i = 0; i < count; i++) {
    entries[i].data = NULL;
    entries[i].size = 0;
  }

  picker.entries = entries;
  picker.count = count;

  ctx.write = take_entry;
  ctx.log = report;
  ctx.user = &picker;
  ctx.files = 0;
  ctx.bytes = 0;

  return vz_extract(zip, zip_size, &ctx, err, err_size);
}
