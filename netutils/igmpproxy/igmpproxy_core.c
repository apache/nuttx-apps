/****************************************************************************
 * apps/netutils/igmpproxy/igmpproxy_core.c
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

#include <limits.h>
#include <string.h>
#include <syslog.h>
#include <time.h>

#include "igmpproxy.h"

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: proxy_update
 *
 * Description:
 *   Bring the route and the upstream join of a group in line with its
 *   members, and free the group if it has none.  What fails is tried again
 *   with the next report.
 *
 ****************************************************************************/

static void proxy_update(FAR struct proxy_s *p, FAR struct proxy_group_s *g)
{
  uint32_t vifs = 0;
  int ret;
  int i;

  for (i = 1; i < p->nvifs; i++)
    {
      if (g->member[i].expire != 0)
        {
          vifs |= UINT32_C(1) << i;
        }
    }

  if (vifs != g->vifs)
    {
      ret = p->ops->route(p, &g->addr, vifs);
      if (ret < 0)
        {
          syslog(LOG_WARNING, "igmpproxy: cannot set a route: %d\n", ret);
        }
      else
        {
          g->vifs = vifs;
        }
    }

  if (vifs != 0 && g->upstream < 0)
    {
      g->upstream = p->ops->join(p, &g->addr);
      if (g->upstream < 0)
        {
          syslog(LOG_WARNING, "igmpproxy: cannot join on %s: %d\n",
                 p->vif[PROXY_UPSTREAM].name, g->upstream);
        }
    }

  if (vifs == 0)
    {
      if (g->upstream >= 0)
        {
          p->ops->leave(p, g->upstream);
        }

      g->used = false;
    }
}

static FAR struct proxy_group_s *
proxy_find(FAR struct proxy_s *p, FAR const union proxy_addr_u *addr,
           bool create)
{
  FAR struct proxy_group_s *unused = NULL;
  int i;

  for (i = 0; i < PROXY_MAXGROUPS; i++)
    {
      FAR struct proxy_group_s *g = &p->group[i];

      if (!g->used)
        {
          unused = unused == NULL ? g : unused;
        }
      else if (memcmp(&g->addr, addr, sizeof(*addr)) == 0)
        {
          return g;
        }
    }

  if (!create)
    {
      return NULL;
    }

  if (unused == NULL)
    {
      syslog(LOG_WARNING, "igmpproxy: too many groups\n");
      return NULL;
    }

  memset(unused, 0, sizeof(*unused));
  unused->used     = true;
  unused->addr     = *addr;
  unused->upstream = -1;
  return unused;
}

static bool proxy_isquerier(FAR struct proxy_s *p, int vif)
{
  return !p->noquerier && p->vif[vif].hasaddr && p->vif[vif].other == 0;
}

/****************************************************************************
 * Name: proxy_checkaddr
 *
 * Description:
 *   Read the source address of our queries again.  The election is about
 *   this address, so it starts again if the address has changed.
 *
 ****************************************************************************/

static void proxy_checkaddr(FAR struct proxy_s *p, int vif)
{
  FAR struct proxy_vif_s *v = &p->vif[vif];
  union proxy_addr_u addr;

  if (p->ops->getaddr(p, vif, &addr) < 0)
    {
      if (!v->warned)
        {
          syslog(LOG_WARNING, "igmpproxy: no address on %s, no queries\n",
                 v->name);
        }

      v->warned  = true;
      v->hasaddr = false;
    }
  else if (!v->hasaddr || memcmp(&v->addr, &addr, sizeof(addr)) != 0)
    {
      v->addr     = addr;
      v->hasaddr  = true;
      v->warned   = false;
      v->other    = 0;
      v->nstartup = PROXY_ROBUSTNESS;
    }
}

/****************************************************************************
 * Name: proxy_vif_timer
 *
 * Description:
 *   Send the general query of a downstream if it is time.  Returns the time
 *   of the next event.
 *
 ****************************************************************************/

static uint64_t proxy_vif_timer(FAR struct proxy_s *p, int vif, uint64_t now)
{
  FAR struct proxy_vif_s *v = &p->vif[vif];
  int ret;

  if (v->other != 0 && now >= v->other)
    {
      syslog(LOG_INFO, "igmpproxy: querier on %s again\n", v->name);
      v->other = 0;
      v->query = now;
    }

  if (now >= v->query)
    {
      proxy_checkaddr(p, vif);
      v->query = now + p->interval;

      if (proxy_isquerier(p, vif))
        {
          ret = p->ops->query(p, vif, NULL, p->maxresp);
          if (ret < 0)
            {
              syslog(LOG_WARNING, "igmpproxy: no query on %s: %d\n",
                     v->name, ret);
            }

          if (v->nstartup > 0 && --v->nstartup > 0)
            {
              v->query = now + p->interval / 4;
            }
        }
    }

  return v->other != 0 && v->other < v->query ? v->other : v->query;
}

/****************************************************************************
 * Name: proxy_member_timer
 *
 * Description:
 *   Send the group query of a member, or end the membership, if it is time.
 *   Returns the time of the next event.
 *
 ****************************************************************************/

static uint64_t proxy_member_timer(FAR struct proxy_s *p,
                                   FAR struct proxy_group_s *g, int vif,
                                   uint64_t now)
{
  FAR struct proxy_member_s *m = &g->member[vif];

  if (m->expire == 0)
    {
      return UINT64_MAX;
    }

  if (now >= m->expire)
    {
      memset(m, 0, sizeof(*m));
      return UINT64_MAX;
    }

  if (m->nqueries > 0 && now >= m->query)
    {
      p->ops->query(p, vif, &g->addr, PROXY_LMQI);
      m->nqueries--;
      m->query = now + PROXY_LMQI;
    }

  return m->nqueries > 0 && m->query < m->expire ? m->query : m->expire;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: proxy_now
 ****************************************************************************/

uint64_t proxy_now(void)
{
  struct timespec ts;

  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/****************************************************************************
 * Name: proxy_start
 *
 * Description:
 *   Prepare the timers: the first queries are sent by proxy_timers().
 *
 ****************************************************************************/

void proxy_start(FAR struct proxy_s *p)
{
  uint64_t now = proxy_now();
  int i;

  for (i = 1; i < p->nvifs; i++)
    {
      p->vif[i].query = now;
    }
}

/****************************************************************************
 * Name: proxy_stop
 *
 * Description:
 *   Delete the routes and leave the groups on the upstream.
 *
 ****************************************************************************/

void proxy_stop(FAR struct proxy_s *p)
{
  int i;

  for (i = 0; i < PROXY_MAXGROUPS; i++)
    {
      if (p->group[i].used)
        {
          memset(p->group[i].member, 0, sizeof(p->group[i].member));
          proxy_update(p, &p->group[i]);
        }
    }
}

/****************************************************************************
 * Name: proxy_report
 ****************************************************************************/

void proxy_report(FAR struct proxy_s *p, int vif,
                  FAR const union proxy_addr_u *group)
{
  FAR struct proxy_group_s *g = proxy_find(p, group, true);
  FAR struct proxy_member_s *m;

  if (g == NULL)
    {
      return;
    }

  /* The group membership interval: two queries may be lost */

  m           = &g->member[vif];
  m->expire   = proxy_now() + PROXY_ROBUSTNESS * p->interval + p->maxresp;
  m->nqueries = 0;
  m->leaving  = false;
  proxy_update(p, g);
}

/****************************************************************************
 * Name: proxy_leave
 ****************************************************************************/

void proxy_leave(FAR struct proxy_s *p, int vif,
                 FAR const union proxy_addr_u *group)
{
  FAR struct proxy_group_s *g = proxy_find(p, group, false);
  FAR struct proxy_member_s *m;
  uint64_t now;

  if (g == NULL || g->member[vif].expire == 0)
    {
      return;
    }

  m = &g->member[vif];
  if (p->fastleave)
    {
      memset(m, 0, sizeof(*m));
      proxy_update(p, g);
    }

  /* Ask if there are other members.  If we are not the querier, the other
   * router asks and proxy_heard() is called.
   */

  else if (!m->leaving && proxy_isquerier(p, vif))
    {
      now         = proxy_now();
      m->leaving  = true;
      m->query    = now;
      m->nqueries = PROXY_ROBUSTNESS;
      m->expire   = now + PROXY_LMQT;
    }
}

/****************************************************************************
 * Name: proxy_heard
 ****************************************************************************/

void proxy_heard(FAR struct proxy_s *p, int vif,
                 FAR const union proxy_addr_u *src,
                 FAR const union proxy_addr_u *group)
{
  FAR struct proxy_vif_s *v = &p->vif[vif];
  FAR struct proxy_group_s *g;
  uint64_t now = proxy_now();

  /* The lowest address wins.  Without our address there is no election. */

  if (!p->noquerier && v->hasaddr)
    {
      if (memcmp(src, &v->addr, sizeof(*src)) >= 0)
        {
          return;
        }

      if (v->other == 0)
        {
          syslog(LOG_INFO, "igmpproxy: another querier on %s\n", v->name);
        }

      v->other = now + PROXY_ROBUSTNESS * p->interval + p->maxresp / 2;
    }

  /* The other querier checks a group: it has no members here if there is no
   * report in time.
   */

  g = group != NULL ? proxy_find(p, group, false) : NULL;
  if (g != NULL && g->member[vif].expire > now + PROXY_LMQT)
    {
      g->member[vif].expire = now + PROXY_LMQT;
    }
}

/****************************************************************************
 * Name: proxy_timers
 ****************************************************************************/

int proxy_timers(FAR struct proxy_s *p)
{
  uint64_t next = UINT64_MAX;
  uint64_t now = proxy_now();
  uint64_t t;
  int i;
  int j;

  for (i = 1; i < p->nvifs; i++)
    {
      t    = proxy_vif_timer(p, i, now);
      next = t < next ? t : next;
    }

  for (i = 0; i < PROXY_MAXGROUPS; i++)
    {
      FAR struct proxy_group_s *g = &p->group[i];

      if (g->used)
        {
          bool expired = false;

          for (j = 1; j < p->nvifs; j++)
            {
              bool member = g->member[j].expire != 0;

              t       = proxy_member_timer(p, g, j, now);
              next    = t < next ? t : next;
              expired = expired || (member && g->member[j].expire == 0);
            }

          if (expired)
            {
              proxy_update(p, g);
            }
        }
    }

  now = proxy_now();
  return next <= now ? 0 : next - now > INT_MAX ? INT_MAX : next - now;
}
