/****************************************************************************
 * apps/testing/nettest/udp/test_udp_procfs.c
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

#include <errno.h>
#include <fcntl.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <cmocka.h>
#include <sys/socket.h>

#include "test_udp.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#if defined(CONFIG_FS_PROCFS) && !defined(CONFIG_FS_PROCFS_EXCLUDE_NET) && \
    defined(CONFIG_NET_STATISTICS)
#  define TEST_UDP_PROCFS 1
#endif

#define TEST_UDP_PROCFS_PATH "/proc/net/udp"
#define TEST_UDP_PROCFS_BUF  1024

/****************************************************************************
 * Private Functions
 ****************************************************************************/

#ifdef TEST_UDP_PROCFS

/****************************************************************************
 * Name: test_udp_procfs_words
 *
 * Description:
 *   The number of words, separated by spaces, in the line at 'line' (up
 *   to its '\n').
 *
 ****************************************************************************/

static int test_udp_procfs_words(FAR const char *line)
{
  bool word = false;
  int n = 0;

  for (; *line != '\0' && *line != '\n'; line++)
    {
      if (*line == ' ')
        {
          word = false;
        }
      else if (!word)
        {
          word = true;
          n++;
        }
    }

  return n;
}

#endif

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_udp_procfs_columns
 *
 * Description:
 *   Each line of /proc/net/udp has a value for each column of the header,
 *   and one line has the bound port.  The header has one word more:
 *   "UDP sl" is the column of "<n>:".
 *
 ****************************************************************************/

void test_udp_procfs_columns(FAR void **state)
{
#ifdef TEST_UDP_PROCFS
  char buf[TEST_UDP_PROCFS_BUF];
  FAR char *line;
  FAR char *end;
  char lport[16];
  bool found = false;
  int columns;
  int lines = 0;
  int port = TEST_UDP_PORT + 50;
  size_t len = 0;
  ssize_t n;
  int err;
  int fd;
  int sd;

  sd = test_udp_socket(state, AF_INET, SOCK_DGRAM, -1, false);
  assert_return_code(test_udp_bind(sd, AF_INET, port, &err), err);

  /* procfs can be configured but not mounted at /proc */

  fd = open(TEST_UDP_PROCFS_PATH, O_RDONLY | O_CLOEXEC);
  if (fd < 0 && errno == ENOENT)
    {
      skip();
    }

  assert_return_code(fd, errno);

  while (len < sizeof(buf) - 1 &&
         (n = read(fd, buf + len, sizeof(buf) - 1 - len)) > 0)
    {
      len += n;
    }

  close(fd);
  assert_true(len > 0);
  buf[len] = '\0';

  assert_int_equal(strncmp(buf, "UDP", 3), 0);
  columns = test_udp_procfs_words(buf) - 1;

  /* A last line without its '\n' did not fit in the buffer.  The line of
   * the socket has the local port in decimal after a ':', padded with
   * spaces.
   */

  snprintf(lport, sizeof(lport), ":%d ", port);
  end = strchr(buf, '\n');
  assert_non_null(end);
  for (line = end + 1; (end = strchr(line, '\n')) != NULL; line = end + 1)
    {
      assert_int_equal(test_udp_procfs_words(line), columns);
      *end  = '\0';
      found = found || strstr(line, lport) != NULL;
      lines++;
    }

  assert_true(lines > 0);
  assert_true(found);
#else
  skip();
#endif
}
