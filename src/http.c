/* HTTPS by way of the orbis network libraries.
 *
 * A payload cannot link against libSceNet, libSceSsl and libSceHttp - it is a
 * freestanding ELF the loader drops into a running process. So the calls are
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
 * The certificate checks are switched off twice: `sceHttpsDisableOption` on the
 * template, and a callback given to `sceHttpsSetSslCallback` that accepts what
 * the system refused. A console whose clock is wrong fails the not-before check
 * on a perfectly good certificate, so neither answer matters; on some firmware
 * the option call is refused outright and only the callback gets the handshake
 * through.
 * A redirect is followed, for example GitHub Releases files can answer 302 on
 * request and keeps the address of the real file in the Location header only.
 * Every hop gets a fresh connection and request, at most HTTP_MAX_HOPS of them.
 */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "http.h"
#include "log.h"
#include "ps4/syscall.h"

#define VAF_HTTP_MAX (64u * 1024u * 1024u)
#define HTTP_CHUNK 16384u

// Stuff to get HTTP through. This is what needed for GH release download page for example.
#define HTTP_MAX_HOPS 5u
#define HTTP_URL_MAX 4096u
#define HTTP_HEADER_MAX (8u * 1024u)

#define HOP_BODY 0
#define HOP_REDIRECT 1

#define NET_POOL_SIZE (1024u * 1024u)
#define SSL_POOL_SIZE (512u * 1024u)
#define HTTP_POOL_SIZE (1024u * 1024u)

#define HTTP_METHOD_GET 0
#define HTTP_VERSION_1_1 2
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
/* Eight byte counters even where the SDK says unsigned int: a 64-bit callee
   writes the whole thing, a 32-bit one only the low half of a zeroed value. */
static int (*http_all_headers)(int req_id, char **header,
                               unsigned long long *header_size);
static int (*http_header_max)(int id, unsigned long long size);

typedef int (*vaf_cert_callback)(int ssl_id, unsigned int verify_error,
                                 void *const certs[], int cert_count, void *arg);
static int (*https_set_callback)(int tmpl_id, vaf_cert_callback callback,
                                 void *arg);
static int (*https_get_ssl_error)(int id, int *err_num, unsigned int *detail);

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

/* The folders a library is loaded from, tried in order. Returned rather than
   kept in a table of pointers, which is a relocation and a bin loader applies
   none. */
static const char *lib_dir(int index)
{
  switch (index) {
    case 0: return "/system/common/lib/";
    case 1: return "/system/priv/lib/";
    case 2: return "/system_ex/common_ex/lib/";
    case 3: return "/system_ex/priv_ex/lib/";
    default: return NULL;
  }
}

static int load_by_path(const char *name)
{
  char path[256];
  const char *dir;
  int module = 0;
  int i;
  long rc;

  for (i = 0; (dir = lib_dir(i)) != NULL; i++) {
    if ((size_t)snprintf(path, sizeof(path), "%s%s", dir, name) >= sizeof(path)) {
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

  // pretty much unneeded in our case, still included for reference
  (void)resolve("libSceHttp.sprx", "sceHttpAddRequestHeader", (void **)&http_add_header);
  (void)resolve("libSceHttp.sprx", "sceHttpsDisableOption", (void **)&https_disable_option);
  (void)resolve("libSceHttp.sprx", "sceHttpGetResponseContentLength",
                (void **)&http_content_length);
  (void)resolve("libSceHttp.sprx", "sceHttpGetAllResponseHeaders",
                (void **)&http_all_headers);
  (void)resolve("libSceHttp.sprx", "sceHttpSetResponseHeaderMaxSize",
                (void **)&http_header_max);
  (void)resolve("libSceHttp.sprx", "sceHttpsSetSslCallback",
                (void **)&https_set_callback);
  (void)resolve("libSceHttp.sprx", "sceHttpsGetSslError",
                (void **)&https_get_ssl_error);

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
  vafi_log("http", "sceNetInit: 0x%08x", (unsigned)rc);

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

static int is_redirect(int status);
static int read_location(int req, int status, const char *url, char *next,
                         size_t next_size, char *err, size_t err_size);
static int accept_certificate(int ssl_id, unsigned int verify_error,
                              void *const certs[], int cert_count, void *arg);
static void log_ssl_error(int tmpl);

/* One request and the answer to it. Returns HOP_BODY with the body in *data and
   *size, HOP_REDIRECT with the next URL in `next`, or -1 with the reason in
   `err`. */
static int one_hop(const char *url, char *next, size_t next_size,
                   unsigned char **data, size_t *size, char *err, size_t err_size)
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
  int result = -1;

  *data = NULL;
  *size = 0;

  if (http_up(err, err_size) != 0) return -1;

  tmpl = http_create_template(http_ctx_id, "vaf-install/1.0", HTTP_VERSION_1_1, 1);
  if (tmpl < 0) {
    snprintf(err, err_size, "sceHttpCreateTemplate failed (0x%08x)", (unsigned)tmpl);
    goto done;
  }

  /* Refused as a policy matter on some firmware (0x8043506B under GoldHEN),
     which is not worth a line: the callback below is what carries that case. */
  if (https_disable_option != NULL) {
    (void)https_disable_option(tmpl, HTTPS_FLAG_ALL);
  }

  if (https_set_callback != NULL) {
    rc = https_set_callback(tmpl, accept_certificate, NULL);
    if (rc != 0) vafi_log("http", "sceHttpsSetSslCallback: 0x%08x", (unsigned)rc);
  }

  if (http_header_max != NULL) {
    rc = http_header_max(tmpl, HTTP_HEADER_MAX);
    if (rc != 0) {
      vafi_log("http", "sceHttpSetResponseHeaderMaxSize(template): 0x%08x",
              (unsigned)rc);
    }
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

  if (http_header_max != NULL) {
    rc = http_header_max(req, HTTP_HEADER_MAX);
    if (rc != 0) {
      vafi_log("http", "sceHttpSetResponseHeaderMaxSize(request): 0x%08x",
              (unsigned)rc);
    }
  }

  if (http_add_header != NULL) {
    (void)http_add_header(req, "Accept-Encoding", "identity", 1);
  }

  rc = http_send(req, NULL, 0);
  if (rc != 0) {
    log_ssl_error(tmpl);
    snprintf(err, err_size, "sceHttpSendRequest failed (0x%08x)", (unsigned)rc);
    goto done;
  }

  rc = http_status(req, &status);
  if (rc < 0) {
    snprintf(err, err_size, "sceHttpGetStatusCode failed (0x%08x)", (unsigned)rc);
    goto done;
  }

  if (is_redirect(status)) {
    if (read_location(req, status, url, next, next_size, err, err_size) != 0) {
      goto done;
    }

    result = HOP_REDIRECT;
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
  result = HOP_BODY;

done:
  if (req >= 0) (void)http_delete_request(req);
  if (conn >= 0) (void)http_delete_connection(conn);
  if (tmpl >= 0) (void)http_delete_template(tmpl);
  if (body != NULL) free(body);

  return result;
}

/* 301, 302, 303, 307 and 308 all put the next address in Location and nowhere
   else; this payload only ever sends a GET, so all five are followed the same
   way. */
static int is_redirect(int status)
{
  return status == 301 || status == 302 || status == 303 ||
         status == 307 || status == 308;
}

static int fold(int c)
{
  return (c >= 'A' && c <= 'Z') ? c + ('a' - 'A') : c;
}

/* The first `len` bytes of `text` are `name`, ignoring case. */
static int name_is(const char *text, size_t len, const char *name)
{
  size_t i;

  for (i = 0; name[i] != '\0'; i++) {
    if (i >= len || fold((unsigned char)text[i]) != fold((unsigned char)name[i])) {
      return 0;
    }
  }

  return 1;
}

static int has_prefix_ci(const char *text, const char *prefix)
{
  size_t i;

  for (i = 0; prefix[i] != '\0'; i++) {
    if (fold((unsigned char)text[i]) != fold((unsigned char)prefix[i])) return 0;
  }

  return 1;
}

/* The value of `field` in a raw header block, trimmed of the spaces and the
   CRLF. The block is "Name: value\r\n" repeated; a folded continuation is not
   something a download server sends, so it is not stitched back together. */
static int find_header(const char *headers, size_t len, const char *field,
                       char *out, size_t out_size)
{
  size_t pos = 0;

  while (pos < len) {
    size_t end = pos;
    size_t colon;
    size_t start;
    size_t stop;

    while (end < len && headers[end] != '\n') end++;

    colon = pos;
    while (colon < end && headers[colon] != ':') colon++;

    if (colon < end && name_is(headers + pos, colon - pos, field)) {
      start = colon + 1;
      while (start < end && (headers[start] == ' ' || headers[start] == '\t')) start++;

      stop = end;
      while (stop > start &&
             (headers[stop - 1] == '\r' || headers[stop - 1] == ' ' ||
              headers[stop - 1] == '\t')) {
        stop--;
      }

      if (stop == start || stop - start >= out_size) return -1;

      memcpy(out, headers + start, stop - start);
      out[stop - start] = '\0';
      return 0;
    }

    pos = end + 1;
  }

  return -1;
}

/* `location` resolved against the request URL: absolute, protocol relative,
   root relative, query only, or a path next to the requested one. */
static int resolve_url(const char *base, const char *location, char *out,
                       size_t out_size)
{
  size_t scheme_len;
  size_t authority_end;
  size_t path_end;
  size_t cut;
  int written;

  if (location[0] == '\0') return -1;

  if (has_prefix_ci(base, "https://")) {
    scheme_len = 8;
  } else if (has_prefix_ci(base, "http://")) {
    scheme_len = 7;
  } else {
    return -1;
  }

  authority_end = scheme_len;
  while (base[authority_end] != '\0' && base[authority_end] != '/' &&
         base[authority_end] != '?' && base[authority_end] != '#') {
    authority_end++;
  }

  path_end = authority_end;
  while (base[path_end] != '\0' && base[path_end] != '?' && base[path_end] != '#') {
    path_end++;
  }

// imagine if a clanker made a comment for every statement...
// in url cheker. 30 20 10 retard retard
  if (has_prefix_ci(location, "http://") || has_prefix_ci(location, "https://")) {
    written = snprintf(out, out_size, "%s", location);
  } else if (location[0] == '/' && location[1] == '/') {
    written = snprintf(out, out_size, "%.*s%s", (int)scheme_len, base,
                       location + 2);
  } else if (location[0] == '/') {
    written = snprintf(out, out_size, "%.*s%s", (int)authority_end, base, location);
  } else if (location[0] == '?') {
    written = snprintf(out, out_size, "%.*s%s", (int)path_end, base, location);
  } else {
    cut = path_end;
    while (cut > authority_end && base[cut - 1] != '/') cut--;

    if (cut > authority_end) {
      written = snprintf(out, out_size, "%.*s%s", (int)cut, base, location);
    } else {
      written = snprintf(out, out_size, "%.*s/%s", (int)authority_end, base,
                         location);
    }
  }

  if (written < 0 || (size_t)written >= out_size) return -1;

  return 0;
}

/* The Location of a 3xx answer, resolved into `next`. */
static int read_location(int req, int status, const char *url, char *next,
                         size_t next_size, char *err, size_t err_size)
{
  char *headers = NULL;
  unsigned long long header_size = 0;
  char location[HTTP_URL_MAX];
  int rc;

  if (http_all_headers == NULL) {
    snprintf(err, err_size,
             "the server answered %d and this firmware cannot read its headers",
             status);
    return -1;
  }

  rc = http_all_headers(req, &headers, &header_size);
  if (rc < 0 || headers == NULL || header_size == 0) {
    snprintf(err, err_size,
             "the server answered %d and its headers could not be read (0x%08x)",
             status, (unsigned)rc);
    return -1;
  }

  if (find_header(headers, (size_t)header_size, "location", location,
                  sizeof(location)) != 0) {
    snprintf(err, err_size, "the server answered %d without a Location", status);
    return -1;
  }

  if (resolve_url(url, location, next, next_size) != 0) {
    snprintf(err, err_size, "the %d answer points at a URL this payload cannot use",
             status);
    return -1;
  }

  vafi_log("http", "%d: %s", status, next);

  return 0;
}

static int accept_certificate(int ssl_id, unsigned int verify_error,
                              void *const certs[], int cert_count, void *arg)
{
  /* Once per run: every hop rejects the same chain, and five identical lines
     say nothing the first one did not. */
  static int reported;

  (void)ssl_id;
  (void)certs;
  (void)cert_count;
  (void)arg;

  if (verify_error != 0 && !reported) {
    reported = 1;
    vafi_log("http", "the system rejected the certificate (0x%08x), accepting it",
            verify_error);
  }

  return 1;
}

/* The HTTP code says only that the request failed; the SSL layer's own number
   says which check or cipher was behind it. */
static void log_ssl_error(int tmpl)
{
  int ssl_err = 0;
  unsigned int detail = 0;

  if (https_get_ssl_error == NULL) return;
  if (https_get_ssl_error(tmpl, &ssl_err, &detail) != 0) return;

  vafi_log("http", "ssl error %d, detail 0x%08x", ssl_err, detail);
}

int vafi_http_get(const char *url, unsigned char **data, size_t *size,
                 char *err, size_t err_size)
{
  char current[HTTP_URL_MAX];
  char next[HTTP_URL_MAX];
  unsigned int hop;
  int rc;

  *data = NULL;
  *size = 0;

  if (url == NULL || strlen(url) >= sizeof(current)) {
    snprintf(err, err_size, "the URL is longer than %u bytes",
             (unsigned)(sizeof(current) - 1));
    return -1;
  }

  memcpy(current, url, strlen(url) + 1);

  if (http_up(err, err_size) != 0) return -1;

  for (hop = 0; hop <= HTTP_MAX_HOPS; hop++) {
    rc = one_hop(current, next, sizeof(next), data, size, err, err_size);

    if (rc == HOP_BODY) return 0;
    if (rc < 0) return -1;

    memcpy(current, next, strlen(next) + 1);
  }

  snprintf(err, err_size, "more than %u redirects in a row",
           (unsigned)HTTP_MAX_HOPS);

  return -1;
}
