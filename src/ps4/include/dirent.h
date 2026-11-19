/* Reading a directory, as the console spells it.
 *
 * There is no opendir here: the payload calls getdents() on a directory file
 * descriptor and walks the records itself. The struct is FreeBSD 9's layout,
 * which is what the PS4 kernel returns -- a uint32 inode, a record length that
 * already includes the padding, the type, the name length and then the name.
 * d_name is not guaranteed to be NUL-terminated, so callers copy d_namlen
 * bytes rather than treating it as a string.
 */
#ifndef VAF_DIRENT_H
#define VAF_DIRENT_H

#include <stddef.h>
#include <stdint.h>

struct dirent {
  uint32_t d_fileno;
  uint16_t d_reclen;
  uint8_t d_type;
  uint8_t d_namlen;
  char d_name[256];
};

#define DT_UNKNOWN 0
#define DT_DIR 4
#define DT_REG 8

int getdents(int fd, void *buf, size_t count);

#endif
