/****************************************************************************
 * apps/wireless/bluetooth/bluedroid/port/bluedroid_nvs.c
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

/* The part of ESP-IDF's NVS (non-volatile storage) that the stack uses, to
 * keep its settings and the bonds: blobs under a key, in a namespace.  Here
 * a namespace is a directory under CONFIG_BLUEDROID_STORAGE_PATH and a blob
 * is a file named after its key.  A blob is written to a temporary file
 * that then replaces the old one, so a blob is either the old or the new
 * one after a power loss.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <syslog.h>
#include <unistd.h>

#include "nvs.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define NVS_MAX_HANDLES           8

/****************************************************************************
 * Private Data
 ****************************************************************************/

static pthread_mutex_t g_nvs_lock = PTHREAD_MUTEX_INITIALIZER;
static FAR char *g_nvs_dirs[NVS_MAX_HANDLES];   /* Handle - 1 indexes */
static bool g_nvs_readonly[NVS_MAX_HANDLES];

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/* Create a directory and those above it */

static int mkdirs(FAR const char *path)
{
  char buf[PATH_MAX];
  FAR char *p;

  if (strlcpy(buf, path, sizeof(buf)) >= sizeof(buf))
    {
      return -ENAMETOOLONG;
    }

  for (p = buf + 1; ; p++)
    {
      if (*p == '/' || *p == '\0')
        {
          char c = *p;

          *p = '\0';
          if (mkdir(buf, 0700) < 0 && errno != EEXIST)
            {
              return -errno;
            }

          *p = c;
          if (c == '\0')
            {
              break;
            }
        }
    }

  return 0;
}

static bool name_valid(FAR const char *name)
{
  size_t len = name != NULL ? strlen(name) : 0;

  return len > 0 && len < NVS_KEY_NAME_MAX_SIZE && name[0] != '.' &&
         strchr(name, '/') == NULL;
}

/* The directory of an open handle, or NULL */

static FAR const char *nvs_dir(nvs_handle_t handle)
{
  if (handle == 0 || handle > NVS_MAX_HANDLES)
    {
      return NULL;
    }

  return g_nvs_dirs[handle - 1];
}

/* Build the path of key in the handle's directory: 0, or an ESP error */

static esp_err_t nvs_path(nvs_handle_t handle, FAR const char *key,
                          FAR const char *prefix, FAR char *buf,
                          size_t size)
{
  FAR const char *dir;
  int len;

  if (!name_valid(key))
    {
      return ESP_ERR_NVS_INVALID_NAME;
    }

  pthread_mutex_lock(&g_nvs_lock);
  dir = nvs_dir(handle);
  len = dir != NULL ? snprintf(buf, size, "%s/%s%s", dir, prefix, key) : 0;
  pthread_mutex_unlock(&g_nvs_lock);

  if (dir == NULL)
    {
      return ESP_ERR_NVS_INVALID_HANDLE;
    }

  return len < size ? ESP_OK : ESP_ERR_NVS_KEY_TOO_LONG;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

esp_err_t bluedroid_nvs_open(FAR const char *name, nvs_open_mode_t mode,
                             FAR nvs_handle_t *out)
{
  struct stat st;
  FAR char *dir;
  int i;

  if (!name_valid(name) || out == NULL)
    {
      return ESP_ERR_NVS_INVALID_NAME;
    }

  if (asprintf(&dir, "%s/%s", CONFIG_BLUEDROID_STORAGE_PATH, name) < 0)
    {
      return ESP_ERR_NO_MEM;
    }

  if (mode == NVS_READONLY)
    {
      if (stat(dir, &st) < 0)
        {
          free(dir);
          return ESP_ERR_NVS_NOT_FOUND;
        }
    }
  else if (mkdirs(dir) < 0)
    {
      syslog(LOG_ERR, "bluedroid: cannot create %s: %d\n", dir, errno);
      free(dir);
      return ESP_ERR_NVS_NOT_INITIALIZED;
    }

  pthread_mutex_lock(&g_nvs_lock);
  for (i = 0; i < NVS_MAX_HANDLES; i++)
    {
      if (g_nvs_dirs[i] == NULL)
        {
          g_nvs_dirs[i]     = dir;
          g_nvs_readonly[i] = mode == NVS_READONLY;
          break;
        }
    }

  pthread_mutex_unlock(&g_nvs_lock);

  if (i == NVS_MAX_HANDLES)
    {
      free(dir);
      return ESP_ERR_NO_MEM;
    }

  *out = i + 1;
  return ESP_OK;
}

void bluedroid_nvs_close(nvs_handle_t handle)
{
  pthread_mutex_lock(&g_nvs_lock);
  if (nvs_dir(handle) != NULL)
    {
      free(g_nvs_dirs[handle - 1]);
      g_nvs_dirs[handle - 1] = NULL;
    }

  pthread_mutex_unlock(&g_nvs_lock);
}

/* With value NULL, give the length of the blob.  Otherwise read it into
 * value, of *length bytes, and give its length.
 */

esp_err_t bluedroid_nvs_get_blob(nvs_handle_t handle, FAR const char *key,
                                 FAR void *value, FAR size_t *length)
{
  char path[PATH_MAX];
  struct stat st;
  esp_err_t err;
  ssize_t nread;
  int fd;

  err = nvs_path(handle, key, "", path, sizeof(path));
  if (err != ESP_OK)
    {
      return err;
    }

  fd = open(path, O_RDONLY | O_CLOEXEC);
  if (fd < 0)
    {
      return errno == ENOENT ? ESP_ERR_NVS_NOT_FOUND : ESP_FAIL;
    }

  if (fstat(fd, &st) < 0)
    {
      close(fd);
      return ESP_FAIL;
    }

  if (value == NULL)
    {
      *length = st.st_size;
      close(fd);
      return ESP_OK;
    }

  if (*length < st.st_size)
    {
      *length = st.st_size;
      close(fd);
      return ESP_ERR_NVS_INVALID_LENGTH;
    }

  nread = read(fd, value, st.st_size);
  close(fd);
  if (nread != st.st_size)
    {
      return ESP_FAIL;
    }

  *length = nread;
  return ESP_OK;
}

esp_err_t bluedroid_nvs_set_blob(nvs_handle_t handle, FAR const char *key,
                                 FAR const void *value, size_t length)
{
  char path[PATH_MAX];
  char tmp[PATH_MAX];
  esp_err_t err;
  ssize_t nwritten;
  int fd;

  if (handle > 0 && handle <= NVS_MAX_HANDLES &&
      g_nvs_readonly[handle - 1])
    {
      return ESP_ERR_NVS_READ_ONLY;
    }

  err = nvs_path(handle, key, "", path, sizeof(path));
  if (err == ESP_OK)
    {
      err = nvs_path(handle, key, ".new.", tmp, sizeof(tmp));
    }

  if (err != ESP_OK)
    {
      return err;
    }

  fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  if (fd < 0)
    {
      return ESP_FAIL;
    }

  nwritten = write(fd, value, length);
  if (nwritten != length || fsync(fd) < 0)
    {
      close(fd);
      unlink(tmp);
      return ESP_ERR_NVS_NOT_ENOUGH_SPACE;
    }

  close(fd);
  if (rename(tmp, path) < 0)
    {
      unlink(tmp);
      return ESP_FAIL;
    }

  return ESP_OK;
}

esp_err_t bluedroid_nvs_erase_key(nvs_handle_t handle, FAR const char *key)
{
  char path[PATH_MAX];
  esp_err_t err;

  err = nvs_path(handle, key, "", path, sizeof(path));
  if (err != ESP_OK)
    {
      return err;
    }

  if (unlink(path) < 0)
    {
      return errno == ENOENT ? ESP_ERR_NVS_NOT_FOUND : ESP_FAIL;
    }

  return ESP_OK;
}

esp_err_t bluedroid_nvs_erase_all(nvs_handle_t handle)
{
  FAR struct dirent *entry;
  FAR DIR *dirp;
  char path[PATH_MAX];
  char dir[PATH_MAX];
  esp_err_t err = ESP_OK;

  pthread_mutex_lock(&g_nvs_lock);
  if (nvs_dir(handle) != NULL)
    {
      strlcpy(dir, nvs_dir(handle), sizeof(dir));
    }
  else
    {
      err = ESP_ERR_NVS_INVALID_HANDLE;
    }

  pthread_mutex_unlock(&g_nvs_lock);
  if (err != ESP_OK)
    {
      return err;
    }

  dirp = opendir(dir);
  if (dirp == NULL)
    {
      return ESP_FAIL;
    }

  while ((entry = readdir(dirp)) != NULL)
    {
      if (entry->d_name[0] == '.')
        {
          continue;
        }

      if (snprintf(path, sizeof(path), "%s/%s", dir, entry->d_name) >=
          sizeof(path))
        {
          err = ESP_FAIL;
          continue;
        }

      if (unlink(path) < 0)
        {
          err = ESP_FAIL;
        }
    }

  closedir(dirp);
  return err;
}

/* Every blob is on the file system once nvs_set_blob() returns. */

esp_err_t bluedroid_nvs_commit(nvs_handle_t handle)
{
  esp_err_t err;

  pthread_mutex_lock(&g_nvs_lock);
  err = nvs_dir(handle) != NULL ? ESP_OK : ESP_ERR_NVS_INVALID_HANDLE;
  pthread_mutex_unlock(&g_nvs_lock);
  return err;
}
