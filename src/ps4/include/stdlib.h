/* Allocation is the payload's own: one anonymous mapping per block, see
   ps4/mem.c. Nothing here assumes a libc heap exists in the host process. */
#ifndef PS4_STDLIB_H
#define PS4_STDLIB_H

#include <stddef.h>

void *malloc(size_t size);
void free(void *ptr);

#endif
