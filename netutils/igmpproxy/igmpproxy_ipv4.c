/****************************************************************************
 * apps/netutils/igmpproxy/igmpproxy_ipv4.c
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

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <syslog.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/ip_mroute.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/time.h>

#include "igmpproxy.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#ifdef CONFIG_NETDEV_MULTIPLE_IPv4
#  define PROXY_NADDRS    CONFIG_NETDEV_MAX_IPv4_ADDR
#else
#  define PROXY_NADDRS    1
#endif

#define PROXY_PKTSIZE     1500

/* The multicast groups of all routers, and of all IGMPv3 routers */

#define PROXY_NROUTERS    2
#define PROXY_ALLHOSTS    0xe0000001  /* 224.0.0.1 */
#define PROXY_ALLROUTERS  0xe0000002  /* 224.0.0.2 */
#define PROXY_V3ROUTERS   0xe0000016  /* 224.0.0.22 */

/* IGMP message types */

#define IGMP_QUERY        0x11
#define IGMP_V1REPORT     0x12
#define IGMP_V2REPORT     0x16
#define IGMP_V2LEAVE      0x17
#define IGMP_V3REPORT     0x22

#define IGMP_MINLEN       8
#define IGMP_V3QUERYLEN   12
#define IGMP_V3SUPPRESS   0x08        /* S flag of a v3 query, byte 8 */

/* IGMPv3 record types (RFC 3376 section 4.2.12) */

#define IGMP_IS_IN        1
#define IGMP_IS_EX        2
#define IGMP_TO_IN        3
#define IGMP_TO_EX        4
#define IGMP_ALLOW        5

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct proxy_ifaddr_s
{
  uint32_t addr;                /* Host order, 0: not set */
  uint32_t mask;
};

struct proxy_ipv4_s
{
  int raw;                      /* Raw IGMP socket, owns the routing */
  int ctl;                      /* UDP socket for the interface ioctls */
  int routers[PROXY_NVIFS][PROXY_NROUTERS];
  struct proxy_ifaddr_s addrs[PROXY_NVIFS][PROXY_NADDRS];
  uint8_t buf[PROXY_PKTSIZE];
};

/****************************************************************************
 * Private Function Prototypes
 ****************************************************************************/

static int ipv4_getaddr(FAR struct proxy_s *p, int vif,
                        FAR union proxy_addr_u *addr);
static int ipv4_query(FAR struct proxy_s *p, int vif,
                      FAR const union proxy_addr_u *group, int maxresp);
static int ipv4_route(FAR struct proxy_s *p,
                      FAR const union proxy_addr_u *group, uint32_t vifs);
static int ipv4_join(FAR struct proxy_s *p,
                     FAR const union proxy_addr_u *group);
static void ipv4_leave(FAR struct proxy_s *p, int handle);

/****************************************************************************
 * Private Data
 ****************************************************************************/

static const struct proxy_ops_s g_ipv4_ops =
{
  ipv4_getaddr,
  ipv4_query,
  ipv4_route,
  ipv4_join,
  ipv4_leave
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static uint32_t ipv4_get32(FAR const uint8_t *buf)
{
  return (uint32_t)buf[0] << 24 | (uint32_t)buf[1] << 16 |
         (uint32_t)buf[2] << 8 | buf[3];
}

/* The Internet checksum: 0 if buf includes a correct one */

static uint16_t ipv4_chksum(FAR const uint8_t *buf, size_t len)
{
  uint32_t sum = 0;
  size_t i;

  for (i = 0; i < len; i++)
    {
      sum += (i & 1) != 0 ? buf[i] : (uint32_t)buf[i] << 8;
    }

  while ((sum >> 16) != 0)
    {
      sum = (sum & 0xffff) + (sum >> 16);
    }

  return ~sum & 0xffff;
}

static int ipv4_error(FAR const char *what)
{
  int ret = -errno;

  fprintf(stderr, "%s: %s\n", what, strerror(-ret));
  return ret;
}

/****************************************************************************
 * Name: ipv4_readaddrs
 *
 * Description:
 *   Read the addresses of a device.  "eth0" is the name of its first
 *   address, "eth0:0" of the second, and so on.
 *
 ****************************************************************************/

static uint32_t ipv4_ioctl(int sd, int cmd, FAR const char *name)
{
  FAR struct sockaddr_in *sin;
  struct ifreq ifr;

  memset(&ifr, 0, sizeof(ifr));
  strlcpy(ifr.ifr_name, name, sizeof(ifr.ifr_name));
  if (ioctl(sd, cmd, (unsigned long)(uintptr_t)&ifr) < 0)
    {
      return 0;
    }

  sin = (FAR struct sockaddr_in *)&ifr.ifr_addr;
  return ntohl(sin->sin_addr.s_addr);
}

static void ipv4_readaddrs(FAR struct proxy_s *p, int vif)
{
  FAR struct proxy_ipv4_s *priv = p->priv;
  char name[IFNAMSIZ + 12];
  int i;

  for (i = 0; i < PROXY_NADDRS; i++)
    {
      strlcpy(name, p->vif[vif].name, sizeof(name));
      if (i > 0)
        {
          snprintf(name, sizeof(name), "%s:%d", p->vif[vif].name, i - 1);
        }

      priv->addrs[vif][i].addr = ipv4_ioctl(priv->ctl, SIOCGIFADDR, name);
      priv->addrs[vif][i].mask = ipv4_ioctl(priv->ctl, SIOCGIFNETMASK,
                                            name);
    }
}

/****************************************************************************
 * Name: ipv4_getaddr
 *
 * Description:
 *   The source address of a raw IGMP socket is always the first address of
 *   the device, also if it is not set and the device has others.
 *
 ****************************************************************************/

static int ipv4_getaddr(FAR struct proxy_s *p, int vif,
                        FAR union proxy_addr_u *addr)
{
  FAR struct proxy_ipv4_s *priv = p->priv;

  ipv4_readaddrs(p, vif);
  addr->in4.s_addr = htonl(priv->addrs[vif][0].addr);
  return addr->in4.s_addr != 0 ? 0 : -EADDRNOTAVAIL;
}

/****************************************************************************
 * Name: ipv4_query
 *
 * Description:
 *   Send an IGMPv2 query.  IGMPv3 hosts answer it with IGMPv2 reports.
 *
 ****************************************************************************/

static int ipv4_query(FAR struct proxy_s *p, int vif,
                      FAR const union proxy_addr_u *group, int maxresp)
{
  FAR struct proxy_ipv4_s *priv = p->priv;
  struct sockaddr_in to;
  struct ip_mreqn mreq;
  uint8_t msg[IGMP_MINLEN];
  uint16_t sum;

  memset(&mreq, 0, sizeof(mreq));
  mreq.imr_ifindex = p->vif[vif].ifindex;
  if (setsockopt(priv->raw, IPPROTO_IP, IP_MULTICAST_IF, &mreq,
                 sizeof(mreq)) < 0)
    {
      return -errno;
    }

  memset(&to, 0, sizeof(to));
  to.sin_family      = AF_INET;
  to.sin_addr.s_addr = group != NULL ? group->in4.s_addr :
                                       htonl(PROXY_ALLHOSTS);

  memset(msg, 0, sizeof(msg));
  msg[0] = IGMP_QUERY;
  msg[1] = maxresp / 100;       /* In 0.1 s */
  if (group != NULL)
    {
      memcpy(&msg[4], &group->in4, 4);
    }

  sum    = ipv4_chksum(msg, sizeof(msg));
  msg[2] = sum >> 8;
  msg[3] = sum & 0xff;

  return sendto(priv->raw, msg, sizeof(msg), 0,
                (FAR struct sockaddr *)&to, sizeof(to)) < 0 ? -errno : 0;
}

/****************************************************************************
 * Name: ipv4_route
 ****************************************************************************/

static int ipv4_route(FAR struct proxy_s *p,
                      FAR const union proxy_addr_u *group, uint32_t vifs)
{
  FAR struct proxy_ipv4_s *priv = p->priv;
  struct mfcctl mfc;
  int i;

  memset(&mfc, 0, sizeof(mfc));
  mfc.mfcc_mcastgrp = group->in4;
  mfc.mfcc_parent   = PROXY_UPSTREAM;

  /* A (*,G) entry only matches if its parent is listed too */

  mfc.mfcc_ttls[PROXY_UPSTREAM] = 1;
  for (i = 1; i < p->nvifs; i++)
    {
      mfc.mfcc_ttls[i] = (vifs & (UINT32_C(1) << i)) != 0 ? 1 : 0;
    }

  return setsockopt(priv->raw, IPPROTO_IP,
                    vifs != 0 ? MRT_ADD_MFC : MRT_DEL_MFC, &mfc,
                    sizeof(mfc)) < 0 ? -errno : 0;
}

/****************************************************************************
 * Name: ipv4_joinon
 *
 * Description:
 *   Join a group on a device, with a UDP socket for each group because the
 *   default of CONFIG_NET_MCAST_MAX_GROUPS is 1.  Returns the socket: the
 *   group is left when it is closed.
 *
 ****************************************************************************/

static int ipv4_joinon(FAR struct proxy_s *p, int vif, in_addr_t group)
{
  FAR struct proxy_ipv4_s *priv = p->priv;
  struct ip_mreq mreq;
  int ret;
  int sd;
  int i;

  /* INADDR_ANY would join on the default device */

  ipv4_readaddrs(p, vif);
  for (i = 0; i < PROXY_NADDRS && priv->addrs[vif][i].addr == 0; i++)
    {
    }

  if (i == PROXY_NADDRS)
    {
      return -EADDRNOTAVAIL;
    }

  sd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  if (sd < 0)
    {
      return -errno;
    }

  mreq.imr_multiaddr.s_addr = group;
  mreq.imr_interface.s_addr = htonl(priv->addrs[vif][i].addr);
  if (setsockopt(sd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mreq,
                 sizeof(mreq)) < 0)
    {
      ret = -errno;
      close(sd);
      return ret;
    }

  return sd;
}

static int ipv4_join(FAR struct proxy_s *p,
                     FAR const union proxy_addr_u *group)
{
  return ipv4_joinon(p, PROXY_UPSTREAM, group->in4.s_addr);
}

static void ipv4_leave(FAR struct proxy_s *p, int handle)
{
  close(handle);
}

/****************************************************************************
 * Name: ipv4_findvif
 *
 * Description:
 *   Find the vif that a packet arrived on, by its source address: the raw
 *   socket does not tell the device.  Returns -1 if there is none, or if the
 *   source is one of our own addresses.
 *
 ****************************************************************************/

static int ipv4_match(FAR struct proxy_s *p, uint32_t src)
{
  FAR struct proxy_ipv4_s *priv = p->priv;
  uint32_t best = 0;
  int vif = -1;
  int i;
  int j;

  for (i = 0; i < p->nvifs; i++)
    {
      for (j = 0; j < PROXY_NADDRS; j++)
        {
          FAR struct proxy_ifaddr_s *a = &priv->addrs[i][j];

          if (a->addr == src)
            {
              return -EADDRINUSE;
            }

          if (a->addr != 0 && a->mask > best &&
              ((a->addr ^ src) & a->mask) == 0)
            {
              best = a->mask;
              vif  = i;
            }
        }
    }

  return vif;
}

static int ipv4_findvif(FAR struct proxy_s *p, uint32_t src)
{
  int vif;
  int i;

  if (src == 0)
    {
      return -1;
    }

  vif = ipv4_match(p, src);
  if (vif == -1)
    {
      /* The addresses may have changed */

      for (i = 0; i < p->nvifs; i++)
        {
          ipv4_readaddrs(p, i);
        }

      vif = ipv4_match(p, src);
    }

  return vif < 0 ? -1 : vif;
}

/****************************************************************************
 * Name: ipv4_event
 *
 * Description:
 *   A host joins or leaves a group.  224.0.0.0/24 is never forwarded.
 *
 ****************************************************************************/

static void ipv4_event(FAR struct proxy_s *p, int vif,
                       FAR const uint8_t *group, bool join)
{
  union proxy_addr_u addr;
  uint32_t host = ipv4_get32(group);

  if (!IN_MULTICAST(host) || (host & 0xffffff00) == 0xe0000000)
    {
      return;
    }

  memcpy(&addr.in4, group, 4);
  if (join)
    {
      proxy_report(p, vif, &addr);
    }
  else
    {
      proxy_leave(p, vif, &addr);
    }
}

/****************************************************************************
 * Name: ipv4_v3report
 *
 * Description:
 *   Process the records of an IGMPv3 report.  The routes have no source: a
 *   host that wants some sources gets them all.
 *
 ****************************************************************************/

static void ipv4_v3report(FAR struct proxy_s *p, int vif,
                          FAR const uint8_t *msg, size_t len)
{
  int nrecs = msg[6] << 8 | msg[7];
  size_t off = IGMP_MINLEN;
  size_t size;
  int nsrcs;
  int i;

  /* Do nothing if any record is not complete */

  for (i = 0; i < nrecs; i++)
    {
      if (len - off < 8)
        {
          return;
        }

      size = 8 + 4 * ((size_t)(msg[off + 2] << 8 | msg[off + 3]) +
                      msg[off + 1]);
      if (len - off < size)
        {
          return;
        }

      off += size;
    }

  for (i = 0, off = IGMP_MINLEN; i < nrecs; i++)
    {
      nsrcs = msg[off + 2] << 8 | msg[off + 3];
      switch (msg[off])
        {
          case IGMP_IS_EX:
          case IGMP_TO_EX:
          case IGMP_ALLOW:
            ipv4_event(p, vif, &msg[off + 4], true);
            break;

          case IGMP_IS_IN:
          case IGMP_TO_IN:
            ipv4_event(p, vif, &msg[off + 4], nsrcs > 0);
            break;

          default:              /* BLOCK: some sources less */
            break;
        }

      off += 8 + 4 * ((size_t)nsrcs + msg[off + 1]);
    }
}

/****************************************************************************
 * Name: ipv4_heard
 *
 * Description:
 *   Process a query of another router.
 *
 ****************************************************************************/

static void ipv4_heard(FAR struct proxy_s *p, int vif, uint32_t src,
                       FAR const uint8_t *msg, size_t len)
{
  union proxy_addr_u group;
  union proxy_addr_u addr;
  bool check;

  /* A v3 query with the S flag, or of some sources, does not change the
   * timers of the group.
   */

  check = ipv4_get32(&msg[4]) != 0 &&
          (len < IGMP_V3QUERYLEN ||
           ((msg[8] & IGMP_V3SUPPRESS) == 0 && msg[10] == 0 &&
            msg[11] == 0));

  addr.in4.s_addr = htonl(src);
  memcpy(&group.in4, &msg[4], 4);
  proxy_heard(p, vif, &addr, check ? &group : NULL);
}

/****************************************************************************
 * Name: ipv4_checksubnets
 *
 * Description:
 *   Two devices in one subnet cannot be told apart by the source address.
 *
 ****************************************************************************/

static int ipv4_checksubnets(FAR struct proxy_s *p)
{
  FAR struct proxy_ipv4_s *priv = p->priv;
  int i;
  int j;

  for (i = 0; i < p->nvifs * PROXY_NADDRS; i++)
    {
      for (j = 0; j < i; j++)
        {
          int vi = i / PROXY_NADDRS;
          int vj = j / PROXY_NADDRS;
          FAR struct proxy_ifaddr_s *a = &priv->addrs[vi][i % PROXY_NADDRS];
          FAR struct proxy_ifaddr_s *b = &priv->addrs[vj][j % PROXY_NADDRS];

          if (vi != vj && a->addr != 0 && b->addr != 0 &&
              a->mask == b->mask && ((a->addr ^ b->addr) & a->mask) == 0)
            {
              fprintf(stderr, "igmpproxy: %s and %s are in one subnet\n",
                      p->vif[vj].name, p->vif[vi].name);
              return -EINVAL;
            }
        }
    }

  return 0;
}

/****************************************************************************
 * Name: ipv4_setup
 *
 * Description:
 *   Own the multicast routing and add the devices to it.
 *
 ****************************************************************************/

static int ipv4_setup(FAR struct proxy_s *p)
{
  FAR struct proxy_ipv4_s *priv = p->priv;
  struct timeval tv;
  struct vifctl vif;
  int one = 1;
  int ret;
  int i;

  priv->ctl = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  priv->raw = socket(AF_INET, SOCK_RAW | SOCK_CLOEXEC, IPPROTO_IGMP);
  if (priv->ctl < 0 || priv->raw < 0)
    {
      return ipv4_error("igmpproxy: socket");
    }

  for (i = 0; i < p->nvifs; i++)
    {
      ipv4_readaddrs(p, i);
    }

  ret = ipv4_checksubnets(p);
  if (ret < 0)
    {
      return ret;
    }

  /* A device that cannot send must not stop the others */

  tv.tv_sec  = 1;
  tv.tv_usec = 0;
  if (setsockopt(priv->raw, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv)) < 0)
    {
      return ipv4_error("igmpproxy: SO_SNDTIMEO");
    }

  if (setsockopt(priv->raw, IPPROTO_IP, MRT_INIT, &one, sizeof(one)) < 0)
    {
      return ipv4_error("igmpproxy: MRT_INIT");
    }

  for (i = 0; i < p->nvifs; i++)
    {
      memset(&vif, 0, sizeof(vif));
      vif.vifc_vifi        = i;
      vif.vifc_flags       = VIFF_USE_IFINDEX;
      vif.vifc_threshold   = 1;
      vif.vifc_lcl_ifindex = p->vif[i].ifindex;
      if (setsockopt(priv->raw, IPPROTO_IP, MRT_ADD_VIF, &vif,
                     sizeof(vif)) < 0)
        {
          return ipv4_error("igmpproxy: MRT_ADD_VIF");
        }
    }

  return 0;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: proxy_ipv4_open
 ****************************************************************************/

int proxy_ipv4_open(FAR struct proxy_s *p)
{
  FAR struct proxy_ipv4_s *priv;
  int ret;
  int i;

  priv = zalloc(sizeof(*priv));
  if (priv == NULL)
    {
      return -ENOMEM;
    }

  p->priv = priv;
  p->ops  = &g_ipv4_ops;
  memset(priv->routers, 0xff, sizeof(priv->routers));

  ret = ipv4_setup(p);
  if (ret < 0)
    {
      proxy_ipv4_close(p);
      return ret;
    }

  /* The kernel delivers the IGMP packets of these groups to the owner of
   * the routing anyway.  The joins open the filter of the hardware.
   */

  for (i = 1; i < p->nvifs; i++)
    {
      priv->routers[i][0] = ipv4_joinon(p, i, htonl(PROXY_ALLROUTERS));
      priv->routers[i][1] = ipv4_joinon(p, i, htonl(PROXY_V3ROUTERS));
      if (priv->routers[i][0] < 0 || priv->routers[i][1] < 0)
        {
          syslog(LOG_WARNING, "igmpproxy: cannot join the router groups on "
                 "%s\n", p->vif[i].name);
        }
    }

  return priv->raw;
}

/****************************************************************************
 * Name: proxy_ipv4_input
 ****************************************************************************/

void proxy_ipv4_input(FAR struct proxy_s *p)
{
  FAR struct proxy_ipv4_s *priv = p->priv;
  FAR const uint8_t *msg;
  uint32_t src;
  size_t hdrlen;
  size_t len;
  ssize_t n;
  int vif;

  n = recv(priv->raw, priv->buf, sizeof(priv->buf), MSG_DONTWAIT);
  if (n < 20)
    {
      return;
    }

  /* The packet starts with the IP header.  A packet that did not fit in the
   * buffer is not complete.
   */

  hdrlen = (priv->buf[0] & 0x0f) * 4;
  len    = priv->buf[2] << 8 | priv->buf[3];
  if (len > n || hdrlen < 20 || len < hdrlen + IGMP_MINLEN)
    {
      return;
    }

  msg  = &priv->buf[hdrlen];
  len -= hdrlen;
  if (ipv4_chksum(msg, len) != 0)
    {
      return;
    }

  src = ipv4_get32(&priv->buf[12]);
  vif = ipv4_findvif(p, src);
  if (vif <= PROXY_UPSTREAM)
    {
      return;
    }

  switch (msg[0])
    {
      case IGMP_QUERY:
        ipv4_heard(p, vif, src, msg, len);
        break;

      case IGMP_V1REPORT:
      case IGMP_V2REPORT:
        ipv4_event(p, vif, &msg[4], true);
        break;

      case IGMP_V2LEAVE:
        ipv4_event(p, vif, &msg[4], false);
        break;

      case IGMP_V3REPORT:
        ipv4_v3report(p, vif, msg, len);
        break;

      default:
        break;
    }
}

/****************************************************************************
 * Name: proxy_ipv4_close
 *
 * Description:
 *   Close the sockets.  The kernel deletes the vifs with the raw socket.
 *
 ****************************************************************************/

void proxy_ipv4_close(FAR struct proxy_s *p)
{
  FAR struct proxy_ipv4_s *priv = p->priv;
  int i;
  int j;

  if (priv->raw >= 0)
    {
      close(priv->raw);
    }

  if (priv->ctl >= 0)
    {
      close(priv->ctl);
    }

  for (i = 1; i < p->nvifs; i++)
    {
      for (j = 0; j < PROXY_NROUTERS; j++)
        {
          if (priv->routers[i][j] >= 0)
            {
              close(priv->routers[i][j]);
            }
        }
    }

  free(priv);
  p->priv = NULL;
}
