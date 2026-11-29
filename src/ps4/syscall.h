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
#ifndef VUE_UNZIP_PS4_SYSCALL_H
#define VUE_UNZIP_PS4_SYSCALL_H

#define VAF_SYS_exit 1
#define VAF_SYS_thr_exit 431
#define VAF_SYS_read 3
#define VAF_SYS_write 4
#define VAF_SYS_open 5
#define VAF_SYS_close 6
#define VAF_SYS_unlink 10
#define VAF_SYS_chmod 15
#define VAF_SYS_ioctl 54
#define VAF_SYS_umask 60
#define VAF_SYS_munmap 73
#define VAF_SYS_fsync 95
#define VAF_SYS_rename 128
#define VAF_SYS_getdents 272
#define VAF_SYS_mkdir 136
#define VAF_SYS_rmdir 137
#define VAF_SYS_mmap 477
#define VAF_SYS_lseek 478

/* Resolving a name in a loaded module: the handle is the module id, 0x2001 is
   libkernel and 0x1 the executable the payload runs in. */
#define VAF_SYS_dynlib_dlsym 591
#define VAF_SYS_dynlib_load_prx 594
#define VAF_HANDLE_LIBKERNEL 0x2001
#define VAF_HANDLE_SELF 0x1

/* Not a kernel interface in the FreeBSD sense: 0x259 is how a process asks
   klog to take a line, and 7 is the level the other payloads use. */
#define VAF_SYS_klog 0x259

#define VAF_PROT_READ 0x1
#define VAF_PROT_WRITE 0x2

#define VAF_MAP_PRIVATE 0x0002
#define VAF_MAP_ANON 0x1000

/* syscall(number, arg1..arg6). Arguments are passed explicitly rather than
   through varargs: reading six arguments out of a varargs list that may have
   been given fewer is undefined, and it costs nothing to be exact. */
static inline long vaf_syscall(long number, long a1, long a2, long a3,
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
