/* Installing download0.dat from a zip held in memory. */
#ifndef VAF_IMAGE_H
#define VAF_IMAGE_H

#include <stddef.h>

/* `zip` is download0.dat.zip: a zip whose single entry is the image. Writes the
   image under /user/download/CUSA00960, verifies it, and returns 0 when the
   console holds the new image. */
int vaf_image_install(const unsigned char *zip, size_t zip_size);

#endif
