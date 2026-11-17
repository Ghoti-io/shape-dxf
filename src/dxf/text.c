/*
 * SPDX-License-Identifier: LGPL-3.0-only
 *
 * Copyright (C) 2026 Corey Pennycuff
 *
 * This file is part of Ghoti.io Shape DXF.
 *
 * Ghoti.io Shape DXF is free software: you can redistribute it and/or modify it
 * under the terms of the GNU Lesser General Public License version 3 as
 * published by the Free Software Foundation.
 *
 * Ghoti.io Shape DXF is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY
 * or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU Lesser General Public
 * License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

/**
 * @file
 *
 * The text buffer, the tag spelling and the number spelling.
 */

#include <ghoti.io/shape-dxf/macros.h>

#include "internal.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void gshdxf_buf_init(Gshdxf_Buf * buf, const GSHSCENE_Allocator * alloc, size_t limit) {
  memset(buf, 0, sizeof *buf);
  buf->alloc = alloc;
  buf->limit = limit;
}

void gshdxf_buf_free(Gshdxf_Buf * buf) {
  if (buf->data) {
    buf->alloc->free_fn(buf->alloc->ctx, buf->data);
  }
  buf->data = NULL;
  buf->len = buf->cap = 0;
}

void gshdxf_buf_append(Gshdxf_Buf * buf, const char * text, size_t count) {
  if (buf->failed || count == 0) {
    return;
  }
  if (count > buf->limit - buf->len || buf->len > buf->limit) {
    buf->failed = GSHDXF_ERR_LIMIT;
    return;
  }
  if (count > buf->cap - buf->len) {
    size_t need = buf->len + count;
    size_t cap = buf->cap ? buf->cap : 4096;
    while (cap < need) {
      if (cap > SIZE_MAX / 2) {
        buf->failed = GSHDXF_ERR_OOM;
        return;
      }
      cap *= 2;
    }
    char * grown = buf->alloc->realloc_fn(buf->alloc->ctx, buf->data, cap);
    if (!grown) {
      buf->failed = GSHDXF_ERR_OOM;
      return;
    }
    buf->data = grown;
    buf->cap = cap;
  }
  memcpy(buf->data + buf->len, text, count);
  buf->len += count;
}

void gshdxf_buf_truncate(Gshdxf_Buf * buf, size_t len) {
  if (len <= buf->len) {
    buf->len = len;
  }
  if (buf->failed == GSHDXF_ERR_LIMIT) {
    buf->failed = 0;
  }
}

/* --- numbers -------------------------------------------------------------------------------- */

size_t gshdxf_fmt_real(char out[GSHDXF_REAL_MAX], double v) {
  if (!(v - v == 0.0)) {
    return 0; /* NaN or an infinity */
  }
  if (v == 0.0) {
    memcpy(out, "0.0", 4);
    return 3;
  }
  /* The shortest precision whose %e spelling reads back as v.  Both directions use the process's locale, so they agree. */
  char e[64];
  int precision = 0;
  for (; precision < 17; precision++) {
    snprintf(e, sizeof e, "%.*e", precision, v);
    if (strtod(e, NULL) == v) {
      break;
    }
  }
  if (precision == 17) {
    snprintf(e, sizeof e, "%.16e", v);
  }
  /* Take the digits and the exponent out of the spelling, whatever the locale's decimal point is. */
  const char * p = e;
  int negative = 0;
  if (*p == '-') {
    negative = 1;
    p++;
  }
  char digits[24];
  size_t nd = 0;
  while (*p && *p != 'e' && *p != 'E') {
    if (*p >= '0' && *p <= '9' && nd + 1 < sizeof digits) {
      digits[nd++] = *p;
    }
    p++;
  }
  int exponent = 0;
  if (*p) {
    exponent = atoi(p + 1);
  }
  while (nd > 1 && digits[nd - 1] == '0') {
    nd--; /* %e keeps no trailing zeros at the shortest precision, but the fallback may */
  }
  char * q = out;
  if (negative) {
    *q++ = '-';
  }
  if (exponent >= 0) {
    size_t int_digits = (size_t)exponent + 1;
    for (size_t i = 0; i < int_digits; i++) {
      *q++ = i < nd ? digits[i] : '0';
    }
    *q++ = '.';
    if (nd > int_digits) {
      for (size_t i = int_digits; i < nd; i++) {
        *q++ = digits[i];
      }
    } else {
      *q++ = '0';
    }
  } else {
    *q++ = '0';
    *q++ = '.';
    for (int i = 0; i < -exponent - 1; i++) {
      *q++ = '0';
    }
    for (size_t i = 0; i < nd; i++) {
      *q++ = digits[i];
    }
  }
  *q = '\0';
  return (size_t)(q - out);
}

/* --- tags -------------------------------------------------------------------------------- */

static void code(Gshdxf_Buf * buf, int c) {
  char line[16];
  int n = snprintf(line, sizeof line, "%3d\n", c);
  gshdxf_buf_append(buf, line, (size_t)n);
}

void gshdxf_tag_int(Gshdxf_Buf * buf, int c, long long value) {
  char line[40];
  int n = snprintf(line, sizeof line, "%lld\n", value);
  code(buf, c);
  gshdxf_buf_append(buf, line, (size_t)n);
}

void gshdxf_tag_hex(Gshdxf_Buf * buf, int c, uint64_t value) {
  char line[24];
  int n = snprintf(line, sizeof line, "%" PRIX64 "\n", value);
  code(buf, c);
  gshdxf_buf_append(buf, line, (size_t)n);
}

void gshdxf_tag_real(Gshdxf_Buf * buf, int c, double value) {
  char text[GSHDXF_REAL_MAX + 2];
  size_t n = gshdxf_fmt_real(text, value);
  if (n == 0) {
    buf->failed = GSHDXF_ERR_LIMIT; /* not a number a file can hold: the item is refused whole */
    return;
  }
  text[n++] = '\n';
  code(buf, c);
  gshdxf_buf_append(buf, text, n);
}

/** Decode one UTF-8 sequence at @p s: its code point and length; U+FFFD and 1 for a byte that does not start a valid one. */
static uint32_t utf8_next(const unsigned char * s, size_t * length) {
  *length = 1;
  if (s[0] < 0xc2 || s[0] > 0xf4) {
    return 0xfffd;
  }
  size_t n = s[0] < 0xe0 ? 2 : s[0] < 0xf0 ? 3 : 4;
  uint32_t cp = n == 2 ? s[0] & 0x1fu : n == 3 ? s[0] & 0x0fu : s[0] & 0x07u;
  for (size_t i = 1; i < n; i++) {
    if ((s[i] & 0xc0u) != 0x80u) {
      return 0xfffd;
    }
    cp = (cp << 6) | (s[i] & 0x3fu);
  }
  if ((n == 3 && (cp < 0x800 || (cp >= 0xd800 && cp <= 0xdfff))) || (n == 4 && (cp < 0x10000 || cp > 0x10ffff))) {
    return 0xfffd;
  }
  *length = n;
  return cp;
}

static void put_u(Gshdxf_Buf * buf, uint32_t unit) {
  char esc[12];
  int n = snprintf(esc, sizeof esc, "\\U+%04X", (unsigned)unit);
  gshdxf_buf_append(buf, esc, (size_t)n);
}

void gshdxf_tag_str(Gshdxf_Buf * buf, int c, const char * value) {
  code(buf, c);
  for (const unsigned char * s = (const unsigned char *)value; *s;) {
    if (*s < 32 || *s == 127) {
      gshdxf_buf_append(buf, "_", 1);
      s++;
    } else if (*s > 126) {
      size_t n;
      uint32_t cp = utf8_next(s, &n);
      if (cp >= 0x10000) { /* a code point past the plane: as the surrogate pair a reader of \U+XXXX joins */
        put_u(buf, 0xd800u + ((cp - 0x10000u) >> 10));
        put_u(buf, 0xdc00u + ((cp - 0x10000u) & 0x3ffu));
      } else {
        put_u(buf, cp);
      }
      s += n;
    } else {
      gshdxf_buf_append(buf, (const char *)s, 1);
      s++;
    }
  }
  gshdxf_buf_append(buf, "\n", 1);
}

void gshdxf_tag_begin(Gshdxf_Buf * buf, const char * name) {
  code(buf, 0);
  gshdxf_buf_append(buf, name, strlen(name));
  gshdxf_buf_append(buf, "\n", 1);
}

uint64_t gshdxf_fnv(uint64_t hash, const void * bytes, size_t count) {
  const unsigned char * p = bytes;
  for (size_t i = 0; i < count; i++) {
    hash ^= p[i];
    hash *= 0x100000001b3ull;
  }
  return hash;
}
