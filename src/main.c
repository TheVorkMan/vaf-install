/* vaf-install: the image and the icon in one run.
 *
 *   download0.dat      the image the app mounts (in the archive as a zip)
 *   icon0.png          the tile the console shows for the app
 *   pic1.png           the picture the console shows behind that tile
 *   pic1.dds           an optional pre-rendered splash, put over the old one
 *
 * A build with WITH_GUARD=1 also locks /user/patch/CUSA00960 once the files are
 * in, so the console cannot replace the patch Vue runs from (see guard.c).
 *
 * The save step is not in this build: localstorage.aes is only written by a
 * payload built with WITH_SAVE=1, which adds it back as a step of its own.
 *
 * They come from one place, looked for in this order:
 *
 *   1. The release archive itself, vaf-install.zip, in one of the local folders
 *      (see local_dir). It is read whole and the files come out of it; the
 *      single files next to it are not looked at.
 *   2. A local folder that holds at least one of the single files, put there by
 *      hand. The payload installs what it finds and downloads nothing. An empty
 *      folder is not a source: the primary folder is always there, because the
 *      report and the save's work folder live in it.
 *   3. The archive URLs baked in at build time, downloaded into memory. The
 *      archive is never written to disk.
 *
 * The image and the save are steps of their own one streams out of a zip,
 * the other mounts a save image. Everything else is a row in FILES: a name, the
 * folder it goes to, and the pre-rendered copy to delete once it is there. A new
 * file in the archive is one row there, and the loading, the report and the run
 * all follow from the table.
 *
 * If a file in local folder from initial vaf-install structure is missing -
 * it's skipped.
 */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "archive_entries.h"
#include "defaults.h"
#include "files.h"
#ifdef WITH_GUARD
#include "guard.h"
#endif
#include "http.h"
#include "image.h"
#include "log.h"
#include "notify.h"
#ifdef WITH_SAVE
#include "save.h"
#endif

/* The files whose whole step is "put this where it belongs". A row is a name in
   the archive, the folder it lands in, the largest size still worth reading, and
   the pre-rendered copy to remove afterwards, or an empty name when there is
   none. */
static const file_spec FILES[] = {
  { ICON_FILE, APPMETA_DIR, TILE_MAX, ICON_DDS, 0 },
  { PIC1_FILE, APPMETA_DIR, TILE_MAX, PIC1_DDS, 0 },
  { PIC1_DDS_FILE, APPMETA_DIR, TILE_MAX, "", 1 },
};

#define FILE_COUNT (sizeof(FILES) / sizeof(FILES[0]))

/* The image comes first in every list this file builds, the save step when the
   build has one, then the plain files. */
#ifdef WITH_SAVE
#define SAVE_STEP_COUNT 1
#else
#define SAVE_STEP_COUNT 0
#endif
#define STEP_COUNT (1 + SAVE_STEP_COUNT + FILE_COUNT)
#define IMAGE_STEP 0
#define SAVE_STEP (IMAGE_STEP + 1)
#define FILE_STEP(i) (IMAGE_STEP + 1 + SAVE_STEP_COUNT + (i))

/* The two URLs baked in at build time, tried in order. Both are NULL when the
   build was given none. Returned rather than kept in a table of pointers, which
   is a relocation and a bin loader applies none. */
static const char *archive_url(int index)
{
  if (index == 0) return ARCHIVE_URL;
  if (index == 1) return ARCHIVE_URL_2;
  return NULL;
}

/* Where the files are when they are put on the console by hand: the second USB
   port first, then the first one, and only then the console's own folder, so a
   stick wins over what an older run left in /data. */
static const char *local_dir(int index)
{
  if (index == 0) return LOCAL_DIR_USB_1;
  if (index == 1) return LOCAL_DIR_USB;
  if (index == 2) return LOCAL_DIR_PRIMARY;
  return NULL;
}

/* 1 when <dir>/<name> is a file that can be opened, 0 otherwise. */
static int dir_has(const char *dir, const char *name)
{
  char path[PATH_LEN];

  if ((size_t)snprintf(path, sizeof(path), "%s/%s", dir, name) >= sizeof(path)) {
    return 0;
  }

  return file_exists(path);
}

/* 1 when the folder holds at least one of the files an install is made of. */
static int dir_has_any(const char *dir)
{
  size_t i;

  if (dir_has(dir, IMAGE_FILE)) return 1;
#ifdef WITH_SAVE
  if (dir_has(dir, SAVE_FILE)) return 1;
#endif

  for (i = 0; i < FILE_COUNT; i++) {
    if (dir_has(dir, FILES[i].name)) return 1;
  }

  return 0;
}

/* The folder that holds the release archive on the console. It wins over the
   single files wherever the two of them are put. */
static const char *find_local_archive(void)
{
  const char *dir;
  int i;

  for (i = 0; (dir = local_dir(i)) != NULL; i++) {
    if (dir_has(dir, ARCHIVE_FILE)) return dir;
  }

  return NULL;
}

/* The folder that holds at least one of the single files, if there is one. The
   folders are checked by their files and not by their existence, because the
   primary one is made on every run for the report and the work folder. */
static const char *find_local_dir(void)
{
  const char *dir;
  int i;

  for (i = 0; (dir = local_dir(i)) != NULL; i++) {
    if (dir_has_any(dir)) return dir;
  }

  return NULL;
}

/* The names that were found, in the order the steps run. */
static void list_found(const archive_entry *steps, char *out, size_t size)
{
  size_t i;

  out[0] = '\0';

  for (i = 0; i < STEP_COUNT; i++) {
    size_t used = strlen(out);
    int written;

    if (steps[i].data == NULL || used >= size) continue;

    written = snprintf(out + used, size - used, "%s%s", used > 0 ? ", " : "",
                       steps[i].name);
    if (written < 0 || (size_t)written >= size - used) break;
  }
}

static int read_local(const char *dir, const char *name, size_t max,
                      unsigned char **data, size_t *size)
{
  char path[PATH_LEN];

  if ((size_t)snprintf(path, sizeof(path), "%s/%s", dir, name) >= sizeof(path)) {
    log_printf("main", "the path %s/%s is too long", dir, name);
    return -1;
  }

  if (read_file(path, max, data, size) != 0) {
    log_printf("main", "no %s -- skipped", path);
    return -1;
  }

  log_printf("main", "%s: %u bytes", path, (unsigned)*size);
  return 0;
}

/* The release archive in a local folder: read whole, then picked apart in
   memory. Returns 0 when every entry that is in it is in `steps`. */
static int read_local_archive(const char *dir, archive_entry *steps,
                              char *err, size_t err_size)
{
  char path[PATH_LEN];
  unsigned char *zip = NULL;
  size_t zip_len = 0;

  if ((size_t)snprintf(path, sizeof(path), "%s/" ARCHIVE_FILE, dir) >= sizeof(path)) {
    log_printf("main", "the path %s/" ARCHIVE_FILE " is too long", dir);
    return -1;
  }

  log_printf("main", "local archive: %s (nothing is downloaded)", path);

  if (read_file(path, ARCHIVE_MAX, &zip, &zip_len) != 0) {
    log_printf("main", "the archive could not be read -- is it larger than %u bytes?",
            (unsigned)ARCHIVE_MAX);
    return -1;
  }

  log_printf("main", "%s: %u bytes", path, (unsigned)zip_len);

  err[0] = '\0';
  if (archive_entries_pick(zip, zip_len, steps, STEP_COUNT, err, err_size) != 0) {
    log_printf("main", "the archive could not be read: %s",
            err[0] ? err : "unknown error");
    free(zip);
    return -1;
  }

  free(zip);
  return 0;
}

/* The archive into the buffers, one per step. Fills `err` and returns -1 when
   the archive could not be read at all. */
static int download_into(archive_entry *steps, char *err, size_t err_size)
{
  unsigned char *downloaded = NULL;
  size_t downloaded_len = 0;
  const char *url;
  int i;

  log_printf("main", "no local folder; downloading the archive");

  for (i = 0; (url = archive_url(i)) != NULL; i++) {
    log_printf("main", "url: %s", url);

    err[0] = '\0';
    if (http_get(url, &downloaded, &downloaded_len, err, err_size) == 0) {
      break;
    }

    log_printf("main", "download failed: %s", err[0] ? err : "unknown error");
  }

  if (downloaded == NULL) {
    log_printf("main", "no archive came through; put the files in %s instead",
            LOCAL_DIR_PRIMARY);
    notify("download failed: put the files in %s, or " ARCHIVE_FILE " there",
               LOCAL_DIR_PRIMARY);
    for (i = 0; i < (int)STEP_COUNT; i++) log_printf("main", "  %s", steps[i].name);
    return -1;
  }

  log_printf("main", "downloaded %u bytes", (unsigned)downloaded_len);
  notify("the archive came through (%u bytes), installing from it",
             (unsigned)downloaded_len);

  err[0] = '\0';
  if (archive_entries_pick(downloaded, downloaded_len, steps, STEP_COUNT,
                               err, err_size) != 0) {
    log_printf("main", "the archive could not be read: %s",
            err[0] ? err : "unknown error");
    notify("the downloaded archive could not be read, see " LOG_PATH);
    free(downloaded);
    return -1;
  }

  free(downloaded);
  return 0;
}

int main(void)
{
  archive_entry steps[STEP_COUNT];
  unsigned char *image = NULL;
  size_t image_len = 0;
#ifdef WITH_SAVE
  unsigned char *save = NULL;
  size_t save_len = 0;
#endif
  char err[256];
  char listing[512];
  const char *archive_dir;
  const char *dir;
  int from_archive = 0;
  int result = 0;
  int installed_any = 0;
  int stop = 0;
  int local_dir_state = 0;
  size_t i;

  for (i = 0; i < STEP_COUNT; i++) {
    steps[i].data = NULL;
    steps[i].size = 0;
  }

  steps[IMAGE_STEP].name = IMAGE_FILE;
#ifdef WITH_SAVE
  steps[SAVE_STEP].name = SAVE_FILE;
#endif
  for (i = 0; i < FILE_COUNT; i++) steps[FILE_STEP(i)].name = FILES[i].name;

  /* The report and the save's work folder live in the primary folder, so it is
     made before the log is opened; the files, not this folder, are the source. */
  if (!dir_exists(LOCAL_DIR_PRIMARY)) {
    local_dir_state = make_dir(LOCAL_DIR_PRIMARY) == 0 ? 1 : -1;
  }

  log_open(LOG_PATH, 0);
  log_printf("main", "vaf-install: the image and the files");
  if (local_dir_state > 0) log_printf("main", "made %s", LOCAL_DIR_PRIMARY);
  else if (local_dir_state < 0) {
    log_printf("main", "%s is missing and could not be made", LOCAL_DIR_PRIMARY);
  }
  log_printf("main", "archive URL: %s", archive_url(0) ? archive_url(0) : "none built in");

  archive_dir = find_local_archive();

  if (archive_dir != NULL) {
    from_archive = 1;

    if (read_local_archive(archive_dir, steps, err, sizeof(err)) != 0) {
      log_printf("main", "stopped: fix or remove %s/" ARCHIVE_FILE
              ", then run the payload again", archive_dir);
      notify("%s could not be read, see " LOG_PATH, ARCHIVE_FILE);
      log_close();
      return 1;
    }

    list_found(steps, listing, sizeof(listing));
    log_printf("main", "the archive is the install: the single files are not read");
    log_printf("main", "the archive holds: %s", listing[0] ? listing : "none of the files");
    notify("using %s/" ARCHIVE_FILE ": %s", archive_dir,
               listing[0] ? listing : "none of the files");
  } else if ((dir = find_local_dir()) != NULL) {
    log_printf("main", "local folder: %s (nothing is downloaded)", dir);
    (void)read_local(dir, steps[IMAGE_STEP].name, IMAGE_MAX,
                     &steps[IMAGE_STEP].data, &steps[IMAGE_STEP].size);
#ifdef WITH_SAVE
    (void)read_local(dir, steps[SAVE_STEP].name, SAVE_MAX,
                     &steps[SAVE_STEP].data, &steps[SAVE_STEP].size);
#endif
    for (i = 0; i < FILE_COUNT; i++) {
      (void)read_local(dir, FILES[i].name, FILES[i].max,
                       &steps[FILE_STEP(i)].data, &steps[FILE_STEP(i)].size);
    }

    list_found(steps, listing, sizeof(listing));
    log_printf("main", "local files: %s", listing[0] ? listing : "none");
    notify("local files in %s: %s", dir, listing[0] ? listing : "none");
  } else if (archive_url(0) == NULL) {
    log_printf("main", "no url specified, using the local files in %s", LOCAL_DIR_PRIMARY);
    log_printf("main", "put %s or these files in %s:", ARCHIVE_FILE, LOCAL_DIR_PRIMARY);
    for (i = 0; i < STEP_COUNT; i++) log_printf("main", "  %s", steps[i].name);
    notify("no url specified, please put files or one " ARCHIVE_FILE " in %s", LOCAL_DIR_PRIMARY);
    log_close();
    return 1;
  } else if (download_into(steps, err, sizeof(err)) != 0) {
    log_close();
    return 1;
  } else {
    from_archive = 1;
  }

  image = steps[IMAGE_STEP].data;
  image_len = steps[IMAGE_STEP].size;
#ifdef WITH_SAVE
  save = steps[SAVE_STEP].data;
  save_len = steps[SAVE_STEP].size;
#endif

  if (from_archive) {
    for (i = 0; i < STEP_COUNT; i++) {
      log_printf("main", "%s: %s", steps[i].name,
              steps[i].data ? "found" : "not in the archive");
    }
  }

  for (i = 0; i < STEP_COUNT; i++) {
    if (steps[i].data != NULL) break;
  }
  if (i == STEP_COUNT) {
    log_printf("main", "nothing to install: the source carries none of the files");
    notify("nothing to install, the source carried none of the files");
    log_close();
    return 1;
  }

  if (image != NULL) {
    if (image_install(image, image_len) != 0) {
      result = -1;
      stop = 1;
      notify("the image could not be written, see " LOG_PATH);
    } else {
      installed_any = 1;
    }
    free(image);
    image = NULL;
  } else {
    log_printf("main", "no " IMAGE_FILE ": skipping the image");
  }

#ifdef WITH_SAVE
  if (!stop && save != NULL) {
    if (save_install(save, save_len) != 0) {
      result = -1;
      stop = 1;
      notify("the save step failed, see " LOG_PATH);
    } else {
      installed_any = 1;
    }
    free(save);
    save = NULL;
  } else if (!stop) {
    log_printf("main", "no " SAVE_FILE ": skipping the save");
  }
#endif

  for (i = 0; !stop && i < FILE_COUNT; i++) {
    unsigned char *data = steps[FILE_STEP(i)].data;
    size_t size = steps[FILE_STEP(i)].size;

    if (data == NULL) {
      log_printf("main", "no %s: skipping", FILES[i].name);
      continue;
    }

    if (install_file(&FILES[i], data, size) != 0) {
      result = -1;
      notify("%s could not be installed, see " LOG_PATH, FILES[i].name);
    } else {
      installed_any = 1;
    }

    free(data);
    steps[FILE_STEP(i)].data = NULL;
  }

#ifdef WITH_GUARD
  /* Last, so a lock can never be in the way of the steps above. A lock that did
     not take is logged and told, but the files are in place either way. */
  if (!stop && guard_install() != 0) {
    notify("the patch could not be locked, see " LOG_PATH);
  }
#endif

  if (stop) {
    log_printf("main", "the run stopped before the remaining steps");
    notify("stopped, see " LOG_PATH);
  }

  if (result == 0 && installed_any) {
    log_printf("main", "done: reboot the console, then open Vue");
    notify("VAF installed, happy jelbreking!");
  }

  log_close();
  return result == 0 && installed_any ? 0 : 1;
}
