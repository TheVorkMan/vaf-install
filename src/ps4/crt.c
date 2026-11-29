/* The entry point of a payload as a loader starts it: no arguments, nothing
   initialised and a stack.
 *
 * elfldr only copies the PT_LOAD bytes it finds in the file, so the .bss between
 * them is whatever the mapping happened to contain; it has to be cleared here
 * before anything with a static variable (errno, for a start) is used.
 *
 * The addresses come from the link through `lea sym(%rip)` rather than from C
 * expressions: a symbol defined by the linker script is absolute, and taking its
 * address the ordinary way in a position-independent build can go through the
 * GOT, whose entries a payload loader does not relocate.
 */
#include <unistd.h>

#include "syscall.h"

extern int main(void);

/* A bin loader jumps to the entry the header names, and the image it is handed
   starts at address 0, so in that build the entry is a section of its own. */
#ifdef VAF_BINLOADER
#define VAF_ENTRY __attribute__((section(".vaf_entry"), used))
#else
#define VAF_ENTRY
#endif

static unsigned char *bss_start(void)
{
  unsigned char *at;

  __asm__ volatile("lea __bss_start(%%rip), %0" : "=r"(at));
  return at;
}

static unsigned char *bss_end(void)
{
  unsigned char *at;

  __asm__ volatile("lea _end(%%rip), %0" : "=r"(at));
  return at;
}

VAF_ENTRY void _start(void)
{
  unsigned char *at;

  for (at = bss_start(); at < bss_end(); at++) *at = 0;

#ifdef VAF_BINLOADER
  /* The payload runs on a thread of the loader's own process, so the process
     exit would take that process down with it; the thread exit does not. */
  (void)main();
  vaf_syscall(VAF_SYS_thr_exit, 0, 0, 0, 0, 0, 0);
  for (;;) { }
#else
  _exit(main());
#endif
}
