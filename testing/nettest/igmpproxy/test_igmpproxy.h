/****************************************************************************
 * apps/testing/nettest/igmpproxy/test_igmpproxy.h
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

#ifndef __APPS_TESTING_NETTEST_IGMPPROXY_TEST_IGMPPROXY_H
#define __APPS_TESTING_NETTEST_IGMPPROXY_TEST_IGMPPROXY_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>
#include <nuttx/compiler.h>

#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <sys/types.h>
#include <net/if.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

/* The upstream and two downstreams: 10.1.<n>.5/24 on TUN device n */

#define PROXY_UP          0
#define PROXY_D1          1
#define PROXY_D2          2
#define PROXY_NTUNS       3

#define PROXY_SENDER      "10.1.0.99"
#define PROXY_HOST1       "10.1.1.99"
#define PROXY_HOST1B      "10.1.1.98"
#define PROXY_HOST2       "10.1.2.99"

#define PROXY_G1          "239.1.1.1"
#define PROXY_G2          "239.1.1.2"
#define PROXY_ALLHOSTS    "224.0.0.1"
#define PROXY_ALLROUTERS  "224.0.0.2"
#define PROXY_V3ROUTERS   "224.0.0.22"

#define PROXY_QUERY       0x11
#define PROXY_V1REPORT    0x12
#define PROXY_V2REPORT    0x16
#define PROXY_V2LEAVE     0x17
#define PROXY_V3REPORT    0x22
#define PROXY_DATA        0x100   /* Not IGMP: the UDP test packet */

#define PROXY_IS_IN       1
#define PROXY_IS_EX       2
#define PROXY_TO_IN       3
#define PROXY_TO_EX       4
#define PROXY_ALLOW       5
#define PROXY_BLOCK       6

#define PROXY_NLOG        256
#define PROXY_PKTLEN      128

/* Time for the daemon to process a packet, in microseconds */

#define PROXY_WAIT        (150 * 1000)

/****************************************************************************
 * Public Types
 ****************************************************************************/

/* A packet that the router sent */

struct proxy_pkt_s
{
  int tun;
  int type;                     /* IGMP type, PROXY_DATA or 0 */
  uint32_t group;               /* Of the IGMP message, or the destination */
  uint32_t ms;                  /* Time it was read */
  uint8_t data[PROXY_PKTLEN];
};

struct proxy_test_s
{
  int tun[PROXY_NTUNS];
  char ifname[PROXY_NTUNS][IFNAMSIZ];
  pid_t pid;                    /* The daemon, or -1 */
  pthread_t reader;
  bool reading;
  volatile bool stop;
  pthread_mutex_t lock;
  int nlog;
  struct proxy_pkt_s log[PROXY_NLOG];
};

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

int test_igmpproxy_setup(FAR void **state);
int test_igmpproxy_teardown(FAR void **state);

/* Set the address of a TUN device; label is the number of a further address,
 * or -1 for the first one.  NULL deletes it.  Returns 0 or -errno.
 */

int proxy_setaddr(FAR struct proxy_test_s *fx, int tun, int label,
                  FAR const char *addr);

/* Start the daemon on the three devices with more options (NULL: none), and
 * stop it with a signal.  proxy_run() starts it with other arguments and
 * returns its exit status.
 */

void proxy_daemon(FAR struct proxy_test_s *fx, FAR const char *opt1,
                  FAR const char *opt2);
int proxy_daemon_stop(FAR struct proxy_test_s *fx, int signo);
int proxy_run(FAR char * const *argv);

/* Send a packet to the router as a host of the network of a TUN device */

void proxy_inject(FAR struct proxy_test_s *fx, int tun,
                  FAR const uint8_t *pkt, int len);
int proxy_igmp(FAR uint8_t *pkt, FAR const char *src, FAR const char *dst,
               FAR const uint8_t *msg, int msglen);
void proxy_v2(FAR struct proxy_test_s *fx, int tun, FAR const char *src,
              int type, FAR const char *group);
void proxy_v3(FAR struct proxy_test_s *fx, int tun, FAR const char *src,
              int record, FAR const char *group, int nsrcs);

/* The packets that the router sent since proxy_clear() */

void proxy_clear(FAR struct proxy_test_s *fx);
int proxy_count(FAR struct proxy_test_s *fx, int tun, int type,
                FAR const char *group);
bool proxy_get(FAR struct proxy_test_s *fx, int tun, int type,
               FAR const char *group, int index,
               FAR struct proxy_pkt_s *pkt);

/* Send one UDP packet to the group on the upstream.  Returns the downstreams
 * that it was forwarded to: bit 0 for the first, bit 1 for the second.
 */

int proxy_forwarded(FAR struct proxy_test_s *fx, FAR const char *group);

uint16_t proxy_chksum(FAR const uint8_t *buf, int len);

/* Cases */

void test_igmpproxy_options(FAR void **state);
void test_igmpproxy_v2(FAR void **state);
void test_igmpproxy_leave(FAR void **state);
void test_igmpproxy_fastleave(FAR void **state);
void test_igmpproxy_expire(FAR void **state);
void test_igmpproxy_v3(FAR void **state);
void test_igmpproxy_ignored(FAR void **state);
void test_igmpproxy_full(FAR void **state);
void test_igmpproxy_exit(FAR void **state);
void test_igmpproxy_query(FAR void **state);
void test_igmpproxy_election(FAR void **state);
void test_igmpproxy_noquerier(FAR void **state);
void test_igmpproxy_noaddr(FAR void **state);
#ifdef CONFIG_NETDEV_MULTIPLE_IPv4
void test_igmpproxy_addrs(FAR void **state);
#endif

#endif /* __APPS_TESTING_NETTEST_IGMPPROXY_TEST_IGMPPROXY_H */
