/****************************************************************************
 * apps/netutils/webclient_ng/webclient_parser.c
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

/* A parser for the answer of an HTTP/1.x server (RFC 9112).  It knows
 * nothing about connections and callbacks and allocates no memory: bytes go
 * in, events come out.  The bytes can come in pieces of any size, and this
 * does not change the events, except that a body comes in other pieces.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>
#include <nuttx/debug.h>

#include <errno.h>
#include <string.h>
#include <strings.h>

#include "webclient_internal.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

/* More flags of struct webclient_parser_s, after WEBCLIENT_PARSER_xxx */

#define PARSER_NOBODY  (1 << 2) /* This answer never has a body */
#define PARSER_LENGTH  (1 << 3) /* Content-Length is in 'left' */
#define PARSER_CHUNKED (1 << 4) /* Transfer-Encoding is chunked */

/****************************************************************************
 * Private Types
 ****************************************************************************/

enum parser_state_e
{
  /* These read lines */

  PARSER_STATUS,               /* The status line */
  PARSER_INTERIM,              /* The header of a 1xx answer */
  PARSER_HEADER,               /* The header */
  PARSER_FOLD,                 /* After a header line: does it go on? */
  PARSER_CHUNK_SIZE,           /* The line before the data of a chunk */
  PARSER_CHUNK_END,            /* The CR LF after the data of a chunk */
  PARSER_TRAILER,              /* The lines after the last chunk */

  /* These read the bytes of a body */

  PARSER_BODY_CHUNK,           /* 'left' bytes of a chunk */
  PARSER_BODY_LENGTH,          /* 'left' bytes */
  PARSER_BODY_CLOSE,           /* Until the connection ends */

  PARSER_DONE                  /* The answer is complete */
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: is_space
 *
 * Description:
 *   The white space of a header.  isspace() has more characters.
 *
 ****************************************************************************/

static bool is_space(char c)
{
  return c == ' ' || c == '\t';
}

/****************************************************************************
 * Name: line_reset
 ****************************************************************************/

static void line_reset(FAR struct webclient_parser_s *p)
{
  p->len       = 0;
  p->truncated = false;
}

/****************************************************************************
 * Name: line_empty
 ****************************************************************************/

static bool line_empty(FAR const struct webclient_parser_s *p)
{
  return p->len == 0 && !p->truncated;
}

/****************************************************************************
 * Name: line_put
 *
 * Description:
 *   Add a byte to the line.  Nothing else writes to the buffer, so this is
 *   the only place that has to check its size: what does not fit is lost,
 *   and the line is marked.
 *
 *   A line ends with CR LF, and has no NUL and no other CR (RFC 9112 2.2,
 *   RFC 9110 5.5).  Only a status line can also end with LF.
 *
 * Returned Value:
 *   1 at the end of the line, which is then a string; 0 before that; or a
 *   negated errno value.
 *
 ****************************************************************************/

static int line_put(FAR struct webclient_parser_s *p, char c)
{
#if CONFIG_WEBCLIENT_MAXHEADERS > 0
  if (p->nheader >= CONFIG_WEBCLIENT_MAXHEADERS)
    {
      nerr("ERROR: more header than CONFIG_WEBCLIENT_MAXHEADERS\n");
      return -E2BIG;
    }

  p->nheader++;
#endif

  if (c == '\n')
    {
      if (!p->cr && p->state != PARSER_STATUS)
        {
          return -EPROTO;
        }

      p->cr = false;
      p->line[p->len] = '\0';
      return 1;
    }

  if (c == '\0' || p->cr)
    {
      return -EPROTO;
    }

  /* The CR is not stored, but it needs a place: the longest complete line
   * has CONFIG_WEBCLIENT_MAXHTTPLINE - 2 characters.
   */

  p->cr = c == '\r';
  if (p->len >= sizeof(p->line) - 1)
    {
      p->truncated = true;
    }
  else if (!p->cr)
    {
      p->line[p->len++] = c;
    }

  return 0;
}

/****************************************************************************
 * Name: parse_number
 *
 * Description:
 *   Read digits, and nothing else: no space, no sign and no 0x.
 *
 * Input Parameters:
 *   text   - The text.  It is moved behind the last digit.
 *   base   - 10 or 16
 *   number - The location for the number
 *
 * Returned Value:
 *   Zero (OK), -EINVAL without a digit, -ERANGE if the number is too large.
 *
 ****************************************************************************/

static int parse_number(FAR const char **text, unsigned int base,
                        FAR uintmax_t *number)
{
  const uintmax_t max = base == 16 ? UINTMAX_MAX / 16 : UINTMAX_MAX / 10;
  FAR const char *s = *text;
  uintmax_t value = 0;

  for (; ; s++)
    {
      char lower = *s | 0x20;
      unsigned int digit;

      if (*s >= '0' && *s <= '9')
        {
          digit = *s - '0';
        }
      else if (base == 16 && lower >= 'a' && lower <= 'f')
        {
          digit = lower - 'a' + 10;
        }
      else
        {
          break;
        }

      if (value > max)
        {
          return -ERANGE;
        }

      /* The product fits.  The sum is smaller than 'digit' if it does not. */

      value = value * base + digit;
      if (value < digit)
        {
          return -ERANGE;
        }
    }

  if (s == *text)
    {
      return -EINVAL;
    }

  *text   = s;
  *number = value;
  return 0;
}

/****************************************************************************
 * Name: parse_status
 *
 * Description:
 *   A status line: "HTTP/1.1 200 OK".  The space and the reason after the
 *   number can be missing.
 *
 ****************************************************************************/

static int parse_status(FAR struct webclient_parser_s *p,
                        FAR struct webclient_event_s *ev)
{
  FAR char *line = p->line;
  unsigned int status = 0;
  int i;

  if (p->truncated)
    {
      nerr("ERROR: CONFIG_WEBCLIENT_MAXHTTPLINE is too small\n");
      return -E2BIG;
    }

  if (strncmp(line, "HTTP/1.", 7) != 0 ||
      (line[7] != '0' && line[7] != '1'))
    {
      return -ECONNABORTED;
    }

  if (line[8] != ' ')
    {
      return -EINVAL;
    }

  for (i = 9; i < 12; i++)
    {
      if (line[i] < '0' || line[i] > '9')
        {
          return -EINVAL;
        }

      status = status * 10 + (line[i] - '0');
    }

  if (status < 100 || (line[12] != ' ' && line[12] != '\0'))
    {
      return -EINVAL;
    }

  /* The final answer comes after the ones with 1xx (RFC 9110 15.2).  101 is
   * final for HTTP: another protocol follows.
   */

  if (status < 200 && status != 101)
    {
      p->state = PARSER_INTERIM;
      return 0;
    }

  /* Without a body, whatever the header says (RFC 9112 6.3) */

  if ((p->flags & WEBCLIENT_PARSER_HEAD) != 0 ||
      ((p->flags & WEBCLIENT_PARSER_CONNECT) != 0 && status / 100 == 2) ||
      status == 101 || status == 204 || status == 304)
    {
      p->flags |= PARSER_NOBODY;
    }

  p->state     = PARSER_HEADER;
  ev->type     = WEBCLIENT_EVENT_STATUS;
  ev->status   = status;
  ev->data     = line;
  ev->len      = p->len;
  ev->value    = line + (line[12] == ' ' ? 13 : 12);
  ev->valuelen = strlen(ev->value);
  return 0;
}

/****************************************************************************
 * Name: parse_framing
 *
 * Description:
 *   Use the header lines that tell how long the body is.  If they are not
 *   clear, nobody can know where the answer ends (RFC 9112 6.3).
 *
 ****************************************************************************/

static int parse_framing(FAR struct webclient_parser_s *p,
                         FAR const struct webclient_event_s *ev)
{
  bool length = webclient_header_is(ev->data, "Content-Length");
  FAR const char *text = ev->value;
  uintmax_t number;
  int ret;

  if (!length && !webclient_header_is(ev->data, "Transfer-Encoding"))
    {
      return 0;
    }

  if (ev->truncated)
    {
      nerr("ERROR: CONFIG_WEBCLIENT_MAXHTTPLINE is too small\n");
      return -E2BIG;
    }

  if (!length)
    {
      if ((p->flags & (PARSER_LENGTH | PARSER_CHUNKED)) != 0 ||
          ev->valuelen != 7 || strncasecmp(text, "chunked", 7) != 0)
        {
          return -EPROTO;
        }

      p->flags |= PARSER_CHUNKED;
      return 0;
    }

  ret = parse_number(&text, 10, &number);
  if (ret < 0)
    {
      return ret;
    }

  if (text != ev->value + ev->valuelen)
    {
      return -EINVAL;
    }

  if ((p->flags & PARSER_CHUNKED) != 0 ||
      ((p->flags & PARSER_LENGTH) != 0 && number != p->left))
    {
      return -EPROTO;
    }

  p->flags |= PARSER_LENGTH;
  p->left   = number;
  return 0;
}

/****************************************************************************
 * Name: parse_header
 *
 * Description:
 *   A complete header line: "Name: value"
 *
 ****************************************************************************/

static int parse_header(FAR struct webclient_parser_s *p,
                        FAR struct webclient_event_s *ev)
{
  FAR char *colon = strchr(p->line, ':');
  FAR const char *end = p->line + p->len;

  if (colon == NULL)
    {
      return p->truncated ? -E2BIG : -EPROTO;
    }

  /* "Content-Length : 5": others can use this line, or not (RFC 9112 5.1) */

  if (colon > p->line && is_space(*(colon - 1)))
    {
      return -EPROTO;
    }

  ev->type      = WEBCLIENT_EVENT_HEADER;
  ev->data      = p->line;
  ev->len       = p->len;
  ev->namelen   = colon - p->line;
  ev->truncated = p->truncated;

  for (colon++; is_space(*colon); colon++)
    {
    }

  while (end > colon && is_space(*(end - 1)))
    {
      end--;
    }

  ev->value    = colon;
  ev->valuelen = end - colon;

  p->state = PARSER_HEADER;
  line_reset(p);
  return (p->flags & PARSER_NOBODY) != 0 ? 0 : parse_framing(p, ev);
}

/****************************************************************************
 * Name: end_header
 *
 * Description:
 *   The empty line after the header.  Now it is known what follows.
 *
 ****************************************************************************/

static void end_header(FAR struct webclient_parser_s *p,
                       FAR struct webclient_event_s *ev)
{
  if ((p->flags & PARSER_NOBODY) != 0)
    {
      p->state = PARSER_DONE;
    }
  else if ((p->flags & PARSER_CHUNKED) != 0)
    {
      p->state = PARSER_CHUNK_SIZE;
    }
  else if ((p->flags & PARSER_LENGTH) != 0)
    {
      p->state = p->left > 0 ? PARSER_BODY_LENGTH : PARSER_DONE;
    }
  else
    {
      p->state = PARSER_BODY_CLOSE;
    }

#if CONFIG_WEBCLIENT_MAXHEADERS > 0
  p->nheader = 0;
#endif
  ev->type   = WEBCLIENT_EVENT_HEADERS_END;
}

/****************************************************************************
 * Name: parse_chunk_size
 *
 * Description:
 *   The line before the data of a chunk: "1A" or "1A;extension".  Nobody
 *   needs the extension, so it can be too long for the buffer.
 *
 ****************************************************************************/

static int parse_chunk_size(FAR struct webclient_parser_s *p)
{
  FAR const char *text = p->line;
  int ret;

  if (line_empty(p))
    {
      return -EPROTO;
    }

  ret = parse_number(&text, 16, &p->left);
  if (ret < 0)
    {
      return ret;
    }

  while (is_space(*text))
    {
      text++;
    }

  if (*text == '\0' && p->truncated)
    {
      return -E2BIG;
    }

  if (*text != '\0' && *text != ';')
    {
      return -EINVAL;
    }

  p->state = p->left > 0 ? PARSER_BODY_CHUNK : PARSER_TRAILER;
  return 0;
}

/****************************************************************************
 * Name: parse_byte
 *
 * Description:
 *   One byte of a line, in the states that read lines
 *
 ****************************************************************************/

static int parse_byte(FAR struct webclient_parser_s *p, char c,
                      FAR struct webclient_event_s *ev)
{
  int ret;

  if (p->state == PARSER_FOLD)
    {
      /* The line before goes on (RFC 9112 5.2) */

      p->state = PARSER_HEADER;
      c = ' ';
    }
  else if (p->state == PARSER_HEADER && is_space(c) && line_empty(p))
    {
      /* There is no line before (RFC 9112 2.2) */

      return -EPROTO;
    }

  ret = line_put(p, c);
  if (ret < 0)
    {
      return ret;
    }

  if (ret == 0)
    {
      /* After a chunk an error is known before the end of the line */

      return p->state == PARSER_CHUNK_END && !line_empty(p) ? -EPROTO : 0;
    }

  ret = 0;
  switch (p->state)
    {
      case PARSER_STATUS:
        ret = parse_status(p, ev);
        break;

      case PARSER_INTERIM:
        if (line_empty(p))
          {
            p->state = PARSER_STATUS;
          }
        break;

      case PARSER_HEADER:
        if (!line_empty(p))
          {
            /* The next byte tells if the line goes on, so keep it */

            p->state = PARSER_FOLD;
            return 0;
          }

        end_header(p, ev);
        break;

      case PARSER_CHUNK_SIZE:
        ret = parse_chunk_size(p);
        break;

      case PARSER_CHUNK_END:
        p->state = PARSER_CHUNK_SIZE;
        break;

      default: /* PARSER_TRAILER */
        if (line_empty(p))
          {
            p->state = PARSER_DONE;
          }
        break;
    }

  line_reset(p);
  return ret;
}

/****************************************************************************
 * Name: parse_body
 *
 * Description:
 *   Give the bytes of the body, and leave what comes after them.
 *
 * Returned Value:
 *   The number of bytes
 *
 ****************************************************************************/

static size_t parse_body(FAR struct webclient_parser_s *p,
                         FAR const char *data, size_t len,
                         FAR struct webclient_event_s *ev)
{
  ev->chunked = p->state == PARSER_BODY_CHUNK;
  if (p->state != PARSER_BODY_CLOSE)
    {
      if (len > p->left)
        {
          len = p->left;
        }

      p->left -= len;
      if (p->left == 0)
        {
          p->state = p->state == PARSER_BODY_CHUNK ? PARSER_CHUNK_END :
                                                     PARSER_DONE;
#if CONFIG_WEBCLIENT_MAXHEADERS > 0
          p->nheader = 0;
#endif
        }
    }

  ev->type    = WEBCLIENT_EVENT_BODY;
  ev->data    = data;
  ev->len     = len;
  return len;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: webclient_parser_init
 *
 * Description:
 *   Prepare the parser for the answer of one request.  This is necessary
 *   for each new connection.
 *
 * Input Parameters:
 *   p     - The parser
 *   flags - Zero or more of WEBCLIENT_PARSER_xxx
 *
 ****************************************************************************/

void webclient_parser_init(FAR struct webclient_parser_s *p,
                           unsigned int flags)
{
  memset(p, 0, sizeof(*p));
  p->flags = flags & (WEBCLIENT_PARSER_HEAD | WEBCLIENT_PARSER_CONNECT);
}

/****************************************************************************
 * Name: webclient_parser_next
 *
 * Description:
 *   Find the next event.  The order is: STATUS, HEADER for each line,
 *   HEADERS_END, BODY for each part, END.  The answers with 1xx before the
 *   final one give no events, and the lines after the last chunk too.
 *
 *   The caller removes the first 'used' bytes from its data, and calls again
 *   with the others until the event is NONE.  Then it needs more data from
 *   the server.  After END the bytes that are left do not belong to the
 *   answer.  END needs no data: it also comes if 'len' is zero.
 *
 * Input Parameters:
 *   p    - The parser
 *   data - The bytes from the server
 *   len  - The number of bytes, can be zero
 *   used - The location for the number of bytes that were used
 *   ev   - The location for the event
 *
 * Returned Value:
 *   Zero (OK), or a negated errno value.  An error stays: each later call
 *   returns it too.
 *
 *   -E2BIG        A line that is needed is longer than
 *                 CONFIG_WEBCLIENT_MAXHTTPLINE, or the header is longer than
 *                 CONFIG_WEBCLIENT_MAXHEADERS
 *   -ECONNABORTED This is not HTTP/1.0 or HTTP/1.1
 *   -EINVAL       Something that is not a number, in place of one
 *   -EPROTO       A broken answer, or one with an unclear length
 *   -ERANGE       A number is too large
 *
 ****************************************************************************/

int webclient_parser_next(FAR struct webclient_parser_s *p,
                          FAR const char *data, size_t len,
                          FAR size_t *used,
                          FAR struct webclient_event_s *ev)
{
  size_t n = 0;

  memset(ev, 0, sizeof(*ev));
  while (p->error == 0 && ev->type == WEBCLIENT_EVENT_NONE)
    {
      if (p->state == PARSER_DONE)
        {
          ev->type = WEBCLIENT_EVENT_END;
        }
      else if (n == len)
        {
          break;
        }
      else if (p->state >= PARSER_BODY_CHUNK)
        {
          n += parse_body(p, data + n, len - n, ev);
        }
      else if (p->state == PARSER_FOLD && !is_space(data[n]))
        {
          p->error = parse_header(p, ev);
        }
      else
        {
          p->error = parse_byte(p, data[n++], ev);
        }
    }

  if (p->error != 0)
    {
      ev->type = WEBCLIENT_EVENT_NONE;
    }

  *used = n;
  return p->error;
}

/****************************************************************************
 * Name: webclient_parser_eof
 *
 * Description:
 *   The server closed the connection.  Is the answer complete?
 *
 * Input Parameters:
 *   p - The parser
 *
 * Returned Value:
 *   Zero (OK) if it is, -EPROTO if the body is shorter than Content-Length,
 *   -ECONNABORTED if the header or the chunks have no end, or the error that
 *   webclient_parser_next() returned before.
 *
 ****************************************************************************/

int webclient_parser_eof(FAR const struct webclient_parser_s *p)
{
  if (p->error != 0)
    {
      return p->error;
    }

  switch (p->state)
    {
      case PARSER_DONE:
      case PARSER_BODY_CLOSE:
        return 0;

      case PARSER_BODY_LENGTH:
        return -EPROTO;

      default:
        return -ECONNABORTED;
    }
}

/****************************************************************************
 * Name: webclient_header_is
 *
 * Description:
 *   Compare the name of a header line.
 *
 * Input Parameters:
 *   line - The line, a string: "Name: value"
 *   name - The name, without the colon
 *
 * Returned Value:
 *   True if it is this header
 *
 ****************************************************************************/

bool webclient_header_is(FAR const char *line, FAR const char *name)
{
  size_t len = strlen(name);

  return strncasecmp(line, name, len) == 0 && line[len] == ':';
}
