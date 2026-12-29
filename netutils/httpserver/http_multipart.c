/****************************************************************************
 * apps/netutils/httpserver/http_multipart.c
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

#include <assert.h>
#include <stdbool.h>
#include <string.h>
#include <strings.h>

#include "netutils/http_multipart.h"
#include "netutils/webcommon.h"

/****************************************************************************
 * Private Types
 ****************************************************************************/

enum http_multipart_state_e
{
  MULTIPART_FIRST = 0,           /* The first line, with the boundary */
  MULTIPART_HEADERS,             /* The headers of a part */
  MULTIPART_DATA,                /* The data of a part */
  MULTIPART_BOUNDARY,            /* What is after a boundary */
  MULTIPART_END                  /* After the last boundary */
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: multipart_lines
 *
 * Description:
 *   Prepare to receive lines after the boundary in the buffer.
 *
 ****************************************************************************/

static void multipart_lines(FAR struct http_multipart_s *form)
{
  webcommon_line_init(&form->line, &form->buffer[form->boundarylen + 1],
                      form->size - form->boundarylen - 1);
}

/****************************************************************************
 * Name: multipart_disposition
 *
 * Description:
 *   Get the names from the value of a header, which is something like:
 *
 *     form-data; name="field"; filename="file.txt"
 *
 *   They stay in the same memory, as strings.
 *
 ****************************************************************************/

static bool multipart_disposition(FAR struct http_multipart_s *form,
                                  FAR char *p)
{
  FAR char *name;
  FAR char *value;
  FAR char *dest;
  char next;

  p += strcspn(p, ";");
  next = *p;
  while (next == ';')
    {
      p++;
      name = p + strspn(p, " \t");
      p    = name + strcspn(name, "=;");
      if (*p != '=')
        {
          return false;
        }

      *p++  = '\0';
      value = p;
      if (*p == '"')
        {
          /* Programs write a quote in a name as %22 or with a backslash */

          value++;
          dest = value;
          for (p++; *p != '"'; *dest++ = *p++)
            {
              if (*p == '\\' && (p[1] == '"' || p[1] == '\\'))
                {
                  p++;
                }

              if (*p == '\0')
                {
                  return false;
                }
            }

          *dest = '\0';
          p++;
          p    += strspn(p, " \t");
          next  = *p;
        }
      else
        {
          p    += strcspn(p, "; \t");
          dest  = p;
          p    += strspn(p, " \t");
          next  = *p;
          *dest = '\0';
        }

      if (strcasecmp(name, "name") == 0)
        {
          form->name = value;
        }
      else if (strcasecmp(name, "filename") == 0)
        {
          form->filename = value;
        }
    }

  return next == '\0' && form->name != NULL;
}

/****************************************************************************
 * Name: multipart_header
 *
 * Description:
 *   Use a header of a part, or the empty line after them.
 *
 ****************************************************************************/

static enum http_multipart_e
multipart_header(FAR struct http_multipart_s *form, bool truncated)
{
  FAR struct webcommon_line_s *line = &form->line;
  FAR char *value;
  size_t used;

  if (line->len == 0)
    {
      if (form->name == NULL)
        {
          return HTTP_MULTIPART_ERROR;
        }

      form->state = MULTIPART_DATA;
      form->match = 0;
      return HTTP_MULTIPART_PART;
    }

  value = webcommon_header(line->buffer, "content-disposition");
  if (value != NULL)
    {
      /* Keep this line, and receive the other ones after it */

      used = line->len + 1;
      if (truncated || form->name != NULL || line->size < used + 2 ||
          !multipart_disposition(form, value))
        {
          return HTTP_MULTIPART_ERROR;
        }

      webcommon_line_init(line, line->buffer + used, line->size - used);
    }

  return HTTP_MULTIPART_NONE;
}

/****************************************************************************
 * Name: multipart_data
 *
 * Description:
 *   Look for the next boundary, which can be cut anywhere.  A part of it at
 *   the end of the received data is not given to the caller until it is
 *   known what it is.  As it is equal to the start of the boundary, there is
 *   no need to keep it.
 *
 ****************************************************************************/

static enum http_multipart_e
multipart_data(FAR struct http_multipart_s *form, FAR const char **data,
               FAR const char *end)
{
  FAR const char *start = *data;
  FAR const char *src = start;
  size_t held = form->match;

  while (src < end && form->match < form->boundarylen)
    {
      if (*src == form->buffer[form->match])
        {
          form->match++;
          src++;
        }
      else if (held > 0)
        {
          /* The end of the last data was not a boundary.  Go back to the
           * start of this one.
           */

          form->data  = form->buffer;
          form->len   = held;
          form->match = 0;
          return HTTP_MULTIPART_DATA;
        }
      else if (form->match > 0)
        {
          /* The CR at the start of a boundary is not in the rest of it, so
           * there is no need to go back.
           */

          form->match = 0;
        }
      else
        {
          src = memchr(src, '\r', end - src);
          if (src == NULL)
            {
              src = end;
            }
        }
    }

  /* First give what is before the boundary */

  form->data = start;
  form->len  = held > 0 ? 0 : src - start - form->match;
  if (form->match == form->boundarylen)
    {
      if (form->len == 0)
        {
          form->state = MULTIPART_BOUNDARY;
          *data = src;
          multipart_lines(form);
          return HTTP_MULTIPART_PARTEND;
        }

      src -= form->match;
      form->match = 0;
    }

  *data = src;
  return form->len > 0 ? HTTP_MULTIPART_DATA : HTTP_MULTIPART_NONE;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: http_multipart_init
 ****************************************************************************/

void http_multipart_init(FAR struct http_multipart_s *form,
                         FAR char *buffer, uint16_t size)
{
  DEBUGASSERT(size > 2);

  memset(form, 0, sizeof(*form));
  form->buffer = buffer;
  form->size   = size;

  /* The boundary includes the end of the line before it, so that the end of
   * the data of a part is not in the data.
   */

  buffer[0] = '\r';
  buffer[1] = '\n';
  webcommon_line_init(&form->line, &buffer[2], size - 2);
}

/****************************************************************************
 * Name: http_multipart_read
 ****************************************************************************/

enum http_multipart_e
http_multipart_read(FAR struct http_multipart_s *form, FAR const char **data,
                    FAR const char *end)
{
  FAR struct webcommon_line_s *line = &form->line;
  enum http_multipart_e ret = HTTP_MULTIPART_NONE;
  enum webcommon_line_e type;

  if (form->state == MULTIPART_BOUNDARY)
    {
      /* The last part ended, and other lines take the place of its names */

      form->name     = NULL;
      form->filename = NULL;
    }

  while (*data < end && ret == HTTP_MULTIPART_NONE)
    {
      if (form->state == MULTIPART_DATA)
        {
          ret = multipart_data(form, data, end);
          continue;
        }

      if (form->state == MULTIPART_END)
        {
          /* What is after the last boundary has no meaning */

          *data = end;
          break;
        }

      type = webcommon_getline(line, data, end);
      if (form->state == MULTIPART_BOUNDARY && line->len >= 2 &&
          line->buffer[0] == '-' && line->buffer[1] == '-')
        {
          /* Some programs do not end this line */

          form->state = MULTIPART_END;
          ret = HTTP_MULTIPART_END;
        }
      else if (type == WEBCOMMON_LINE_NONE)
        {
          break;
        }
      else if (type == WEBCOMMON_LINE_LF)
        {
          ret = HTTP_MULTIPART_ERROR;
        }
      else if (form->state == MULTIPART_HEADERS)
        {
          ret = multipart_header(form, type == WEBCOMMON_LINE_TRUNC);
        }
      else
        {
          /* There can be spaces after a boundary */

          while (line->len > 0 && (line->buffer[line->len - 1] == ' ' ||
                                   line->buffer[line->len - 1] == '\t'))
            {
              line->buffer[--line->len] = '\0';
            }

          if (form->state == MULTIPART_FIRST)
            {
              form->boundarylen = line->len + 2;
              if (line->len < 3 || strncmp(line->buffer, "--", 2) != 0 ||
                  form->size < form->boundarylen + 4)
                {
                  type = WEBCOMMON_LINE_TRUNC;
                }
            }
          else if (line->len > 0)
            {
              type = WEBCOMMON_LINE_TRUNC;
            }

          if (type == WEBCOMMON_LINE_TRUNC)
            {
              ret = HTTP_MULTIPART_ERROR;
            }
          else
            {
              form->state = MULTIPART_HEADERS;
              multipart_lines(form);
            }
        }
    }

  return ret;
}
