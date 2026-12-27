/****************************************************************************
 * apps/testing/nettest/bindtodev/test_bindtodev.h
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

#ifndef __APPS_TESTING_NETTEST_BINDTODEV_TEST_BINDTODEV_H
#define __APPS_TESTING_NETTEST_BINDTODEV_TEST_BINDTODEV_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <stdbool.h>
#include <stdint.h>
#include <net/if.h>
#include <sys/socket.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define BINDTODEV_NTUN      2        /* TUN devices */
#define BINDTODEV_NSOCK     4        /* Sockets that the teardown closes */

/* TCP flags */

#define BINDTODEV_SYN       0x02
#define BINDTODEV_RST       0x04
#define BINDTODEV_ACK       0x10

#define BINDTODEV_WAIT_MS   3000     /* For what must come */

/****************************************************************************
 * Public Types
 ****************************************************************************/

struct bindtodev_s
{
  sa_family_t family;                      /* AF_INET or AF_INET6 */
  uint16_t    port;                        /* The local port of the case */
  uint16_t    pport;                       /* The last port of a peer */
  int         tun[BINDTODEV_NTUN];         /* The TUN devices */
  char        ifname[BINDTODEV_NTUN][IFNAMSIZ];
  int         sd[BINDTODEV_NSOCK];
  uint8_t     pkt[CONFIG_NET_TUN_PKTSIZE];
};

/* A TCP connection from a peer that the program plays */

struct bindtodev_peer_s
{
  int         dev;                         /* The TUN device of the peer */
  uint16_t    pport;                       /* The port of the peer */
  uint32_t    seq;                         /* The next byte of the peer */
  uint32_t    ack;                         /* The next byte that it expects */
};

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

/* Setup and teardown of a case */

int test_bindtodev_setup_ipv4(FAR void **state);
int test_bindtodev_setup_ipv6(FAR void **state);
int test_bindtodev_setup_tap_ipv4(FAR void **state);
int test_bindtodev_setup_tap_ipv6(FAR void **state);
int test_bindtodev_teardown(FAR void **state);

/* Helper functions (test_bindtodev_common.c) */

int test_bindtodev_host(FAR struct bindtodev_s *st, int dev, int host,
                        FAR uint8_t *addr);
void test_bindtodev_addr(FAR struct bindtodev_s *st, int dev, uint16_t port,
                         FAR struct sockaddr_storage *addr,
                         FAR socklen_t *addrlen);
int test_bindtodev_socket(FAR struct bindtodev_s *st, int type);
void test_bindtodev_close(FAR struct bindtodev_s *st, int sd);
int test_bindtodev_option(int sd, FAR const char *ifname);
int test_bindtodev_bind(FAR struct bindtodev_s *st, int sd);
int test_bindtodev_listener(FAR struct bindtodev_s *st,
                            FAR const char *ifname);
FAR uint8_t *test_bindtodev_header(FAR struct bindtodev_s *st);
void test_bindtodev_inject(FAR struct bindtodev_s *st, int dev, int proto,
                           FAR const uint8_t *src, FAR const uint8_t *dest,
                           int len);
FAR const uint8_t *test_bindtodev_reply(FAR struct bindtodev_s *st, int dev,
                                        int proto, int timeout_ms);

/* The cases */

void test_bindtodev_tcp_device(FAR void **state);
void test_bindtodev_tcp_two(FAR void **state);
void test_bindtodev_tcp_order(FAR void **state);
void test_bindtodev_tcp_late(FAR void **state);
void test_bindtodev_tcp_change(FAR void **state);
void test_bindtodev_tcp_pending(FAR void **state);
void test_bindtodev_tcp_close(FAR void **state);
void test_bindtodev_tcp_backlog(FAR void **state);
void test_bindtodev_tcp_local(FAR void **state);
void test_bindtodev_tcp_loopback(FAR void **state);

void test_bindtodev_connect_route(FAR void **state);
void test_bindtodev_connect_order(FAR void **state);
void test_bindtodev_connect_lo(FAR void **state);
void test_bindtodev_connect_gone(FAR void **state);
void test_bindtodev_connect_resolve(FAR void **state);

void test_bindtodev_udp_unicast(FAR void **state);
void test_bindtodev_udp_multicast(FAR void **state);
void test_bindtodev_udp_broadcast(FAR void **state);

#endif /* __APPS_TESTING_NETTEST_BINDTODEV_TEST_BINDTODEV_H */
