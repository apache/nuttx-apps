/****************************************************************************
 * apps/testing/net/webclient/cbmc/parser_proof.c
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

#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdlib.h>

/* The file itself, so that its private functions and types are here */

#include "../../../../netutils/webclient_ng/webclient_parser.c"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define LINE_SIZE CONFIG_WEBCLIENT_MAXHTTPLINE
#define FLAGS_ALL (WEBCLIENT_PARSER_HEAD | WEBCLIENT_PARSER_CONNECT | \
                   PARSER_NOBODY | PARSER_LENGTH | PARSER_CHUNKED)

/* run.sh can also define these:
 *
 * PROOF_STATE  The state of the parser before the call, else any
 * PROOF_LEN    The number of bytes of the call, else any up to MAX_LEN
 * PROOF_FIRST  The first byte of the call for proof_split(), else any
 * PROOF_BASE   The base of the numbers for proof_number()
 */

#ifndef PROOF_BASE
#  define PROOF_BASE 10
#endif

#define MAX_LEN ((size_t)1 << 48)

/****************************************************************************
 * Private Types
 ****************************************************************************/

/* What the caller of the parser has seen until now */

struct seen_s
{
  uintmax_t length;            /* The value of Content-Length */
  uintmax_t body;              /* The bytes of all BODY events.  Without
                                * Content-Length: 0 for none, or 1.
                                */
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

static struct seen_s g_seen;

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: valid_state
 *
 * Description:
 *   The invariant: what is true for a parser between two calls, if there was
 *   no error.  proof_init() and proof_step() show that this is so.
 *
 ****************************************************************************/

static bool valid_state(FAR const struct webclient_parser_s *p)
{
  bool length  = (p->flags & PARSER_LENGTH) != 0;
  bool chunked = (p->flags & PARSER_CHUNKED) != 0;
  bool nobody  = (p->flags & PARSER_NOBODY) != 0;
  size_t i;

  /* The members */

  if (p->error != 0 || p->state > PARSER_DONE ||
      (p->flags & ~FLAGS_ALL) != 0 || p->len > LINE_SIZE - 1 ||
      (p->truncated && p->len != LINE_SIZE - 1))
    {
      return false;
    }

#if CONFIG_WEBCLIENT_MAXHEADERS > 0
  if (p->nheader > CONFIG_WEBCLIENT_MAXHEADERS)
    {
      return false;
    }
#endif

  /* The end of the body is clear */

  if (length + chunked + nobody > 1 ||
      ((length || chunked || nobody) && p->state < PARSER_HEADER))
    {
      return false;
    }

  /* No NUL in the line.  After a header line it is a string that is not
   * empty.
   */

  for (i = 0; i < p->len; i++)
    {
      if (p->line[i] == '\0')
        {
          return false;
        }
    }

  switch (p->state)
    {
      case PARSER_FOLD:
        if (p->cr || p->len == 0 || p->line[p->len] != '\0')
          {
            return false;
          }

        break;

      case PARSER_CHUNK_SIZE:
      case PARSER_TRAILER:
        if (!chunked)
          {
            return false;
          }

        break;

      case PARSER_CHUNK_END:
        if (!chunked || !line_empty(p))
          {
            return false;
          }

        break;

      case PARSER_BODY_CHUNK:
        if (!chunked || p->left == 0 || p->cr || !line_empty(p))
          {
            return false;
          }

        break;

      case PARSER_BODY_LENGTH:
        if (!length || p->left == 0 || p->cr || !line_empty(p))
          {
            return false;
          }

        break;

      case PARSER_BODY_CLOSE:
        if (length || chunked || nobody || p->cr || !line_empty(p))
          {
            return false;
          }

        break;

      default:
        break;
    }

  /* The body and Content-Length */

  if (p->state <= PARSER_FOLD && g_seen.body != 0)
    {
      return false;
    }

  if (length)
    {
      return g_seen.body <= g_seen.length &&
             p->left == g_seen.length - g_seen.body &&
             (p->state != PARSER_DONE || p->left == 0);
    }

  return !nobody || g_seen.body == 0;
}

/****************************************************************************
 * Name: valid_event
 *
 * Description:
 *   What is true for each event, if data[0] to data[used - 1] were used.
 *   The strings are inside of the line of the parser, and the bytes of a
 *   body are inside of the data of the caller.
 *
 ****************************************************************************/

static bool valid_event(FAR const struct webclient_parser_s *p,
                        FAR const struct webclient_event_s *ev,
                        FAR const char *data, size_t used)
{
  size_t begin = 0;

  switch (ev->type)
    {
      case WEBCLIENT_EVENT_STATUS:
        if (!SAME_OBJECT(ev->value, p) || ev->value < p->line)
          {
            return false;
          }

        begin = ev->value - p->line;
        return ev->status >= 100 && ev->status <= 999 &&
               p->state == PARSER_HEADER && line_empty(p) &&
               ev->data == p->line && ev->len < LINE_SIZE &&
               p->line[ev->len] == '\0' &&
               begin <= ev->len && ev->valuelen == ev->len - begin;

      case WEBCLIENT_EVENT_HEADER:
        if (!SAME_OBJECT(ev->value, p) || ev->value < p->line)
          {
            return false;
          }

        begin = ev->value - p->line;
        return p->state == PARSER_HEADER && line_empty(p) &&
               ev->data == p->line && ev->len < LINE_SIZE &&
               p->line[ev->len] == '\0' &&
               ev->namelen < begin && p->line[ev->namelen] == ':' &&
               begin <= ev->len && ev->valuelen <= ev->len - begin &&
               (!ev->truncated || ev->len == LINE_SIZE - 1);

      case WEBCLIENT_EVENT_HEADERS_END:
        return used > 0 && p->state >= PARSER_CHUNK_SIZE;

      case WEBCLIENT_EVENT_BODY:
        return ev->len > 0 && ev->len <= used &&
               ev->data == data + (used - ev->len);

      default:
        return ev->type == WEBCLIENT_EVENT_END && p->state == PARSER_DONE;
    }
}

/****************************************************************************
 * Name: any_parser
 *
 * Description:
 *   Any valid state.  The members of 'p' have no value yet, so CBMC takes
 *   all.  run.sh gives the one of 'state'.
 *
 ****************************************************************************/

static void any_parser(FAR struct webclient_parser_s *p)
{
  struct seen_s seen;
  int cr;
  int truncated;

#ifdef PROOF_STATE
  p->state     = PROOF_STATE;
#endif
  p->cr        = cr != 0;
  p->truncated = truncated != 0;
  g_seen       = seen;
  ASSUME(valid_state(p));
}

/****************************************************************************
 * Name: any_len
 ****************************************************************************/

static size_t any_len(void)
{
  size_t len;

#ifdef PROOF_LEN
  len = PROOF_LEN;
#endif
  ASSUME(len <= MAX_LEN);
  return len;
}

/****************************************************************************
 * Name: any_data
 *
 * Description:
 *   A buffer with exactly 'len' bytes, so that one more is an error
 *
 ****************************************************************************/

static FAR char *any_data(size_t len)
{
  FAR char *data = malloc(len);

  ASSUME(data != NULL);
  return data;
}

/****************************************************************************
 * Name: call_next
 *
 * Description:
 *   One call of webclient_parser_next().  Check all that it promises.
 *
 ****************************************************************************/

static void call_next(FAR struct webclient_parser_s *p,
                      FAR const char *data, size_t len)
{
  struct webclient_event_s ev;
  bool length = (p->flags & PARSER_LENGTH) != 0;
  uint8_t state = p->state;
  size_t used;
  int ret;

  ret = webclient_parser_next(p, data, len, &used, &ev);

  assert(ret == p->error && ret <= 0);
  assert(used <= len);

  if (ret != 0)
    {
      assert(ev.type == WEBCLIENT_EVENT_NONE);
      return;
    }

  if (ev.type == WEBCLIENT_EVENT_NONE)
    {
      assert(used == len);
    }
  else
    {
      assert(valid_event(p, &ev, data, used));

      /* The caller cannot repeat this without an end: only the end itself
       * and a header line can use no byte, and not two lines in a row.
       */

      assert(used > 0 || ev.type == WEBCLIENT_EVENT_END ||
             (ev.type == WEBCLIENT_EVENT_HEADER && state == PARSER_FOLD));
    }

  if (ev.type == WEBCLIENT_EVENT_BODY)
    {
      if (length)
        {
          /* The bytes of the body are never more than Content-Length */

          assert(ev.len <= g_seen.length - g_seen.body);
          g_seen.body += ev.len;
        }
      else
        {
          g_seen.body = 1;
        }
    }

  if (!length && (p->flags & PARSER_LENGTH) != 0)
    {
      assert(ev.type == WEBCLIENT_EVENT_HEADER);
      g_seen.length = p->left;
    }

  assert(valid_state(p));
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: proof_init
 *
 * Description:
 *   The new parser is valid, with any flags.
 *
 ****************************************************************************/

void proof_init(void)
{
  struct webclient_parser_s p;
  unsigned int flags;

  g_seen.body = 0;
  webclient_parser_init(&p, flags);
  assert(valid_state(&p));
}

/****************************************************************************
 * Name: proof_step
 *
 * Description:
 *   From any valid state, with any bytes: the call ends, all that it
 *   promises is true, and the state after it is valid again.
 *
 ****************************************************************************/

void proof_step(void)
{
  struct webclient_parser_s p;
  size_t len = any_len();

  any_parser(&p);
  call_next(&p, any_data(len), len);
}

/****************************************************************************
 * Name: proof_error
 *
 * Description:
 *   After an error each call returns the same error, uses nothing and gives
 *   no event.
 *
 ****************************************************************************/

void proof_error(void)
{
  struct webclient_parser_s p;
  struct webclient_event_s ev;
  size_t used;
  size_t len = any_len();
  int error = p.error;

  ASSUME(error != 0);

  assert(webclient_parser_next(&p, any_data(len), len, &used, &ev) == error);
  assert(used == 0 && ev.type == WEBCLIENT_EVENT_NONE && p.error == error);
  assert(webclient_parser_eof(&p) == error);
}

/****************************************************************************
 * Name: proof_eof
 *
 * Description:
 *   The end of the connection is only a success if the answer is complete.
 *   With Content-Length the body has exactly this size then.
 *
 ****************************************************************************/

void proof_eof(void)
{
  struct webclient_parser_s p;
  int ret;

  any_parser(&p);
  ret = webclient_parser_eof(&p);
  assert(ret <= 0);
  if (ret == 0)
    {
      assert(p.state == PARSER_DONE || p.state == PARSER_BODY_CLOSE);
      assert((p.flags & PARSER_LENGTH) == 0 || g_seen.body == g_seen.length);
    }
}

/****************************************************************************
 * Name: proof_fold
 *
 * Description:
 *   After a header line, if the first byte does not continue it: the call
 *   ends with the event of this line, or with an error, and uses no byte.
 *   So it does not matter how many bytes there are.  proof_split() has the
 *   other bytes.
 *
 ****************************************************************************/

void proof_fold(void)
{
  struct webclient_parser_s p;
  struct webclient_event_s ev;
  FAR char *data = any_data(2);
  size_t used;
  int ret;

  any_parser(&p);
  ASSUME(!is_space(data[0]));
  ret = webclient_parser_next(&p, data, 2, &used, &ev);
  assert(used == 0 && (ret != 0 || ev.type == WEBCLIENT_EVENT_HEADER));
}

/****************************************************************************
 * Name: proof_split
 *
 * Description:
 *   From any valid state: a call with two bytes does the same as two calls
 *   with one byte.  So the pieces in which the data comes do not matter.
 *   Only the bytes of a body come in other pieces, proof_step() has them.
 *
 ****************************************************************************/

void proof_split(void)
{
  struct webclient_parser_s p;
  struct webclient_parser_s q;
  struct webclient_event_s ev;
  struct webclient_event_s first;
  char data[2];
  size_t used;
  size_t n;
  size_t i;
  int ret;
  int one;

#ifdef PROOF_FIRST
  data[0] = PROOF_FIRST;
#endif

  any_parser(&p);
  q = p;

  ret = webclient_parser_next(&p, data, 2, &used, &ev);
  one = webclient_parser_next(&q, data, 1, &n, &first);
  if (one == 0 && first.type == WEBCLIENT_EVENT_NONE)
    {
      assert(n == 1);
      one = webclient_parser_next(&q, data + 1, 1, &n, &first);
      n++;
    }

  assert(ret == one && used == n);
  assert(ev.type == first.type && ev.status == first.status);
  assert(ev.len == first.len && ev.namelen == first.namelen);
  assert(ev.valuelen == first.valuelen && ev.truncated == first.truncated);
  assert(p.left == q.left && p.len == q.len && p.state == q.state);
  assert(p.flags == q.flags && p.cr == q.cr && p.truncated == q.truncated);
  assert(p.error == q.error);

  /* The strings are at the same place in each parser, and the bytes of a
   * body, after the size of a chunk, are the same ones.
   */

  assert(ev.chunked == first.chunked);
  assert(ev.type != WEBCLIENT_EVENT_BODY || ev.data == first.data);
  if (ev.type == WEBCLIENT_EVENT_STATUS || ev.type == WEBCLIENT_EVENT_HEADER)
    {
      assert(SAME_OBJECT(ev.data, &p) && SAME_OBJECT(first.data, &q));
      assert(ev.data - p.line == first.data - q.line);
      assert(SAME_OBJECT(ev.value, &p) && SAME_OBJECT(first.value, &q));
      assert(ev.value - p.line == first.value - q.line);
    }

#if CONFIG_WEBCLIENT_MAXHEADERS > 0
  assert(p.nheader == q.nheader);
#endif

  for (i = 0; i < LINE_SIZE; i++)
    {
      assert(p.line[i] == q.line[i]);
    }
}

/****************************************************************************
 * Name: proof_number
 *
 * Description:
 *   parse_number() gives the same as a calculation where the compiler checks
 *   each step for an overflow, for each string that fits in the line.
 *   run.sh gives PROOF_BASE, 10 or 16.
 *
 ****************************************************************************/

void proof_number(void)
{
  char line[LINE_SIZE];
  FAR const char *text = line;
  uintmax_t value = 0;
  uintmax_t number;
  bool overflow = false;
  int digit;
  int ret;
  int i;

  line[LINE_SIZE - 1] = '\0';
  ret = parse_number(&text, PROOF_BASE, &number);

  for (i = 0; !overflow; i++)
    {
      if (line[i] >= '0' && line[i] <= '9')
        {
          digit = line[i] - '0';
        }
      else if (PROOF_BASE == 16 && line[i] >= 'a' && line[i] <= 'f')
        {
          digit = line[i] - 'a' + 10;
        }
      else if (PROOF_BASE == 16 && line[i] >= 'A' && line[i] <= 'F')
        {
          digit = line[i] - 'A' + 10;
        }
      else
        {
          break;
        }

      overflow = __builtin_mul_overflow(value, PROOF_BASE, &value) ||
                 __builtin_add_overflow(value, digit, &value);
    }

  if (overflow)
    {
      assert(ret == -ERANGE);
    }
  else if (i == 0)
    {
      assert(ret == -EINVAL);
    }
  else
    {
      assert(ret == 0 && number == value && text == line + i);
    }
}
