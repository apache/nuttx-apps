/****************************************************************************
 * apps/netutils/igmpproxy/igmpproxy.h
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

#ifndef __APPS_NETUTILS_IGMPPROXY_IGMPPROXY_H
#define __APPS_NETUTILS_IGMPPROXY_IGMPPROXY_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>
#include <nuttx/compiler.h>

#include <stdbool.h>
#include <stdint.h>
#include <net/if.h>
#include <netinet/in.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

/* Vif 0 is the upstream, vifs 1..PROXY_MAXDOWN are the downstreams */

#define PROXY_UPSTREAM    0
#define PROXY_MAXDOWN     CONFIG_NETUTILS_IGMPPROXY_MAXDOWN
#define PROXY_NVIFS       (PROXY_MAXDOWN + 1)
#define PROXY_MAXGROUPS   CONFIG_NETUTILS_IGMPPROXY_MAXGROUPS

/* RFC 2236 section 8, in milliseconds */

#define PROXY_ROBUSTNESS  2
#define PROXY_LMQI        1000  /* Last member query interval */
#define PROXY_LMQT        (PROXY_ROBUSTNESS * PROXY_LMQI)

/****************************************************************************
 * Public Types
 ****************************************************************************/

/* An address in network order: memcmp() gives the numeric order */

union proxy_addr_u
{
  struct in_addr in4;
};

/* A network device that takes part */

struct proxy_vif_s
{
  char name[IFNAMSIZ];
  int ifindex;
  union proxy_addr_u addr;      /* Source address of our queries */
  bool hasaddr;                 /* addr is valid */
  bool warned;                  /* The missing address was logged */
  uint8_t nstartup;             /* Startup queries that are left */
  uint64_t query;               /* Time of the next general query */
  uint64_t other;               /* Another querier until this time, or 0 */
};

/* The members of a group on one downstream */

struct proxy_member_s
{
  uint64_t expire;              /* No member after this time, 0: none */
  uint64_t query;               /* Time of the next group query */
  uint8_t nqueries;             /* Group queries that are left */
  bool leaving;                 /* A leave is being checked */
};

struct proxy_group_s
{
  bool used;
  union proxy_addr_u addr;
  uint32_t vifs;                /* The downstreams in the route, 0: none */
  int upstream;                 /* Handle of the upstream join, or < 0 */
  struct proxy_member_s member[PROXY_NVIFS];
};

struct proxy_s;

/* What depends on the address family.  The functions return 0 (join: a
 * handle) or a negated errno value.
 */

struct proxy_ops_s
{
  /* Read the source address that a query on the vif has now */

  CODE int (*getaddr)(FAR struct proxy_s *p, int vif,
                      FAR union proxy_addr_u *addr);

  /* Send a general query, or the query of a group.  maxresp is in ms. */

  CODE int (*query)(FAR struct proxy_s *p, int vif,
                    FAR const union proxy_addr_u *group, int maxresp);

  /* Forward a group from the upstream to vifs, or to nothing if 0 */

  CODE int (*route)(FAR struct proxy_s *p,
                    FAR const union proxy_addr_u *group, uint32_t vifs);

  /* Join and leave a group on the upstream */

  CODE int (*join)(FAR struct proxy_s *p,
                   FAR const union proxy_addr_u *group);
  CODE void (*leave)(FAR struct proxy_s *p, int handle);
};

struct proxy_s
{
  FAR const struct proxy_ops_s *ops;
  FAR void *priv;               /* State of the address family */
  bool fastleave;               /* -f */
  bool noquerier;               /* -n */
  uint32_t interval;            /* Query interval, ms */
  uint32_t maxresp;             /* Query response interval, ms */
  int nvifs;                    /* Upstream included */
  struct proxy_vif_s vif[PROXY_NVIFS];
  struct proxy_group_s group[PROXY_MAXGROUPS];
};

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

/* igmpproxy_core.c: memberships, timers and the querier election */

uint64_t proxy_now(void);
void proxy_start(FAR struct proxy_s *p);
void proxy_stop(FAR struct proxy_s *p);

/* A host reports or leaves a group on a downstream */

void proxy_report(FAR struct proxy_s *p, int vif,
                  FAR const union proxy_addr_u *group);
void proxy_leave(FAR struct proxy_s *p, int vif,
                 FAR const union proxy_addr_u *group);

/* Another router sent a query on a downstream.  group is NULL for a
 * general query and for one that must not change the timers.
 */

void proxy_heard(FAR struct proxy_s *p, int vif,
                 FAR const union proxy_addr_u *src,
                 FAR const union proxy_addr_u *group);

/* Run the timers that have expired.  Returns the ms until the next one. */

int proxy_timers(FAR struct proxy_s *p);

/* igmpproxy_ipv4.c: sockets, IGMP messages and MRT_* options */

int proxy_ipv4_open(FAR struct proxy_s *p);   /* Returns a socket to poll */
void proxy_ipv4_input(FAR struct proxy_s *p);
void proxy_ipv4_close(FAR struct proxy_s *p);

#endif /* __APPS_NETUTILS_IGMPPROXY_IGMPPROXY_H */
