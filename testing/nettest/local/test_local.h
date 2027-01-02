/****************************************************************************
 * apps/testing/nettest/local/test_local.h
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

#ifndef __APPS_TESTING_NETTEST_LOCAL_TEST_LOCAL_H
#define __APPS_TESTING_NETTEST_LOCAL_TEST_LOCAL_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/compiler.h>

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

/****************************************************************************
 * Name: test_local_group_setup
 ****************************************************************************/

int test_local_group_setup(FAR void **state);

/****************************************************************************
 * Name: test_local_group_teardown
 ****************************************************************************/

int test_local_group_teardown(FAR void **state);

/****************************************************************************
 * Name: test_local_scm_rights
 ****************************************************************************/

void test_local_scm_rights(FAR void **state);

/****************************************************************************
 * Name: test_local_accept_rcvtimeo
 ****************************************************************************/

void test_local_accept_rcvtimeo(FAR void **state);

/****************************************************************************
 * Name: test_local_listen_connected
 ****************************************************************************/

void test_local_listen_connected(FAR void **state);

/****************************************************************************
 * Name: test_local_pollhup_*
 ****************************************************************************/

void test_local_pollhup_close(FAR void **state);
void test_local_pollhup_shutdown(FAR void **state);

/****************************************************************************
 * Name: test_local_recv_*
 ****************************************************************************/

int test_local_recv_setup(FAR void **state);
int test_local_recv_teardown(FAR void **state);
void test_local_recv_dontwait_close(FAR void **state);
void test_local_recv_dontwait_shutdown(FAR void **state);
void test_local_recv_dontwait_accept(FAR void **state);
void test_local_recv_nonblock_close(FAR void **state);
void test_local_recv_dontwait_peek(FAR void **state);
void test_local_recv_dontwait_iov(FAR void **state);
void test_local_recv_peek_length(FAR void **state);
void test_local_recv_nonblock_peek(FAR void **state);

/****************************************************************************
 * Name: test_local_peercred_*
 ****************************************************************************/

void test_local_peercred_pair(FAR void **state);
void test_local_peercred_unconn(FAR void **state);
void test_local_peercred_listen(FAR void **state);
void test_local_peercred_fork(FAR void **state);
void test_local_peercred_accept(FAR void **state);

/****************************************************************************
 * Name: test_local_scm_lost_*
 ****************************************************************************/

void test_local_scm_lost_descriptor(FAR void **state);
void test_local_scm_lost_buffer(FAR void **state);
void test_local_scm_lost_socket(FAR void **state);
void test_local_scm_lost_peek(FAR void **state);
void test_local_scm_lost_close(FAR void **state);
void test_local_scm_lost_accept(FAR void **state);
void test_local_scm_lost_nested(FAR void **state);
void test_local_scm_lost_send(FAR void **state);

#endif /* __APPS_TESTING_NETTEST_LOCAL_TEST_LOCAL_H */
