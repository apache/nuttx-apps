/****************************************************************************
 * apps/testing/nettest/tun/test_tun.h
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

#ifndef __APPS_TESTING_NETTEST_TUN_TEST_TUN_H
#define __APPS_TESTING_NETTEST_TUN_TEST_TUN_H

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

/****************************************************************************
 * Name: test_tun_tcp_setup
 ****************************************************************************/

int test_tun_tcp_setup(FAR void **state);

/****************************************************************************
 * Name: test_tun_tcp_client_setup
 ****************************************************************************/

int test_tun_tcp_client_setup(FAR void **state);

/****************************************************************************
 * Name: test_tun_tcp_teardown
 ****************************************************************************/

int test_tun_tcp_teardown(FAR void **state);

/****************************************************************************
 * Name: test_tun_tcp_connect_again
 ****************************************************************************/

void test_tun_tcp_connect_again(FAR void **state);

/****************************************************************************
 * Name: test_tun_tcp_connect_intr
 ****************************************************************************/

void test_tun_tcp_connect_intr(FAR void **state);

/****************************************************************************
 * Name: test_tun_tcp_close_*
 ****************************************************************************/

void test_tun_tcp_close_lastack(FAR void **state);
void test_tun_tcp_close_closing(FAR void **state);

/****************************************************************************
 * Name: test_tun_tcp_rexmit_noiob
 ****************************************************************************/

void test_tun_tcp_rexmit_noiob(FAR void **state);

/****************************************************************************
 * Name: test_tun_tcp_lossy
 ****************************************************************************/

void test_tun_tcp_lossy(FAR void **state);

/****************************************************************************
 * Name: test_tun_tcp_partack
 ****************************************************************************/

void test_tun_tcp_partack(FAR void **state);

/****************************************************************************
 * Name: test_tun_fin_setup
 ****************************************************************************/

int test_tun_fin_setup(FAR void **state);

/****************************************************************************
 * Name: test_tun_fin_teardown
 ****************************************************************************/

int test_tun_fin_teardown(FAR void **state);

/****************************************************************************
 * Name: test_tun_fin_*
 ****************************************************************************/

void test_tun_fin_data(FAR void **state);
void test_tun_fin_waitall(FAR void **state);
void test_tun_fin_noiob(FAR void **state);
void test_tun_fin_noiob_halfclose(FAR void **state);
void test_tun_fin_noiob_wait(FAR void **state);
void test_tun_fin_wait1(FAR void **state);
void test_tun_fin_wait1_ack(FAR void **state);
void test_tun_fin_wait2(FAR void **state);
void test_tun_fin_closed1(FAR void **state);
void test_tun_fin_closed2(FAR void **state);
void test_tun_fin_gap(FAR void **state);
void test_tun_fin_overlap(FAR void **state);

/****************************************************************************
 * Name: test_tun_signal_setup
 ****************************************************************************/

int test_tun_signal_setup(FAR void **state);

/****************************************************************************
 * Name: test_tun_signal_teardown
 ****************************************************************************/

int test_tun_signal_teardown(FAR void **state);

/****************************************************************************
 * Name: test_tun_signal_read
 ****************************************************************************/

void test_tun_signal_read(FAR void **state);

/****************************************************************************
 * Name: test_tun_signal_write
 ****************************************************************************/

void test_tun_signal_write(FAR void **state);

/****************************************************************************
 * Name: test_tun_unread_*
 ****************************************************************************/

int test_tun_unread_setup(FAR void **state);
int test_tun_unread_teardown(FAR void **state);
void test_tun_unread_short(FAR void **state);
void test_tun_unread_long(FAR void **state);

/****************************************************************************
 * Name: test_tun_neigh_setup, test_tun_neigh_teardown
 ****************************************************************************/

int test_tun_neigh_setup(FAR void **state);
int test_tun_neigh_teardown(FAR void **state);

/****************************************************************************
 * Name: test_tun_neigh_*
 *
 * Description:
 *   UDP to a peer on a TAP device whose hardware address is not known, with
 *   ARP (4) and with the Neighbor Discovery of IPv6 (6).
 *
 *   dontwait, nonblock:  A send with MSG_DONTWAIT or O_NONBLOCK asks for the
 *                        address and returns, before the peer answers.
 *   wait:                Any other send waits.
 *   flood:               The datagrams that wait leave I/O buffers for
 *                        others.
 *   full:                So do datagrams that cannot wait, because the ARP
 *                        table has no space.
 *
 ****************************************************************************/

#ifdef CONFIG_NET_ARP
void test_tun_neigh_dontwait4(FAR void **state);
void test_tun_neigh_nonblock4(FAR void **state);
void test_tun_neigh_wait4(FAR void **state);
void test_tun_neigh_flood4(FAR void **state);
void test_tun_neigh_full4(FAR void **state);
#endif

#ifdef CONFIG_NET_ICMPv6
void test_tun_neigh_dontwait6(FAR void **state);
void test_tun_neigh_nonblock6(FAR void **state);
void test_tun_neigh_wait6(FAR void **state);
void test_tun_neigh_flood6(FAR void **state);
#endif

#endif /* __APPS_TESTING_NETTEST_TUN_TEST_TUN_H */
