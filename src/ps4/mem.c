/* malloc and free over anonymous mappings.
 *
 * A payload runs inside a process it did not start, and the libc heap there was
 * sized by whoever created the process -- elfldr grows it, a HEN's loader may
 * not. So the payload does not use that heap at all: every block is its own
 * mapping, which is also why free() is exact and there is no fragmentation to
 * reason about. An update allocates the archive once and one file at a time,
 * which is a handful of calls.
 *
 * The header keeps the mapping length, so free() does not need to be told a
 * size. It also leaves the payload data 16-byte aligned.
 */
#include <errno.h>
#include <stddef.h>
#include <stdlib.h>

#include "syscall.h"

#define MAP_FAILED ((void *)-1)

struct block {
  size_t mapped;
  size_t padding;
};

void *malloc(size_t size)
{
  struct block *block;
  size_t body;

  if (size == 0) size = 1;
  body = (size + 15u) & ~(size_t)15u;

  block = (struct block *)vaf_syscall(VAF_SYS_mmap, 0,
                                      (long)(sizeof(*block) + body),
                                      VAF_PROT_READ | VAF_PROT_WRITE,
                                      VAF_MAP_PRIVATE | VAF_MAP_ANON, -1, 0);
  if (block == MAP_FAILED || block == NULL) {
    errno = ENOMEM;
    return NULL;
  }

  block->mapped = sizeof(*block) + body;

  return block + 1;
}

void free(void *ptr)
{
  struct block *block;

  if (ptr == NULL) return;

  block = (struct block *)ptr - 1;
  vaf_syscall(VAF_SYS_munmap, (long)block, (long)block->mapped, 0, 0, 0, 0);
}
