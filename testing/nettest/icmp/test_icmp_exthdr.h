/****************************************************************************
 * apps/testing/nettest/icmp/test_icmp_exthdr.h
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

#ifndef __APPS_TESTING_NETTEST_ICMP_TEST_ICMP_EXTHDR_H
#define __APPS_TESTING_NETTEST_ICMP_TEST_ICMP_EXTHDR_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>
#include <nuttx/compiler.h>

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

/* An MLD report with a Hop-by-Hop Options header arrives: recvmsg() on a
 * raw ICMPv6 socket returns the MLD message without the extension header.
 */

void test_icmp_exthdr_queued(FAR void **state);
void test_icmp_exthdr_blocked(FAR void **state);

/* A raw ICMPv6 socket sends an MLD query with hop limit 1 and a Router Alert
 * option, set with IPV6_UNICAST_HOPS and IPV6_HOPOPTS.
 */

#ifdef CONFIG_NET_BINDTODEVICE
void test_icmp_exthdr_send(FAR void **state);
#endif

#endif /* __APPS_TESTING_NETTEST_ICMP_TEST_ICMP_EXTHDR_H */
