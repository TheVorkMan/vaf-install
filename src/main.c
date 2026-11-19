/* vaf-install: the image, the save and the icon in one run.
 *
 * Vue needs three things before it boots its own menu instead of the error
 * screen:
 *
 *   download0.dat      the image the app mounts (in the archive as a zip)
 *   localstorage.aes   the file inside the save, which fakes the payload auth
 *   icon0.png          the tile the console shows for the app
 *
 * They come from one install archive, laid out flat:
 *
 *   download0.dat.zip  the image, zipped
 *   localstorage.aes   208 bytes, encrypted
 *   icon0.png          the custom icon
 *
 * The archive is looked for in two places, in this order:
 *
 *   1. A folder on /data with the three files in it, put there by hand. The
 *      payload then installs what it finds and downloads nothing.
 *   2. The URL below, downloaded into memory. The archive is never written to
 *      disk: it is read out of the buffer and only the files inside it land.
 *
 * A missing file is skipped, not an error: an archive may carry only the image,
 * a console may already have the save. A step that fails stops the run before
 * the next one, so a console never ends up with a save pointing at an image
 * that is not there.
 *
 * Run it with Vue closed (GoldHEN's payload launcher, or elfldr on 9021), then
 * reboot and open Vue.
 */
#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "archive.h"
#include "http.h"
#include "icon.h"
#include "image.h"
#include "log.h"
#include "save.h"

#ifndef VAF_ARCHIVE_URL
#define VAF_ARCHIVE_URL "https://files.catbox.moe/vaf-install.zip"
#endif

#define LOG_PATH "/data/payloads/vaf-install.log"

/* Where the files are when they are put on the console by hand. */
static const char *const LOCAL_DIRS[] = {
  "/data/payloads/vaf-install",
  "/data/vaf-install",
  NULL
};

#define IMAGE_FILE "download0.dat.zip"
#define SAVE_FILE "localstorage.aes"
#define ICON_FILE "icon0.png"

#define IMAGE_MAX (64u * 1024u * 1024u)
#define SAVE_MAX (64u * 1024u)
#define ICON_MAX (16u * 1024u * 1024u)

#define PATH_MAX_LEN 1024

/* The whole file into a malloc'ed buffer. Anything larger than `max` is not one
   of the install files. */
static int read_whole(const char *path, size_t max, unsigned char **data, size_t *size)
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

/* The folder the user put the files in, if there is one. An empty folder is
   still a local install: it says the user meant to install from hand and the
   missing files are simply skipped. */
static const char *find_local_dir(void)
{
  int i;

  for (i = 0; LOCAL_DIRS[i] != NULL; i++) {
    int fd = open(LOCAL_DIRS[i], O_RDONLY | O_DIRECTORY, 0);

    if (fd < 0) continue;
    close(fd);
    return LOCAL_DIRS[i];
  }

  return NULL;
}

static int read_local(const char *dir, const char *name, size_t max,
                      unsigned char **data, size_t *size)
{
  char path[PATH_MAX_LEN];

  if ((size_t)snprintf(path, sizeof(path), "%s/%s", dir, name) >= sizeof(path)) {
    vaf_log("main", "the path %s/%s is too long", dir, name);
    return -1;
  }

  if (read_whole(path, max, data, size) != 0) {
    vaf_log("main", "no %s -- skipped", path);
    return -1;
  }

  vaf_log("main", "%s: %u bytes", path, (unsigned)*size);
  return 0;
}

int main(void)
{
  vaf_entry entries[3];
  const char *dir;
  unsigned char *image = NULL;
  unsigned char *save = NULL;
  unsigned char *icon = NULL;
  unsigned char *downloaded = NULL;
  size_t image_len = 0;
  size_t save_len = 0;
  size_t icon_len = 0;
  size_t downloaded_len = 0;
  char err[256];
  int result = 0;
  int installed_any = 0;
  int stop = 0;

  vaf_log_open(LOG_PATH, 0);
  vaf_log("main", "vaf-install: the image, the save and the icon");

  dir = find_local_dir();

  if (dir != NULL) {
    vaf_log("main", "local folder: %s (nothing is downloaded)", dir);
    (void)read_local(dir, IMAGE_FILE, IMAGE_MAX, &image, &image_len);
    (void)read_local(dir, SAVE_FILE, SAVE_MAX, &save, &save_len);
    (void)read_local(dir, ICON_FILE, ICON_MAX, &icon, &icon_len);
  } else {
    vaf_log("main", "no local folder on /data; downloading the archive");
    vaf_log("main", "url: %s", VAF_ARCHIVE_URL);

    err[0] = '\0';
    if (vaf_http_get(VAF_ARCHIVE_URL, &downloaded, &downloaded_len, err, sizeof(err)) != 0) {
      vaf_log("main", "download failed: %s", err[0] ? err : "unknown error");
      vaf_log("main", "put %s, %s and %s in %s instead",
              IMAGE_FILE, SAVE_FILE, ICON_FILE, LOCAL_DIRS[0]);
      vaf_log_close();
      return 1;
    }

    vaf_log("main", "downloaded %u bytes", (unsigned)downloaded_len);

    entries[0].name = IMAGE_FILE;
    entries[1].name = SAVE_FILE;
    entries[2].name = ICON_FILE;

    err[0] = '\0';
    if (vaf_archive_pick(downloaded, downloaded_len, entries, 3, err, sizeof(err)) != 0) {
      vaf_log("main", "the archive could not be read: %s",
              err[0] ? err : "unknown error");
      free(downloaded);
      vaf_log_close();
      return 1;
    }

    image = entries[0].data;
    image_len = entries[0].size;
    save = entries[1].data;
    save_len = entries[1].size;
    icon = entries[2].data;
    icon_len = entries[2].size;

    vaf_log("main", "%s: %s", IMAGE_FILE, image ? "found" : "not in the archive");
    vaf_log("main", "%s: %s", SAVE_FILE, save ? "found" : "not in the archive");
    vaf_log("main", "%s: %s", ICON_FILE, icon ? "found" : "not in the archive");

    free(downloaded);
    downloaded = NULL;
  }

  if (image == NULL && save == NULL && icon == NULL) {
    vaf_log("main", "nothing to install: no image, no save and no icon");
    vaf_log_close();
    return 1;
  }

  if (image != NULL) {
    if (vaf_image_install(image, image_len) != 0) {
      result = -1;
      stop = 1;
    } else {
      installed_any = 1;
    }
    free(image);
    image = NULL;
  } else {
    vaf_log("main", "no " IMAGE_FILE ": skipping the image");
  }

  if (!stop && save != NULL) {
    if (vaf_save_install(save, save_len) != 0) {
      result = -1;
      stop = 1;
    } else {
      installed_any = 1;
    }
    free(save);
    save = NULL;
  } else if (!stop) {
    vaf_log("main", "no " SAVE_FILE ": skipping the save");
  }

  if (!stop && icon != NULL) {
    if (vaf_icon_install(icon, icon_len) != 0) {
      result = -1;
    } else {
      installed_any = 1;
    }
    free(icon);
    icon = NULL;
  } else if (!stop) {
    vaf_log("main", "no " ICON_FILE ": skipping the icon");
  }

  if (stop) {
    vaf_log("main", "the run stopped before the remaining steps");
  }

  if (result == 0 && installed_any) {
    vaf_log("main", "done: reboot the console, then open Vue");
  }

  vaf_log_close();
  return result == 0 && installed_any ? 0 : 1;
}
