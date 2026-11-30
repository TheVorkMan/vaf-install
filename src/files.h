/* Moving files: the bytes the archive carries, and the same bytes put on the
 * console by hand.
 *
 * A row of `vaf_file` is a file with a name and a place, and nothing else: what
 * the bytes mean is the business of the step that knows the format. That is why
 * `vaf_files_install` writes, flushes, renames and unlinks the stale copy the row
 * names, and stops there -- the image step, which has to be sure, checks its own
 * file after the rename.
 */
#ifndef VAF_FILES_H
#define VAF_FILES_H

#include <stddef.h>

/* One file that is installed by being put where it belongs. `name` is the name
   in the archive and in the local folder, which is also the name on the console;
   `dir` is the folder it lands in, made when it is missing; `max` is the largest
   file that could still be this one; `stale` is the pre-rendered copy the console
   prefers over it, removed after it lands, or empty when there is none;
   `unlink_first` removes the target before it is written, for a file the console
   would otherwise keep. The names live in the row itself, not behind a pointer,
   because a pointer in a read-only table is a relocation and a bin loader applies
   none. */
typedef struct {
  char name[48];
  char dir[48];
  unsigned max;
  char stale[48];
  int unlink_first;
} vaf_file;

/* 1 when `path` is a folder that can be opened, 0 otherwise. */
int vafi_files_dir(const char *path);

/* 1 when `path` is a file that can be opened, 0 otherwise. */
int vafi_files_exists(const char *path);

/* Creates `path` and the folders above it. Returns 0 when the folder is there
   afterwards, -1 with a line in the report otherwise. */
int vafi_files_make_dir(const char *path);

/* The whole file into a malloc'ed buffer the caller frees. An empty file and one
   larger than `max` are refused. Returns 0 when the bytes were read. */
int vafi_files_read(const char *path, size_t max, unsigned char **data, size_t *size);

/* Writes `data` to `<dir>/<name>.part` and renames it over `<dir>/<name>`, then
   removes `<dir>/<stale>` when the row names one, so a run that dies half way
   leaves the old file in place. A row with `unlink_first` removes the target
   before the write instead. An empty file is skipped and returns 0. Returns 0
   when the file is in place. */
int vaf_files_install(const vaf_file *file, const unsigned char *data, size_t size);

#endif
