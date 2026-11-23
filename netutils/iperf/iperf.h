/****************************************************************************
 * apps/netutils/iperf/iperf.h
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

#ifndef __APPS_NETUTILS_IPERF_IPERF_H
#define __APPS_NETUTILS_IPERF_IPERF_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>
#include <sys/types.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

/* The netpoll datapath bypasses the network stack and accesses the netdev
 * lower-half directly, so it is only usable from iperf when the application
 * shares the kernel address space, i.e. in the flat build.
 */

#if defined(CONFIG_NET_NETPOLL) && defined(CONFIG_BUILD_FLAT)
#  define IPERF_HAVE_NETPOLL 1
#endif

#ifndef __ASSEMBLY__

#if defined(__cplusplus)
extern "C"
{
#endif

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define IPERF_FLAG_CLIENT  (1 << 0)
#define IPERF_FLAG_SERVER  (1 << 1)
#define IPERF_FLAG_TCP     (1 << 2)
#define IPERF_FLAG_UDP     (1 << 3)
#define IPERF_FLAG_LOCAL   (1 << 4)
#define IPERF_FLAG_RPMSG   (1 << 5)
#define IPERF_FLAG_VSOCK   (1 << 6)
#define IPERF_FLAG_VGUEST  (1 << 7) /* Vsock guest side */
#define IPERF_FLAG_NETPOLL (1 << 8) /* netpoll UDP datapath (no stack) */

/****************************************************************************
 * Public Types
 ****************************************************************************/

struct iperf_cfg_t
{
  uint32_t flag;
  uint32_t dip;
  uint32_t sip;
  uint16_t dport;
  uint16_t sport;
  uint32_t interval;
  uint32_t time;
  uint32_t cid;         /* vsock cid */
  uint32_t len;         /* traffic buffer length, 0 = use built-in default */
  uint32_t wndsize;     /* socket buffer size, 0 = use stack default */
  FAR const char *host; /* host name (dip) or rpmsg cpu */
  FAR const char *path; /* local path or rpmsg name */
};

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

/****************************************************************************
 * Name: iperf_start
 *
 * Description:
 *   Start iperf task.
 *
 ****************************************************************************/

int iperf_start(FAR struct iperf_cfg_t *cfg);

/****************************************************************************
 * Name: iperf_stop
 *
 * Description:
 *   Stop iperf task.
 *
 ****************************************************************************/

int iperf_stop(pid_t pid);

#ifdef __cplusplus
}
#endif

#endif /* __ASSEMBLY__ */
#endif /* __APPS_NETUTILS_IPERF_IPERF_H */
