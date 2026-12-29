/****************************************************************************
 * apps/netutils/webcommon/webcommon_mime.c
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

#include <sys/param.h>

#include <stddef.h>
#include <string.h>
#include <strings.h>

#include "netutils/webcommon.h"

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct webcommon_mime_s
{
  char ext[6];
  char type[25];
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

static const struct webcommon_mime_s g_mimes[] =
{
  { "html", "text/html" },
  { "htm",  "text/html" },
  { "css",  "text/css" },
  { "js",   "text/javascript" },
  { "json", "application/json" },
  { "svg",  "image/svg+xml" },
  { "png",  "image/png" },
  { "jpg",  "image/jpeg" },
  { "jpeg", "image/jpeg" },
  { "gif",  "image/gif" },
  { "ico",  "image/x-icon" },
  { "txt",  "text/plain" },
  { "log",  "text/plain" },
  { "xml",  "application/xml" },
  { "pdf",  "application/pdf" },
  { "",     "application/octet-stream" }
};

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: webcommon_mimetype
 ****************************************************************************/

FAR const char *webcommon_mimetype(FAR const char *path)
{
  FAR const char *ext = strrchr(path, '.');
  size_t i = nitems(g_mimes) - 1;

  if (ext != NULL)
    {
      for (i = 0; i < nitems(g_mimes) - 1; i++)
        {
          if (strcasecmp(ext + 1, g_mimes[i].ext) == 0)
            {
              break;
            }
        }
    }

  return g_mimes[i].type;
}
