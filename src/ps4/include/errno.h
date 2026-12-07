/* errno the way FreeBSD spells it: a function, so a system call stub can set
   the caller's value without a global the linker would have to relocate. */
#ifndef PS4_ERRNO_H
#define PS4_ERRNO_H

int *__error(void);
#define errno (*__error())

#define EPERM 1
#define ENOENT 2
#define EIO 5
#define EBADF 9
#define ENOMEM 12
#define EACCES 13
#define EEXIST 17
#define ENOTDIR 20
#define EISDIR 21
#define EINVAL 22
#define EMFILE 24
#define ENOSPC 28
#define ENAMETOOLONG 63

#endif
