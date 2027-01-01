/****************************************************************************
 * apps/testing/libc/fopencookie/fopencookie.c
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
#include <unistd.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <errno.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define BUF_SIZE 32

/* fopencookie_signal_test() needs signal handlers, alarm() and a stream
 * buffer.
 */

#if defined(CONFIG_ENABLE_ALL_SIGNALS) && \
    !defined(CONFIG_DISABLE_POSIX_TIMERS) && \
    !defined(CONFIG_STDIO_DISABLE_BUFFERING)
#  define FOPENCOOKIE_SIGNAL_TEST
#endif

/****************************************************************************
 * Private data
 ****************************************************************************/

struct my_cookie
{
  char   *buf;
  size_t  endpos;
  size_t  bufsize;
  off_t   offset;
};

static const char correctbuf[] = "abcdefghijklmnopqrstuvwxyz";

#ifdef FOPENCOOKIE_SIGNAL_TEST
static volatile sig_atomic_t g_raised;
static volatile sig_atomic_t g_handled;
#endif

/****************************************************************************
 * Private Functions
 ****************************************************************************/

ssize_t fopencookie_write_hook(void *c, const char *buf, size_t size)
{
  char *new_buff;
  off_t realloc_size;
  struct my_cookie *cookie = (struct my_cookie *)c;

  DEBUGASSERT(c != NULL);

  if (size + cookie->offset > cookie->bufsize)
    {
      realloc_size = size + cookie->offset - cookie->bufsize + 1;
      new_buff = realloc(cookie->buf, realloc_size);
      if (new_buff == NULL)
        {
          fprintf(stderr, "ERROR: Cannot reallocate memory!\n");
          return -1;
        }

      cookie->buf = new_buff;
      cookie->bufsize = realloc_size;
    }

  memcpy(cookie->buf + cookie->offset, buf, size);

  cookie->offset += size;
  if (cookie->offset > cookie->endpos)
    {
      cookie->endpos = cookie->offset;
    }

  return size;
}

ssize_t fopencookie_read_hook(void *c, char *buf, size_t size)
{
  struct my_cookie *cookie = (struct my_cookie *)c;

  if (cookie->offset + size > cookie->endpos)
    {
      size = cookie->endpos - cookie->offset;
    }

  if (size < 0)
    {
      size = 0;
    }

  memcpy(buf, cookie->buf + cookie->offset, size);

  cookie->offset += size;
  return size;
}

off_t fopencookie_seek_hook(void *c, off_t *offset, int whence)
{
  off_t new_offset;
  struct my_cookie *cookie = (struct my_cookie *)c;

  if (whence == SEEK_SET)
    {
      new_offset = *offset;
    }

  else if (whence == SEEK_END)
    {
      new_offset = cookie->endpos + *offset;
    }

  else if (whence == SEEK_CUR)
    {
      new_offset = cookie->offset + *offset;
    }

  else
    {
      return -1;
    }

  if (new_offset < 0)
    {
      return -1;
    }

  cookie->offset = new_offset;
  *offset = new_offset;
  return new_offset;
}

int fopencookie_close_hook(void *c)
{
  struct my_cookie *cookie = (struct my_cookie *)c;

  cookie->bufsize = 0;

  return OK;
}

/****************************************************************************
 * Name: fopencookie_write_test
 ****************************************************************************/

static int fopencookie_write_test(FILE *stream)
{
  int n;

  n = fputs(correctbuf, stream);
  if (n < 0)
    {
      printf("fopencookie_write_test: fputs failed: %d\n", -errno);
      return -1;
    }

  printf("fopencookie_write_test: written buffer: %.*s\n", n, correctbuf);
  printf("fopencookie_write_test: successful\n");
  return 0;
}

#ifndef CONFIG_STDIO_DISABLE_BUFFERING
/****************************************************************************
 * Name: partial_write
 ****************************************************************************/

static ssize_t partial_write(FAR void *c, FAR const char *buf, size_t size)
{
  FAR struct my_cookie *cookie = c;
  size_t space = cookie->bufsize - cookie->endpos;

  if (space == 0)
    {
      errno = EAGAIN;
      return -1;
    }

  if (size > space)
    {
      size = space;
    }

  memcpy(cookie->buf + cookie->endpos, buf, size);
  cookie->endpos += size;
  return size;
}

/****************************************************************************
 * Name: fopencookie_flush_test
 ****************************************************************************/

static int fopencookie_flush_test(void)
{
  char output[8];
  char buffer[BUF_SIZE];
  FAR FILE *stream;
  int ret = -1;
  cookie_io_functions_t funcs =
    {
      .write = partial_write
    };

  struct my_cookie cookie =
    {
      .buf = output,
      .bufsize = 2
    };

  stream = fopencookie(&cookie, "w", funcs);
  if (stream == NULL)
    {
      return -1;
    }

  /* Accept two bytes, then block until the retry. */

  if (setvbuf(stream, buffer, _IOFBF, sizeof(buffer)) == 0 &&
      fwrite("ABCDEF", 1, 6, stream) == 6 &&
      fflush(stream) == EOF && errno == EAGAIN && ferror(stream) &&
      cookie.endpos == 2)
    {
      clearerr(stream);
      cookie.bufsize = sizeof(output);
      if (fflush(stream) == 0 && cookie.endpos == 6 &&
          memcmp(output, "ABCDEF", 6) == 0)
        {
          ret = 0;
        }
    }

  fclose(stream);
  if (ret < 0)
    {
      printf("fopencookie_flush_test: expected ABCDEF, got %.*s\n",
             (int)cookie.endpos, output);
    }

  return ret;
}
#endif

/****************************************************************************
 * Name: partial_read
 ****************************************************************************/

static ssize_t partial_read(FAR void *c, FAR char *buf, size_t size)
{
  FAR struct my_cookie *cookie = c;

  if (cookie->offset == cookie->endpos)
    {
      errno = EAGAIN;
      return -1;
    }

  return fopencookie_read_hook(c, buf, size);
}

/****************************************************************************
 * Name: fopencookie_partial_read_test
 ****************************************************************************/

static int fopencookie_partial_read_test(size_t bufsize)
{
  char input[] = "ABCD";
  char output[4];
  FAR FILE *stream;
  int ret = -1;
  cookie_io_functions_t funcs =
    {
      .read = partial_read
    };

  struct my_cookie cookie =
    {
      .buf = input,
      .endpos = 2
    };

  stream = fopencookie(&cookie, "r", funcs);
  if (stream == NULL)
    {
      return -1;
    }

#ifndef CONFIG_STDIO_DISABLE_BUFFERING
  if (setvbuf(stream, NULL, bufsize ? _IOFBF : _IONBF, bufsize) != 0)
    {
      fclose(stream);
      return -1;
    }
#endif

  /* Retry after EAGAIN without clearing the error indicator. */

  errno = 0;
  if (fread(output, 2, 2, stream) == 1 && errno == EAGAIN &&
      ferror(stream) && !feof(stream))
    {
      cookie.endpos = 4;
      if (fread(output + 2, 1, 2, stream) == 2 &&
          memcmp(output, input, 4) == 0)
        {
          ret = 0;
        }
    }

  if (ret < 0)
    {
      printf("partial read: bufsize=%zu feof=%d ferror=%d\n",
             bufsize, feof(stream), ferror(stream));
    }

  fclose(stream);
  return ret;
}

/****************************************************************************
 * Name: fopencookie_write_test
 ****************************************************************************/

static int fopencookie_read_test(FILE *stream)
{
  int n;
  int endpos;
  char buf[256];

  fseek(stream, 0, SEEK_END);
  endpos = ftell(stream);
  fseek(stream, 0, SEEK_SET);

  n = fread(buf, 1, endpos, stream);

  for (int i = 0; i < n; i++)
    {
      if (correctbuf[i] != buf[i])
        {
          printf("fopencookie_write_test: error %d got %c, expected %c\n", i,
                 buf[i], correctbuf[i]);
          return -1;
        }
    }

  printf("fopencookie_read_test: read buffer: %.*s\n", n, correctbuf);
  printf("fopencookie_read_test: successful\n");
  return 0;
}

/****************************************************************************
 * Name: fopencookie_seek_test
 ****************************************************************************/

static int fopencookie_seek_test(FILE *stream)
{
  int endpos;
  int i;
  int n;
  char buf[1];

  fseek(stream, 0, SEEK_END);
  endpos = ftell(stream);
  fseek(stream, 0, SEEK_SET);

  for (i = 0; i < endpos; i += 2)
    {
      fseek(stream, i, SEEK_SET);
      n = fread(buf, 1, 1, stream);
      if (n != 1)
        {
          printf("fopencookie_seek_test: read at %i failed\n", i);
        }

      if (correctbuf[i] != buf[0])
        {
          printf("fopencookie_seek_test: error %d got %c, expected %c\n", i,
                 buf[0], correctbuf[i]);
          return -1;
        }

      printf("fopencookie_seek_test: pos %d, char %c\n", i, buf[i]);
    }

  printf("fopencookie_seek_test: successful\n");

  fseek(stream, 0, SEEK_SET);
  return 0;
}

#ifdef FOPENCOOKIE_SIGNAL_TEST
/****************************************************************************
 * Name: fopencookie_raise_hook
 *
 * Description:
 *   A write function that raises SIGUSR1 on its first call.
 *
 ****************************************************************************/

static ssize_t fopencookie_raise_hook(void *c, const char *buf, size_t size)
{
  if (!g_raised)
    {
      g_raised = 1;
      raise(SIGUSR1);
    }

  return size;
}

/****************************************************************************
 * Name: fopencookie_flush_handler
 *
 * Description:
 *   The handler of SIGUSR1.  It interrupts a flush of all streams, which
 *   holds the lock of the stream list, and flushes all streams again.
 *
 ****************************************************************************/

static void fopencookie_flush_handler(int signo)
{
  if (fflush(NULL) == 0)
    {
      g_handled = 1;
    }
}

/****************************************************************************
 * Name: fopencookie_alarm_handler
 ****************************************************************************/

static void fopencookie_alarm_handler(int signo)
{
  static const char msg[] =
    "fopencookie_signal_test: ERROR fflush(NULL) in a signal handler "
    "waits\n";

  write(STDOUT_FILENO, msg, sizeof(msg) - 1);
  _exit(EXIT_FAILURE);
}

/****************************************************************************
 * Name: fopencookie_signal_test
 *
 * Description:
 *   A signal handler that calls fflush(NULL) during fflush(NULL) of the
 *   same thread.  It must not wait for ever.  SIGALRM ends the test if it
 *   does.
 *
 ****************************************************************************/

static int fopencookie_signal_test(void)
{
  cookie_io_functions_t funcs =
    {
      .write = fopencookie_raise_hook
    };

  struct sigaction act;
  struct sigaction oldusr1;
  struct sigaction oldalrm;
  FILE *stream;
  int ret = 0;

  stream = fopencookie(NULL, "w", funcs);
  if (stream == NULL)
    {
      printf("fopencookie_signal_test: fopencookie failed: %d\n", errno);
      return -1;
    }

  setvbuf(stream, NULL, _IOFBF, BUF_SIZE);
  fputc('x', stream);

  memset(&act, 0, sizeof(act));
  act.sa_handler = fopencookie_flush_handler;
  sigaction(SIGUSR1, &act, &oldusr1);
  act.sa_handler = fopencookie_alarm_handler;
  sigaction(SIGALRM, &act, &oldalrm);

  g_raised = 0;
  g_handled = 0;
  alarm(5);

  if (fflush(NULL) != 0)
    {
      printf("fopencookie_signal_test: fflush failed: %d\n", errno);
      ret = -1;
    }

  alarm(0);
  sigaction(SIGALRM, &oldalrm, NULL);
  sigaction(SIGUSR1, &oldusr1, NULL);
  fclose(stream);

  if (!g_raised || !g_handled)
    {
      printf("fopencookie_signal_test: ERROR the handler did not flush: "
             "raised %d, handled %d\n", g_raised, g_handled);
      ret = -1;
    }

  if (ret == 0)
    {
      printf("fopencookie_signal_test: successful\n");
    }

  return ret;
}
#endif

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  int ret;
  FILE *stream;
  struct my_cookie mycookie;
  cookie_io_functions_t cookie_funcs =
    {
      .read  = fopencookie_read_hook,
      .write = fopencookie_write_hook,
      .seek  = fopencookie_seek_hook,
      .close = fopencookie_close_hook
    };

  /* Set up the cookie before calling fopencookie(). */

  mycookie.buf = malloc(BUF_SIZE);
  if (mycookie.buf == NULL)
    {
      printf("Could not allocate memory for cookie.\n");
      return -1;
    }

  mycookie.bufsize = BUF_SIZE;
  mycookie.offset = 0;
  mycookie.endpos = 0;

  stream = fopencookie(&mycookie, "w+", cookie_funcs);
  if (stream == NULL)
    {
      free(mycookie.buf);
      return -1;
    }

  ret = fopencookie_write_test(stream);
  if (ret < 0)
    {
      goto fopencookie_ret;
    }

  ret = fopencookie_read_test(stream);
  if (ret < 0)
    {
      goto fopencookie_ret;
    }

  ret = fopencookie_seek_test(stream);
  if (ret < 0)
    {
      goto fopencookie_ret;
    }

#ifdef FOPENCOOKIE_SIGNAL_TEST
  ret = fopencookie_signal_test();
  if (ret < 0)
    {
      goto fopencookie_ret;
    }
#endif

#ifndef CONFIG_STDIO_DISABLE_BUFFERING
  ret = fopencookie_flush_test();
  if (ret < 0)
    {
      goto fopencookie_ret;
    }
#endif

  ret = fopencookie_partial_read_test(0);
#ifndef CONFIG_STDIO_DISABLE_BUFFERING
  /* Exercise direct reads and buffer refills. */

  ret |= fopencookie_partial_read_test(1);
  ret |= fopencookie_partial_read_test(BUF_SIZE);
#endif

  if (ret < 0)
    {
      goto fopencookie_ret;
    }

  printf("fopencokie tests were successful.\n");

fopencookie_ret:
  fclose(stream);
  free(mycookie.buf);

  return ret;
}
