/* Every value that is the same in more than one place: the folders on the
 * console, the names the files have, the report, the folders searched for a
 * hand-made install, the size limits and the two download URLs. A folder or a
 * name changes here, not in the step that happens to use it.
 */
#ifndef VAF_DEFAULTS_H
#define VAF_DEFAULTS_H

#include <stddef.h>

#ifndef VAF_ARCHIVE_URL
#define VAF_ARCHIVE_URL NULL
#endif
#ifndef VAF_ARCHIVE_URL_2
#define VAF_ARCHIVE_URL_2 NULL
#endif

/* Where things live on the console. */
#define APP_DIR "/user/download/CUSA00960"
#define APPMETA_DIR "/user/appmeta/CUSA00960"
#define PAYLOAD_DIR "/data/payloads"
#define SAVE_WORK_DIR "/data/vaf-install/work-dir"

/* The report, rewritten on every run. */
#define LOG_PATH "/data/vaf-install/vaf-install.log"

/* A folder with the install files in it, put there by hand, searched in this
   order. The first one that holds at least one of them is the install source and
   nothing is downloaded; the primary one is also where the report and the work
   folder live, so it is made on every run and its existence means nothing. */
#define LOCAL_DIR_PRIMARY "/data/vaf-install"
#define LOCAL_DIR_USB "/mnt/usb0/vaf-install"
#define LOCAL_DIR_USB_1 "/mnt/usb1/vaf-install"

/* The release archive itself, when it is already on the console: a folder that
   holds it installs from it and the single files are not read. */
#define ARCHIVE_FILE "vaf-install.zip"

/* The names the files have in the archive and in the local folder. */
#define IMAGE_FILE "download0.dat.zip"   /* the image, zipped */
#define IMAGE_ENTRY "download0.dat"      /* the image inside that zip */
#define IMAGE_INFO "download0_info.dat"  /* the index Vue caches for the image */
#define SAVE_FILE "localstorage.aes"
#define ICON_FILE "icon0.png"
#define PIC1_FILE "pic1.png"
#define ICON_DDS "icon0.dds"
#define PIC1_DDS "pic1.dds"
#define PIC1_DDS_FILE "pic1.dds"  /* an optional pre-rendered splash */
#define FAKE_SIGNIN_PAYLOAD_FILE "fake-signin.bin"

/* Anything larger than these is not the file it claims to be. */
#define ARCHIVE_MAX (192u * 1024u * 1024u)
#define IMAGE_MAX (64u * 1024u * 1024u)
#define SAVE_MAX (64u * 1024u)
#define TILE_MAX (16u * 1024u * 1024u)
#define PAYLOAD_MAX (16u * 1024u * 1024u)

/* The longest path this payload builds. */
#define VAF_PATH_MAX 1024u

#endif
