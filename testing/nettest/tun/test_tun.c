/****************************************************************************
 * apps/testing/nettest/tun/test_tun.c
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

#include <setjmp.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <cmocka.h>

#include "test_tun.h"

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  const struct CMUnitTest tun_tests[] =
    {
#if defined(CONFIG_NET_UDP) && defined(CONFIG_NET_LOOPBACK) && \
    defined(CONFIG_NET_TCPBACKLOG)
      cmocka_unit_test_setup_teardown(test_tun_unread_short,
                                      test_tun_unread_setup,
                                      test_tun_unread_teardown),
      cmocka_unit_test_setup_teardown(test_tun_unread_long,
                                      test_tun_unread_setup,
                                      test_tun_unread_teardown),
#endif
#ifdef CONFIG_NET_ARP
      cmocka_unit_test_setup_teardown(test_tun_neigh_dontwait4,
                                      test_tun_neigh_setup,
                                      test_tun_neigh_teardown),
      cmocka_unit_test_setup_teardown(test_tun_neigh_nonblock4,
                                      test_tun_neigh_setup,
                                      test_tun_neigh_teardown),
      cmocka_unit_test_setup_teardown(test_tun_neigh_wait4,
                                      test_tun_neigh_setup,
                                      test_tun_neigh_teardown),
      cmocka_unit_test_setup_teardown(test_tun_neigh_flood4,
                                      test_tun_neigh_setup,
                                      test_tun_neigh_teardown),
      cmocka_unit_test_setup_teardown(test_tun_neigh_full4,
                                      test_tun_neigh_setup,
                                      test_tun_neigh_teardown),
#endif
#ifdef CONFIG_NET_ICMPv6
      cmocka_unit_test_setup_teardown(test_tun_neigh_dontwait6,
                                      test_tun_neigh_setup,
                                      test_tun_neigh_teardown),
      cmocka_unit_test_setup_teardown(test_tun_neigh_nonblock6,
                                      test_tun_neigh_setup,
                                      test_tun_neigh_teardown),
      cmocka_unit_test_setup_teardown(test_tun_neigh_wait6,
                                      test_tun_neigh_setup,
                                      test_tun_neigh_teardown),
      cmocka_unit_test_setup_teardown(test_tun_neigh_flood6,
                                      test_tun_neigh_setup,
                                      test_tun_neigh_teardown),
#endif
      cmocka_unit_test_setup_teardown(test_tun_tcp_connect_again,
                                      test_tun_tcp_client_setup,
                                      test_tun_tcp_teardown),
#ifndef CONFIG_DISABLE_ALL_SIGNALS
      cmocka_unit_test_setup_teardown(test_tun_tcp_connect_intr,
                                      test_tun_tcp_client_setup,
                                      test_tun_tcp_teardown),
#endif
      cmocka_unit_test_setup_teardown(test_tun_tcp_close_lastack,
                                      test_tun_tcp_client_setup,
                                      test_tun_tcp_teardown),
      cmocka_unit_test_setup_teardown(test_tun_tcp_close_closing,
                                      test_tun_tcp_client_setup,
                                      test_tun_tcp_teardown),
      cmocka_unit_test_setup_teardown(test_tun_fin_data,
                                      test_tun_fin_setup,
                                      test_tun_fin_teardown),
      cmocka_unit_test_setup_teardown(test_tun_fin_waitall,
                                      test_tun_fin_setup,
                                      test_tun_fin_teardown),
      cmocka_unit_test_setup_teardown(test_tun_fin_noiob,
                                      test_tun_fin_setup,
                                      test_tun_fin_teardown),
      cmocka_unit_test_setup_teardown(test_tun_fin_noiob_halfclose,
                                      test_tun_fin_setup,
                                      test_tun_fin_teardown),
      cmocka_unit_test_setup_teardown(test_tun_fin_noiob_wait,
                                      test_tun_fin_setup,
                                      test_tun_fin_teardown),
      cmocka_unit_test_setup_teardown(test_tun_fin_wait1,
                                      test_tun_fin_setup,
                                      test_tun_fin_teardown),
      cmocka_unit_test_setup_teardown(test_tun_fin_wait1_ack,
                                      test_tun_fin_setup,
                                      test_tun_fin_teardown),
      cmocka_unit_test_setup_teardown(test_tun_fin_wait2,
                                      test_tun_fin_setup,
                                      test_tun_fin_teardown),
      cmocka_unit_test_setup_teardown(test_tun_fin_closed1,
                                      test_tun_fin_setup,
                                      test_tun_fin_teardown),
      cmocka_unit_test_setup_teardown(test_tun_fin_closed2,
                                      test_tun_fin_setup,
                                      test_tun_fin_teardown),
      cmocka_unit_test_setup_teardown(test_tun_fin_gap,
                                      test_tun_fin_setup,
                                      test_tun_fin_teardown),
      cmocka_unit_test_setup_teardown(test_tun_fin_overlap,
                                      test_tun_fin_setup,
                                      test_tun_fin_teardown),
      cmocka_unit_test_setup_teardown(test_tun_tcp_lossy,
                                      test_tun_tcp_setup,
                                      test_tun_tcp_teardown),
      cmocka_unit_test_setup_teardown(test_tun_tcp_partack,
                                      test_tun_tcp_setup,
                                      test_tun_tcp_teardown),
#ifdef CONFIG_NET_TCP_WRITE_BUFFERS
      cmocka_unit_test_setup_teardown(test_tun_tcp_rexmit_noiob,
                                      test_tun_tcp_client_setup,
                                      test_tun_tcp_teardown),
#endif
      cmocka_unit_test_setup_teardown(test_tun_signal_read,
                                      test_tun_signal_setup,
                                      test_tun_signal_teardown),
      cmocka_unit_test_setup_teardown(test_tun_signal_write,
                                      test_tun_signal_setup,
                                      test_tun_signal_teardown),
    };

  return cmocka_run_group_tests(tun_tests, NULL, NULL);
}
