/* The file system, as the payload sees it.
 *
 * Each wrapper is one syscall and the usual translation: a negative result is
 * -errno, which becomes -1 with errno set.
 */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stddef.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "syscall.h"

static int fail_with(long rc)
{
  errno = (int)-rc;
  return -1;
}

int *__error(void)
{
  static int value;
  return &value;
}

int open(const char *path, int flags, ...)
{
  unsigned mode = 0;
  long rc;

  if ((flags & O_CREAT) != 0) {
    va_list args;

    va_start(args, flags);
    mode = va_arg(args, unsigned);
    va_end(args);
  }

  rc = vaf_syscall(VAF_SYS_open, (long)path, flags, (long)mode, 0, 0, 0);
  return rc < 0 ? fail_with(rc) : (int)rc;
}

int close(int fd)
{
  long rc = vaf_syscall(VAF_SYS_close, fd, 0, 0, 0, 0, 0);
  return rc < 0 ? fail_with(rc) : 0;
}

ssize_t read(int fd, void *buf, size_t count)
{
  long rc = vaf_syscall(VAF_SYS_read, fd, (long)buf, (long)count, 0, 0, 0);
  return rc < 0 ? (ssize_t)fail_with(rc) : (ssize_t)rc;
}

ssize_t write(int fd, const void *buf, size_t count)
{
  long rc = vaf_syscall(VAF_SYS_write, fd, (long)buf, (long)count, 0, 0, 0);
  return rc < 0 ? (ssize_t)fail_with(rc) : (ssize_t)rc;
}

off_t lseek(int fd, off_t offset, int whence)
{
  long rc = vaf_syscall(VAF_SYS_lseek, fd, (long)offset, whence, 0, 0, 0);
  return rc < 0 ? (off_t)fail_with(rc) : (off_t)rc;
}

int unlink(const char *path)
{
  long rc = vaf_syscall(VAF_SYS_unlink, (long)path, 0, 0, 0, 0, 0);
  return rc < 0 ? fail_with(rc) : 0;
}

int rename(const char *from, const char *to)
{
  long rc = vaf_syscall(VAF_SYS_rename, (long)from, (long)to, 0, 0, 0, 0);
  return rc < 0 ? fail_with(rc) : 0;
}

int mkdir(const char *path, mode_t mode)
{
  long rc = vaf_syscall(VAF_SYS_mkdir, (long)path, (long)mode, 0, 0, 0, 0);
  return rc < 0 ? fail_with(rc) : 0;
}

int rmdir(const char *path)
{
  long rc = vaf_syscall(VAF_SYS_rmdir, (long)path, 0, 0, 0, 0, 0);
  return rc < 0 ? fail_with(rc) : 0;
}

int chmod(const char *path, mode_t mode)
{
  long rc = vaf_syscall(VAF_SYS_chmod, (long)path, (long)mode, 0, 0, 0, 0);
  return rc < 0 ? fail_with(rc) : 0;
}

mode_t umask(mode_t mask)
{
  long rc = vaf_syscall(VAF_SYS_umask, (long)mask, 0, 0, 0, 0, 0);
  return (mode_t)rc;
}

int fsync(int fd)
{
  long rc = vaf_syscall(VAF_SYS_fsync, fd, 0, 0, 0, 0, 0);
  return rc < 0 ? fail_with(rc) : 0;
}

int ioctl(int fd, unsigned long request, void *arg)
{
  long rc = vaf_syscall(VAF_SYS_ioctl, fd, (long)request, (long)arg, 0, 0, 0);
  return rc < 0 ? fail_with(rc) : (int)rc;
}

/* The kernel fills `buf` with whole struct dirent records; the return value is
   the number of bytes written, and 0 at the end of the directory. */
int getdents(int fd, void *buf, size_t count)
{
  long rc = vaf_syscall(VAF_SYS_getdents, fd, (long)buf, (long)count, 0, 0, 0);
  return rc < 0 ? fail_with(rc) : (int)rc;
}

/* Ending the process is the one thing that is better done the way the SDK does
   it: `_exit` from libkernel, then from the executable. The payload runs inside
   a process someone else created, and the raw exit syscall is not what the
   other payloads use when they stop. If neither resolves, the syscall is tried
   and then the payload simply stops here instead of returning into the loader. */
typedef void (*exit_function)(int);

static exit_function resolve(long handle, const char *name)
{
  exit_function found = NULL;
  long rc;

  rc = vaf_syscall(VAF_SYS_dynlib_dlsym, handle, (long)name, (long)&found, 0, 0, 0);
  if (rc != 0) return NULL;

  return found;
}

void _exit(int status)
{
  exit_function stop = resolve(VAF_HANDLE_LIBKERNEL, "_exit");

  if (stop == NULL) stop = resolve(VAF_HANDLE_SELF, "_exit");
  if (stop != NULL) stop(status);

  for (;;) {
    vaf_syscall(VAF_SYS_exit, status, 0, 0, 0, 0, 0);
  }
}
