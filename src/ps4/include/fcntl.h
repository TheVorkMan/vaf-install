/* The open(2) flags, with FreeBSD's values -- the console's open() takes these
   numbers, not Linux's, and the difference (O_CREAT is 0x200, not 0x40) is the
   kind that writes into the wrong place instead of failing. */
#ifndef VAF_FCNTL_H
#define VAF_FCNTL_H

#define O_RDONLY 0x000000
#define O_WRONLY 0x000001
#define O_RDWR 0x000002
#define O_APPEND 0x000008
#define O_CREAT 0x000200
#define O_TRUNC 0x000400
#define O_EXCL 0x000800
#define O_DIRECTORY 0x020000

int open(const char *path, int flags, ...);

#endif
