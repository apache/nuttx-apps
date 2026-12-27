/****************************************************************************
 * apps/testing/ostest/setvbuf.c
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

#include <assert.h>
#include <stdio.h>
#include <stdio_ext.h>
#include <stdbool.h>
#include <string.h>

#ifndef CONFIG_STDIO_DISABLE_BUFFERING

/****************************************************************************
 * Private Data
 ****************************************************************************/

static char g_output[128];
static size_t g_noutput;

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * bufsize_write
 ****************************************************************************/

static ssize_t bufsize_write(FAR void *cookie, FAR const char *buf,
                             size_t len)
{
  size_t nleft = sizeof(g_output) - g_noutput;

  memcpy(&g_output[g_noutput], buf, len < nleft ? len : nleft);
  g_noutput += len < nleft ? len : nleft;
  return len;
}

/****************************************************************************
 * bufsize_test
 *
 * Description:
 *   Give a stream a buffer of 'size' bytes and write 'first' and then
 *   'second' bytes.  fwrite() must stay inside the buffer and keep the
 *   order of the data, also if 'size' is not CONFIG_STDIO_BUFFER_SIZE.
 *
 ****************************************************************************/

static int bufsize_test(size_t size, size_t first, size_t second)
{
  static char area[192];
  static char data[128];
  cookie_io_functions_t io;
  FAR FILE *stream;
  size_t i;

  printf("setvbuf_test: Test FULL buffering, buffer size %zu\n", size);

  memset(&io, 0, sizeof(io));
  io.write  = bufsize_write;
  g_noutput = 0;

  for (i = 0; i < sizeof(data); i++)
    {
      data[i] = ' ' + i % 95;
    }

  stream = fopencookie(NULL, "w", io);
  if (stream == NULL)
    {
      printf("setvbuf_test ERROR: fopencookie() failed\n");
      ASSERT(false);
      return ERROR;
    }

  /* The stream may only use the first 'size' bytes of area[] */

  memset(area, 0xff, sizeof(area));
  if (setvbuf(stream, area, _IOFBF, size) != 0)
    {
      printf("setvbuf_test ERROR: "
             "setvbuf(stream, area, _IOFBF, %zu) failed\n", size);
      ASSERT(false);
    }

  fwrite(data, 1, first, stream);
  fwrite(&data[first], 1, second, stream);
  fclose(stream);

  for (i = size; i < sizeof(area); i++)
    {
      if ((unsigned char)area[i] != 0xff)
        {
          printf("setvbuf_test ERROR: fwrite() wrote after the buffer\n");
          ASSERT(false);
          return ERROR;
        }
    }

  if (g_noutput != first + second || memcmp(g_output, data, g_noutput) != 0)
    {
      printf("setvbuf_test ERROR: wrong output, %zu bytes\n", g_noutput);
      ASSERT(false);
      return ERROR;
    }

  return OK;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * setvbuf_test
 ****************************************************************************/

int setvbuf_test(void)
{
  FILE *stream;
  char buffer[64];
  int ret;

  if (bufsize_test(8, 3, 37) < 0 || bufsize_test(128, 64, 64) < 0)
    {
      return ERROR;
    }

  printf("setvbuf_test: Test NO buffering\n");

  stream = fopen("/dev/console", "w");
  if (stream == NULL)
    {
      printf("setvbuf_test ERROR: fopen(dev/console, rw) failed\n");
      ASSERT(false);
      return ERROR;
    }

  ret = setvbuf(stream, NULL, _IONBF, 0);
  if (ret < 0)
    {
      printf("setvbuf_test ERROR: "
             "setvbuf(stream, NULL, _IONBF, 0) failed\n");
      ASSERT(false);
    }

  fprintf(stream, "setvbuf_test: Using NO buffering\r\n");

  /* Close the stream.  setvbuf() may only be called AFTER the stream has
   * been opened and BEFORE any operations have been performed on the
   * stream.
   */

  fclose(stream);

  printf("setvbuf_test: Test default FULL buffering\n");

  stream = fopen("/dev/console", "w");
  if (stream == NULL)
    {
      printf("setvbuf_test ERROR: fopen(dev/console, rw) failed\n");
      ASSERT(false);
      return ERROR;
    }

  ret = setvbuf(stream, NULL, _IOFBF, 0);
  if (ret < 0)
    {
      printf("ssetvbuf_test ERROR: "
             "setvbuf(stream, NULL, _IOFBF, 0) failed\n");
      ASSERT(false);
    }

  fprintf(stream, "setvbuf_test: Using default FULL buffering\r\n");

  /* Close the stream.  setvbuf() may only be called AFTER the stream has
   * been opened and BEFORE any operations have been performed on the
   * stream.
   */

  fclose(stream);

  printf("setvbuf_test: Test FULL buffering, buffer size 64\n");

  stream = fopen("/dev/console", "w");
  if (stream == NULL)
    {
      printf("setvbuf_test ERROR: fopen(dev/console, rw) failed\n");
      ASSERT(false);
      return ERROR;
    }

  ret = setvbuf(stream, NULL, _IOFBF, 64);
  if (ret < 0)
    {
      printf("ssetvbuf_test ERROR: "
             "setvbuf(stream, NULL, _IOFBF, 64) failed\n");
      ASSERT(false);
    }

  fprintf(stream, "setvbuf_test: Using FULL buffering, buffer size 64\r\n");

  /* Close the stream.  setvbuf() may only be called AFTER the stream has
   * been opened and BEFORE any operations have been performed on the
   * stream.
   */

  fclose(stream);

  printf("setvbuf_test: Test FULL buffering, pre-allocated buffer\n");

  stream = fopen("/dev/console", "w");
  if (stream == NULL)
    {
      printf("setvbuf_test ERROR: fopen(dev/console, rw) failed\n");
      ASSERT(false);
      return ERROR;
    }

  ret = setvbuf(stream, buffer, _IOFBF, 64);
  if (ret < 0)
    {
      printf("ssetvbuf_test ERROR: "
             "setvbuf(stream, buffer, _IOFBF, 64) failed\n");
      ASSERT(false);
    }

  fprintf(stream,
          "setvbuf_test: Using FULL buffering, pre-allocated buffer\r\n");

  /* Close the stream.  setvbuf() may only be called AFTER the stream has
   * been opened and BEFORE any operations have been performed on the
   * stream.
   */

  fclose(stream);

  printf("setvbuf_test: Test LINE buffering, buffer size 64\n");

  stream = fopen("/dev/console", "w");
  if (stream == NULL)
    {
      printf("setvbuf_test ERROR: fopen(dev/console, rw) failed\n");
      ASSERT(false);
      return ERROR;
    }

  ret = setvbuf(stream, NULL, _IOLBF, 64);
  if (ret < 0)
    {
      printf("setvbuf_test ERROR: "
             "setvbuf(stream, NULL, _IOLBF, 64) failed\n");
      ASSERT(false);
    }

  fprintf(stream, "setvbuf_test: Using LINE buffering, buffer size 64\r\n");

  /* Close the stream.  setvbuf() may only be called AFTER the stream has
   * been opened and BEFORE any operations have been performed on the
   * stream.
   */

  fclose(stream);

  printf("setvbuf_test: Test FULL buffering, pre-allocated buffer\n");

  stream = fopen("/dev/console", "w");
  if (stream == NULL)
    {
      printf("setvbuf_test ERROR: fopen(dev/console, rw) failed\n");
      ASSERT(false);
      return ERROR;
    }

  ret = setvbuf(stream, buffer, _IOLBF, 64);
  if (ret < 0)
    {
      printf("setvbuf_test ERROR: "
             "setvbuf(stream, buffer, _IOLBF, 64) failed\n");
      ASSERT(false);
    }

  fprintf(stream,
          "setvbuf_test: Using FULL buffering, pre-allocated buffer\r\n");

  fclose(stream);

  /* Nobody changed the buffering of stderr yet */

  printf("setvbuf_test: Test that stderr is not buffered\n");

  if (__fbufsize(stderr) != 0)
    {
      printf("setvbuf_test ERROR: stderr has a buffer of %zu bytes\n",
             __fbufsize(stderr));
      ASSERT(false);
      return ERROR;
    }

  return 0;
}

#endif /* CONFIG_STDIO_DISABLE_BUFFERING */
