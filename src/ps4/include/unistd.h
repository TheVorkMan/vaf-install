/* File descriptors, as the payload uses them. */
#ifndef VAF_UNISTD_H
#define VAF_UNISTD_H

#include <stddef.h>
#include <sys/types.h>

#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

ssize_t read(int fd, void *buf, size_t count);
ssize_t write(int fd, const void *buf, size_t count);
off_t lseek(int fd, off_t offset, int whence);
int close(int fd);
int unlink(const char *path);
int rename(const char *from, const char *to);
int rmdir(const char *path);
int fsync(int fd);

mode_t umask(mode_t mask);

void _exit(int status) __attribute__((noreturn));

#endif
