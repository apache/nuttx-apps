/****************************************************************************
 * apps/testing/nettest/usrsock/test_usrsock_common.c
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

#include <errno.h>
#include <netinet/in.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include <cmocka.h>

#include "test_usrsock.h"

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_usrsock_listen
 ****************************************************************************/

void test_usrsock_listen(int fd, FAR struct sockaddr_in *addr)
{
  socklen_t addrlen = sizeof(*addr);

  memset(addr, 0, sizeof(*addr));
  addr->sin_family      = AF_INET;
  addr->sin_addr.s_addr = htonl(INADDR_LOOPBACK);

  assert_return_code(bind(fd, (FAR struct sockaddr *)addr, addrlen), errno);
  assert_return_code(listen(fd, 2), errno);
  assert_return_code(getsockname(fd, (FAR struct sockaddr *)addr,
                                 &addrlen), errno);
}

/****************************************************************************
 * Name: test_usrsock_setup
 ****************************************************************************/

int test_usrsock_setup(FAR void **state)
{
  FAR struct test_usrsock_state_s *st = malloc(sizeof(*st));

  assert_non_null(st);
  st->listener = -1;
  st->client   = -1;
  st->peer     = -1;
  st->fd       = -1;
  *state       = st;

  st->listener = socket(AF_INET, SOCK_STREAM, 0);
  assert_return_code(st->listener, errno);
  test_usrsock_listen(st->listener, &st->addr);

  st->client = socket(AF_INET, SOCK_STREAM, 0);
  assert_return_code(st->client, errno);
  assert_return_code(connect(st->client, (FAR struct sockaddr *)&st->addr,
                             sizeof(st->addr)), errno);

  st->peer = accept(st->listener, NULL, NULL);
  assert_return_code(st->peer, errno);
  return 0;
}

/****************************************************************************
 * Name: test_usrsock_teardown
 ****************************************************************************/

int test_usrsock_teardown(FAR void **state)
{
  FAR struct test_usrsock_state_s *st = *state;
  int fds[4];
  int i;

  fds[0] = st->fd;
  fds[1] = st->peer;
  fds[2] = st->client;
  fds[3] = st->listener;

  for (i = 0; i < 4; i++)
    {
      if (fds[i] >= 0)
        {
          close(fds[i]);
        }
    }

  free(st);
  return 0;
}
