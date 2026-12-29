/****************************************************************************
 * apps/include/netutils/http_multipart.h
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

#ifndef __APPS_INCLUDE_NETUTILS_HTTP_MULTIPART_H
#define __APPS_INCLUDE_NETUTILS_HTTP_MULTIPART_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>
#include <nuttx/compiler.h>

#include <stddef.h>
#include <stdint.h>

#include "netutils/webcommon.h"

/****************************************************************************
 * Public Types
 ****************************************************************************/

/* What http_multipart_read() found */

enum http_multipart_e
{
  HTTP_MULTIPART_NONE = 0, /* Nothing else.  It needs more data. */
  HTTP_MULTIPART_PART,     /* The start of a part.  See name and filename. */
  HTTP_MULTIPART_DATA,     /* Some data of the part.  See data and len. */
  HTTP_MULTIPART_PARTEND,  /* The end of the part.  Its names are still valid
                            * up to the next call.
                            */
  HTTP_MULTIPART_END,      /* The end of the form */
  HTTP_MULTIPART_ERROR     /* The form is not valid, or the buffer is small.
                            * Do not read more of it.
                            */
};

/* A form that comes in pieces */

struct http_multipart_s
{
  FAR const char *name;     /* The name of the field, up to its end */
  FAR const char *filename; /* The name of the file, or NULL.  It comes from
                             * the client: it can have a '/' or be "..".
                             */
  FAR const char *data;
  size_t len;

  /* From here, only for the library.  The buffer has the boundary, and then
   * the header with the names, and then another header.
   */

  struct webcommon_line_s line;
  FAR char *buffer;
  uint16_t size;
  uint16_t boundarylen;
  uint16_t match;           /* The length of what can be a boundary */
  uint8_t state;
};

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

#ifdef __cplusplus
extern "C"
{
#endif

/****************************************************************************
 * Name: http_multipart_init
 *
 * Description:
 *   Prepare to read a body of the type multipart/form-data, which is the one
 *   of an HTML form with files.  The boundary is taken from its first line,
 *   so there is no need for the Content-Type header.
 *
 * Input Parameters:
 *   form   - The state of the form
 *   buffer - Memory for the boundary and the names.  It is in use up to the
 *            end of the form.
 *   size   - The size of the buffer.  With 256 bytes, there are 120 or more
 *            for the names.
 *
 ****************************************************************************/

void http_multipart_init(FAR struct http_multipart_s *form,
                         FAR char *buffer, uint16_t size);

/****************************************************************************
 * Name: http_multipart_read
 *
 * Description:
 *   Read the received data up to the next thing in the form.  Call it until
 *   it returns HTTP_MULTIPART_NONE, with each part of the body.  The data
 *   can stop anywhere, and only the names are kept in memory.
 *
 *   If the body ends before HTTP_MULTIPART_END, it is not complete.
 *
 * Input Parameters:
 *   form - The state of the form
 *   data - The received data.  On return, what was not read.
 *   end  - The end of the received data
 *
 * Returned Value:
 *   See enum http_multipart_e.
 *
 ****************************************************************************/

enum http_multipart_e
http_multipart_read(FAR struct http_multipart_s *form, FAR const char **data,
                    FAR const char *end);

#ifdef __cplusplus
}
#endif

#endif /* __APPS_INCLUDE_NETUTILS_HTTP_MULTIPART_H */
