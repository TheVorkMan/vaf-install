/* Writing localstorage.aes into the save the console already has. */
#ifndef VAF_SAVE_H
#define VAF_SAVE_H

#include <stddef.h>

/* `content` is the encrypted localstorage.aes (208 bytes), read from the
   archive. Copies the console's save image, mounts the copy with the save's own
   sealed key, writes the file inside it, verifies it, and only then puts the
   image back. Returns 0 when the save holds the new file. */
int vaf_save_install(const unsigned char *content, size_t content_len);

#endif
