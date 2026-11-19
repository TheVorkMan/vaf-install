/* Replacing the app icon in /user/appmeta. */
#ifndef VAF_ICON_H
#define VAF_ICON_H

#include <stddef.h>

/* `png` is icon0.png from the install archive. Writes it over the icon the
   console shows for CUSA00960 and returns 0 when the file on disk is the new
   one. A console without the appmeta folder skips the icon rather than failing
   the run. */
int vaf_icon_install(const unsigned char *png, size_t png_len);

#endif
