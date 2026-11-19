/* Host test for vaf_archive_pick: the three entries the payload wants come out
 * of a zip made by zip(1), and an entry that is not in the archive stays empty.
 *
 *   test_archive ARCHIVE DIR
 *
 * DIR holds the files the archive was made from; every picked entry is compared
 * byte for byte with its file there.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "archive.h"

static unsigned char *slurp(const char *path, size_t *size)
{
  FILE *file = fopen(path, "rb");
  unsigned char *data;
  long length;

  if (file == NULL) return NULL;

  if (fseek(file, 0, SEEK_END) != 0) {
    fclose(file);
    return NULL;
  }
  length = ftell(file);
  if (length <= 0 || fseek(file, 0, SEEK_SET) != 0) {
    fclose(file);
    return NULL;
  }

  data = (unsigned char *)malloc((size_t)length);
  if (data == NULL) {
    fclose(file);
    return NULL;
  }

  if (fread(data, 1, (size_t)length, file) != (size_t)length) {
    free(data);
    fclose(file);
    return NULL;
  }

  fclose(file);
  *size = (size_t)length;
  return data;
}

static int matches(const vaf_entry *entry, const char *dir)
{
  char path[1024];
  unsigned char *want;
  size_t size = 0;
  int ok;

  if (entry->data == NULL) {
    fprintf(stderr, "error: %s was not picked\n", entry->name);
    return 0;
  }

  snprintf(path, sizeof(path), "%s/%s", dir, entry->name);
  want = slurp(path, &size);
  if (want == NULL) {
    fprintf(stderr, "error: cannot read %s\n", path);
    return 0;
  }

  ok = size == entry->size && memcmp(want, entry->data, size) == 0;
  if (!ok) {
    fprintf(stderr, "error: %s does not match (%lu bytes, the file has %lu)\n",
            entry->name, (unsigned long)entry->size, (unsigned long)size);
  }

  free(want);
  return ok;
}

int main(int argc, char **argv)
{
  vaf_entry entries[4];
  unsigned char *zip;
  size_t zip_size = 0;
  char err[256];
  int ok = 1;
  int i;

  if (argc != 3) {
    fprintf(stderr, "usage: test_archive ARCHIVE DIR\n");
    return 2;
  }

  zip = slurp(argv[1], &zip_size);
  if (zip == NULL) {
    fprintf(stderr, "error: cannot read %s\n", argv[1]);
    return 2;
  }

  entries[0].name = "download0.dat.zip";
  entries[1].name = "localstorage.aes";
  entries[2].name = "icon0.png";
  entries[3].name = "nope.bin";

  err[0] = '\0';
  if (vaf_archive_pick(zip, zip_size, entries, 4, err, sizeof(err)) != 0) {
    fprintf(stderr, "error: the archive could not be read: %s\n", err);
    free(zip);
    return 1;
  }

  for (i = 0; i < 3; i++) {
    if (!matches(&entries[i], argv[2])) ok = 0;
  }

  if (entries[3].data != NULL) {
    fprintf(stderr, "error: an entry that is not in the archive was filled in\n");
    ok = 0;
  }

  for (i = 0; i < 4; i++) free(entries[i].data);
  free(zip);

  if (!ok) return 1;

  printf("ok: %s (%lu bytes) -- three entries picked, the fourth left empty\n",
         argv[1], (unsigned long)zip_size);
  return 0;
}
