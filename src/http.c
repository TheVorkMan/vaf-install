/* HTTPS by way of the console's network libraries.
 *
 * A payload cannot link against libSceNet, libSceSsl and libSceHttp -- it is a
 * freestanding ELF the loader drops into a running process -- so the calls are
 * looked up at run time. The modules are usually already in the process (the
 * loader's host has networking); when they are not, they are loaded from the
 * firmware's library folders and the lookup is tried again.
 *
 * The call order is the one the remote package installer uses:
 *
 *   sceNetPoolCreate -> sceSslInit -> sceHttpInit
 *   sceHttpCreateTemplate -> sceHttpCreateConnectionWithURL
 *   sceHttpCreateRequestWithURL -> sceHttpSendRequest
 *   sceHttpGetStatusCode -> sceHttpGetResponseContentLength -> sceHttpReadData
 *
 * The certificate checks are switched off on the template: a console whose
 * clock is wrong fails the not-before check on a perfectly good certificate,
 * and this download only carries an install archive, not credentials.
 */
#include <fcntl.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "http.h"
#include "log.h"
#include "ps4/syscall.h"

#define VAF_HTTP_MAX (64u * 1024u * 1024u)
#define HTTP_CHUNK 16384u

/* The pool sizes the remote installer uses: 1 MB for the network pool and the
   HTTP heap, 128 KB for TLS. */
#define NET_POOL_SIZE (1024u * 1024u)
#define SSL_POOL_SIZE (128u * 1024u)
#define HTTP_POOL_SIZE (1024u * 1024u)

#define HTTP_METHOD_GET 0
#define HTTP_VERSION_1_1 0x11
#define HTTPS_FLAG_ALL 0x3Fu

#define MAX_MODULES 256

#define SYS_DYNLIB_GET_LIST 592

static int (*net_pool_create)(const char *name, int size, int flags);
static int (*net_init)(int pool_size, int callout_pri, int callout_stack,
                       int netinit_pool, int netinit_limit);
static int (*ssl_init)(size_t pool_size);
static int (*http_init)(int net_mem_id, int ssl_ctx_id, size_t pool_size);
static int (*http_create_template)(int ctx_id, const char *user_agent,
                                   int http_ver, int is_ssl);
static int (*http_create_connection)(int tmpl_id, const char *url, int is_default);
static int (*http_create_request)(int conn_id, int method, const char *url,
                                  unsigned long long content_length);
static int (*http_add_header)(int req_id, const char *name, const char *value,
                              int overwrite);
static int (*https_disable_option)(int tmpl_id, unsigned int option);
static int (*http_send)(int req_id, const void *post_data, unsigned int size);
static int (*http_status)(int req_id, int *status_code);
static int (*http_content_length)(int req_id, int *length_type,
                                  unsigned long long *length);
static int (*http_read)(int req_id, void *data, unsigned int size);
static int (*http_delete_request)(int req_id);
static int (*http_delete_connection)(int conn_id);
static int (*http_delete_template)(int tmpl_id);

static int module_ids[MAX_MODULES];
static size_t module_count;
static int modules_listed;

static int list_modules(void)
{
  size_t actual = 0;
  long rc;

  if (modules_listed) return 0;

  rc = vaf_syscall(SYS_DYNLIB_GET_LIST, (long)module_ids, MAX_MODULES,
                   (long)&actual, 0, 0, 0);
  if (rc < 0) return -1;

  module_count = actual > MAX_MODULES ? MAX_MODULES : actual;
  modules_listed = 1;
  return 0;
}

static int dlsym_in(int module, const char *name, void **out)
{
  long rc = vaf_syscall(VAF_SYS_dynlib_dlsym, module, (long)name, (long)out, 0, 0, 0);

  return (rc == 0 && *out != NULL) ? 0 : -1;
}

/* The first loaded module that exports the name. The network libraries are
   usually already there, but which handle they have is not fixed, so every
   module the process has is asked. */
static int resolve_loaded(const char *name, void **out)
{
  size_t i;

  if (list_modules() == 0) {
    for (i = 0; i < module_count; i++) {
      if (dlsym_in(module_ids[i], name, out) == 0) return 0;
    }
  }

  if (dlsym_in(VAF_HANDLE_LIBKERNEL, name, out) == 0) return 0;

  return -1;
}

static const char *const LIB_DIRS[] = {
  "/system/common/lib/",
  "/system/priv/lib/",
  "/system_ex/common_ex/lib/",
  "/system_ex/priv_ex/lib/",
  NULL
};

static int load_by_path(const char *name)
{
  char path[256];
  int module = 0;
  int i;
  long rc;

  for (i = 0; LIB_DIRS[i] != NULL; i++) {
    if ((size_t)snprintf(path, sizeof(path), "%s%s", LIB_DIRS[i], name) >= sizeof(path)) {
      continue;
    }

    module = 0;
    rc = vaf_syscall(VAF_SYS_dynlib_load_prx, (long)path, 0, (long)&module, 0, 0, 0);

    if (rc >= 0 && module > 0) {
      modules_listed = 0;
      return module;
    }
  }

  return -1;
}

/* Resolve, and if the module is not in the process, load it and resolve again.
   Returns 0 with the address in *out. */
static int resolve(const char *library, const char *name, void **out)
{
  *out = NULL;

  if (resolve_loaded(name, out) == 0) return 0;

  if (library != NULL && load_by_path(library) > 0) {
    if (resolve_loaded(name, out) == 0) return 0;
  }

  return -1;
}

#define NEED(library, field, symbol) do {                                     \
    if (resolve((library), (symbol), (void **)&(field)) != 0 || (field) == NULL) { \
      snprintf(err, err_size, "%s is not available", (symbol));               \
      return -1;                                                              \
    }                                                                         \
  } while (0)

static int bind_http(char *err, size_t err_size)
{
  NEED("libSceNet.sprx", net_pool_create, "sceNetPoolCreate");
  NEED("libSceNet.sprx", net_init, "sceNetInit");
  NEED("libSceSsl.sprx", ssl_init, "sceSslInit");
  NEED("libSceHttp.sprx", http_init, "sceHttpInit");
  NEED("libSceHttp.sprx", http_create_template, "sceHttpCreateTemplate");
  NEED("libSceHttp.sprx", http_create_connection, "sceHttpCreateConnectionWithURL");
  NEED("libSceHttp.sprx", http_create_request, "sceHttpCreateRequestWithURL");
  NEED("libSceHttp.sprx", http_send, "sceHttpSendRequest");
  NEED("libSceHttp.sprx", http_status, "sceHttpGetStatusCode");
  NEED("libSceHttp.sprx", http_read, "sceHttpReadData");
  NEED("libSceHttp.sprx", http_delete_request, "sceHttpDeleteRequest");
  NEED("libSceHttp.sprx", http_delete_connection, "sceHttpDeleteConnection");
  NEED("libSceHttp.sprx", http_delete_template, "sceHttpDeleteTemplate");

  /* Optional: without them the request still works, one header and the
     certificate bypass are just not set. */
  (void)resolve("libSceHttp.sprx", "sceHttpAddRequestHeader", (void **)&http_add_header);
  (void)resolve("libSceHttp.sprx", "sceHttpsDisableOption", (void **)&https_disable_option);
  (void)resolve("libSceHttp.sprx", "sceHttpGetResponseContentLength",
                (void **)&http_content_length);

  return 0;
}

static int ready;
static int net_mem_id = -1;
static int http_ctx_id = -1;

/* The network stack may be already up in the process this payload runs in.
   The pool is what sceHttpInit takes, so it is created either way; only when
   that fails is the stack initialised from here. */
static int net_up(char *err, size_t err_size)
{
  int rc;

  rc = net_pool_create("vaf-install", (int)NET_POOL_SIZE, 0);
  if (rc >= 0) {
    net_mem_id = rc;
    return 0;
  }

  rc = net_init(0, 0, 0, 0, 0);
  vaf_log("http", "sceNetInit: 0x%08x", (unsigned)rc);

  rc = net_pool_create("vaf-install", (int)NET_POOL_SIZE, 0);
  if (rc < 0) {
    snprintf(err, err_size, "the network pool could not be created (0x%08x)",
             (unsigned)rc);
    return -1;
  }

  net_mem_id = rc;
  return 0;
}

static int http_up(char *err, size_t err_size)
{
  int ssl_id;
  int rc;

  if (ready) return 0;

  if (bind_http(err, err_size) != 0) return -1;
  if (net_up(err, err_size) != 0) return -1;

  ssl_id = ssl_init(SSL_POOL_SIZE);
  if (ssl_id < 0) {
    snprintf(err, err_size, "sceSslInit failed (0x%08x)", (unsigned)ssl_id);
    return -1;
  }

  rc = http_init(net_mem_id, ssl_id, HTTP_POOL_SIZE);
  if (rc < 0) {
    snprintf(err, err_size, "sceHttpInit failed (0x%08x)", (unsigned)rc);
    return -1;
  }

  http_ctx_id = rc;
  ready = 1;
  return 0;
}

/* Grow `buf` to at least `need` bytes. */
static int grow(unsigned char **buf, size_t *cap, size_t need)
{
  unsigned char *bigger;
  size_t size = *cap ? *cap : (1024u * 1024u);

  if (need <= *cap) return 0;
  if (need > VAF_HTTP_MAX) return -1;

  while (size < need) {
    size *= 2;
    if (size > VAF_HTTP_MAX) size = VAF_HTTP_MAX;
  }

  bigger = (unsigned char *)malloc(size);
  if (bigger == NULL) return -1;

  if (*buf != NULL) {
    memcpy(bigger, *buf, *cap);
    free(*buf);
  }

  *buf = bigger;
  *cap = size;
  return 0;
}

int vaf_http_get(const char *url, unsigned char **data, size_t *size,
                 char *err, size_t err_size)
{
  int tmpl = -1;
  int conn = -1;
  int req = -1;
  int status = 0;
  int length_type = 0;
  unsigned long long length = 0;
  unsigned char *body = NULL;
  size_t cap = 0;
  size_t got = 0;
  int rc = -1;

  *data = NULL;
  *size = 0;

  if (http_up(err, err_size) != 0) return -1;

  tmpl = http_create_template(http_ctx_id, "vaf-install/1.0", HTTP_VERSION_1_1, 1);
  if (tmpl < 0) {
    snprintf(err, err_size, "sceHttpCreateTemplate failed (0x%08x)", (unsigned)tmpl);
    goto done;
  }

  if (https_disable_option != NULL) {
    (void)https_disable_option(tmpl, HTTPS_FLAG_ALL);
  }

  conn = http_create_connection(tmpl, url, 1);
  if (conn < 0) {
    snprintf(err, err_size, "sceHttpCreateConnectionWithURL failed (0x%08x)",
             (unsigned)conn);
    goto done;
  }

  req = http_create_request(conn, HTTP_METHOD_GET, url, 0);
  if (req < 0) {
    snprintf(err, err_size, "sceHttpCreateRequestWithURL failed (0x%08x)",
             (unsigned)req);
    goto done;
  }

  if (http_add_header != NULL) {
    (void)http_add_header(req, "Accept-Encoding", "identity", 1);
  }

  rc = http_send(req, NULL, 0);
  if (rc != 0) {
    snprintf(err, err_size, "sceHttpSendRequest failed (0x%08x)", (unsigned)rc);
    goto done;
  }

  rc = http_status(req, &status);
  if (rc < 0) {
    snprintf(err, err_size, "sceHttpGetStatusCode failed (0x%08x)", (unsigned)rc);
    goto done;
  }

  if (status != 200 && status != 206) {
    snprintf(err, err_size, "the server answered %d", status);
    goto done;
  }

  if (http_content_length != NULL) {
    rc = http_content_length(req, &length_type, &length);
    if (rc < 0) length = 0;
  }

  if (length > VAF_HTTP_MAX) {
    snprintf(err, err_size, "the file is %llu bytes, larger than this payload accepts",
             length);
    goto done;
  }

  if (length > 0 && grow(&body, &cap, (size_t)length + 1) != 0) {
    snprintf(err, err_size, "out of memory for %llu bytes", length);
    goto done;
  }

  for (;;) {
    unsigned int want = HTTP_CHUNK;

    if (length > 0 && (unsigned long long)got < length) {
      unsigned long long left = length - (unsigned long long)got;
      if (left < want) want = (unsigned int)left;
    }

    if (grow(&body, &cap, got + want + 1) != 0) {
      snprintf(err, err_size, "the file is larger than this payload accepts");
      goto done;
    }

    rc = http_read(req, body + got, want);
    if (rc < 0) {
      snprintf(err, err_size, "sceHttpReadData failed (0x%08x)", (unsigned)rc);
      goto done;
    }
    if (rc == 0) break;

    got += (size_t)rc;

    if (got >= VAF_HTTP_MAX) {
      snprintf(err, err_size, "the file is larger than this payload accepts");
      goto done;
    }
  }

  if (got == 0) {
    snprintf(err, err_size, "the server sent no data");
    goto done;
  }

  *data = body;
  *size = got;
  body = NULL;
  rc = 0;

done:
  if (req >= 0) (void)http_delete_request(req);
  if (conn >= 0) (void)http_delete_connection(conn);
  if (tmpl >= 0) (void)http_delete_template(tmpl);
  if (body != NULL) free(body);

  return rc == 0 ? 0 : -1;
}
