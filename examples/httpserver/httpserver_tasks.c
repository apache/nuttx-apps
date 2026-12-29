/****************************************************************************
 * apps/examples/httpserver/httpserver_tasks.c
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

#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <malloc.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "httpserver.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

/* The longest strings in /proc/<pid>/status, and a task in JSON with them */

#define NAME_LEN    18
#define STATE_LEN   24
#define POLICY_LEN  16
#define TASK_LEN    (112 + 2 * NAME_LEN + STATE_LEN + POLICY_LEN)

/* A part of the response, with as many tasks as fit in it.  The buffer of a
 * connection has place for only one, and each part is a send().
 */

#define PART_LEN    1024

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct tasks_s
{
  FAR DIR *dir;
  bool next;                     /* There is a task before the next one */
  char buffer[PART_LEN];
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: tasks_read
 *
 * Description:
 *   Read a file of a task, as a string.  It is empty if there is no such
 *   file.
 *
 ****************************************************************************/

static void tasks_read(FAR const char *pid, FAR const char *file,
                       FAR char *buffer, size_t size)
{
  char path[32];
  size_t len = 0;
  ssize_t ret;
  int fd;

  snprintf(path, sizeof(path), "/proc/%s/%s", pid, file);
  fd = open(path, O_RDONLY | O_CLOEXEC);
  if (fd >= 0)
    {
      while ((ret = read(fd, &buffer[len], size - 1 - len)) > 0)
        {
          len += ret;
        }

      close(fd);
    }

  buffer[len] = '\0';
}

/****************************************************************************
 * Name: tasks_field
 *
 * Description:
 *   Get the value of a line such as "State:      Running", up to a length.
 *   It is empty if there is no such line.
 *
 ****************************************************************************/

static FAR char *tasks_field(FAR const char *text, FAR const char *key,
                             FAR char *value, size_t size)
{
  size_t len = 0;

  text = strstr(text, key);
  if (text != NULL)
    {
      text += strlen(key);
      text += strspn(text, " ");
      len   = strcspn(text, "\n");
      len   = len < size ? len : size - 1;
      memcpy(value, text, len);
    }

  value[len] = '\0';
  return value;
}

/****************************************************************************
 * Name: tasks_print
 *
 * Description:
 *   Write a task in JSON, or nothing if it is not there any more.
 *
 ****************************************************************************/

static size_t tasks_print(FAR const char *pid, FAR char *buffer)
{
  char text[256];
  char value[STATE_LEN + 1];
  size_t len;

  tasks_read(pid, "status", text, sizeof(text));
  tasks_field(text, "Name:", value, NAME_LEN + 1);
  if (value[0] == '\0')
    {
      return 0;
    }

  len  = sprintf(buffer, "{\"pid\":%d,\"name\":", atoi(pid));
  len += json_string(&buffer[len], value);
  len += sprintf(&buffer[len], ",\"state\":\"%s\"",
                 tasks_field(text, "State:", value, STATE_LEN + 1));
  len += sprintf(&buffer[len], ",\"policy\":\"%s\"",
                 tasks_field(text, "Scheduler:", value, POLICY_LEN + 1));
  len += sprintf(&buffer[len], ",\"priority\":%d",
                 atoi(tasks_field(text, "Priority:", value,
                                  sizeof(value))));

  tasks_read(pid, "stack", text, sizeof(text));
  len += sprintf(&buffer[len], ",\"stack\":%d",
                 atoi(tasks_field(text, "StackSize:", value,
                                  sizeof(value))));

#ifdef CONFIG_STACK_COLORATION
  len += sprintf(&buffer[len], ",\"used\":%d",
                 atoi(tasks_field(text, "StackUsed:", value,
                                  sizeof(value))));
#endif

#ifndef CONFIG_SCHED_CPULOAD_NONE
  /* Such as "  1.5%" */

  tasks_read(pid, "loadavg", value, sizeof(value));
  value[strcspn(value, "%")] = '\0';
  if (value[0] != '\0')
    {
      len += sprintf(&buffer[len], ",\"cpu\":%s", value);
    }
#endif

  buffer[len++] = '}';
  return len;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: tasks_handler
 *
 * Description:
 *   Send the heap, and the tasks from /proc, in parts.
 *
 ****************************************************************************/

int tasks_handler(FAR struct http_request_s *req, enum http_event_e event,
                  FAR struct http_response_s *resp)
{
  FAR struct tasks_s *tasks = req->priv;
  FAR struct dirent *entry;
  FAR char *buffer;
  struct mallinfo info;
  size_t len = 0;
  size_t ret;

  if (event == HTTP_EVENT_COMPLETE || event == HTTP_EVENT_ABORTED)
    {
      if (tasks != NULL)
        {
          closedir(tasks->dir);
          free(tasks);
        }

      return 0;
    }

  if (event != HTTP_EVENT_FINAL)
    {
      return 0;
    }

  if (tasks == NULL)
    {
      tasks = malloc(sizeof(*tasks));
      if (tasks == NULL)
        {
          return 503;
        }

      tasks->dir = opendir("/proc");
      if (tasks->dir == NULL)
        {
          free(tasks);
          return 503;
        }

      req->priv   = tasks;
      tasks->next = false;
      info        = mallinfo();
      len = sprintf(tasks->buffer, "{\"heap\":{\"total\":%u,\"free\":%u,"
                    "\"largest\":%u,\"peak\":%u},\"tasks\":[",
                    info.arena, info.fordblks, info.mxordblk,
                    info.usmblks);
    }

  buffer     = tasks->buffer;
  resp->more = true;
  while (PART_LEN - len >= TASK_LEN)
    {
      entry = readdir(tasks->dir);
      if (entry == NULL)
        {
          len += sprintf(&buffer[len], "]}");
          resp->more = false;
          break;
        }

      if (isdigit((unsigned char)entry->d_name[0]))
        {
          ret = tasks_print(entry->d_name, &buffer[len + tasks->next]);
          if (ret > 0)
            {
              if (tasks->next)
                {
                  buffer[len++] = ',';
                }

              len += ret;
              tasks->next = true;
            }
        }
    }

  resp->type = "application/json";
  resp->body = buffer;
  resp->len  = len;
  return 0;
}
