/* vsnprintf, enough for what the payload prints.
 *
 * The paths the payload builds are made with snprintf, so this is not only
 * logging: a wrong %s here writes a file to a wrong name. It handles the
 * conversions the payload uses -- s, c, d, i, u, x, X, o and p -- with the '-',
 * '0', '+' and ' ' flags, a width, a precision, and the l/ll/z/j length
 * modifiers. Anything else is printed as it was written.
 *
 * The return value is what snprintf promises: the length the text would have
 * had, so a caller can detect truncation (main.c does).
 */
#include <stdarg.h>
#include <stddef.h>

struct output {
  char *buf;
  size_t size;
  size_t len;
};

static void emit(struct output *out, char c)
{
  if (out->buf != NULL && out->len + 1 < out->size) out->buf[out->len] = c;
  out->len++;
}

static void emit_text(struct output *out, const char *text, size_t len)
{
  size_t i;

  for (i = 0; i < len; i++) emit(out, text[i]);
}

static void emit_padding(struct output *out, char c, int count)
{
  while (count-- > 0) emit(out, c);
}

/* The sign (or the 0x of a pointer) and the digits are separate so that zero
   padding lands between them: "-0042", "0x00ff". */
static void emit_field(struct output *out, const char *prefix, size_t prefix_len,
                       const char *body, size_t body_len,
                       int width, int left, int zero)
{
  int total = (int)prefix_len + (int)body_len;
  int fill = width > total ? width - total : 0;

  if (left) {
    emit_text(out, prefix, prefix_len);
    emit_text(out, body, body_len);
    emit_padding(out, ' ', fill);
  } else if (zero) {
    emit_text(out, prefix, prefix_len);
    emit_padding(out, '0', fill);
    emit_text(out, body, body_len);
  } else {
    emit_padding(out, ' ', fill);
    emit_text(out, prefix, prefix_len);
    emit_text(out, body, body_len);
  }
}

static size_t utoa(char *dst, unsigned long long value, unsigned base, int upper)
{
  static const char lower_digits[] = "0123456789abcdef";
  static const char upper_digits[] = "0123456789ABCDEF";
  const char *digits = upper ? upper_digits : lower_digits;
  char reversed[32];
  size_t len = 0;
  size_t i;

  do {
    reversed[len++] = digits[value % base];
    value /= base;
  } while (value != 0);

  for (i = 0; i < len; i++) dst[i] = reversed[len - 1 - i];

  return len;
}

static size_t text_length(const char *text)
{
  size_t len = 0;

  while (text[len] != '\0') len++;

  return len;
}

int vsnprintf(char *buf, size_t size, const char *fmt, va_list args)
{
  struct output out;
  const char *at = fmt;

  out.buf = buf;
  out.size = size;
  out.len = 0;

  while (*at != '\0') {
    int left = 0;
    int zero = 0;
    int plus = 0;
    int space = 0;
    int width = 0;
    int precision = -1;
    int length = 0; /* 0: int, 1: long, 2: long long, 3: size_t */
    char conversion = *at++;

    if (conversion != '%') {
      emit(&out, conversion);
      continue;
    }

    for (;;) {
      if (*at == '-') { left = 1; at++; }
      else if (*at == '0') { zero = 1; at++; }
      else if (*at == '+') { plus = 1; at++; }
      else if (*at == ' ') { space = 1; at++; }
      else break;
    }

    if (*at == '*') {
      width = va_arg(args, int);
      at++;
      if (width < 0) { left = 1; width = -width; }
    } else {
      while (*at >= '0' && *at <= '9') width = width * 10 + (*at++ - '0');
    }

    if (*at == '.') {
      at++;
      precision = 0;
      if (*at == '*') {
        precision = va_arg(args, int);
        at++;
        if (precision < 0) precision = -1;
      } else {
        while (*at >= '0' && *at <= '9') precision = precision * 10 + (*at++ - '0');
      }
    }

    for (;;) {
      if (*at == 'l') { length++; at++; }
      else if (*at == 'h') { at++; }
      else if (*at == 'z' || *at == 't') { length = 3; at++; }
      else if (*at == 'j') { length = 2; at++; }
      else break;
    }

    conversion = *at;

    if (conversion == '\0') {
      emit(&out, '%');
      break;
    }
    at++;

    if (conversion == '%') {
      emit(&out, '%');
    } else if (conversion == 'c') {
      char text = (char)va_arg(args, int);
      emit_field(&out, "", 0, &text, 1, width, left, 0);
    } else if (conversion == 's') {
      const char *text = va_arg(args, const char *);
      size_t len;

      if (text == NULL) text = "(null)";
      len = text_length(text);
      if (precision >= 0 && (size_t)precision < len) len = (size_t)precision;
      emit_field(&out, "", 0, text, len, width, left, 0);
    } else if (conversion == 'd' || conversion == 'i') {
      long long signed_value;
      unsigned long long magnitude;
      const char *sign = "";
      char digits[32];
      char body[32];
      size_t count;
      size_t zeros = 0;
      size_t i;

      if (length == 2) signed_value = va_arg(args, long long);
      else if (length >= 1) signed_value = (long long)va_arg(args, long);
      else signed_value = (long long)va_arg(args, int);

      if (signed_value < 0) {
        sign = "-";
        magnitude = (unsigned long long)(-(signed_value + 1)) + 1u;
      } else {
        if (plus) sign = "+";
        else if (space) sign = " ";
        magnitude = (unsigned long long)signed_value;
      }

      count = utoa(digits, magnitude, 10, 0);
      if (precision >= 0) {
        zero = 0;
        if ((size_t)precision > count) zeros = (size_t)precision - count;
      }
      if (precision == 0 && magnitude == 0) count = 0;

      for (i = 0; i < zeros; i++) body[i] = '0';
      for (i = 0; i < count; i++) body[zeros + i] = digits[i];

      emit_field(&out, sign, text_length(sign), body, zeros + count, width, left, zero);
    } else if (conversion == 'u' || conversion == 'x' || conversion == 'X' || conversion == 'o') {
      unsigned long long value;
      unsigned base = conversion == 'u' ? 10 : (conversion == 'o' ? 8 : 16);
      char digits[32];
      char body[32];
      size_t count;
      size_t zeros = 0;
      size_t i;

      if (length == 2) value = va_arg(args, unsigned long long);
      else if (length >= 1) value = (unsigned long long)va_arg(args, unsigned long);
      else value = (unsigned long long)va_arg(args, unsigned int);

      count = utoa(digits, value, base, conversion == 'X');
      if (precision >= 0) {
        zero = 0;
        if ((size_t)precision > count) zeros = (size_t)precision - count;
      }
      if (precision == 0 && value == 0) count = 0;

      for (i = 0; i < zeros; i++) body[i] = '0';
      for (i = 0; i < count; i++) body[zeros + i] = digits[i];

      emit_field(&out, "", 0, body, zeros + count, width, left, zero);
    } else if (conversion == 'p') {
      char digits[32];
      size_t count = utoa(digits, (unsigned long long)(size_t)va_arg(args, void *), 16, 0);

      emit_field(&out, "0x", 2, digits, count, width, left, zero);
    } else {
      emit(&out, '%');
      emit(&out, conversion);
    }
  }

  if (out.buf != NULL && out.size > 0) {
    out.buf[out.len < out.size ? out.len : out.size - 1] = '\0';
  }

  return (int)out.len;
}

int snprintf(char *buf, size_t size, const char *fmt, ...)
{
  va_list args;
  int len;

  va_start(args, fmt);
  len = vsnprintf(buf, size, fmt, args);
  va_end(args);

  return len;
}
