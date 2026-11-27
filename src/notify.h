/* The on-screen notification, which is the only thing a user sees of a run.
 *
 * The payload runs inside a loader process with no window, so a toast from
 * libkernel is how it tells the user what it is doing: the source it picked, the
 * step that failed, and the line to run afterwards. Everything the toast does not
 * fit goes to the report file.
 */
#ifndef VAF_NOTIFY_H
#define VAF_NOTIFY_H

/* Shows "vaf-install: <text>" in the console's notification area. A console that
   cannot show it is not a reason to stop, so a failure is only logged. */
void vafi_notify(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#endif
