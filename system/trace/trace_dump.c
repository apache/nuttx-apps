/****************************************************************************
 * apps/system/trace/trace_dump.c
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
#include <nuttx/note/note_driver.h>

#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "trace.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define TRACE_DUMP_BUFFER_SIZE 1024

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: trace_dump
 *
 * Description:
 *   Read notes and dump trace results.
 *
 ****************************************************************************/

int trace_dump(int fd, FAR FILE *out, bool binary)
{
  uint8_t *tracedata = NULL;
  int ret;

  if (binary)
    {
      unsigned int mode = NOTE_MODE_READ_BINARY;

      ret = ioctl(fd, NOTE_SETREADMODE, &mode);
      if (ret < 0)
        {
          fprintf(stderr, "trace: cannot set read mode\n");
          return ERROR;
        }
    }

  tracedata = malloc(TRACE_DUMP_BUFFER_SIZE);
  if (tracedata == NULL)
    {
      fprintf(stderr, "trace: cannot allocate memory\n");
      return ERROR;
    }

  /* Read and output all notes */

  while (1)
    {
      ret = read(fd, tracedata, TRACE_DUMP_BUFFER_SIZE);
      if (ret < 0 || ret > TRACE_DUMP_BUFFER_SIZE)
        {
          fprintf(stderr, "trace: read error: %d, errno:%d\n", ret, errno);
          continue;
        }
      else if (ret == 0)
        {
          break;
        }

      fwrite(tracedata, 1, ret, out);
    }

  free(tracedata);
  return ret;
}

/****************************************************************************
 * Name: trace_dump_clear
 *
 * Description:
 *   Clear all contents of the buffer
 *
 ****************************************************************************/

void trace_dump_clear(int fd)
{
  ioctl(fd, NOTE_CLEAR, 0);
}

/****************************************************************************
 * Name: trace_dump_get_overwrite
 *
 * Description:
 *   Get overwrite mode
 *
 ****************************************************************************/

bool trace_dump_get_overwrite(int fd)
{
  unsigned int mode = 0;

  ioctl(fd, NOTE_GETMODE, (unsigned long)&mode);

  return mode == NOTE_MODE_OVERWRITE_ENABLE;
}

/****************************************************************************
 * Name: trace_dump_set_overwrite
 *
 * Description:
 *   Set overwrite mode
 *
 ****************************************************************************/

void trace_dump_set_overwrite(int fd, bool enable)
{
  unsigned int mode;

  mode = enable ? NOTE_MODE_OVERWRITE_ENABLE :
                  NOTE_MODE_OVERWRITE_DISABLE;

  ioctl(fd, NOTE_SETMODE, (unsigned long)&mode);
}
