/****************************************************************************
 * apps/netutils/httpserver/http_websocket.c
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Licensed to the Apache Software Foundation (ASF) under one or more
 * contributor license agreements.  See the NOTICE file distributed with
 * this work for additional information regarding copyright ownership.  The
 * ASF licenses this file to you under the Apache License, Version 2.0 (the
 * "License"); you may not use this file except in compliance with the
 * License.  You may obtain a copy of the License at
 *
 *   http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS, WITHOUT
 * WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.  See the
 * License for the specific language governing permissions and limitations
 * under the License.
 *
 ****************************************************************************/

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "http_websocket.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define ROL(x, n) ((x) << (n) | (x) >> (32 - (n)))

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: http_ws_sha1
 *
 * Description:
 *   Add a block to a SHA-1 hash.  The hash is not used for security here,
 *   and is always of the same length.  The one of the crypto library is in
 *   the kernel, and it is 15 times larger.
 *
 ****************************************************************************/

static void http_ws_sha1(FAR uint32_t *hash, FAR uint32_t *w)
{
  static const uint32_t k[] =
    {
      0x5a827999, 0x6ed9eba1, 0x8f1bbcdc, 0xca62c1d6
    };

  uint32_t a = hash[0];
  uint32_t b = hash[1];
  uint32_t c = hash[2];
  uint32_t d = hash[3];
  uint32_t e = hash[4];
  uint32_t f;
  int i;

  for (i = 0; i < 80; i++)
    {
      if (i >= 16)
        {
          f = w[(i + 13) & 15] ^ w[(i + 8) & 15] ^ w[(i + 2) & 15] ^
              w[i & 15];
          w[i & 15] = ROL(f, 1);
        }

      if (i < 20)
        {
          f = (b & c) | (~b & d);
        }
      else if (i >= 40 && i < 60)
        {
          f = (b & c) | (b & d) | (c & d);
        }
      else
        {
          f = b ^ c ^ d;
        }

      f += ROL(a, 5) + e + k[i / 20] + w[i & 15];
      e  = d;
      d  = c;
      c  = ROL(b, 30);
      b  = a;
      a  = f;
    }

  hash[0] += a;
  hash[1] += b;
  hash[2] += c;
  hash[3] += d;
  hash[4] += e;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: http_ws_accept
 ****************************************************************************/

void http_ws_accept(FAR const char *key, FAR char *accept)
{
  static const char guid[] = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
  static const char base64[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

  uint32_t hash[] =
    {
      0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0, 0
    };

  uint32_t w[16];
  uint8_t c;
  size_t i;

  /* The key and the GUID are 60 bytes.  With the bit that ends the message,
   * they fill the first block.  The second one has only the length.
   */

  memset(w, 0, sizeof(w));
  for (i = 0; i <= 60; i++)
    {
      c = i < HTTP_WS_KEYLEN ? key[i] :
          i < 60 ? guid[i - HTTP_WS_KEYLEN] : 0x80;
      w[i / 4] |= (uint32_t)c << (24 - 8 * (i & 3));
    }

  http_ws_sha1(hash, w);
  memset(w, 0, sizeof(w));
  w[15] = 60 * 8;
  http_ws_sha1(hash, w);

  /* In base64, 20 bytes are 27 characters and a '='.  Each character has 6
   * bits, which can be in two words.
   */

  for (i = 0; i < HTTP_WS_ACCEPTLEN - 1; i++)
    {
      uint64_t bits = (uint64_t)hash[6 * i / 32] << 32 |
                      hash[6 * i / 32 + 1];

      accept[i] = base64[bits >> (58 - 6 * i % 32) & 0x3f];
    }

  accept[i++] = '=';
  accept[i]   = '\0';
}
