/****************************************************************************
 * apps/testing/nettest/igmpraw/test_igmpraw.h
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

#ifndef __APPS_TESTING_NETTEST_IGMPRAW_TEST_IGMPRAW_H
#define __APPS_TESTING_NETTEST_IGMPRAW_TEST_IGMPRAW_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>
#include <nuttx/compiler.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/socket.h>
#include <net/if.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define IGMPRAW_PKTSIZE     256

#define IGMPRAW_IFADDR      "10.0.0.1"
#define IGMPRAW_IFADDR2     "10.0.1.1"    /* Second TUN, send cases */
#define IGMPRAW_SRCADDR     "10.0.0.99"
#define IGMPRAW_GROUP       "239.1.2.3"   /* Joined on the TUN device */
#define IGMPRAW_OTHER       "239.9.9.9"   /* Not joined */
#define IGMPRAW_ALLSYSTEMS  "224.0.0.1"

#define IGMPRAW_PROTO_ICMP  1
#define IGMPRAW_PROTO_IGMP  2
#define IGMPRAW_PROTO_UDP   17

#define IGMPRAW_QUERY       0x11
#define IGMPRAW_V2REPORT    0x16

/* IPv4 header with the Router Alert option, as IGMP packets have it */

#define IGMPRAW_IPHDRLEN    24
#define IGMPRAW_LEN         8
#define IGMPRAW_IGMPLEN     (IGMPRAW_IPHDRLEN + IGMPRAW_LEN)

/* The number of raw sockets that one case can have open at a time */

#define IGMPRAW_NRAW        4

/* Time for the stack to process an injected packet, in microseconds */

#define IGMPRAW_INPUT_WAIT  (200 * 1000)

/* The stack answers an IGMP query within 1 s (maximum response time) */

#define IGMPRAW_ANSWER_WAIT (1500 * 1000)

/****************************************************************************
 * Public Types
 ****************************************************************************/

/* The state of one case.  The setup creates the TUN device with the
 * address 10.0.0.1/24 and joins 239.1.2.3 on it; the teardown closes
 * everything, so that a failed case does not change the next one.
 */

struct igmpraw_s
{
  int  tun;                    /* The TUN device: its interface goes with it */
  int  tun2;                   /* A second TUN device, or -1 */
  int  join;                   /* UDP socket that holds the membership */
  int  raw[IGMPRAW_NRAW];      /* The raw sockets of the case */
  char ifname[IFNAMSIZ];       /* Name of the interface */
  char ifname2[IFNAMSIZ];      /* Name of the second interface */
};

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

/****************************************************************************
 * Name: test_igmpraw_setup / test_igmpraw_teardown
 ****************************************************************************/

int test_igmpraw_setup(FAR void **state);
int test_igmpraw_teardown(FAR void **state);

/****************************************************************************
 * Name: test_igmpraw_open
 *
 * Description:
 *   Open a raw socket of a protocol that the teardown closes, and return it
 *   or -errno.
 *
 ****************************************************************************/

int test_igmpraw_open(FAR struct igmpraw_s *fx, int proto);

/****************************************************************************
 * Name: test_igmpraw_tun2
 *
 * Description:
 *   Open a second TUN device with the address 10.0.1.1/24, that the
 *   teardown closes.  Returns 0 or an errno value.
 *
 ****************************************************************************/

int test_igmpraw_tun2(FAR struct igmpraw_s *fx);

/****************************************************************************
 * Name: test_igmpraw_recv / test_igmpraw_count
 *
 * Description:
 *   Receive one packet without waiting: its length or -errno.  Count the
 *   queued packets and the IGMP packets among them.
 *
 ****************************************************************************/

int test_igmpraw_recv(int sd, FAR uint8_t *buf, size_t len,
                      FAR struct sockaddr_storage *from,
                      FAR socklen_t *fromlen, FAR int *msgflags);
int test_igmpraw_count(int sd, FAR int *nigmp);

/****************************************************************************
 * Name: test_igmpraw_igmp / test_igmpraw_udp / test_igmpraw_echo
 *
 * Description:
 *   Build a packet: an IGMPv2 packet (with badsum, the IGMP checksum is
 *   wrong), a UDP packet to a group, and an ICMP echo request to the
 *   address of the TUN device.  Return its length.
 *
 ****************************************************************************/

int test_igmpraw_igmp(FAR uint8_t *pkt, FAR const char *dst, uint8_t type,
                      uint8_t maxresp, FAR const char *group, bool badsum);
int test_igmpraw_udp(FAR uint8_t *pkt, FAR const char *dst);
int test_igmpraw_echo(FAR uint8_t *pkt);

/****************************************************************************
 * Name: test_igmpraw_inject / test_igmpraw_inject_wait
 *
 * Description:
 *   Inject a packet as if it was received on the TUN device, and with
 *   _wait wait for the stack to process it.
 *
 ****************************************************************************/

void test_igmpraw_inject(FAR struct igmpraw_s *fx, FAR const uint8_t *pkt,
                         int len);
void test_igmpraw_inject_wait(FAR struct igmpraw_s *fx,
                              FAR const uint8_t *pkt, int len);

/****************************************************************************
 * Name: test_igmpraw_drain / test_igmpraw_reports / test_igmpraw_replies
 *
 * Description:
 *   Discard what the stack sent out of the TUN device, or count the IGMPv2
 *   reports for the group or the ICMP echo replies among it.
 *
 ****************************************************************************/

void test_igmpraw_drain(FAR struct igmpraw_s *fx);
int test_igmpraw_reports(FAR struct igmpraw_s *fx);
int test_igmpraw_replies(FAR struct igmpraw_s *fx);

/****************************************************************************
 * Name: test_igmpraw_settle
 *
 * Description:
 *   NuttX repeats its report for a joined group once, 1 s after the join.
 *   Let that pass and discard it, so that a report that is counted
 *   afterwards can only be the answer to a query.
 *
 ****************************************************************************/

void test_igmpraw_settle(FAR struct igmpraw_s *fx);

/****************************************************************************
 * Name: test_igmpraw_check_addr
 *
 * Description:
 *   Assert that a source address returned by recvfrom() or recvmsg() has
 *   the length of a struct sockaddr_in, AF_INET, the source address, port 0
 *   and sin_zero cleared, as on Linux.
 *
 ****************************************************************************/

void test_igmpraw_check_addr(FAR const struct sockaddr_storage *ss,
                             socklen_t fromlen);

/****************************************************************************
 * Name: test_igmpraw_iobfree
 *
 * Description:
 *   Let the stack settle, then return the number of free I/O buffers from
 *   /proc/iobinfo, or -1.
 *
 ****************************************************************************/

int test_igmpraw_iobfree(FAR struct igmpraw_s *fx);

/****************************************************************************
 * Name: test_igmpraw_*
 *
 * Description:
 *   The cases.  Each opens its own raw sockets on the device that the setup
 *   made.
 *
 ****************************************************************************/

/* Socket creation and unsupported operations */

void test_igmpraw_create(FAR void **state);
void test_igmpraw_unsupported(FAR void **state);

/* poll() */

void test_igmpraw_poll(FAR void **state);

/* sendto() */

void test_igmpraw_send_query(FAR void **state);
void test_igmpraw_send_ttl(FAR void **state);
void test_igmpraw_send_device(FAR void **state);
void test_igmpraw_send_errors(FAR void **state);

/* Receive and address, filtering and truncation */

void test_igmpraw_receive(FAR void **state);
void test_igmpraw_filter(FAR void **state);
void test_igmpraw_truncate(FAR void **state);

/* Several sockets, and receivers that block */

void test_igmpraw_two(FAR void **state);
void test_igmpraw_blocked(FAR void **state);
void test_igmpraw_blocked_igmp(FAR void **state);
void test_igmpraw_blocked_icmp(FAR void **state);

/* Raw ICMP sockets: the whole source address */

void test_igmpraw_icmp_addr(FAR void **state);

/* IGMP of other hosts, with a multicast routing owner (MRT_INIT) */

#ifdef CONFIG_NET_IPFORWARD_MULTICAST
void test_igmpraw_mroute_owner(FAR void **state);
void test_igmpraw_mroute_filter(FAR void **state);
void test_igmpraw_mroute_host(FAR void **state);
#endif

/* open() and close() while packets arrive, and the I/O buffers */

void test_igmpraw_close(FAR void **state);

#endif /* __APPS_TESTING_NETTEST_IGMPRAW_TEST_IGMPRAW_H */
