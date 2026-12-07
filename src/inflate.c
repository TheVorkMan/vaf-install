/* Raw DEFLATE (RFC 1951).
 *
 * About 350 lines and no zlib: a payload is a freestanding ELF that has to link
 * against the console's libc, and pulling a library in for one code path is more
 * than the job needs. The decoder is the classic table walk: canonical Huffman
 * codes, a 15-level code table, the fixed and dynamic block headers, and the
 * length/distance tables.
 *
 * Output goes through a sink, in pieces. The decoder only needs the last 32 KB
 * of what it produced (that is what a match can reach back to), so the state
 * holds a 64 KB buffer: the window plus room for new bytes. When the buffer
 * fills, everything older than the window is handed to the sink and the window
 * is moved to the front. That is what lets an image of any size be written
 * straight to a file instead of being held in memory.
 *
 * The state is static because a payload is single-threaded and runs once: 64 KB
 * in .bss is cheaper and safer than the same amount on a stack the loader sized.
 */

#include "inflate.h"

#include <string.h>

#define MAXBITS 15      /* longest code in a deflate block */
#define MAXLCODES 286   /* literal/length codes */
#define MAXDCODES 30    /* distance codes */
#define FIXLCODES 288   /* literal/length codes in a fixed block */
#define MAXSYMS 288

#define WINDOW 32768u          /* how far a match can reach back */
#define OUTBUF (WINDOW * 2u)   /* window + new bytes */

struct huffman {
  short count[MAXBITS + 1];  /* number of symbols of each length */
  short symbol[MAXSYMS];     /* symbols ordered by code */
};

struct state {
  const unsigned char *in;
  size_t inlen;
  size_t incnt;

  unsigned long bitbuf;      /* bits not yet used from the last byte read */
  int bitcnt;

  inflate_sink_fn sink;
  void *user;
  unsigned char buf[OUTBUF];
  size_t pos;                /* bytes in buf */
  size_t total;              /* bytes handed to the sink or waiting in buf */
  size_t limit;              /* the size the zip recorded for this entry */
};

static struct state g_state;

/* need bits, least significant first. Always leaves fewer than eight bits in the
   buffer, which is what lets a stored block drop them and start on a boundary. */
static int bits(struct state *s, int need, unsigned *value)
{
  unsigned long val = s->bitbuf;

  while (s->bitcnt < need) {
    if (s->incnt >= s->inlen) return -1;
    val |= (unsigned long)s->in[s->incnt++] << s->bitcnt;
    s->bitcnt += 8;
  }

  s->bitbuf = val >> need;
  s->bitcnt -= need;
  *value = (unsigned)(val & ((1UL << need) - 1));
  return 0;
}

/* Canonical code from a list of code lengths. Returns 0 for a complete code, a
   positive number of unused codes for an incomplete one, -1 for an
   over-subscribed one -- the caller decides which of those it accepts. */
static int build(struct huffman *h, const short *length, int n)
{
  short offs[MAXBITS + 1];
  int symbol;
  int len;
  int left;

  for (len = 0; len <= MAXBITS; len++) h->count[len] = 0;
  for (symbol = 0; symbol < n; symbol++) h->count[length[symbol]]++;
  if (h->count[0] == n) return 0;

  left = 1;
  for (len = 1; len <= MAXBITS; len++) {
    left <<= 1;
    left -= h->count[len];
    if (left < 0) return -1;
  }

  offs[1] = 0;
  for (len = 1; len < MAXBITS; len++) offs[len + 1] = (short)(offs[len] + h->count[len]);

  for (symbol = 0; symbol < n; symbol++) {
    if (length[symbol] != 0) h->symbol[offs[length[symbol]]++] = (short)symbol;
  }

  return left;
}

static int decode(struct state *s, const struct huffman *h)
{
  int len;
  int code = 0;
  int first = 0;
  int index = 0;
  int count;

  for (len = 1; len <= MAXBITS; len++) {
    unsigned bit;
    if (bits(s, 1, &bit)) return -1;
    code |= (int)bit;
    count = h->count[len];
    if (code - count < first) return h->symbol[index + (code - first)];
    index += count;
    first += count;
    first <<= 1;
    code <<= 1;
  }

  return -1;
}

/* Hand everything but the window to the sink and keep the window. Only called
   with a full buffer, so the part handed over is never the window itself. */
static int flush_full(struct state *s)
{
  size_t len = s->pos - WINDOW;

  if (len > 0 && s->sink(s->user, s->buf, len) != 0) return -1;

  memmove(s->buf, s->buf + len, WINDOW);
  s->pos = WINDOW;
  return 0;
}

static int put(struct state *s, unsigned char byte)
{
  if (s->total >= s->limit) return -1;
  if (s->pos == OUTBUF && flush_full(s) != 0) return -1;

  s->buf[s->pos++] = byte;
  s->total++;
  return 0;
}

static int put_run(struct state *s, const unsigned char *src, size_t len)
{
  if (len > s->limit - s->total) return -1;

  while (len > 0) {
    size_t space = OUTBUF - s->pos;
    size_t n;

    if (space == 0) {
      if (flush_full(s) != 0) return -1;
      space = OUTBUF - s->pos;
    }

    n = len < space ? len : space;
    memcpy(s->buf + s->pos, src, n);
    s->pos += n;
    s->total += n;
    src += n;
    len -= n;
  }

  return 0;
}

/* A length/distance pair. The bytes are copied one at a time because a match may
   overlap itself; the buffer holds the last 32 KB, so the source is always
   still there. */
static int copy_match(struct state *s, size_t dist, size_t len)
{
  if (dist > s->pos) return -1;  /* reaching before the start of the stream */
  if (len > s->limit - s->total) return -1;

  while (len-- > 0) {
    if (s->pos == OUTBUF && flush_full(s) != 0) return -1;
    s->buf[s->pos] = s->buf[s->pos - dist];
    s->pos++;
    s->total++;
  }

  return 0;
}

static const short LBASE[29] = {
  3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
  35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
};

static const short LEXT[29] = {
  0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
  3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
};

static const short DBASE[30] = {
  1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
  257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193,
  12289, 16385, 24577
};

static const short DEXT[30] = {
  0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
  7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
};

/* The literal/length and distance codes of one block, until the end-of-block
   symbol. A distance never reaches back before the start of the window and the
   block never writes past the size the entry recorded. */
static int codes(struct state *s, const struct huffman *lencode,
                 const struct huffman *distcode)
{
  for (;;) {
    int symbol = decode(s, lencode);
    unsigned extra;
    unsigned len;
    size_t dist;
    int dist_symbol;

    if (symbol < 0) return -1;

    if (symbol < 256) {
      if (put(s, (unsigned char)symbol) != 0) return -1;
      continue;
    }

    if (symbol == 256) return 0;

    symbol -= 257;
    if (symbol >= 29) return -1;

    if (bits(s, LEXT[symbol], &extra)) return -1;
    len = (unsigned)LBASE[symbol] + extra;

    dist_symbol = decode(s, distcode);
    if (dist_symbol < 0 || dist_symbol >= MAXDCODES) return -1;

    if (bits(s, DEXT[dist_symbol], &extra)) return -1;
    dist = (size_t)DBASE[dist_symbol] + extra;

    if (copy_match(s, dist, len) != 0) return -1;
  }
}

static int stored(struct state *s)
{
  unsigned len;
  unsigned nlen;

  /* The header ended somewhere inside a byte; the rest of that byte is padding. */
  s->bitbuf = 0;
  s->bitcnt = 0;

  if (s->incnt + 4 > s->inlen) return -1;

  len = (unsigned)s->in[s->incnt] | ((unsigned)s->in[s->incnt + 1] << 8);
  nlen = (unsigned)s->in[s->incnt + 2] | ((unsigned)s->in[s->incnt + 3] << 8);
  s->incnt += 4;

  if (len != (~nlen & 0xffffu)) return -1;
  if (s->incnt + len > s->inlen) return -1;
  if (put_run(s, s->in + s->incnt, len) != 0) return -1;

  s->incnt += len;
  return 0;
}

static int fixed(struct state *s)
{
  short lengths[FIXLCODES];
  struct huffman lencode;
  struct huffman distcode;
  int symbol;

  for (symbol = 0; symbol < 144; symbol++) lengths[symbol] = 8;
  for (; symbol < 256; symbol++) lengths[symbol] = 9;
  for (; symbol < 280; symbol++) lengths[symbol] = 7;
  for (; symbol < FIXLCODES; symbol++) lengths[symbol] = 8;

  if (build(&lencode, lengths, FIXLCODES) < 0) return -1;

  for (symbol = 0; symbol < MAXDCODES; symbol++) lengths[symbol] = 5;
  if (build(&distcode, lengths, MAXDCODES) < 0) return -1;

  return codes(s, &lencode, &distcode);
}

static int dynamic(struct state *s)
{
  /* The code length code comes first, then the lengths it describes. */
  static const short order[19] = {
    16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
  };

  short lengths[MAXLCODES + MAXDCODES];
  struct huffman lencode;
  struct huffman distcode;
  unsigned value;
  int nlen;
  int ndist;
  int ncode;
  int index;
  int err;

  if (bits(s, 5, &value)) return -1;
  nlen = (int)value + 257;
  if (bits(s, 5, &value)) return -1;
  ndist = (int)value + 1;
  if (bits(s, 4, &value)) return -1;
  ncode = (int)value + 4;

  if (nlen > MAXLCODES || ndist > MAXDCODES) return -1;

  for (index = 0; index < ncode; index++) {
    if (bits(s, 3, &value)) return -1;
    lengths[order[index]] = (short)value;
  }
  for (; index < 19; index++) lengths[order[index]] = 0;

  if (build(&lencode, lengths, 19) < 0) return -1;

  index = 0;
  while (index < nlen + ndist) {
    int symbol = decode(s, &lencode);
    int repeat;
    short len;

    if (symbol < 0) return -1;

    if (symbol < 16) {
      lengths[index++] = (short)symbol;
      continue;
    }

    len = 0;
    if (symbol == 16) {
      if (index == 0) return -1;
      len = lengths[index - 1];
      if (bits(s, 2, &value)) return -1;
      repeat = 3 + (int)value;
    } else if (symbol == 17) {
      if (bits(s, 3, &value)) return -1;
      repeat = 3 + (int)value;
    } else {
      if (bits(s, 7, &value)) return -1;
      repeat = 11 + (int)value;
    }

    if (index + repeat > nlen + ndist) return -1;
    while (repeat-- > 0) lengths[index++] = len;
  }

  /* A block with no end-of-block symbol can never finish. */
  if (lengths[256] == 0) return -1;

  err = build(&lencode, lengths, nlen);
  if (err < 0) return -1;
  if (err > 0 && nlen != lencode.count[0] + lencode.count[1]) return -1;

  err = build(&distcode, lengths + nlen, ndist);
  if (err < 0) return -1;
  if (err > 0 && ndist != distcode.count[0] + distcode.count[1]) return -1;

  return codes(s, &lencode, &distcode);
}

int inflate_stream(const unsigned char *src, size_t src_size,
                   inflate_sink_fn sink, void *user,
                   size_t expected, size_t *out)
{
  struct state *s = &g_state;
  int last;

  if (src == NULL || sink == NULL) return -1;

  s->in = src;
  s->inlen = src_size;
  s->incnt = 0;
  s->bitbuf = 0;
  s->bitcnt = 0;
  s->sink = sink;
  s->user = user;
  s->pos = 0;
  s->total = 0;
  s->limit = expected;

  do {
    unsigned type;
    int err;

    if (bits(s, 1, &type)) return -1;
    last = (int)type;

    if (bits(s, 2, &type)) return -1;

    if (type == 0) err = stored(s);
    else if (type == 1) err = fixed(s);
    else if (type == 2) err = dynamic(s);
    else return -1;  /* type 3 is reserved */

    if (err) return -1;
  } while (!last);

  if (s->pos > 0 && s->sink(s->user, s->buf, s->pos) != 0) return -1;
  s->pos = 0;

  if (s->total != expected) return -1;
  if (out != NULL) *out = s->total;
  return 0;
}

struct memory {
  unsigned char *dst;
  size_t size;
  size_t used;
};

static int memory_write(void *user, const unsigned char *data, size_t len)
{
  struct memory *m = (struct memory *)user;

  if (len > m->size - m->used) return -1;
  if (len > 0) memcpy(m->dst + m->used, data, len);
  m->used += len;
  return 0;
}

int inflate_buffer(const unsigned char *src, size_t src_size,
                   unsigned char *dst, size_t dst_size, size_t *out)
{
  struct memory m;

  if (dst == NULL || out == NULL) return -1;

  m.dst = dst;
  m.size = dst_size;
  m.used = 0;

  if (inflate_stream(src, src_size, memory_write, &m, dst_size, NULL) != 0) return -1;

  *out = m.used;
  return 0;
}
