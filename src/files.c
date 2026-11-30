/* The file system side of an install: reading the hand-made folder, making the
 * folders the files land in, and putting a file in place.
 *
 * The .part name next to the target is the whole of the care taken here: the
 * finished file is renamed over the old one, so the console either has the new
 * file or the one it had. Nothing is read back and nothing is checked against
 * the bytes -- `vaf_file.max` is only there to keep a wrong entry out of memory.
 * A row that names a `stale` copy has it unlinked once the file is in place,
 * because the console draws that pre-rendered copy instead of the new file.
 */
#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "defaults.h"
#include "files.h"
#include "log.h"

static int write_all(int fd, const unsigned char *data, size_t len)
{
  while (len > 0) {
    ssize_t n = write(fd, data, len);

    if (n <= 0) return -1;
    data += (size_t)n;
    len -= (size_t)n;
  }

  return 0;
}

int vafi_files_dir(const char *path)
{
  int fd = open(path, O_RDONLY | O_DIRECTORY, 0);

  if (fd < 0) return 0;
  close(fd);
  return 1;
}

int vafi_files_exists(const char *path)
{
  int fd = open(path, O_RDONLY, 0);

  if (fd < 0) return 0;
  close(fd);
  return 1;
}

int vafi_files_make_dir(const char *path)
{
  char buf[VAF_PATH_MAX];
  size_t i;

  if (strlen(path) >= sizeof(buf)) {
    vafi_log("files", "the path %s is too long", path);
    return -1;
  }
  memcpy(buf, path, strlen(path) + 1);

  /* Every slash in turn, so /a/b/c is made even when only /a was there. */
  for (i = 1; buf[i] != '\0'; i++) {
    if (buf[i] != '/') continue;

    buf[i] = '\0';
    if (mkdir(buf, 0777) != 0 && errno != EEXIST) {
      vafi_log("files", "cannot create %s (%d)", buf, errno);
      return -1;
    }
    buf[i] = '/';
  }

  if (mkdir(buf, 0777) != 0 && errno != EEXIST) {
    vafi_log("files", "cannot create %s (%d)", buf, errno);
    return -1;
  }

  return 0;
}

int vafi_files_read(const char *path, size_t max, unsigned char **data, size_t *size)
{
  unsigned char *buf;
  off_t end;
  size_t got = 0;
  int fd;

  *data = NULL;
  *size = 0;

  fd = open(path, O_RDONLY, 0);
  if (fd < 0) return -1;

  end = lseek(fd, 0, SEEK_END);
  if (end <= 0 || (unsigned long long)end > max) {
    close(fd);
    return -1;
  }
  if (lseek(fd, 0, SEEK_SET) != 0) {
    close(fd);
    return -1;
  }

  buf = (unsigned char *)malloc((size_t)end);
  if (buf == NULL) {
    close(fd);
    return -1;
  }

  while (got < (size_t)end) {
    ssize_t n = read(fd, buf + got, (size_t)end - got);

    if (n <= 0) break;
    got += (size_t)n;
  }

  close(fd);

  if (got != (size_t)end) {
    free(buf);
    return -1;
  }

  *data = buf;
  *size = got;
  return 0;
}

int vaf_files_install(const vaf_file *file, const unsigned char *data, size_t size)
{
  char target[VAF_PATH_MAX];
  char part[VAF_PATH_MAX];
  int fd;

  if (file == NULL || data == NULL) return -1;

  if (size == 0) {
    vafi_log("files", "%s is empty, skipped", file->name);
    return 0;
  }

  if (size > file->max) {
    vafi_log("files", "%s is %lu bytes, more than this file can be", file->name,
            (unsigned long)size);
    return -1;
  }

  if (vafi_files_make_dir(file->dir) != 0) return -1;

  if ((size_t)snprintf(target, sizeof(target), "%s/%s", file->dir, file->name) >=
          sizeof(target) ||
      (size_t)snprintf(part, sizeof(part), "%s/%s.part", file->dir, file->name) >=
          sizeof(part)) {
    vafi_log("files", "the path %s/%s is too long", file->dir, file->name);
    return -1;
  }

  /* The console would otherwise keep drawing the copy it made of the old file,
     so this row is deleted first and only then written. */
  if (file->unlink_first) {
    if (unlink(target) == 0) {
      vafi_log("files", "removed %s", target);
    } else if (errno != ENOENT) {
      vafi_log("files", "cannot remove the old %s (%d)", target, errno);
      return -1;
    }
  }

  unlink(part);

  fd = open(part, O_WRONLY | O_CREAT | O_TRUNC, 0666);
  if (fd < 0) {
    vafi_log("files", "cannot create %s (%d)", part, errno);
    return -1;
  }

  if (write_all(fd, data, size) != 0) {
    vafi_log("files", "cannot write %s (%d)", part, errno);
    close(fd);
    unlink(part);
    return -1;
  }

  /* Flushed before the rename, so a console that loses power here keeps the old
     file rather than an empty one. */
  if (fsync(fd) != 0) {
    vafi_log("files", "warning: %s could not be flushed (%d)", part, errno);
  }
  close(fd);

  if (rename(part, target) != 0) {
    vafi_log("files", "cannot replace %s (%d)", target, errno);
    unlink(part);
    return -1;
  }

  vafi_log("files", "installed %s (%lu bytes)", target, (unsigned long)size);

  /* The console prefers the pre-rendered .dds over the picture, so a stale one
     would keep the old art on screen. */
  if (file->stale[0] != '\0') {
    char stale[VAF_PATH_MAX];

    if ((size_t)snprintf(stale, sizeof(stale), "%s/%s", file->dir, file->stale) <
        sizeof(stale)) {
      if (unlink(stale) == 0) {
        vafi_log("files", "removed %s", stale);
      } else if (errno != ENOENT) {
        vafi_log("files", "cannot remove %s (%d)", stale, errno);
      }
    }
  }

  return 0;
}
