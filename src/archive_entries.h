/* Picking the named entries out of the install archive held in memory.
 *
 * This is the archive side of an install and nothing else: the caller says which
 * names it wants and gets their bytes, so no step has to know what a zip is. The
 * reader underneath is unzip.c, the one the image step uses to stream a single
 * entry straight to disk.
 *
 * The archive is small -- the image inside it is already compressed -- so it is
 * read whole and every wanted entry is copied into its own buffer. A missing
 * entry is not an error: the payload installs what the archive carries and skips
 * the rest.
 */
#ifndef VAF_ARCHIVE_ENTRIES_H
#define VAF_ARCHIVE_ENTRIES_H

#include <stddef.h>

typedef struct {
  const char *name;        /* basename the archive entry is matched against */
  unsigned char *data;     /* filled in when the entry was found (malloc'ed) */
  size_t size;
} vaf_archive_entry;

/* Reads every entry of `zip` and stores the ones named in `entries`. Returns 0
   when the archive could be read at all, -1 with a reason in `err` otherwise. */
int vaf_archive_entries_pick(const unsigned char *zip, size_t zip_size,
                             vaf_archive_entry *entries, size_t count,
                             char *err, size_t err_size);

#endif
