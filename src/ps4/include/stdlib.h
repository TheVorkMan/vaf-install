/* Allocation is the payload's own: one anonymous mapping per block, see
   ps4/mem.c. Nothing here assumes a libc heap exists in the host process. */
#ifndef VAF_STDLIB_H
#define VAF_STDLIB_H

#include <stddef.h>

void *malloc(size_t size);
void free(void *ptr);

#endif
