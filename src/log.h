/* One report file and the kernel log, shared by every step.
 *
 * The payload runs inside a loader process and has no screen, so everything it
 * has to say goes to /data/vaf-install/vaf-install.log (rewritten on each run)
 * and to the console klog. Each line carries the step that printed it.
 */
#ifndef VAF_LOG_H
#define VAF_LOG_H

#include <stddef.h>

/* Opens the report. Returns 0 when the file could be opened; a log that cannot
   be written is not a reason to stop, so the caller only logs the failure. */
int vafi_log_open(const char *path, int append);

void vafi_log(const char *tag, const char *fmt, ...)
  __attribute__((format(printf, 2, 3)));

void vafi_log_close(void);

#endif
