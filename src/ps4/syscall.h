/* The console's syscall ABI, without the SDK.
 *
 * A payload is a freestanding ELF that the loader maps into an already running
 * process and jumps into. Everything it can do to the outside world is a
 * syscall: the numbers below are FreeBSD 9's, which is the kernel the PS4 keeps,
 * and they are the same ones ps4-linux-loader and the payload SDK end up at.
 *
 * The call returns -errno when the kernel sets carry and the positive result
 * otherwise; the wrappers in sys.c turn that into the usual -1 plus errno.
 */
#ifndef PS4_SYSCALL_H
#define PS4_SYSCALL_H

#define SYS_EXIT 1
#define SYS_THR_EXIT 431
#define SYS_READ 3
#define SYS_WRITE 4
#define SYS_OPEN 5
#define SYS_CLOSE 6
#define SYS_UNLINK 10
#define SYS_CHMOD 15
#define SYS_CHFLAGS 34
#define SYS_IOCTL 54
#define SYS_UMASK 60
#define SYS_MUNMAP 73
#define SYS_FSYNC 95
#define SYS_RENAME 128
#define SYS_GETDENTS 272
#define SYS_MKDIR 136
#define SYS_RMDIR 137
#define SYS_MMAP 477
#define SYS_LSEEK 478

/* Resolving a name in a loaded module: the handle is the module id, 0x2001 is
   libkernel and 0x1 the executable the payload runs in. */
#define SYS_DYNLIB_DLSYM 591
#define SYS_DYNLIB_LOAD_PRX 594
#define HANDLE_LIBKERNEL 0x2001
#define HANDLE_SELF 0x1

/* Not a kernel interface in the FreeBSD sense: 0x259 is how a process asks
   klog to take a line, and 7 is the level the other payloads use. */
#define SYS_KLOG 0x259

#define PROT_READ 0x1
#define PROT_WRITE 0x2

#define MAP_PRIVATE 0x0002
#define MAP_ANON 0x1000

/* syscall(number, arg1..arg6). Arguments are passed explicitly rather than
   through varargs: reading six arguments out of a varargs list that may have
   been given fewer is undefined, and it costs nothing to be exact. */
static inline long syscall6(long number, long a1, long a2, long a3,
                               long a4, long a5, long a6)
{
  register long r10 __asm__("r10") = a4;
  register long r8 __asm__("r8") = a5;
  register long r9 __asm__("r9") = a6;
  unsigned long ret;
  char failed;

  __asm__ volatile("syscall"
                   : "=a"(ret), "=@ccc"(failed), "+r"(r10), "+r"(r8), "+r"(r9)
                   : "a"(number), "D"(a1), "S"(a2), "d"(a3)
                   : "rcx", "r11", "memory");

  return failed ? -(long)ret : (long)ret;
}

#endif
