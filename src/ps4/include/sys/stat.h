/* mkdir(2) and chmod(2): the payload never stats a file, it opens it. */
#ifndef VAF_SYS_STAT_H
#define VAF_SYS_STAT_H

#include <sys/types.h>

int mkdir(const char *path, mode_t mode);
int chmod(const char *path, mode_t mode);

#endif
