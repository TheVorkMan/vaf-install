/* The entry point of a payload as elfldr starts it: no arguments, nothing
   initialised, a stack and the exit syscall.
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

extern int main(void);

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

void _start(void)
{
  unsigned char *at;

  for (at = bss_start(); at < bss_end(); at++) *at = 0;

  _exit(main());
}
