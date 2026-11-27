/* A toast through libkernel's sceKernelSendNotificationRequest.
 *
 * The request is what every payload sends: an unused 45-byte prefix, then the
 * text. The call is resolved by name from libkernel first, then from the module
 * the payload runs in, and the whole run goes on without it if neither has it.
 */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "log.h"
#include "notify.h"
#include "ps4/syscall.h"

#define NOTIFY_DEVICE 0
#define NOTIFY_PREFIX "vaf-install: "

typedef struct {
  char unused[45];
  char text[3075];
} notify_request;

typedef int (*notify_function)(int device, notify_request *request, size_t size,
                               int blocking);

static notify_function send_notification;
static int resolved = 0;

static notify_function resolve(void)
{
  notify_function found = NULL;

  if (vaf_syscall(VAF_SYS_dynlib_dlsym, VAF_HANDLE_LIBKERNEL,
                  (long)"sceKernelSendNotificationRequest", (long)&found, 0, 0, 0) == 0 &&
      found != NULL) {
    return found;
  }

  found = NULL;
  (void)vaf_syscall(VAF_SYS_dynlib_dlsym, VAF_HANDLE_SELF,
                    (long)"sceKernelSendNotificationRequest", (long)&found, 0, 0, 0);

  return found;
}

void vafi_notify(const char *fmt, ...)
{
  notify_request request;
  size_t prefix = sizeof(NOTIFY_PREFIX) - 1;
  va_list args;

  if (!resolved) {
    send_notification = resolve();
    resolved = 1;
    if (send_notification == NULL) {
      vafi_log("notify", "this console has no sceKernelSendNotificationRequest");
    }
  }

  if (send_notification == NULL) return;

  memset(&request, 0, sizeof(request));
  memcpy(request.text, NOTIFY_PREFIX, prefix);

  va_start(args, fmt);
  vsnprintf(request.text + prefix, sizeof(request.text) - prefix, fmt, args);
  va_end(args);

  if (send_notification(NOTIFY_DEVICE, &request, sizeof(request), 0) != 0) {
    vafi_log("notify", "the console did not show: %s", request.text);
  }
}
