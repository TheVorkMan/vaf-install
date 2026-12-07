/* The update guard: the patch folder locked so the console cannot replace it.
 *
 * Runs last, after everything else is installed: once the flags are on
 * /user/patch/CUSA00960 the console's own attempt to put a patch there fails
 * instead of replacing the one Vue runs from. Only the two user flags are set,
 * so the owner can clear them again with chflags(2).
 */
#ifndef GUARD_H
#define GUARD_H

/* Sets UF_IMMUTABLE and UF_NOUNLINK on the patch folder. Returns 0 when the
   folder is locked or when there is no patch on the console to lock, -1 with a
   line in the report when the kernel refused. */
int guard_install(void);

#endif
