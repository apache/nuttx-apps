/****************************************************************************
 * apps/examples/httpserver/httpserver_files.c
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
#include <sys/stat.h>
#include <sys/statfs.h>

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "netutils/http_multipart.h"

#include "httpserver.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define FILES_DIR   CONFIG_EXAMPLES_HTTPSERVER_FILES_DIR

/* The file that is received has this name up to its end, so that a transfer
 * that fails does not change the file that is there.  There is only one, so
 * the board can lose the power any number of times and it takes no more
 * space.
 */

#define FILES_TEMP  "upload.tmp"

/* What a file adds to the list, without its name */

#define FILES_ENTRY 48

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct files_list_s
{
  FAR DIR *dir;
  FAR struct dirent *entry;      /* The next one to send, or NULL */
  bool first;
  char path[sizeof(FILES_DIR) + NAME_MAX + 1];
  char part[2 * NAME_MAX + 256]; /* It has space for any name */
};

#ifdef CONFIG_EXAMPLES_HTTPSERVER_FILES_FORM
struct files_form_s
{
  struct http_multipart_s form;
  char buffer[256];
  bool end;
};
#endif

/****************************************************************************
 * Private Data
 ****************************************************************************/

/* The task that receives a file.  If it is killed, another one can. */

static pid_t g_receiving;

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: files_next
 *
 * Description:
 *   Look for the next file.  Directories and devices are not in the list.
 *
 ****************************************************************************/

static void files_next(FAR struct files_list_s *list)
{
  do
    {
      list->entry = readdir(list->dir);
    }
  while (list->entry != NULL &&
         (!DIRENT_ISFILE(list->entry->d_type) ||
          strcmp(list->entry->d_name, FILES_TEMP) == 0));
}

/****************************************************************************
 * Name: files_list
 *
 * Description:
 *   Send the list in parts, each one with the files that fit in it.
 *
 ****************************************************************************/

static int files_list(FAR struct http_request_s *req,
                      FAR struct http_response_s *resp)
{
  FAR struct files_list_s *list = req->priv;
  FAR char *buffer;
  struct statfs fs;
  struct stat st;
  size_t len = 0;

  if (list == NULL)
    {
      list = req->priv = calloc(1, sizeof(*list));
      if (list == NULL)
        {
          return 503;
        }

      list->dir = opendir(FILES_DIR);
      if (list->dir == NULL)
        {
          return 503;
        }

      list->first = true;
      files_next(list);

      /* A tmpfs has no size of its own */

      buffer = list->part;
      len = strlcpy(buffer, "{", sizeof(list->part));
      if (statfs(FILES_DIR, &fs) == 0 && fs.f_type != TMPFS_MAGIC)
        {
          len += snprintf(&buffer[len], sizeof(list->part) - len,
                          "\"free\":%ju,\"total\":%ju,",
                          (uintmax_t)fs.f_bavail * fs.f_bsize,
                          (uintmax_t)fs.f_blocks * fs.f_bsize);
        }

      len += strlcpy(&buffer[len], "\"files\":[",
                     sizeof(list->part) - len);
    }
  else if (list->dir == NULL)
    {
      /* The end was sent */

      return 0;
    }

  buffer = list->part;
  while (list->entry != NULL && len + 2 * strlen(list->entry->d_name) +
         FILES_ENTRY < sizeof(list->part))
    {
      snprintf(list->path, sizeof(list->path), FILES_DIR "/%s",
               list->entry->d_name);
      if (stat(list->path, &st) == 0)
        {
          len += snprintf(&buffer[len], sizeof(list->part) - len,
                          "%s{\"name\":", list->first ? "" : ",");
          len += json_string(&buffer[len], list->entry->d_name);
          len += snprintf(&buffer[len], sizeof(list->part) - len,
                          ",\"size\":%ju}", (uintmax_t)st.st_size);
          list->first = false;
        }

      files_next(list);
    }

  if (list->entry == NULL && len + 2 < sizeof(list->part))
    {
      len += strlcpy(&buffer[len], "]}", sizeof(list->part) - len);
      closedir(list->dir);
      list->dir = NULL;
    }

  resp->type = "application/json";
  resp->body = buffer;
  resp->len  = len;
  resp->more = true;
  return 0;
}

/****************************************************************************
 * Name: files_name
 *
 * Description:
 *   The name comes from the client: accept only a file of this directory.
 *
 ****************************************************************************/

static bool files_name(FAR const char *name)
{
  return *name != '\0' && strchr(name, '/') == NULL &&
         strcmp(name, ".") != 0 && strcmp(name, "..") != 0 &&
         strcmp(name, FILES_TEMP) != 0 && strlen(name) <= NAME_MAX;
}

/****************************************************************************
 * Name: files_begin
 *
 * Description:
 *   Prepare to receive a file.  Only one is received at a time.
 *
 * Returned Value:
 *   Zero (OK) on success, or the HTTP status of the error.
 *
 ****************************************************************************/

static int files_begin(FAR struct http_request_s *req, FAR const char *name)
{
  if (!files_name(name))
    {
      return 400;
    }

  if (g_receiving == getpid())
    {
      return 503;
    }

  req->fd = open(FILES_DIR "/" FILES_TEMP,
                 O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
  if (req->fd < 0)
    {
      return errno == ENOSPC ? 507 : 500;
    }

  g_receiving = getpid();
  return 0;
}

/****************************************************************************
 * Name: files_write
 ****************************************************************************/

static int files_write(FAR struct http_request_s *req, FAR const char *data,
                       size_t len)
{
  ssize_t ret;

  while (len > 0)
    {
      ret = write(req->fd, data, len);
      if (ret <= 0)
        {
          return ret == 0 || errno == ENOSPC ? 507 : 500;
        }

      data += ret;
      len  -= ret;
    }

  return 0;
}

/****************************************************************************
 * Name: files_end
 *
 * Description:
 *   Give the file its name, or delete it if the name is NULL.  Some errors
 *   of the writes, such as no space, only appear in the close.
 *
 ****************************************************************************/

static int files_end(FAR struct http_request_s *req, FAR const char *name)
{
  char path[sizeof(FILES_DIR) + NAME_MAX + 1];
  int ret = 0;

  if (req->fd < 0)
    {
      return 0;
    }

  if (close(req->fd) < 0)
    {
      ret  = errno == ENOSPC ? 507 : 500;
      name = NULL;
    }

  req->fd     = -1;
  g_receiving = 0;

  if (name != NULL)
    {
      snprintf(path, sizeof(path), FILES_DIR "/%s", name);
      if (rename(FILES_DIR "/" FILES_TEMP, path) == 0)
        {
          return 0;
        }

      /* Not all file systems accept all the names */

      ret = errno == ENOSPC ? 507 : errno == EINVAL ? 400 : 500;
    }

  unlink(FILES_DIR "/" FILES_TEMP);
  return ret;
}

#ifdef CONFIG_EXAMPLES_HTTPSERVER_FILES_FORM

/****************************************************************************
 * Name: files_form
 *
 * Description:
 *   Receive the files of a form.  The other fields are ignored.
 *
 ****************************************************************************/

static int files_form(FAR struct http_request_s *req,
                      enum http_event_e event)
{
  FAR struct files_form_s *state = req->priv;
  FAR struct http_multipart_s *form;
  FAR const char *data = req->data;
  FAR const char *name;
  enum http_multipart_e type;
  int ret = 0;

  if (state == NULL)
    {
      state = req->priv = calloc(1, sizeof(*state));
      if (state == NULL)
        {
          return 503;
        }

      http_multipart_init(&state->form, state->buffer,
                          sizeof(state->buffer));
    }

  form = &state->form;
  do
    {
      type = http_multipart_read(form, &data,
                                 (FAR const char *)req->data + req->len);
      if (type == HTTP_MULTIPART_ERROR)
        {
          return 400;
        }

      state->end |= type == HTTP_MULTIPART_END;

      /* A form with no file has an empty name for it */

      if (form->filename == NULL || form->filename[0] == '\0')
        {
          continue;
        }

      /* Some programs send the whole path */

      name = strrchr(form->filename, '/');
      name = name != NULL ? name + 1 : form->filename;

      if (type == HTTP_MULTIPART_PART)
        {
          ret = files_begin(req, name);
        }
      else if (type == HTTP_MULTIPART_DATA)
        {
          ret = files_write(req, form->data, form->len);
        }
      else if (type == HTTP_MULTIPART_PARTEND)
        {
          ret = files_end(req, name);
        }
    }
  while (ret == 0 && type != HTTP_MULTIPART_NONE);

  return ret != 0 || event == HTTP_EVENT_MORE || state->end ? ret : 400;
}

#endif /* CONFIG_EXAMPLES_HTTPSERVER_FILES_FORM */

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: files_handler
 *
 * Description:
 *   GET sends the list of the files.  POST receives a form with files.
 *
 ****************************************************************************/

int files_handler(FAR struct http_request_s *req, enum http_event_e event,
                  FAR struct http_response_s *resp)
{
  if (event == HTTP_EVENT_COMPLETE || event == HTTP_EVENT_ABORTED)
    {
      if (req->method == HTTP_GET && req->priv != NULL &&
          ((FAR struct files_list_s *)req->priv)->dir != NULL)
        {
          closedir(((FAR struct files_list_s *)req->priv)->dir);
        }

      files_end(req, NULL);
      free(req->priv);
      return 0;
    }

#ifdef CONFIG_EXAMPLES_HTTPSERVER_FILES_FORM
  if (req->method == HTTP_POST)
    {
      resp->status = 204;
      return files_form(req, event);
    }
#endif

  return event == HTTP_EVENT_MORE || req->len > 0 ? 413 :
         files_list(req, resp);
}

/****************************************************************************
 * Name: file_handler
 *
 * Description:
 *   PUT receives a file, which is the whole body, and DELETE removes it.
 *
 ****************************************************************************/

int file_handler(FAR struct http_request_s *req, enum http_event_e event,
                 FAR struct http_response_s *resp)
{
  char path[sizeof(FILES_DIR) + NAME_MAX + 1];
  int ret = 0;

  if (event == HTTP_EVENT_COMPLETE || event == HTTP_EVENT_ABORTED)
    {
      return files_end(req, NULL);
    }

  resp->status = 204;
  if (req->method == HTTP_DELETE)
    {
      if (event == HTTP_EVENT_MORE || req->len > 0)
        {
          return 413;
        }

      if (!files_name(req->name))
        {
          return 404;
        }

      snprintf(path, sizeof(path), FILES_DIR "/%s", req->name);
      return unlink(path) == 0 ? 0 : errno == ENOENT ? 404 : 500;
    }

  if (req->fd < 0)
    {
      ret = files_begin(req, req->name);
    }

  if (ret == 0)
    {
      ret = files_write(req, req->data, req->len);
    }

  if (ret == 0 && event == HTTP_EVENT_FINAL)
    {
      ret = files_end(req, req->name);
    }

  return ret;
}
