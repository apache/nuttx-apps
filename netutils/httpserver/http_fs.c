/****************************************************************************
 * apps/netutils/httpserver/http_fs.c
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

#include <sys/stat.h>

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "netutils/http_server.h"
#include "netutils/webcommon.h"

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: http_fs_open
 *
 * Description:
 *   Open the file of a request.  The server decoded the name, so here it is
 *   as the file system sees it.
 *
 * Returned Value:
 *   Zero (OK) on success, or the HTTP status of the error.
 *
 ****************************************************************************/

static int http_fs_open(FAR struct http_request_s *req,
                        FAR struct http_response_s *resp)
{
  FAR const char *name = req->name;
  struct stat st;
  size_t len;
  int ret;

  /* No part of the name can be "..", to never leave the directory */

  do
    {
      len = strcspn(name, "/");
      if (len == 2 && name[0] == '.' && name[1] == '.')
        {
          return 404;
        }

      name += len;
    }
  while (*name++ != '\0');

  /* An empty name, or one that ends with a '/', is a directory */

  len = strlen(req->name);
  ret = snprintf(resp->buffer, resp->buflen, "%s/%s%s",
                 (FAR const char *)req->arg, req->name,
                 len == 0 || req->name[len - 1] == '/' ? "index.html" : "");
  if (ret >= resp->buflen)
    {
      return 414;
    }

  /* To open a device could do something, so look at what it is before that */

  if (stat(resp->buffer, &st) < 0 || !S_ISREG(st.st_mode))
    {
      return 404;
    }

  req->fd = open(resp->buffer, O_RDONLY | O_CLOEXEC);
  if (req->fd < 0)
    {
      return errno == ENOENT ? 404 : 500;
    }

  resp->type  = webcommon_mimetype(resp->buffer);
  resp->total = st.st_size;
  return 0;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: http_fs_handler
 ****************************************************************************/

int http_fs_handler(FAR struct http_request_s *req, enum http_event_e event,
                    FAR struct http_response_s *resp)
{
  ssize_t nread;
  int ret;

  if (event == HTTP_EVENT_MORE || req->len > 0)
    {
      return 413;
    }

  if (event != HTTP_EVENT_FINAL)
    {
      if (req->fd >= 0)
        {
          close(req->fd);
        }

      return 0;
    }

  if (req->fd < 0)
    {
      ret = http_fs_open(req, resp);
      if (ret != 0)
        {
          return ret;
        }
    }

  nread = read(req->fd, resp->buffer, resp->buflen);
  if (nread < 0)
    {
      return 500;
    }

  /* The server compares the parts with the length that it sent: if the file
   * is shorter now, it closes the connection, so that the client knows.
   */

  resp->body = resp->buffer;
  resp->len  = nread;
  resp->more = true;
  return 0;
}
