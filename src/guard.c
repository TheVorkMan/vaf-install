/* The update guard, as one step of the install.
 *
 * Sets chflags(2) with UF_IMMUTABLE and UF_NOUNLINK on the patch folder, so the console cannot
 * replace or delete the patch.
 */
#include <errno.h>

#include "defaults.h"
#include "files.h"
#include "guard.h"
#include "log.h"
#include "ps4/syscall.h"

/* The two user flags, 0x12: the folder's entries cannot be written or unlinked
   until someone clears them. */
#define GUARD_FLAGS 0x12

/* chflags(2): 0, or -1 with errno set. */
static int set_flags(const char *path, unsigned flags)
{
  long rc = syscall6(SYS_CHFLAGS, (long)path, (long)flags, 0, 0, 0, 0);

  if (rc < 0) {
    errno = (int)-rc;
    return -1;
  }

  return 0;
}

int guard_install(void)
{
  if (!dir_exists(PATCH_DIR)) {
    log_printf("guard", "%s is not there: no patch to lock, nothing done", PATCH_DIR);
    return 0;
  }

  if (set_flags(PATCH_DIR, GUARD_FLAGS) != 0) {
    log_printf("guard", "chflags %s 0x%x failed: errno %d", PATCH_DIR, GUARD_FLAGS,
             errno);
    return -1;
  }

  log_printf("guard", "locked %s: the console cannot replace or delete the patch",
           PATCH_DIR);
  return 0;
}
