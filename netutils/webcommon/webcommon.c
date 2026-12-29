/****************************************************************************
 * apps/netutils/webcommon/webcommon.c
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

#include <errno.h>
#include <string.h>
#include <strings.h>

#include "netutils/webcommon.h"

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: webcommon_line_init
 ****************************************************************************/

void webcommon_line_init(FAR struct webcommon_line_s *line,
                         FAR char *buffer, size_t size)
{
  line->buffer = buffer;
  line->size   = size;
  line->done   = true;
}

/****************************************************************************
 * Name: webcommon_getline
 ****************************************************************************/

enum webcommon_line_e webcommon_getline(FAR struct webcommon_line_s *line,
                                        FAR const char **data,
                                        FAR const char *end)
{
  enum webcommon_line_e ret = WEBCOMMON_LINE_NONE;
  FAR const char *src = *data;

  while (src < end && ret == WEBCOMMON_LINE_NONE)
    {
      char ch = *src++;

      if (line->done)
        {
          line->done      = false;
          line->truncated = false;
          line->len       = 0;
        }

      if (ch == '\n')
        {
          ret = WEBCOMMON_LINE_LF;
          if (line->truncated)
            {
              ret = WEBCOMMON_LINE_TRUNC;
            }
          else if (line->len > 0 && line->buffer[line->len - 1] == '\r')
            {
              line->len--;
              ret = WEBCOMMON_LINE_CRLF;
            }
        }
      else if (line->len < line->size - 1)
        {
          line->buffer[line->len++] = ch;
        }
      else
        {
          line->truncated = true;
        }
    }

  if (ret != WEBCOMMON_LINE_NONE)
    {
      line->buffer[line->len] = '\0';
      line->done = true;
    }

  *data = src;
  return ret;
}

/****************************************************************************
 * Name: webcommon_header
 ****************************************************************************/

FAR char *webcommon_header(FAR char *line, FAR const char *name)
{
  size_t len = strlen(name);

  if (strncasecmp(line, name, len) != 0 || line[len] != ':')
    {
      return NULL;
    }

  line += len + 1;
  line += strspn(line, " \t");
  len   = strlen(line);
  while (len > 0 && (line[len - 1] == ' ' || line[len - 1] == '\t'))
    {
      line[--len] = '\0';
    }

  return line;
}

/****************************************************************************
 * Name: webcommon_parsenum
 ****************************************************************************/

int webcommon_parsenum(FAR const char *str, int base,
                       FAR uintmax_t *value)
{
  uintmax_t result = 0;

  do
    {
      int digit = *str++;

      if (digit >= '0' && digit <= '9')
        {
          digit -= '0';
        }
      else
        {
          digit = (digit | 0x20) - 'a' + 10;
          if (digit < 10 || digit >= base)
            {
              return -EINVAL;
            }
        }

      /* This limit is right for both bases, and needs no division */

      if (result > UINTMAX_MAX >> 4)
        {
          return -ERANGE;
        }

      result = result * base + digit;
    }
  while (*str != '\0');

  *value = result;
  return 0;
}
