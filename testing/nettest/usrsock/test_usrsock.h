/****************************************************************************
 * apps/testing/nettest/usrsock/test_usrsock.h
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

#ifndef __APPS_TESTING_NETTEST_USRSOCK_TEST_USRSOCK_H
#define __APPS_TESTING_NETTEST_USRSOCK_TEST_USRSOCK_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <netinet/in.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define TEST_USRSOCK_TIMEOUT 5000 /* ms, time for an event that must come */

/****************************************************************************
 * Public Types
 ****************************************************************************/

struct test_usrsock_state_s
{
  struct sockaddr_in addr;  /* Of the listener */
  int listener;
  int client;               /* Connected to peer */
  int peer;                 /* Accepted from the listener */
  int fd;                   /* The socket that a test case adds */
};

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

/****************************************************************************
 * Name: test_usrsock_setup
 *
 * Description:
 *   Create a listener on the loopback address of the daemon, and one
 *   connection to it.
 *
 ****************************************************************************/

int test_usrsock_setup(FAR void **state);

/****************************************************************************
 * Name: test_usrsock_teardown
 ****************************************************************************/

int test_usrsock_teardown(FAR void **state);

/****************************************************************************
 * Name: test_usrsock_listen
 *
 * Description:
 *   Bind a socket to a free port of the loopback address of the daemon and
 *   listen.  Return the address in addr.
 *
 ****************************************************************************/

void test_usrsock_listen(int fd, FAR struct sockaddr_in *addr);

/****************************************************************************
 * Name: Test cases
 ****************************************************************************/

void test_usrsock_poll_listen(FAR void **state);
void test_usrsock_poll_connect(FAR void **state);
void test_usrsock_poll_twice(FAR void **state);

#endif /* __APPS_TESTING_NETTEST_USRSOCK_TEST_USRSOCK_H */
