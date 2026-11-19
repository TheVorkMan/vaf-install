/* The image step: download0.dat, out of the archive and into place.
 *
 * Vue mounts one file, /user/download/CUSA00960/download0.dat, and the archive
 * carries it zipped. The new image is written to download0.dat.part and renamed
 * over the old one only when every byte is there, so a failed run leaves the
 * console with the image it had. The result is read back -- the size and four
 * bytes at a fixed offset -- and download0_info.dat is removed afterwards,
 * because the app would otherwise read the index it cached for the old image.
 *
 * It must run with Vue closed: the app has the image mounted while it runs, and
 * writing from under a live mount is what this payload must not do.
 */
#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "image.h"
#include "log.h"
#include "unzip.h"

#define PATH_MAX_LEN 1024

/* The single file the payload installs, as it is named inside the archive. */
#define ENTRY "download0.dat"
#define INFO "download0_info.dat"

/* Four bytes taken from the image itself and compared with the file on the
   console after the install. This offset holds the UFS2 magic (19 01 54 19), so
   it also says the archive really is an image. */
#define PROBE_OFFSET 65516ull
#define PROBE_LEN 4

/* The folder Vue's image lives in. The second spelling is the one the upstream
   setup guide uses in a few places, so it is tried too rather than guessed. */
static const char *const BASES[] = {
  "/user/download/CUSA00960",
  "/user/download/CUSA000960",
  NULL
};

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

/* The image sits in the folder Vue's download0 comes from. The folder that
   already holds the image is that one -- a same-looking folder without it is
   not, and writing there leaves the console with the old image while every call
   still reports success. */
static const char *find_base(void)
{
  const char *fallback = NULL;
  int i;

  for (i = 0; BASES[i] != NULL; i++) {
    char probe[PATH_MAX_LEN];
    unsigned long long size;
    int fd = open(BASES[i], O_RDONLY, 0);

    if (fd < 0) {
      vaf_log("image", "no %s", BASES[i]);
      continue;
    }
    close(fd);

    if ((size_t)snprintf(probe, sizeof(probe), "%s/" ENTRY, BASES[i]) < sizeof(probe) &&
        file_size(probe, &size) == 0) {
      vaf_log("image", "%s holds " ENTRY " (%llu bytes)", BASES[i], size);
      return BASES[i];
    }

    vaf_log("image", "%s exists, but holds no " ENTRY, BASES[i]);
    if (fallback == NULL) fallback = BASES[i];
  }

  return fallback;
}

/* config.json in the mounted image is only readable while the app has it
   mounted. */
static int image_mounted(const char *base)
{
  char probe[PATH_MAX_LEN];
  int fd;

  if ((size_t)snprintf(probe, sizeof(probe), "%s/" ENTRY "/config.json", base) >=
      sizeof(probe)) {
    return 0;
  }

  fd = open(probe, O_RDONLY, 0);
  if (fd < 0) return 0;
  close(fd);
  return 1;
}

struct target {
  int fd;
  unsigned long long bytes;
  unsigned char probe[PROBE_LEN];
  int probe_ok;
};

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

static int write_chunk(void *user, const unsigned char *data, size_t len)
{
  struct target *t = (struct target *)user;
  unsigned long long before = t->bytes;

  if (!t->probe_ok && before <= PROBE_OFFSET &&
      before + (unsigned long long)len >= PROBE_OFFSET + PROBE_LEN) {
    memcpy(t->probe, data + (size_t)(PROBE_OFFSET - before), PROBE_LEN);
    t->probe_ok = 1;
  }

  if (write_all(t->fd, data, len) != 0) return -1;

  t->bytes = before + (unsigned long long)len;
  return 0;
}

/* A last resort for a kernel where rename() reports success and leaves both
   files where they were: copy the finished image over the old one. */
static int copy_over(const char *from, const char *to)
{
  static unsigned char buf[64 * 1024];
  int in = open(from, O_RDONLY, 0);
  int out;
  int rc = 0;

  if (in < 0) return -1;

  out = open(to, O_WRONLY | O_CREAT | O_TRUNC, 0666);
  if (out < 0) {
    close(in);
    return -1;
  }

  for (;;) {
    ssize_t n = read(in, buf, sizeof(buf));

    if (n < 0) {
      rc = -1;
      break;
    }
    if (n == 0) break;
    if (write_all(out, buf, (size_t)n) != 0) {
      rc = -1;
      break;
    }
  }

  if (close(out) != 0) rc = -1;
  close(in);

  return rc;
}

/* A successful rename() is not proof: the payload runs in someone else's
   process, and what that process sees under /user is not necessarily what the
   app mounts. The file is opened again, its size checked and four bytes of it
   compared with the ones that came out of the archive. */
static int installed(const char *target, const char *part, unsigned long long expected,
                     const unsigned char *probe)
{
  unsigned char seen[PROBE_LEN];
  unsigned long long size;
  int fd;

  if (file_size(part, &size) == 0) {
    vaf_log("image", "%s is still there (%llu bytes)", part, size);
    return 0;
  }

  if (file_size(target, &size) != 0) {
    vaf_log("image", "%s cannot be opened after the install", target);
    return 0;
  }

  if (size != expected) {
    vaf_log("image", "%s is %llu bytes, not %llu", target, size, expected);
    return 0;
  }

  fd = open(target, O_RDONLY, 0);
  if (fd < 0) {
    vaf_log("image", "%s cannot be read back (%d)", target, errno);
    return 0;
  }

  if (lseek(fd, (off_t)PROBE_OFFSET, SEEK_SET) != (off_t)PROBE_OFFSET ||
      read(fd, seen, sizeof(seen)) != (ssize_t)sizeof(seen)) {
    close(fd);
    vaf_log("image", "%s cannot be read at %llu (%d)", target, PROBE_OFFSET, errno);
    return 0;
  }

  close(fd);

  if (memcmp(seen, probe, sizeof(seen)) != 0) {
    vaf_log("image", "%s has %02x%02x%02x%02x at %llu, the archive has "
            "%02x%02x%02x%02x", target, seen[0], seen[1], seen[2], seen[3],
            PROBE_OFFSET, probe[0], probe[1], probe[2], probe[3]);
    return 0;
  }

  return 1;
}

int vaf_image_install(const unsigned char *zip, size_t zip_size)
{
  const char *base;
  unsigned long long entry_size = 0;
  unsigned long long info_size = 0;
  struct target out;
  char target[PATH_MAX_LEN];
  char part[PATH_MAX_LEN];
  char info[PATH_MAX_LEN];
  char err[VZ_ERR_LEN];
  int rc;

  err[0] = '\0';

  base = find_base();
  if (base == NULL) {
    vaf_log("image", "no /user/download/CUSA00960 on this console -- is Vue installed?");
    return -1;
  }

  if (image_mounted(base)) {
    vaf_log("image", "Vue is running and has %s mounted", base);
    vaf_log("image", "close Vue, then run this payload again");
    return -1;
  }

  if ((size_t)snprintf(target, sizeof(target), "%s/" ENTRY, base) >= sizeof(target) ||
      (size_t)snprintf(part, sizeof(part), "%s/" ENTRY ".part", base) >= sizeof(part) ||
      (size_t)snprintf(info, sizeof(info), "%s/" INFO, base) >= sizeof(info)) {
    vaf_log("image", "the path under %s is too long", base);
    return -1;
  }

  vaf_log("image", "image: %s", target);

  out.fd = open(part, O_WRONLY | O_CREAT | O_TRUNC, 0666);
  out.bytes = 0;
  out.probe_ok = 0;
  if (out.fd < 0) {
    vaf_log("image", "cannot create %s (%d)", part, errno);
    return -1;
  }

  rc = vz_extract_file(zip, zip_size, ENTRY, write_chunk, &out, &entry_size,
                       err, sizeof(err));

  if (close(out.fd) != 0 && rc == 0) {
    vaf_log("image", "cannot close %s (%d)", part, errno);
    rc = -1;
  }

  if (rc != 0) {
    vaf_log("image", "stopped: %s", err[0] ? err : "the image could not be written");
    unlink(part);
    vaf_log("image", "the image on the console is unchanged");
    return -1;
  }

  if (out.bytes != entry_size) {
    vaf_log("image", "wrote %llu of %llu bytes", out.bytes, entry_size);
    unlink(part);
    vaf_log("image", "the image on the console is unchanged");
    return -1;
  }

  if (!out.probe_ok) {
    vaf_log("image", "stopped: the archive is too short to be an image (%llu bytes)",
            entry_size);
    unlink(part);
    return -1;
  }

  vaf_log("image", "the archive holds %llu bytes, magic %02x%02x%02x%02x at %llu",
          entry_size, out.probe[0], out.probe[1], out.probe[2], out.probe[3],
          PROBE_OFFSET);
  vaf_log("image", "wrote %llu bytes to %s", out.bytes, part);

  if (rename(part, target) != 0) {
    vaf_log("image", "cannot replace %s (%d)", target, errno);
  }

  if (!installed(target, part, entry_size, out.probe)) {
    unsigned long long left = 0;

    if (file_size(part, &left) != 0) {
      vaf_log("image", "stopped: %s did not check out and %s is gone", target, part);
      return -1;
    }

    vaf_log("image", "copying the image over %s in place (%llu bytes)", target, left);
    if (copy_over(part, target) != 0) {
      vaf_log("image", "stopped: %s could not be written", target);
      return -1;
    }

    if (unlink(part) != 0) {
      vaf_log("image", "could not remove %s (%d) -- delete it by hand", part, errno);
    }

    if (!installed(target, part, entry_size, out.probe)) {
      vaf_log("image", "stopped: %s does not hold the new image", target);
      vaf_log("image", "leave %s in place and report this log", target);
      return -1;
    }
  }

  vaf_log("image", "installed %s (%llu bytes)", target, entry_size);

  /* The app may otherwise read the index it cached for the old image. */
  if (unlink(info) == 0) {
    vaf_log("image", "removed %s", info);
  } else if (errno != ENOENT) {
    vaf_log("image", "could not remove %s (%d) -- delete it by hand", info, errno);
  }

  if (file_size(info, &info_size) == 0) {
    vaf_log("image", "%s is still there (%llu bytes) -- delete it by hand", info,
            info_size);
  }

  return 0;
}
