/* The icon step: /user/appmeta/CUSA00960/icon0.png.
 *
 * The console draws the app's tile from a PNG in appmeta, not from inside the
 * app image, so the icon can be replaced without touching the app. The new file
 * is written next to the old one, read back, and only then renamed over it --
 * the same shape as the image step, for the same reason.
 */
#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "icon.h"
#include "log.h"

#define PATH_MAX_LEN 1024
#define ICON_DIR "/user/appmeta/CUSA00960"
#define ICON_NAME "icon0.png"

/* Every PNG starts with these eight bytes; a file without them is not one. */
static const unsigned char PNG_MAGIC[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};

static int file_size(const char *path, unsigned long long *size)
{
  off_t end;
  int fd = open(path, O_RDONLY, 0);

  if (fd < 0) return -1;

  end = lseek(fd, 0, SEEK_END);
  close(fd);

  if (end < 0) return -1;

  *size = (unsigned long long)end;
  return 0;
}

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

static int read_back(const char *path, unsigned long long *size)
{
  unsigned char head[8];
  int fd;

  if (file_size(path, size) != 0) return -1;

  fd = open(path, O_RDONLY, 0);
  if (fd < 0) return -1;

  if (read(fd, head, sizeof(head)) != (ssize_t)sizeof(head)) {
    close(fd);
    return -1;
  }
  close(fd);

  return memcmp(head, PNG_MAGIC, sizeof(head)) == 0 ? 0 : -1;
}

/* A console where the app was never installed has no appmeta folder; the icon
   is then skipped, because there is no tile to draw. */
static int appmeta_exists(void)
{
  int fd = open(ICON_DIR, O_RDONLY | O_DIRECTORY, 0);

  if (fd < 0) return 0;
  close(fd);
  return 1;
}

int vaf_icon_install(const unsigned char *png, size_t png_len)
{
  char target[PATH_MAX_LEN];
  char part[PATH_MAX_LEN];
  unsigned long long size = 0;
  int fd;

  if (png == NULL || png_len < sizeof(PNG_MAGIC)) {
    vaf_log("icon", "the icon is empty or too short -- skipped");
    return 0;
  }

  if (memcmp(png, PNG_MAGIC, sizeof(PNG_MAGIC)) != 0) {
    vaf_log("icon", "the icon is not a PNG -- skipped");
    return 0;
  }

  if (!appmeta_exists()) {
    vaf_log("icon", "no %s on this console -- the icon was skipped", ICON_DIR);
    return 0;
  }

  if ((size_t)snprintf(target, sizeof(target), "%s/" ICON_NAME, ICON_DIR) >=
      sizeof(target) ||
      (size_t)snprintf(part, sizeof(part), "%s/" ICON_NAME ".part", ICON_DIR) >=
      sizeof(part)) {
    vaf_log("icon", "the path under %s is too long", ICON_DIR);
    return -1;
  }

  unlink(part);

  fd = open(part, O_WRONLY | O_CREAT | O_TRUNC, 0666);
  if (fd < 0) {
    vaf_log("icon", "cannot create %s (%d)", part, errno);
    return -1;
  }

  if (write_all(fd, png, png_len) != 0) {
    vaf_log("icon", "cannot write %s (%d)", part, errno);
    close(fd);
    unlink(part);
    return -1;
  }

  if (fsync(fd) != 0) {
    vaf_log("icon", "warning: the icon could not be flushed (%d)", errno);
  }
  close(fd);

  if (read_back(part, &size) != 0 || size != (unsigned long long)png_len) {
    vaf_log("icon", "%s did not come out as a %lu byte PNG (%llu bytes)", part,
            (unsigned long)png_len, size);
    unlink(part);
    return -1;
  }

  if (rename(part, target) != 0) {
    vaf_log("icon", "cannot replace %s (%d)", target, errno);
  }

  if (read_back(target, &size) != 0 || size != (unsigned long long)png_len) {
    vaf_log("icon", "%s does not hold the new icon (%llu bytes)", target, size);
    unlink(part);
    return -1;
  }

  vaf_log("icon", "installed %s (%llu bytes)", target, size);
  return 0;
}
