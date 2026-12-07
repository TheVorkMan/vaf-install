/* The save step: put localstorage.aes into the save the console has.
 *
 * Vue mounts /user/home/<uid>/savedata/CUSA00960/sdimg_localstorage.aes (a PFS
 * image of 96 32 KB blocks) as /savedata0 and reads /savedata0/localstorage.aes
 * from it. That file is what carries forceCachedPayloadAuth, the manifestUrl
 * pointing at the local download0 and the fake PSN token.
 *
 * Copying a save image and its sealed key from another console does not work:
 * the image carries the account binding the console wrote when it created the
 * save. So the image is left alone -- it is copied to /data, mounted with its
 * own sealed key, the file is written inside, and only then is the image put
 * back. The key, param.sfo and the keystone are not touched.
 */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>

#include "defaults.h"
#include "log.h"
#include "save.h"
#include "ps4/syscall.h"

#define SAVE_TITLE "CUSA00960"

/* The file inside the save, and the image that holds it. */
#define CONTENT_NAME "localstorage.aes"
#define IMAGE_PREFIX "sdimg_"

/* The name some older guides use for the sealed key next to the image. It is
   only a fallback: the file rotated with the save is preferred. */
#define KEY_ALT_NAME "sce_sdmemory"

#define KEY_LEN 96u
#define KEY_MAGIC "pfsSKKey"
#define KEY_MAGIC_LEN 8u
#define DEC_KEY_LEN 32u
#define BLOCK_SIZE 32768u

/* The encrypted localstorage is a few hundred bytes; anything near a block is
   the save image itself, put in the wrong place. */
#define MAX_CONTENT (64u * 1024u)

/* SBL: hand it the 96-byte sealed key, get the 32-byte volume key back at
   offset 96 of the same buffer. */
#define SBL_DECRYPT_KEY 0xc0845302UL

#define SAVE_LIBRARY_NAME "libSceFsInternalForVsh.sprx"

/* The places the library is looked for, in order. Returned rather than kept in a
   table of pointers, which is a relocation and a bin loader applies none. */
static const char *save_library(int index)
{
  switch (index) {
    case 0: return "/system/priv/lib/" SAVE_LIBRARY_NAME;
    case 1: return "/system/common/lib/" SAVE_LIBRARY_NAME;
    case 2: return SAVE_LIBRARY_NAME;
    default: return NULL;
  }
}

#define WORK_DIR SAVE_WORK_DIR
#define WORK_IMAGE WORK_DIR "/image"
#define WORK_KEY WORK_DIR "/key.bin"
#define WORK_MOUNT WORK_DIR "/mnt"

#define COPY_CHUNK (64u * 1024u)

enum key_state {
  KEY_UNSEALED = 0,
  KEY_UNAVAILABLE = 1,
  KEY_REJECTED = -1
};

/* sceFsMountSaveData's argument: a byte, padding, then the budget id. */
typedef struct {
  unsigned char read_only;
  unsigned char pad[7];
  const char *budgetid;
} mount_options;

typedef struct {
  unsigned char pad[16];
} umount_options;

static int (*save_mount_init)(mount_options *opt);
static int (*save_mount)(mount_options *opt, const char *volume, const char *mount,
                         unsigned char *key);
static int (*save_umount_init)(umount_options *opt);
static int (*save_umount)(umount_options *opt, const char *mount, int handle,
                          int ignore_errors);

static unsigned char copy_buf[COPY_CHUNK];
static unsigned char sbl_buf[KEY_LEN + DEC_KEY_LEN];
static unsigned char sealed_key[KEY_LEN];
static unsigned char decrypted_key[DEC_KEY_LEN];
static unsigned char check[MAX_CONTENT];
static int key_keyset = 0;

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

static int exists(const char *path)
{
  int fd = open(path, O_RDONLY, 0);

  if (fd < 0) return 0;
  close(fd);
  return 1;
}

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

static int ends_with(const char *text, const char *suffix)
{
  size_t text_len = strlen(text);
  size_t suffix_len = strlen(suffix);

  if (text_len < suffix_len) return 0;

  return memcmp(text + text_len - suffix_len, suffix, suffix_len) == 0;
}

/* getdents() hands back records, not names; this walks them without a libc
   opendir. Each call fills `name` with one entry, or returns 0 at the end. */
struct dir_list {
  int fd;
  int len;
  int pos;
  unsigned char buf[4096] __attribute__((aligned(8)));
};

static int dir_open(struct dir_list *list, const char *path)
{
  list->fd = open(path, O_RDONLY, 0);
  list->len = 0;
  list->pos = 0;

  return list->fd >= 0 ? 0 : -1;
}

static void dir_close(struct dir_list *list)
{
  if (list->fd >= 0) close(list->fd);
  list->fd = -1;
}

static int dir_next(struct dir_list *list, char *name, size_t size)
{
  for (;;) {
    struct dirent *entry;

    if (list->fd < 0) return 0;

    if (list->pos >= list->len) {
      int got = getdents(list->fd, list->buf, sizeof(list->buf));

      if (got <= 0) return 0;
      list->len = got;
      list->pos = 0;
    }

    entry = (struct dirent *)(void *)(list->buf + list->pos);

    if (entry->d_reclen == 0 || list->pos + (int)entry->d_reclen > list->len) {
      return 0;
    }

    list->pos += entry->d_reclen;

    if (entry->d_namlen == 0) continue;
    if (entry->d_name[0] == '.' &&
        (entry->d_namlen == 1 || (entry->d_namlen == 2 && entry->d_name[1] == '.'))) {
      continue;
    }
    if ((size_t)entry->d_namlen >= size) continue;

    memcpy(name, entry->d_name, entry->d_namlen);
    name[entry->d_namlen] = '\0';
    return 1;
  }
}

/* The save folder of the user Vue runs under. It is found by looking for the
   folder that already has it -- a console with several users would otherwise
   get the save under whoever happens to be listed first. */
static int find_save_dir(char *out, size_t size)
{
  struct dir_list list;
  char name[256];
  char candidate[PATH_LEN];

  if (dir_open(&list, "/user/home") != 0) {
    log_printf("save", "cannot read /user/home (%d)", errno);
    return 0;
  }

  while (dir_next(&list, name, sizeof(name))) {
    if ((size_t)snprintf(candidate, sizeof(candidate), "/user/home/%s/savedata/" SAVE_TITLE,
                         name) >= sizeof(candidate)) {
      continue;
    }

    if (exists(candidate)) {
      log_printf("save", "save folder: %s", candidate);
      (void)snprintf(out, size, "%s", candidate);
      dir_close(&list);
      return 1;
    }

    log_printf("save", "no %s", candidate);
  }

  dir_close(&list);

  /* Without a save of its own the app has never created one, and there is
     nothing to write the file into. */
  log_printf("save", "there is no " SAVE_TITLE " save under /user/home");
  log_printf("save", "open Vue once so it creates the save, then run this payload again");
  return 0;
}

/* The image file in the save folder. Its name carries the save's dirName, so
   the one that is already there is used as it is. */
static int find_image_name(const char *dir, char *out, size_t size)
{
  struct dir_list list;
  char name[256];
  char first[256];
  int count = 0;

  first[0] = '\0';

  if (dir_open(&list, dir) != 0) {
    log_printf("save", "cannot read %s (%d)", dir, errno);
    return -1;
  }

  while (dir_next(&list, name, sizeof(name))) {
    if (memcmp(name, IMAGE_PREFIX, sizeof(IMAGE_PREFIX) - 1) != 0) continue;
    if (ends_with(name, ".part")) continue;

    if (strcmp(name, IMAGE_PREFIX "localstorage.aes") == 0) {
      (void)snprintf(out, size, "%s", name);
      dir_close(&list);
      return 1;
    }

    if (count == 0) (void)snprintf(first, sizeof(first), "%s", name);
    count++;
  }

  dir_close(&list);

  if (count > 1) {
    log_printf("save", "%s holds more than one " IMAGE_PREFIX "* file (the first is %s)",
            dir, first);
    return -1;
  }

  if (count == 1) {
    (void)snprintf(out, size, "%s", first);
    return 1;
  }

  (void)snprintf(out, size, IMAGE_PREFIX "localstorage.aes");
  return 0;
}

/* The key is stored as <dirName>.bin next to sdimg_<dirName>. */
static void key_name_for(const char *image, char *out, size_t size)
{
  const char *base = image;
  size_t prefix_len = sizeof(IMAGE_PREFIX) - 1;

  if (memcmp(image, IMAGE_PREFIX, prefix_len) == 0) base = image + prefix_len;

  (void)snprintf(out, size, "%s.bin", base);
}

static int load_key(const char *path)
{
  unsigned long long size = 0;
  ssize_t got;
  int fd;

  if (file_size(path, &size) != 0) {
    log_printf("save", "cannot open %s (%d)", path, errno);
    return -1;
  }

  if (size != KEY_LEN) {
    log_printf("save", "%s is %llu bytes; a sealed save key is %u", path, size, KEY_LEN);
    return -1;
  }

  fd = open(path, O_RDONLY, 0);
  if (fd < 0) {
    log_printf("save", "cannot open %s (%d)", path, errno);
    return -1;
  }

  got = read(fd, sealed_key, KEY_LEN);
  close(fd);

  if (got != (ssize_t)KEY_LEN) {
    log_printf("save", "%s could not be read whole", path);
    return -1;
  }

  if (memcmp(sealed_key, KEY_MAGIC, KEY_MAGIC_LEN) != 0) {
    log_printf("save", "%s does not start with " KEY_MAGIC ": it is not a sealed save key",
            path);
    return -1;
  }

  key_keyset = sealed_key[8] | (sealed_key[9] << 8);
  log_printf("save", "sealed key: %s (%u bytes, keyset %d)", path, KEY_LEN, key_keyset);
  return 0;
}

/* Unseal the key. The volume key has to be in hand to mount the image, so a
   refusal is a stop rather than a warning. */
static int unseal_key(void)
{
  int fd;
  int rc;
  int saved_errno;

  fd = open("/dev/sbl_srv", O_RDWR, 0);
  if (fd < 0) {
    log_printf("save", "cannot open /dev/sbl_srv (%d): the key cannot be unsealed", errno);
    return KEY_UNAVAILABLE;
  }

  memset(sbl_buf, 0, sizeof(sbl_buf));
  memcpy(sbl_buf, sealed_key, KEY_LEN);

  rc = ioctl(fd, SBL_DECRYPT_KEY, sbl_buf);
  saved_errno = errno;
  close(fd);

  if (rc < 0) {
    memset(sbl_buf, 0, sizeof(sbl_buf));
    log_printf("save", "the console refused to unseal the key (%d)",
               saved_errno);
    return KEY_REJECTED;
  }

  memcpy(decrypted_key, sbl_buf + KEY_LEN, DEC_KEY_LEN);
  memset(sbl_buf, 0, sizeof(sbl_buf));

  log_printf("save", "the console unsealed the key -- the save belongs to this keyset");
  return KEY_UNSEALED;
}

static int copy_to(const char *from, const char *to)
{
  int in = open(from, O_RDONLY, 0);
  int out;
  int rc = 0;

  if (in < 0) return -1;

  out = open(to, O_WRONLY | O_CREAT | O_TRUNC, 0777);
  if (out < 0) {
    close(in);
    return -1;
  }

  for (;;) {
    ssize_t n = read(in, copy_buf, sizeof(copy_buf));

    if (n < 0) {
      rc = -1;
      break;
    }
    if (n == 0) break;
    if (write_all(out, copy_buf, (size_t)n) != 0) {
      rc = -1;
      break;
    }
  }

  if (close(out) != 0) rc = -1;
  close(in);

  return rc;
}

/* Write the new file beside the old one, whole and read back, before anything
   replaces the old file: a run that dies here leaves the save as it was. */
static int stage(const char *source, const char *target, unsigned long long expected)
{
  char part[PATH_LEN];
  unsigned long long size = 0;

  if ((size_t)snprintf(part, sizeof(part), "%s.part", target) >= sizeof(part)) {
    log_printf("save", "the path %s.part is too long", target);
    return -1;
  }

  unlink(part);

  if (copy_to(source, part) != 0) {
    log_printf("save", "cannot write %s (%d)", part, errno);
    unlink(part);
    return -1;
  }

  if (file_size(part, &size) != 0 || size != expected) {
    log_printf("save", "%s came out at %llu bytes, not %llu", part, size, expected);
    unlink(part);
    return -1;
  }

  return 0;
}

/* Rename the staged file over the old one, and check that the name really
   moved. The fallback rewrites the file in place. */
static int commit(const char *target, unsigned long long expected)
{
  char part[PATH_LEN];
  unsigned long long size = 0;

  if ((size_t)snprintf(part, sizeof(part), "%s.part", target) >= sizeof(part)) {
    return -1;
  }

  /* The old image and the new one are the same length, so the size of the
     target proves nothing on its own: only a rename that reported success makes
     it worth reading, and a refused one goes to the copy below. */
  if (rename(part, target) == 0) {
    if (file_size(target, &size) == 0 && size == expected) return 0;
  } else {
    log_printf("save", "cannot replace %s (%d)", target, errno);
  }

  if (file_size(part, &size) != 0 || size != expected) {
    log_printf("save", "%s did not take the new file", target);
    return -1;
  }

  log_printf("save", "copying the file over %s in place (%llu bytes)", target, expected);

  if (copy_to(part, target) != 0) {
    log_printf("save", "cannot write %s (%d)", target, errno);
    return -1;
  }

  if (unlink(part) != 0 && errno != ENOENT) {
    log_printf("save", "could not remove %s (%d) -- delete it by hand", part, errno);
  }

  if (file_size(target, &size) != 0 || size != expected) {
    log_printf("save", "%s does not hold the new file", target);
    return -1;
  }

  return 0;
}

/* ---- the save layer ---------------------------------------------------- */

static int resolve_symbol(int handle, const char *name, void **target)
{
  long rc = syscall6(SYS_DYNLIB_DLSYM, handle, (long)name, (long)target, 0, 0, 0);

  if (rc != 0 || *target == NULL) {
    log_printf("save", "the save library has no %s (0x%08x)", name,
               (unsigned)rc);
    return -1;
  }

  return 0;
}

static int resolve_save_symbols(int handle)
{
  if (resolve_symbol(handle, "sceFsInitMountSaveDataOpt",
                     (void **)&save_mount_init) != 0 ||
      resolve_symbol(handle, "sceFsMountSaveData", (void **)&save_mount) != 0 ||
      resolve_symbol(handle, "sceFsInitUmountSaveDataOpt",
                     (void **)&save_umount_init) != 0 ||
      resolve_symbol(handle, "sceFsUmountSaveData", (void **)&save_umount) != 0) {
    return -1;
  }

  return 0;
}

typedef int (*start_module_function)(const char *path, size_t args,
                                     const void *argp, unsigned int flags,
                                     const void *opt, int *result);

/* sys_dynlib_load_prx takes the path, flags, and the module id (dlsym then
   takes that id as the handle). The call, not the return value, is where the id
   lands; a buffer left zero means the loader did nothing. */
static int load_save_module(const char *path)
{
  static start_module_function kernel_load;
  int module = 0;
  long rc;

  rc = syscall6(SYS_DYNLIB_LOAD_PRX, (long)path, 0, (long)&module, 0, 0, 0);
  if (rc >= 0 && module > 0) {
    log_printf("save", "%s loaded (module %d)", path, module);
    return module;
  }

  log_printf("save", "%s: the loader said 0x%08x, module id %d", path,
          (unsigned)(rc < 0 ? -rc : rc), module);

  if (kernel_load == NULL) {
    rc = syscall6(SYS_DYNLIB_DLSYM, HANDLE_LIBKERNEL,
                     (long)"sceKernelLoadStartModule", (long)&kernel_load, 0, 0, 0);
    if (rc != 0) {
      kernel_load = NULL;
      log_printf("save", "libkernel has no sceKernelLoadStartModule (0x%08x)", (unsigned)-rc);
      return -1;
    }
  }

  module = 0;
  rc = kernel_load(path, 0, NULL, 0, NULL, &module);

  if (rc < 0) {
    log_printf("save", "%s: sceKernelLoadStartModule said 0x%08x", path, (unsigned)-rc);
    return -1;
  }

  if (rc == 0 && module > 0) rc = module;
  if (rc <= 0) {
    log_printf("save", "%s: sceKernelLoadStartModule returned %d, module id %d",
            path, (int)rc, module);
    return -1;
  }

  log_printf("save", "%s loaded through sceKernelLoadStartModule (module %d)", path, (int)rc);
  return (int)rc;
}

/* The library the save manager itself uses. Which path exists depends on the
   firmware, so a miss on one is not the end: the next location is tried. */
static int load_save_library(void)
{
  const char *path;
  int i;
  int handle = 0;

  for (i = 0; (path = save_library(i)) != NULL && handle <= 0; i++) {
    if (path[0] == '/') {
      log_printf("save", "%s: %s", path, exists(path) ? "present" : "not found there");
    }

    handle = load_save_module(path);
    if (handle <= 0) continue;

    if (resolve_save_symbols(handle) == 0) {
      log_printf("save", "save library: %s (handle %d)", path, handle);
      return 0;
    }

    log_printf("save", "%s does not carry the save calls; trying the next location", path);
    handle = 0;
  }

  log_printf("save", "cannot load " SAVE_LIBRARY_NAME ": the save layer is out of reach");
  return -1;
}

/* Mount the working copy read-write. The copy lives on /data because a direct
   mount from the user's savedata path is not accepted. */
static int mount_working_copy(void)
{
  mount_options opt;
  int rc;

  memset(&opt, 0, sizeof(opt));
  if (save_mount_init(&opt) < 0) {
    log_printf("save", "sceFsInitMountSaveDataOpt failed");
    return -1;
  }

  opt.read_only = 0;
  opt.budgetid = "system";

  rc = save_mount(&opt, WORK_IMAGE, WORK_MOUNT, decrypted_key);
  if (rc < 0) {
    log_printf("save", "the console did not mount the save image (0x%08x)", (unsigned)rc);
    return -1;
  }

  log_printf("save", "mounted the working copy (handle %d)", rc);
  return rc;
}

static int unmount_working_copy(int handle)
{
  umount_options opt;
  int rc;

  memset(&opt, 0, sizeof(opt));
  if (save_umount_init(&opt) < 0) {
    log_printf("save", "sceFsInitUmountSaveDataOpt failed");
    return -1;
  }

  rc = save_umount(&opt, WORK_MOUNT, handle, 0);
  if (rc < 0) rc = save_umount(&opt, WORK_MOUNT, 0, 0);

  if (rc < 0) {
    log_printf("save", "the console did not unmount the save (0x%08x)", (unsigned)rc);
    return -1;
  }

  log_printf("save", "unmounted the working copy");
  return 0;
}

/* A previous run can die between the mount and the unmount (the loader kills
   the payload process once it is done). The stale mount would make the next
   mount fail with EBUSY, so it is dropped first, without a report. */
static void unmount_stale(void)
{
  umount_options opt;

  memset(&opt, 0, sizeof(opt));
  if (save_umount_init(&opt) < 0) return;

  (void)save_umount(&opt, WORK_MOUNT, 0, 1);
}

/* The file inside the mounted save. It is opened 0777 with the umask already
   zeroed: the app checks the mode of its localStorage before using it. */
static int write_inside_save(const unsigned char *data, size_t len)
{
  char path[PATH_LEN];
  int fd;

  if ((size_t)snprintf(path, sizeof(path), "%s/" CONTENT_NAME, WORK_MOUNT) >= sizeof(path)) {
    log_printf("save", "the path under %s is too long", WORK_MOUNT);
    return -1;
  }

  fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0777);
  if (fd < 0) {
    log_printf("save", "cannot open %s (%d)", path, errno);
    return -1;
  }

  if (write_all(fd, data, len) != 0) {
    log_printf("save", "cannot write %s (%d)", path, errno);
    close(fd);
    return -1;
  }

  if (chmod(path, 0777) != 0) {
    log_printf("save", "warning: cannot set 0777 on %s (%d)", path, errno);
  }
  if (fsync(fd) != 0) {
    log_printf("save", "warning: the file could not be flushed (%d)", errno);
  }

  close(fd);
  log_printf("save", "wrote %s (%lu bytes)", path, (unsigned long)len);
  return 0;
}

static int read_inside_save(unsigned char *out, size_t len)
{
  char path[PATH_LEN];
  ssize_t got;
  int fd;

  if ((size_t)snprintf(path, sizeof(path), "%s/" CONTENT_NAME, WORK_MOUNT) >= sizeof(path)) {
    return -1;
  }

  fd = open(path, O_RDONLY, 0);
  if (fd < 0) {
    log_printf("save", "cannot read %s back (%d)", path, errno);
    return -1;
  }

  got = read(fd, out, len);
  close(fd);

  if (got != (ssize_t)len) {
    log_printf("save", "%s reads back %ld bytes, not %lu", path, (long)got,
            (unsigned long)len);
    return -1;
  }

  return 0;
}

static void clean_work(void)
{
  unlink(WORK_IMAGE);
  unlink(WORK_KEY);
  rmdir(WORK_MOUNT);
  rmdir(WORK_DIR);
}

int save_install(const unsigned char *content, size_t content_len)
{
  char save_dir[PATH_LEN];
  char image_name[256];
  char key_name[256];
  char image_path[PATH_LEN];
  char key_path[PATH_LEN];
  char alt_key[PATH_LEN];
  unsigned long long image_size = 0;
  unsigned long long size = 0;
  int choice;
  int unsealed;
  int handle;

  /* The file inside the save has to be world-writable; the default umask would
     quietly clear that on a mounted PFS. */
  umask(0);

  if (content == NULL || content_len == 0) {
    log_printf("save", "nothing to write: " CONTENT_NAME " was not found");
    return -1;
  }

  if (content_len % BLOCK_SIZE == 0 && content_len >= 3145728u) {
    log_printf("save", "%s is %lu bytes: that is a save image, not the file inside it",
            CONTENT_NAME, (unsigned long)content_len);
    return -1;
  }

  if (content_len < 16 || content_len > MAX_CONTENT || content_len % 16 != 0) {
    log_printf("save", "the content is %lu bytes: not an encrypted "
               CONTENT_NAME, (unsigned long)content_len);
    return -1;
  }

  log_printf("save", "content: %lu bytes", (unsigned long)content_len);

  if (!find_save_dir(save_dir, sizeof(save_dir))) {
    return -1;
  }

  choice = find_image_name(save_dir, image_name, sizeof(image_name));
  if (choice < 0) {
    log_printf("save", "remove the extra image files, or name the right one "
            IMAGE_PREFIX "localstorage.aes");
    return -1;
  }

  if (choice == 0) {
    log_printf("save", "the save folder holds no " IMAGE_PREFIX
            "* image -- open Vue once so it creates the save");
    return -1;
  }

  if ((size_t)snprintf(image_path, sizeof(image_path), "%s/%s", save_dir, image_name) >=
      sizeof(image_path)) {
    log_printf("save", "the path under %s is too long", save_dir);
    return -1;
  }

  key_name_for(image_name, key_name, sizeof(key_name));
  if ((size_t)snprintf(key_path, sizeof(key_path), "%s/%s", save_dir, key_name) >=
      sizeof(key_path)) {
    log_printf("save", "the path under %s is too long", save_dir);
    return -1;
  }

  /* A save made before the key was renamed may still carry sce_sdmemory. */
  if (!exists(key_path) &&
      (size_t)snprintf(alt_key, sizeof(alt_key), "%s/" KEY_ALT_NAME, save_dir) <
          sizeof(alt_key) &&
      exists(alt_key)) {
    (void)snprintf(key_path, sizeof(key_path), "%s", alt_key);
    log_printf("save", "the save keeps its key as " KEY_ALT_NAME);
  }

  log_printf("save", "image: %s", image_path);
  log_printf("save", "key:   %s", key_path);

  if (file_size(image_path, &image_size) != 0) {
    log_printf("save", "cannot size %s (%d)", image_path, errno);
    return -1;
  }
  if (image_size < BLOCK_SIZE) {
    log_printf("save", "%s is %llu bytes: not a save image", image_path, image_size);
    return -1;
  }
  log_printf("save", "the save image holds %llu bytes (%llu blocks)",
             image_size, image_size / BLOCK_SIZE);

  if (load_key(key_path) != 0) return -1;

  unsealed = unseal_key();
  if (unsealed != KEY_UNSEALED) {
    log_printf("save", "not installing: the save cannot be opened on this console");
    log_printf("save", "the save on the console is unchanged");
    return -1;
  }

  /* Work on a copy: the console's image is only replaced after the whole round
     trip succeeded. */
  if (mkdir(WORK_DIR, 0777) != 0 && errno != EEXIST) {
    log_printf("save", "cannot create %s (%d)", WORK_DIR, errno);
    return -1;
  }
  unlink(WORK_IMAGE);
  unlink(WORK_KEY);

  log_printf("save", "copying the image to %s", WORK_IMAGE);
  if (copy_to(image_path, WORK_IMAGE) != 0) {
    log_printf("save", "cannot copy the image to %s (%d)", WORK_IMAGE, errno);
    clean_work();
    return -1;
  }
  if (file_size(WORK_IMAGE, &size) != 0 || size != image_size) {
    log_printf("save", "the working copy is %llu bytes, not %llu", size, image_size);
    clean_work();
    return -1;
  }
  if (copy_to(key_path, WORK_KEY) != 0) {
    log_printf("save", "cannot copy the key to %s (%d)", WORK_KEY, errno);
    clean_work();
    return -1;
  }

  if (load_save_library() != 0) {
    log_printf("save", "the save was not touched: reopen the console with GoldHEN, "
            "then run the payload again");
    clean_work();
    return -1;
  }

  if (mkdir(WORK_MOUNT, 0777) != 0 && errno != EEXIST) {
    log_printf("save", "cannot create %s (%d)", WORK_MOUNT, errno);
    clean_work();
    return -1;
  }

  unmount_stale();

  handle = mount_working_copy();
  if (handle < 0) {
    log_printf("save", "the save was not touched");
    clean_work();
    return -1;
  }

  if (write_inside_save(content, content_len) != 0) {
    log_printf("save",
               "nothing was written into the save; unmounting the copy");
    if (unmount_working_copy(handle) == 0) clean_work();
    return -1;
  }

  if (read_inside_save(check, content_len) != 0 ||
      memcmp(check, content, content_len) != 0) {
    log_printf("save", "the file inside the mounted save does not match what was written");
    if (unmount_working_copy(handle) == 0) clean_work();
    return -1;
  }
  log_printf("save", "read it back: %lu bytes, the same", (unsigned long)content_len);

  if (unmount_working_copy(handle) != 0) {
    log_printf("save", "the working copy was not flushed, so the save on the console "
            "is unchanged");
    log_printf("save", "the copy is left at %s; reboot the console before the next run",
            WORK_IMAGE);
    return -1;
  }

  /* Only now does the console's own image change. */
  if (stage(WORK_IMAGE, image_path, image_size) != 0) {
    log_printf("save", "the save image was not installed; the one on the console is "
            "unchanged");
    clean_work();
    return -1;
  }

  if (commit(image_path, image_size) != 0) {
    log_printf("save", "the image did not land in place; the old one may still be there");
    clean_work();
    return -1;
  }

  log_printf("save", "installed %s (%llu bytes)", image_path, image_size);
  clean_work();
  return 0;
}
