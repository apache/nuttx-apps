/****************************************************************************
 * apps/include/netutils/webcommon.h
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

#ifndef __APPS_INCLUDE_NETUTILS_WEBCOMMON_H
#define __APPS_INCLUDE_NETUTILS_WEBCOMMON_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/compiler.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/****************************************************************************
 * Public Types
 ****************************************************************************/

/* What webcommon_getline() found */

enum webcommon_line_e
{
  WEBCOMMON_LINE_NONE = 0, /* No complete line yet: it needs more data */
  WEBCOMMON_LINE_CRLF,     /* A line that ended with CR LF */
  WEBCOMMON_LINE_LF,       /* A line that ended with LF only */
  WEBCOMMON_LINE_TRUNC     /* The start of a line longer than the buffer */
};

/* A line that comes in pieces */

struct webcommon_line_s
{
  FAR char *buffer;        /* The line, without its end, as a string */
  size_t size;             /* The size of the buffer */
  size_t len;              /* The length of the line */
  bool done;               /* The next character starts another line */
  bool truncated;          /* The line is longer than the buffer */
};

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

#ifdef __cplusplus
extern "C"
{
#endif

/****************************************************************************
 * Name: webcommon_line_init
 *
 * Description:
 *   Prepare to read lines into a buffer.
 *
 ****************************************************************************/

void webcommon_line_init(FAR struct webcommon_line_s *line,
                         FAR char *buffer, size_t size);

/****************************************************************************
 * Name: webcommon_getline
 *
 * Description:
 *   Take characters from the received data up to the end of a line.  The
 *   data can stop anywhere: the next call goes on from there.
 *
 * Input Parameters:
 *   line - The state of the line
 *   data - The received data.  On return, what is after the line.
 *   end  - The end of the received data
 *
 * Returned Value:
 *   See enum webcommon_line_e.  The line is valid until the next call.
 *
 ****************************************************************************/

enum webcommon_line_e webcommon_getline(FAR struct webcommon_line_s *line,
                                        FAR const char **data,
                                        FAR const char *end);

/****************************************************************************
 * Name: webcommon_header
 *
 * Description:
 *   Get the value of a header line, if it has this name.
 *
 * Input Parameters:
 *   line - The header line.  The spaces at its end are removed.
 *   name - The name of the header, in any case
 *
 * Returned Value:
 *   The value, without the spaces around it, or NULL if the name differs.
 *
 ****************************************************************************/

FAR char *webcommon_header(FAR char *line, FAR const char *name);

/****************************************************************************
 * Name: webcommon_parsenum
 *
 * Description:
 *   Convert the length of a body or of a chunk.  Only digits are valid: no
 *   sign, space or prefix, as these numbers tell where a message ends.
 *
 * Input Parameters:
 *   str   - The number
 *   base  - 10 or 16
 *   value - The location to return the number
 *
 * Returned Value:
 *   Zero (OK) on success; -EINVAL if it is not a number and -ERANGE if it is
 *   too large.
 *
 ****************************************************************************/

int webcommon_parsenum(FAR const char *str, int base,
                       FAR uintmax_t *value);

/****************************************************************************
 * Name: webcommon_mimetype
 *
 * Description:
 *   Get the type of the content of a file from the end of its name, such as
 *   "text/html" for ".html".  Others are "application/octet-stream".
 *
 ****************************************************************************/

FAR const char *webcommon_mimetype(FAR const char *path);

#ifdef __cplusplus
}
#endif

#endif /* __APPS_INCLUDE_NETUTILS_WEBCOMMON_H */
