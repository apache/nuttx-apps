/****************************************************************************
 * apps/testing/net/webclient/host/fuzz_parser.c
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

/* Any bytes for the parser of the answer.  The first byte gives the flags,
 * and the second one the pieces.  The events must be in their order and
 * have correct strings, the body is never longer than Content-Length, and
 * the pieces do not matter.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>
#include <nuttx/compiler.h>

#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "fake.h"
#include "webclient_internal.h"

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct result_s
{
  uint64_t hash;               /* Of all lines */
  uint64_t body;               /* Of all bytes of the body */
  uintmax_t nbody;
  uintmax_t length;            /* The value of Content-Length */
  size_t used;
  unsigned int status;
  int error;
  int eof;
  enum webclient_event_e last;
  bool has_length;
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: mix
 ****************************************************************************/

static uint64_t mix(uint64_t hash, FAR const void *data, size_t len)
{
  FAR const uint8_t *bytes = data;

  while (len-- > 0)
    {
      hash = (hash ^ *bytes++) * 1099511628211ull;
    }

  return hash;
}

/****************************************************************************
 * Name: check_line
 *
 * Description:
 *   A header line and its parts
 *
 ****************************************************************************/

static void check_line(FAR const struct webclient_event_s *ev)
{
  FAKE_CHECK(strlen(ev->data) == ev->len);
  FAKE_CHECK(ev->len < CONFIG_WEBCLIENT_MAXHTTPLINE);
  FAKE_CHECK(!ev->truncated || ev->len == CONFIG_WEBCLIENT_MAXHTTPLINE - 1);
  FAKE_CHECK(strcspn(ev->data, "\r\n") == ev->len);
  FAKE_CHECK(strcspn(ev->data, ":") == ev->namelen);
  FAKE_CHECK(ev->value > ev->data + ev->namelen);
  FAKE_CHECK(ev->value + ev->valuelen <= ev->data + ev->len);
}

/****************************************************************************
 * Name: feed
 *
 * Description:
 *   Give a piece of the answer to the parser, and check each event.
 *
 ****************************************************************************/

static void feed(FAR struct webclient_parser_s *p, FAR struct result_s *r,
                 FAR const uint8_t *data, size_t len)
{
  struct webclient_event_s ev;
  FAR char *copy;
  size_t offset = 0;
  size_t used;
  size_t calls = 0;

  if (r->error != 0 || r->last == WEBCLIENT_EVENT_END)
    {
      return;
    }

  /* A copy of the exact size, so that a sanitizer sees each byte that is
   * too much
   */

  copy = malloc(len);
  FAKE_CHECK(copy != NULL || len == 0);
  if (len > 0)
    {
      memcpy(copy, data, len);
    }

  do
    {
      FAKE_CHECK(calls++ <= 2 * len + 4);
      r->error = webclient_parser_next(p, copy + offset, len - offset, &used,
                                       &ev);
      FAKE_CHECK(used <= len - offset);
      offset  += used;
      r->used += used;
      FAKE_CHECK(r->error <= 0);

      switch (ev.type)
        {
          case WEBCLIENT_EVENT_NONE:
            FAKE_CHECK(r->error != 0 || offset == len);
            break;

          case WEBCLIENT_EVENT_STATUS:
            FAKE_CHECK(r->last == WEBCLIENT_EVENT_NONE);
            FAKE_CHECK(ev.status == 101 ||
                       (ev.status >= 200 && ev.status <= 999));
            FAKE_CHECK(strlen(ev.data) == ev.len);
            FAKE_CHECK(ev.value >= ev.data + 12);
            FAKE_CHECK(ev.value + ev.valuelen == ev.data + ev.len);
            r->status = ev.status;
            r->hash   = mix(r->hash, ev.data, ev.len + 1);
            break;

          case WEBCLIENT_EVENT_HEADER:
            FAKE_CHECK(r->last == WEBCLIENT_EVENT_STATUS ||
                       r->last == WEBCLIENT_EVENT_HEADER);
            check_line(&ev);
            r->hash = mix(r->hash, ev.data, ev.len + 1);
            r->hash = mix(r->hash, ev.value, ev.valuelen);
            r->hash = mix(r->hash, &ev.truncated, 1);
            if (webclient_header_is(ev.data, "Content-Length"))
              {
                r->has_length = true;
                r->length     = strtoumax(ev.value, NULL, 10);
              }
            break;

          case WEBCLIENT_EVENT_HEADERS_END:
            FAKE_CHECK(r->last == WEBCLIENT_EVENT_STATUS ||
                       r->last == WEBCLIENT_EVENT_HEADER);
            break;

          case WEBCLIENT_EVENT_BODY:
            FAKE_CHECK(r->last == WEBCLIENT_EVENT_HEADERS_END ||
                       r->last == WEBCLIENT_EVENT_BODY);
            FAKE_CHECK(ev.len > 0 && ev.len <= used);
            FAKE_CHECK(ev.data == copy + offset - ev.len);
            r->nbody += ev.len;
            r->body   = mix(r->body, ev.data, ev.len);
            FAKE_CHECK(!r->has_length || r->nbody <= r->length);
            break;

          default:
            FAKE_CHECK(ev.type == WEBCLIENT_EVENT_END);
            FAKE_CHECK(r->last == WEBCLIENT_EVENT_HEADERS_END ||
                       r->last == WEBCLIENT_EVENT_BODY);
            FAKE_CHECK(!r->has_length || r->nbody == 0 ||
                       r->nbody == r->length);
            break;
        }

      if (ev.type != WEBCLIENT_EVENT_NONE)
        {
          r->last = ev.type;
        }
    }
  while (ev.type != WEBCLIENT_EVENT_NONE && ev.type != WEBCLIENT_EVENT_END);

  if (r->error != 0)
    {
      /* An error stays, and uses nothing more */

      FAKE_CHECK(webclient_parser_next(p, copy, len, &used, &ev) ==
                 r->error);
      FAKE_CHECK(used == 0 && ev.type == WEBCLIENT_EVENT_NONE);
    }

  free(copy);
}

/****************************************************************************
 * Name: run
 *
 * Description:
 *   Parse an answer in pieces: 0 for only one, 1 for single bytes, else
 *   random ones.
 *
 ****************************************************************************/

static void run(FAR struct webclient_parser_s *p, FAR struct result_s *r,
                unsigned int flags, FAR const uint8_t *data, size_t size,
                uint32_t seed)
{
  size_t offset = 0;
  size_t len;

  memset(r, 0, sizeof(*r));
  webclient_parser_init(p, flags);
  feed(p, r, data, 0);
  while (offset < size)
    {
      len = size;
      if (seed != 0)
        {
          len = 1;
        }

      if (seed > 1)
        {
          seed = seed * 1103515245 + 12345;
          len  = (seed >> 16) % 23 + 1;
          seed |= 2;
        }

      if (len > size - offset)
        {
          len = size - offset;
        }

      feed(p, r, data + offset, len);
      offset += len;
    }

  r->eof = webclient_parser_eof(p);
  FAKE_CHECK(r->error == 0 || r->eof == r->error);
  FAKE_CHECK(r->last != WEBCLIENT_EVENT_END || r->eof == 0);
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: fuzz_one
 ****************************************************************************/

int fuzz_one(FAR const uint8_t *data, size_t size)
{
  static struct webclient_parser_s one;
  static struct webclient_parser_s other;
  static struct result_s want;
  static struct result_s have;
  unsigned int flags;
  uint32_t seed;

  if (size < 2)
    {
      return 0;
    }

  flags = data[0] & 3;
  run(&one, &want, flags, data + 2, size - 2, 0);
  for (seed = 1; seed < 3; seed++)
    {
      run(&other, &have, flags, data + 2, size - 2,
          seed == 1 ? 1 : data[1] + 2);
      FAKE_CHECK(memcmp(&have, &want, sizeof(have)) == 0);
      FAKE_CHECK(memcmp(&other, &one, sizeof(other)) == 0);
    }

  return 0;
}
