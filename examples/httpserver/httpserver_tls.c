/****************************************************************************
 * apps/examples/httpserver/httpserver_tls.c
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
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "httpserver.h"

/****************************************************************************
 * Private Data
 ****************************************************************************/

static struct http_tls_config_s g_tls;

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: tls_load
 *
 * Description:
 *   Read a file to memory, with a null character after it: PEM needs it.
 *
 ****************************************************************************/

static FAR void *tls_load(FAR const char *path, FAR size_t *len)
{
  FAR char *data = NULL;
  struct stat st;
  ssize_t nread = -1;
  int fd;

  fd = open(path, O_RDONLY | O_CLOEXEC);
  if (fd >= 0)
    {
      if (fstat(fd, &st) == 0)
        {
          data = malloc(st.st_size + 1);
          if (data != NULL)
            {
              nread = read(fd, data, st.st_size);
            }
        }

      close(fd);
    }

  if (nread <= 0)
    {
      fprintf(stderr, "ERROR: Could not read %s: %d\n", path, errno);
      free(data);
      return NULL;
    }

  data[nread] = '\0';
  *len = data[0] == '-' ? nread + 1 : nread;
  return data;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: tls_initialize
 ****************************************************************************/

FAR const struct http_tls_config_s *tls_initialize(void)
{
#ifdef CONFIG_EXAMPLES_HTTPSERVER_FILES
  /* Do not serve the private key */

  FAR char *dir = realpath(CONFIG_EXAMPLES_HTTPSERVER_FILES_DIR, NULL);
  FAR char *key = realpath(CONFIG_EXAMPLES_HTTPSERVER_TLS_KEY, NULL);
  size_t len = dir != NULL ? strlen(dir) : 0;
  bool inside = key != NULL && len > 0 && strncmp(dir, key, len) == 0 &&
                (key[len] == '/' || dir[len - 1] == '/');

  free(dir);
  free(key);
  if (inside)
    {
      fprintf(stderr, "ERROR: %s is in the directory of the files\n",
              CONFIG_EXAMPLES_HTTPSERVER_TLS_KEY);
      return NULL;
    }
#endif

  g_tls.cert = tls_load(CONFIG_EXAMPLES_HTTPSERVER_TLS_CERT,
                        &g_tls.certlen);
  g_tls.key  = tls_load(CONFIG_EXAMPLES_HTTPSERVER_TLS_KEY, &g_tls.keylen);
  if (g_tls.cert == NULL || g_tls.key == NULL)
    {
      tls_free();
      return NULL;
    }

  return &g_tls;
}

/****************************************************************************
 * Name: tls_free
 ****************************************************************************/

void tls_free(void)
{
  if (g_tls.key != NULL)
    {
      explicit_bzero((FAR void *)g_tls.key, g_tls.keylen);
    }

  free((FAR void *)g_tls.key);
  free((FAR void *)g_tls.cert);
  memset(&g_tls, 0, sizeof(g_tls));
}
