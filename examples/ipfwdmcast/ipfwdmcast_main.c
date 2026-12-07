/****************************************************************************
 * apps/examples/ipfwdmcast/ipfwdmcast_main.c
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

#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <netinet/ip_mroute.h>
#include <netinet6/ip6_mroute.h>
#include <nuttx/mm/iob.h>
#include <nuttx/net/ioctl.h>
#include <nuttx/net/tun.h>

#include "netutils/netlib.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

/* tun0 is the receiving device, tun1 and tun2 are the egress devices */

#define NDEVS           3
#define PKTSIZE         512

#define GROUP4          "239.1.1.1"
#define GROUP6          "ff05::1234"
#define ERRGROUP4       "239.5.5.5"
#define ERRGROUP6       "ff05::5555"
#define SRCADDR4        "10.0.0.99"
#define SRCADDR6        "fd00::99"
#define PAYLOAD         "ipfwdmcast"

#define IP4_HDRLEN      20
#define IP6_HDRLEN      40
#define UDP_HDRLEN      8
#define PROTO_UDP       17
#define UDP_SPORT       4000
#define UDP_DPORT       5000
#define HOPLIMIT        64

/* Time for the stack to forward an injected packet */

#define FORWARD_WAIT    (300 * 1000)

/* Stress test: packets injected while the table is changed */

#define STRESS_PACKETS  150
#define STRESS_WAIT     (20 * 1000)
#define STRESS_OTHER    "239.8.8.8"

/* Close test: packets injected while the owner is closed */

#define CLOSE_PACKETS   100
#define CLOSE_WAIT      (5 * 1000)

/* Vif n is the device tun<n> */

#define VIF(n)          ((uint32_t)1 << (n))
#define ALLVIFS         (VIF(0) | VIF(1) | VIF(2))

/* Entry operations of mrt_mfc() */

#define MFC_ADD         0
#define MFC_DEL         1
#define MFC_ADD_PROXY   2
#define MFC_DEL_PROXY   3

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct ipfwdmcast_dev_s
{
  int  fd;                /* File descriptor of the TUN device */
  char name[IFNAMSIZ];    /* Name of the network device */
};

/* State shared with the thread of the stress test */

struct stress_s
{
  volatile bool stop;     /* Set to stop the thread */
  int sd4;                /* Owner of IPv4 multicast routing */
  int sd6;                /* Owner of IPv6 multicast routing */
  int loops;              /* Rounds of requests done */
  int errors;             /* Requests that failed */
};

/* State shared with the task that has dropped PR_CAP_ADMIN */

struct nocap_s
{
  volatile bool done;     /* Set when the task has finished */
  bool ipv6;              /* Test IPv6 instead of IPv4 */
  int drop;               /* Result of prctl(PR_CAPS_DROP) */
  int caps;               /* prctl(PR_CAPS_GET) after the drop */
  int sd;                 /* Result of opening the raw socket */
  int init;               /* MRT_INIT */
  int addvif;             /* MRT_ADD_VIF */
  int addmfc;             /* MRT_ADD_MFC */
  int flush;              /* MRT_FLUSH */
  int done_ret;           /* MRT_DONE */
  int version;            /* MRT_VERSION */
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

static struct ipfwdmcast_dev_s g_dev[NDEVS];
static int g_ctl = -1;    /* Socket for the ioctl commands */
#ifdef CONFIG_NET_IPFORWARD_MULTICAST
static char g_what[96];   /* Name of the current check */
#endif
static int g_pass;
static int g_fail;
static uint16_t g_ipid;

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: chksum_add / chksum_fold
 *
 * Description:
 *   Accumulate and finish an Internet checksum.  The result is in host
 *   order.
 *
 ****************************************************************************/

static uint32_t chksum_add(FAR const uint8_t *buf, size_t len, uint32_t sum)
{
  size_t i;

  for (i = 0; i + 1 < len; i += 2)
    {
      sum += (uint32_t)((buf[i] << 8) | buf[i + 1]);
    }

  if ((len & 1) != 0)
    {
      sum += (uint32_t)(buf[len - 1] << 8);
    }

  return sum;
}

static uint16_t chksum_fold(uint32_t sum)
{
  while ((sum >> 16) != 0)
    {
      sum = (sum & 0xffff) + (sum >> 16);
    }

  return (uint16_t)~sum;
}

/****************************************************************************
 * Name: put16
 *
 * Description:
 *   Store a 16-bit value in network order.
 *
 ****************************************************************************/

static void put16(FAR uint8_t *buf, uint16_t value)
{
  buf[0] = value >> 8;
  buf[1] = value & 0xff;
}

/****************************************************************************
 * Name: build_udp
 *
 * Description:
 *   Build the UDP header and payload.  The checksum is left at zero.
 *
 ****************************************************************************/

static int build_udp(FAR uint8_t *udp)
{
  int len = UDP_HDRLEN + sizeof(PAYLOAD) - 1;

  memset(udp, 0, UDP_HDRLEN);
  put16(&udp[0], UDP_SPORT);
  put16(&udp[2], UDP_DPORT);
  put16(&udp[4], len);
  memcpy(&udp[UDP_HDRLEN], PAYLOAD, sizeof(PAYLOAD) - 1);
  return len;
}

/****************************************************************************
 * Name: build_ipv4
 *
 * Description:
 *   Build an IPv4 UDP packet to a group, as if it came from a host on the
 *   network of tun0.  IPv4 allows a UDP checksum of zero.
 *
 ****************************************************************************/

static int build_ipv4(FAR uint8_t *pkt, FAR const char *group, uint8_t ttl)
{
  int len = IP4_HDRLEN + build_udp(&pkt[IP4_HDRLEN]);

  memset(pkt, 0, IP4_HDRLEN);
  pkt[0] = 0x45;
  put16(&pkt[2], len);
  put16(&pkt[4], ++g_ipid);
  pkt[8] = ttl;
  pkt[9] = PROTO_UDP;
  inet_pton(AF_INET, SRCADDR4, &pkt[12]);
  inet_pton(AF_INET, group, &pkt[16]);
  put16(&pkt[10], chksum_fold(chksum_add(pkt, IP4_HDRLEN, 0)));
  return len;
}

/****************************************************************************
 * Name: build_ipv6
 *
 * Description:
 *   Build an IPv6 UDP packet to a group, with its mandatory UDP checksum.
 *
 ****************************************************************************/

static int build_ipv6(FAR uint8_t *pkt, FAR const char *group,
                      uint8_t hoplimit)
{
  FAR uint8_t *udp = &pkt[IP6_HDRLEN];
  uint8_t pseudo[8];
  uint32_t sum;
  int udplen;

  memset(pkt, 0, IP6_HDRLEN);
  udplen = build_udp(udp);
  pkt[0] = 0x60;
  put16(&pkt[4], udplen);
  pkt[6] = PROTO_UDP;
  pkt[7] = hoplimit;
  inet_pton(AF_INET6, SRCADDR6, &pkt[8]);
  inet_pton(AF_INET6, group, &pkt[24]);

  memset(pseudo, 0, sizeof(pseudo));
  put16(&pseudo[2], udplen);
  pseudo[7] = PROTO_UDP;
  sum = chksum_add(&pkt[8], 32, 0);
  sum = chksum_add(pseudo, sizeof(pseudo), sum);
  sum = chksum_add(udp, udplen, sum);
  put16(&udp[6], chksum_fold(sum));
  return IP6_HDRLEN + udplen;
}

/****************************************************************************
 * Name: drain
 *
 * Description:
 *   Read all the packets that the stack sent out of a device and count the
 *   UDP packets among them.  Other traffic, like MLD or IGMP reports, is
 *   ignored.
 *
 ****************************************************************************/

static int drain(int idx)
{
  uint8_t buf[PKTSIZE];
  struct pollfd pfd;
  int count = 0;

  pfd.fd     = g_dev[idx].fd;
  pfd.events = POLLIN;

  while (poll(&pfd, 1, 0) > 0 && (pfd.revents & POLLIN) != 0)
    {
      if (read(g_dev[idx].fd, buf, sizeof(buf)) <= 0)
        {
          break;
        }

      if (((buf[0] >> 4) == 4 && buf[9] == PROTO_UDP) ||
          ((buf[0] >> 4) == 6 && buf[6] == PROTO_UDP))
        {
          count++;
        }
    }

  return count;
}

/****************************************************************************
 * Name: inject
 *
 * Description:
 *   Inject one packet as if it was received on a device (tun0 for inject()),
 *   then count the copies that each device sent out.
 *
 ****************************************************************************/

static void inject_on(int dev, bool ipv6, FAR const char *group,
                      uint8_t ttl, FAR int *count)
{
  uint8_t pkt[PKTSIZE];
  int len;
  int i;

  for (i = 0; i < NDEVS; i++)
    {
      drain(i);
    }

  len = ipv6 ? build_ipv6(pkt, group, ttl) : build_ipv4(pkt, group, ttl);
  if (write(g_dev[dev].fd, pkt, len) != len)
    {
      printf("  write to %s failed: %d\n", g_dev[dev].name, errno);
    }

  usleep(FORWARD_WAIT);

  for (i = 0; i < NDEVS; i++)
    {
      count[i] = drain(i);
    }
}

#ifdef CONFIG_NET_IPFORWARD_MULTICAST
/****************************************************************************
 * Name: inject
 *
 * Description:
 *   Inject one packet as if it was received on tun0.
 *
 ****************************************************************************/

static void inject(bool ipv6, FAR const char *group, uint8_t ttl,
                   FAR int *count)
{
  inject_on(0, ipv6, group, ttl, count);
}
#endif

/****************************************************************************
 * Name: result
 *
 * Description:
 *   Record and print the result of one check.
 *
 ****************************************************************************/

static void result(bool ok, FAR const char *what, FAR const char *detail)
{
  printf("%s %-56s %s\n", ok ? "PASS" : "FAIL", what, detail);
  if (ok)
    {
      g_pass++;
    }
  else
    {
      g_fail++;
    }
}

#if defined(CONFIG_NET_IPFORWARD_MULTICAST) && \
    !(defined(CONFIG_SCHED_CAPABILITIES) && defined(CONFIG_BUILD_FLAT))
/****************************************************************************
 * Name: skip
 *
 * Description:
 *   Say that a check is not run.  It counts as neither passed nor failed.
 *
 ****************************************************************************/

static void skip(FAR const char *what, FAR const char *why)
{
  printf("SKIP %-56s %s\n", what, why);
}
#endif

/****************************************************************************
 * Name: check_fwd_on
 *
 * Description:
 *   Inject a packet on a device and check how many copies each device sent
 *   out.  check_fwd() injects it on tun0.
 *
 ****************************************************************************/

static void check_fwd_on(int dev, FAR const char *what, bool ipv6,
                         FAR const char *group, int exp0, int exp1,
                         int exp2)
{
  char detail[64];
  int count[NDEVS];

  inject_on(dev, ipv6, group, HOPLIMIT, count);
  snprintf(detail, sizeof(detail), "%d %d %d (expect %d %d %d)",
           count[0], count[1], count[2], exp0, exp1, exp2);
  result(count[0] == exp0 && count[1] == exp1 && count[2] == exp2,
         what, detail);
}

static void check_fwd(FAR const char *what, bool ipv6, FAR const char *group,
                      int exp0, int exp1, int exp2)
{
  check_fwd_on(0, what, ipv6, group, exp0, exp1, exp2);
}

#ifdef CONFIG_NET_IPFORWARD_MULTICAST
/****************************************************************************
 * Name: check_fwd_ttl
 *
 * Description:
 *   Inject an IPv4 packet with the given TTL on tun0 and check how many
 *   copies each device sent out.
 *
 ****************************************************************************/

static void check_fwd_ttl(FAR const char *what, FAR const char *group,
                          uint8_t ttl, int exp0, int exp1, int exp2)
{
  char detail[64];
  int count[NDEVS];

  inject_on(0, false, group, ttl, count);
  snprintf(detail, sizeof(detail), "%d %d %d (expect %d %d %d)",
           count[0], count[1], count[2], exp0, exp1, exp2);
  result(count[0] == exp0 && count[1] == exp1 && count[2] == exp2,
         what, detail);
}
#endif

/****************************************************************************
 * Name: tun_create
 *
 * Description:
 *   Create a TUN device.
 *
 ****************************************************************************/

static int tun_create(FAR struct ipfwdmcast_dev_s *dev)
{
  struct ifreq ifr;

  dev->fd = open("/dev/tun", O_RDWR);
  if (dev->fd < 0)
    {
      return -errno;
    }

  memset(&ifr, 0, sizeof(ifr));
  ifr.ifr_flags = IFF_TUN;
  if (ioctl(dev->fd, TUNSETIFF, (unsigned long)&ifr) < 0)
    {
      int ret = -errno;

      close(dev->fd);
      return ret;
    }

  strlcpy(dev->name, ifr.ifr_name, IFNAMSIZ);
  return 0;
}

/****************************************************************************
 * Name: tun_config
 *
 * Description:
 *   Give a TUN device the addresses 10.0.<n>.1/24 and fd00:<n>::1/64 and
 *   bring it up.
 *
 ****************************************************************************/

static void tun_config(FAR struct ipfwdmcast_dev_s *dev, int n)
{
  struct in6_addr addr6;
  struct in6_addr mask6;
  struct in_addr addr;
  struct in_addr mask;
  char str[32];

  snprintf(str, sizeof(str), "10.0.%d.1", n);
  inet_pton(AF_INET, str, &addr);
  inet_pton(AF_INET, "255.255.255.0", &mask);
  snprintf(str, sizeof(str), "fd00:%d::1", n);
  inet_pton(AF_INET6, str, &addr6);
  inet_pton(AF_INET6, "ffff:ffff:ffff:ffff::", &mask6);

  if (netlib_set_ipv4addr(dev->name, &addr) < 0 ||
      netlib_set_ipv4netmask(dev->name, &mask) < 0 ||
      netlib_set_ipv6addr(dev->name, &addr6) < 0 ||
      netlib_set_ipv6netmask(dev->name, &mask6) < 0 ||
      netlib_ifup(dev->name) < 0)
    {
      printf("  failed to configure %s\n", dev->name);
    }
}

/****************************************************************************
 * Name: join_ipv4
 *
 * Description:
 *   Join an IPv4 group on the device that has the address ifaddr.  The
 *   membership lasts until the returned socket is closed.
 *
 ****************************************************************************/

static int join_ipv4(FAR const char *group, FAR const char *ifaddr)
{
  struct ip_mreq mreq;
  int sd;

  sd = socket(AF_INET, SOCK_DGRAM, 0);
  if (sd < 0)
    {
      return -errno;
    }

  inet_pton(AF_INET, group, &mreq.imr_multiaddr);
  inet_pton(AF_INET, ifaddr, &mreq.imr_interface);
  if (setsockopt(sd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mreq,
                 sizeof(mreq)) < 0)
    {
      int ret = -errno;

      close(sd);
      return ret;
    }

  return sd;
}

/****************************************************************************
 * Name: check_value
 *
 * Description:
 *   Check a value against the expected one.
 *
 ****************************************************************************/

static void check_value(FAR const char *what, int value, int expect)
{
  char detail[64];

  snprintf(detail, sizeof(detail), "%d (expect %d)", value, expect);
  result(value == expect, what, detail);
}

#ifdef CONFIG_NET_IPFORWARD_MULTICAST

/****************************************************************************
 * Name: name
 *
 * Description:
 *   Name a check of one address family, "IPv4: <what>" or "IPv6: <what>".
 *   The name is valid until the next call.
 *
 ****************************************************************************/

static FAR const char *name(bool ipv6, FAR const char *what)
{
  snprintf(g_what, sizeof(g_what), "%s: %s", ipv6 ? "IPv6" : "IPv4", what);
  return g_what;
}

/****************************************************************************
 * Name: get_ifindex
 ****************************************************************************/

static int get_ifindex(FAR const char *ifname)
{
  struct ifreq ifr;

  memset(&ifr, 0, sizeof(ifr));
  strlcpy(ifr.ifr_name, ifname, IFNAMSIZ);
  if (ioctl(g_ctl, SIOCGIFINDEX, (unsigned long)&ifr) < 0)
    {
      return -errno;
    }

  return ifr.ifr_ifindex;
}

/****************************************************************************
 * Name: mrt_socket
 *
 * Description:
 *   Open a socket that can own multicast routing: a raw IPPROTO_IGMP socket
 *   for IPv4, a raw IPPROTO_ICMPV6 socket for IPv6.
 *
 ****************************************************************************/

static int mrt_socket(bool ipv6)
{
  int sd;

  sd = ipv6 ? socket(AF_INET6, SOCK_RAW, IPPROTO_ICMPV6) :
              socket(AF_INET, SOCK_RAW, IPPROTO_IGMP);
  return sd < 0 ? -errno : sd;
}

/****************************************************************************
 * Name: mrt_set
 *
 * Description:
 *   Set a multicast routing option at the level of the family.
 *
 ****************************************************************************/

static int mrt_set(int sd, bool ipv6, int option, FAR const void *value,
                   socklen_t len)
{
  return setsockopt(sd, ipv6 ? IPPROTO_IPV6 : IPPROTO_IP, option, value,
                    len) < 0 ? -errno : 0;
}

static int mrt_int(int sd, bool ipv6, int option, int value)
{
  return mrt_set(sd, ipv6, option, &value, sizeof(int));
}

static int mrt_init(int sd, bool ipv6)
{
  return mrt_int(sd, ipv6, ipv6 ? MRT6_INIT : MRT_INIT, 1);
}

static int mrt_done(int sd, bool ipv6)
{
  return mrt_int(sd, ipv6, ipv6 ? MRT6_DONE : MRT_DONE, 0);
}

static int mrt_flush(int sd, bool ipv6, int flags)
{
  return mrt_int(sd, ipv6, ipv6 ? MRT6_FLUSH : MRT_FLUSH, flags);
}

/****************************************************************************
 * Name: mrt_get
 *
 * Description:
 *   Get a multicast routing option, an int.  Returns the value or a
 *   negated errno value.
 *
 ****************************************************************************/

static int mrt_get(int sd, bool ipv6, int option)
{
  socklen_t len = sizeof(int);
  int value = 0;

  if (getsockopt(sd, ipv6 ? IPPROTO_IPV6 : IPPROTO_IP, option, &value,
                 &len) < 0)
    {
      return -errno;
    }

  return value;
}

/****************************************************************************
 * Name: mrt_addvif_flags / mrt_addvif / mrt_delvif
 *
 * Description:
 *   Add a vif (mif for IPv6) for a device given by its interface index, or
 *   delete one.  mrt_addvif() uses the supported flags: VIFF_USE_IFINDEX
 *   for IPv4, 0 for IPv6.
 *
 ****************************************************************************/

static int mrt_addvif_flags(int sd, bool ipv6, int vif, int ifindex,
                            int flags)
{
  struct mif6ctl mif;
  struct vifctl vifc;

  if (ipv6)
    {
      memset(&mif, 0, sizeof(mif));
      mif.mif6c_mifi  = vif;
      mif.mif6c_flags = flags;
      mif.mif6c_pifi  = ifindex;
      return mrt_set(sd, true, MRT6_ADD_MIF, &mif, sizeof(mif));
    }

  memset(&vifc, 0, sizeof(vifc));
  vifc.vifc_vifi        = vif;
  vifc.vifc_flags       = flags;
  vifc.vifc_threshold   = 1;
  vifc.vifc_lcl_ifindex = ifindex;
  return mrt_set(sd, false, MRT_ADD_VIF, &vifc, sizeof(vifc));
}

static int mrt_addvif(int sd, bool ipv6, int vif, int ifindex)
{
  return mrt_addvif_flags(sd, ipv6, vif, ifindex,
                          ipv6 ? 0 : VIFF_USE_IFINDEX);
}

static int mrt_delvif(int sd, bool ipv6, int vif)
{
  struct vifctl vifc;
  mifi_t mifi = vif;

  if (ipv6)
    {
      return mrt_set(sd, true, MRT6_DEL_MIF, &mifi, sizeof(mifi));
    }

  memset(&vifc, 0, sizeof(vifc));
  vifc.vifc_vifi = vif;
  return mrt_set(sd, false, MRT_DEL_VIF, &vifc, sizeof(vifc));
}

/****************************************************************************
 * Name: mrt_vifs
 *
 * Description:
 *   Add the vifs 0, 1 and 2 for tun0, tun1 and tun2.  Returns the first
 *   error, or zero.
 *
 ****************************************************************************/

static int mrt_vifs(int sd, bool ipv6)
{
  int ret = 0;
  int i;

  for (i = 0; i < NDEVS && ret == 0; i++)
    {
      ret = mrt_addvif(sd, ipv6, i, get_ifindex(g_dev[i].name));
    }

  return ret;
}

/****************************************************************************
 * Name: mrt_mfc
 *
 * Description:
 *   Add or delete the (*,G) entry of a group.  vifs is the set of vifs to
 *   forward to: a TTL threshold of 1 in mfcc_ttls for IPv4, a bit of
 *   mf6cc_ifset for IPv6.
 *
 ****************************************************************************/

static int mrt_mfc(int sd, bool ipv6, int op, FAR const char *group,
                   int parent, uint32_t vifs)
{
  static const int opt4[] =
  {
    MRT_ADD_MFC, MRT_DEL_MFC, MRT_ADD_MFC_PROXY, MRT_DEL_MFC_PROXY
  };

  static const int opt6[] =
  {
    MRT6_ADD_MFC, MRT6_DEL_MFC, MRT6_ADD_MFC_PROXY, MRT6_DEL_MFC_PROXY
  };

  struct mf6cctl mfc6;
  struct mfcctl mfc;
  int i;

  if (ipv6)
    {
      memset(&mfc6, 0, sizeof(mfc6));
      mfc6.mf6cc_origin.sin6_family   = AF_INET6;
      mfc6.mf6cc_mcastgrp.sin6_family = AF_INET6;
      inet_pton(AF_INET6, group, &mfc6.mf6cc_mcastgrp.sin6_addr);
      mfc6.mf6cc_parent = parent;
      for (i = 0; i < MAXMIFS; i++)
        {
          if ((vifs & VIF(i)) != 0)
            {
              IF_SET(i, &mfc6.mf6cc_ifset);
            }
        }

      return mrt_set(sd, true, opt6[op], &mfc6, sizeof(mfc6));
    }

  memset(&mfc, 0, sizeof(mfc));
  inet_pton(AF_INET, group, &mfc.mfcc_mcastgrp);
  mfc.mfcc_parent = parent;
  for (i = 0; i < MAXVIFS; i++)
    {
      mfc.mfcc_ttls[i] = (vifs & VIF(i)) != 0 ? 1 : 0;
    }

  return mrt_set(sd, false, opt4[op], &mfc, sizeof(mfc));
}

/****************************************************************************
 * Name: mrt_mfc_ttls
 *
 * Description:
 *   Add the IPv4 (*,G) entry of a group with the TTL thresholds of tun0,
 *   tun1 and tun2 in mfcc_ttls.
 *
 ****************************************************************************/

static int mrt_mfc_ttls(int sd, FAR const char *group, int parent,
                        uint8_t ttl0, uint8_t ttl1, uint8_t ttl2)
{
  struct mfcctl mfc;

  memset(&mfc, 0, sizeof(mfc));
  inet_pton(AF_INET, group, &mfc.mfcc_mcastgrp);
  mfc.mfcc_parent  = parent;
  mfc.mfcc_ttls[0] = ttl0;
  mfc.mfcc_ttls[1] = ttl1;
  mfc.mfcc_ttls[2] = ttl2;
  return mrt_set(sd, false, MRT_ADD_MFC, &mfc, sizeof(mfc));
}

/****************************************************************************
 * Name: mrt_owner
 *
 * Description:
 *   Open a socket, make it the owner and add the vifs of tun0..tun2.
 *   Returns the socket or a negated errno value.
 *
 ****************************************************************************/

static int mrt_owner(bool ipv6)
{
  int ret;
  int sd;

  sd = mrt_socket(ipv6);
  if (sd < 0)
    {
      return sd;
    }

  ret = mrt_init(sd, ipv6);
  if (ret == 0)
    {
      ret = mrt_vifs(sd, ipv6);
    }

  if (ret < 0)
    {
      close(sd);
      return ret;
    }

  return sd;
}

/****************************************************************************
 * Name: mrt_route
 *
 * Description:
 *   Open a new owner with the vifs of tun0..tun2 and the entry of a group
 *   from tun0 to tun1 and tun2.  Every group of checks starts with its own
 *   owner, so that a failure does not carry over to the next group.
 *
 ****************************************************************************/

static int mrt_route(bool ipv6, FAR const char *group)
{
  int ret;
  int sd;

  sd = mrt_owner(ipv6);
  if (sd < 0)
    {
      return sd;
    }

  ret = mrt_mfc(sd, ipv6, MFC_ADD, group, 0, ALLVIFS);
  if (ret < 0)
    {
      close(sd);
      return ret;
    }

  return sd;
}

#ifdef CONFIG_NET_STATISTICS
/****************************************************************************
 * Name: get_dropped
 *
 * Description:
 *   Read the number of dropped IPv4 or IPv6 packets from /proc/net/stat.
 *
 ****************************************************************************/

static int get_dropped(bool ipv6)
{
  FAR FILE *stream;
  FAR char *end;
  char line[160];
  unsigned long drop4;
  unsigned long drop6;
  int ret = -1;

  stream = fopen("/proc/net/stat", "r");
  if (stream == NULL)
    {
      return -1;
    }

  while (fgets(line, sizeof(line), stream) != NULL)
    {
      if (strncmp(line, "Dropped", 7) == 0)
        {
          drop4 = strtoul(&line[7], &end, 16);
          drop6 = strtoul(end, NULL, 16);
          ret   = (int)(ipv6 ? drop6 : drop4);
          break;
        }
    }

  fclose(stream);
  return ret;
}
#endif /* CONFIG_NET_STATISTICS */

/****************************************************************************
 * Name: get_iobfree
 *
 * Description:
 *   Get the number of free IOBs, -1 if it cannot be read.  /proc/iobinfo
 *   is gone, so this calls iob_navail() as testing/mm/iob does, which an
 *   application can only do in a flat build.
 *
 ****************************************************************************/

static int get_iobfree(void)
{
#ifdef CONFIG_BUILD_FLAT
  return iob_navail(false);
#else
  return -1;
#endif
}

/****************************************************************************
 * Name: nocap_main
 *
 * Description:
 *   A task that drops PR_CAP_ADMIN and then tries what a socket that is not
 *   the owner can do.  The results go to the caller, which checks them.
 *
 ****************************************************************************/

#if defined(CONFIG_SCHED_CAPABILITIES) && defined(CONFIG_BUILD_FLAT)
static int nocap_main(int argc, FAR char *argv[])
{
  FAR struct nocap_s *c = NULL;
  int sd;

  if (argc < 2 || sscanf(argv[1], "%p", (FAR void **)&c) != 1 || c == NULL)
    {
      return EXIT_FAILURE;
    }

  c->drop = prctl(PR_CAPS_DROP, PR_CAP_ADMIN) < 0 ? -errno : 0;
  c->caps = prctl(PR_CAPS_GET);

  sd = mrt_socket(c->ipv6);
  c->sd = sd < 0 ? sd : 0;
  if (sd >= 0)
    {
      c->init     = mrt_init(sd, c->ipv6);
      c->addvif   = mrt_addvif(sd, c->ipv6, 0, get_ifindex(g_dev[0].name));
      c->addmfc   = mrt_mfc(sd, c->ipv6, MFC_ADD, c->ipv6 ? GROUP6 : GROUP4,
                            0, ALLVIFS);
      c->flush    = mrt_flush(sd, c->ipv6, MRT_FLUSH_MFC);
      c->done_ret = mrt_done(sd, c->ipv6);
      c->version  = mrt_get(sd, c->ipv6, c->ipv6 ? MRT6_VERSION :
                                                   MRT_VERSION);
      close(sd);
    }

  c->done = true;
  return EXIT_SUCCESS;
}
#endif

/****************************************************************************
 * Name: test_nocap
 *
 * Description:
 *   Check that a socket of a task without PR_CAP_ADMIN gets EACCES when it
 *   is not the owner.  A task cannot get the capability back, so the checks
 *   run in a task of their own.  They need CONFIG_SCHED_CAPABILITIES:
 *   without it every task holds the capability.
 *
 ****************************************************************************/

static void test_nocap(bool ipv6)
{
#if defined(CONFIG_SCHED_CAPABILITIES) && defined(CONFIG_BUILD_FLAT)
  struct nocap_s c;
  char arg[32];
  FAR char *argv[2];
  int pid;
  int i;

  memset(&c, 0, sizeof(c));
  c.ipv6 = ipv6;
  snprintf(arg, sizeof(arg), "%p", &c);
  argv[0] = arg;
  argv[1] = NULL;

  pid = task_create("ipfwdnocap", 100, CONFIG_DEFAULT_TASK_STACKSIZE,
                    nocap_main, argv);
  check_value(name(ipv6, "start the task without PR_CAP_ADMIN"),
              pid > 0 ? 0 : -errno, 0);
  if (pid <= 0)
    {
      return;
    }

  for (i = 0; i < 500 && !c.done; i++)
    {
      usleep(10 * 1000);
    }

  check_value(name(ipv6, "the task finished"), c.done, true);
  if (!c.done)
    {
      return;
    }

  check_value(name(ipv6, "PR_CAPS_DROP of PR_CAP_ADMIN"), c.drop, 0);
  check_value(name(ipv6, "PR_CAP_ADMIN is gone"),
              c.caps >= 0 && (c.caps & PR_CAP_ADMIN) == 0, true);
  check_value(name(ipv6, "no PR_CAP_ADMIN, open the raw socket"), c.sd, 0);
  check_value(name(ipv6, "no PR_CAP_ADMIN, MRT_INIT EADDRINUSE"), c.init,
              -EADDRINUSE);
  check_value(name(ipv6, "no PR_CAP_ADMIN, MRT_ADD_VIF EACCES"), c.addvif,
              -EACCES);
  check_value(name(ipv6, "no PR_CAP_ADMIN, MRT_ADD_MFC EACCES"), c.addmfc,
              -EACCES);
  check_value(name(ipv6, "no PR_CAP_ADMIN, MRT_FLUSH EACCES"), c.flush,
              -EACCES);
  check_value(name(ipv6, "no PR_CAP_ADMIN, MRT_DONE EACCES"), c.done_ret,
              -EACCES);
  check_value(name(ipv6, "no PR_CAP_ADMIN, MRT_VERSION still read"),
              c.version, 0x0305);
#elif !defined(CONFIG_SCHED_CAPABILITIES)
  skip(name(ipv6, "a task without PR_CAP_ADMIN"),
       "CONFIG_SCHED_CAPABILITIES is off: every task holds it");
#else
  skip(name(ipv6, "a task without PR_CAP_ADMIN"),
       "needs CONFIG_BUILD_FLAT");
#endif
}

/****************************************************************************
 * Name: test_owner
 *
 * Description:
 *   Check which sockets can own multicast routing and what the others get.
 *
 ****************************************************************************/

static void test_owner(bool ipv6, FAR const char *group)
{
  int owner;
  int other;
  int sd;

  check_fwd(name(ipv6, "no owner, not forwarded"), ipv6, group, 0, 0, 0);

  /* Only raw IPPROTO_IGMP (IPPROTO_ICMPV6) sockets can own it */

  sd = socket(ipv6 ? AF_INET6 : AF_INET, SOCK_DGRAM, 0);
  check_value(name(ipv6, "UDP socket, MRT_INIT EOPNOTSUPP"),
              mrt_init(sd, ipv6), -EOPNOTSUPP);
  check_value(name(ipv6, "UDP socket, MRT_VERSION EOPNOTSUPP"),
              mrt_get(sd, ipv6, ipv6 ? MRT6_VERSION : MRT_VERSION),
              -EOPNOTSUPP);
  close(sd);

  sd = ipv6 ? socket(AF_INET6, SOCK_DGRAM, IPPROTO_ICMPV6) :
              socket(AF_INET, SOCK_RAW, IPPROTO_ICMP);
  check_value(name(ipv6, ipv6 ? "ICMPv6 datagram socket, EOPNOTSUPP" :
                                "raw ICMP socket, EOPNOTSUPP"),
              mrt_init(sd, ipv6), -EOPNOTSUPP);
  close(sd);

  owner = mrt_socket(ipv6);
  other = mrt_socket(ipv6);
  if (owner < 0 || other < 0)
    {
      result(false, name(ipv6, "open the raw sockets"), "");
      return;
    }

  check_value(name(ipv6, "MRT_INIT"), mrt_init(owner, ipv6), 0);
  check_value(name(ipv6, "MRT_VERSION is 0x0305"),
              mrt_get(owner, ipv6, ipv6 ? MRT6_VERSION : MRT_VERSION),
              0x0305);
  check_value(name(ipv6, "owner, MRT_INIT again EADDRINUSE"),
              mrt_init(owner, ipv6), -EADDRINUSE);

  /* MRT_INIT fails for everybody while there is an owner, and options can
   * be read.
   */

  check_value(name(ipv6, "non-owner, MRT_INIT EADDRINUSE"),
              mrt_init(other, ipv6), -EADDRINUSE);
  check_value(name(ipv6, "non-owner, MRT_VERSION still read"),
              mrt_get(other, ipv6, ipv6 ? MRT6_VERSION : MRT_VERSION),
              0x0305);

  /* A task without PR_CAP_ADMIN can't change anything */

  test_nocap(ipv6);

  /* MRT_DONE needs the owner, whatever the capabilities */

  check_value(name(ipv6, "non-owner, MRT_DONE EACCES"),
              mrt_done(other, ipv6), -EACCES);

  /* A task with PR_CAP_ADMIN can change the vifs and the entries (without
   * CONFIG_SCHED_CAPABILITIES every task holds it), but it does not become
   * the owner.
   */

  check_value(name(ipv6, "non-owner with PR_CAP_ADMIN, MRT_ADD_VIF"),
              mrt_vifs(other, ipv6), 0);
  check_value(name(ipv6, "non-owner with PR_CAP_ADMIN, MRT_ADD_MFC"),
              mrt_mfc(other, ipv6, MFC_ADD, group, 0, ALLVIFS), 0);
  check_fwd(name(ipv6, "non-owner with PR_CAP_ADMIN, entry forwards"),
            ipv6, group, 0, 1, 1);
  check_value(name(ipv6, "non-owner with PR_CAP_ADMIN, MRT_DEL_MFC"),
              mrt_mfc(other, ipv6, MFC_DEL, group, 0, 0), 0);
  check_fwd(name(ipv6, "non-owner with PR_CAP_ADMIN, entry deleted"),
            ipv6, group, 0, 0, 0);
  check_value(name(ipv6, "non-owner with PR_CAP_ADMIN, MRT_DEL_VIF"),
              mrt_delvif(other, ipv6, 2), 0);
  check_value(name(ipv6, "non-owner with PR_CAP_ADMIN, MRT_FLUSH"),
              mrt_flush(other, ipv6, MRT_FLUSH_MFC | MRT_FLUSH_VIFS), 0);
  check_value(name(ipv6, "non-owner with PR_CAP_ADMIN, MRT_DONE EACCES"),
              mrt_done(other, ipv6), -EACCES);

  /* MRT_INIT of another socket fails only while there is an owner */

  check_value(name(ipv6, "MRT_DONE of a non-owner kept the owner"),
              mrt_init(other, ipv6), -EADDRINUSE);
  check_value(name(ipv6, "non-owner with PR_CAP_ADMIN, MRT_INIT"),
              mrt_init(other, ipv6), -EADDRINUSE);

  /* Closing another socket does not release the ownership */

  close(other);
  sd = mrt_socket(ipv6);
  check_value(name(ipv6, "non-owner closed, the owner keeps the ownership"),
              mrt_init(sd, ipv6), -EADDRINUSE);
  close(sd);

  /* Closing the owner releases it */

  close(owner);
  sd = mrt_socket(ipv6);
  check_value(name(ipv6, "owner closed, the ownership is released"),
              mrt_init(sd, ipv6), 0);
  close(sd);
}

/****************************************************************************
 * Name: test_match
 *
 * Description:
 *   Check which packets an entry forwards, and where.
 *
 ****************************************************************************/

static void test_match(bool ipv6, FAR const char *group)
{
  FAR const char *local = ipv6 ? "ff02::9" : "224.0.0.9";
  int count[NDEVS];
  int sd;
#ifdef CONFIG_NET_STATISTICS
  int before;
#endif

  sd = mrt_owner(ipv6);
  check_value(name(ipv6, "MRT_INIT and the vifs of tun0, tun1 and tun2"),
              sd >= 0 ? 0 : sd, 0);

  check_fwd(name(ipv6, "owner and vifs, no entry, not forwarded"), ipv6,
            group, 0, 0, 0);

  mrt_mfc(sd, ipv6, MFC_ADD, group, 0, VIF(0) | VIF(1));
  check_fwd(name(ipv6, "entry from tun0 to {tun1}, tun1 only"), ipv6,
            group, 0, 1, 0);

  check_value(name(ipv6, "MRT_ADD_MFC again replaces the entry"),
              mrt_mfc(sd, ipv6, MFC_ADD, group, 0, ALLVIFS), 0);
  check_fwd(name(ipv6, "entry to {tun1,tun2}, both"), ipv6, group,
            0, 1, 1);
  check_fwd(name(ipv6, "never back out the arrival device"), ipv6, group,
            0, 1, 1);

  /* (*,G) matching as on Linux: the arrival vif must be the parent and be
   * listed in the entry.
   */

  mrt_mfc(sd, ipv6, MFC_ADD, group, 0, VIF(1) | VIF(2));
  check_fwd(name(ipv6, "parent not listed, not forwarded"), ipv6, group,
            0, 0, 0);
  mrt_mfc(sd, ipv6, MFC_ADD, group, 1, ALLVIFS);
  check_fwd(name(ipv6, "arrival vif not the parent, not forwarded"), ipv6,
            group, 0, 0, 0);
  mrt_mfc(sd, ipv6, MFC_ADD, group, 0, ALLVIFS);

  /* The other filters still apply */

  check_fwd(name(ipv6, "other group, not forwarded"), ipv6,
            ipv6 ? "ff05::9999" : "239.9.9.9", 0, 0, 0);
  inject(ipv6, group, 1, count);
  check_value(name(ipv6, "TTL or hop limit 1, not forwarded"),
              count[0] + count[1] + count[2], 0);
  mrt_mfc(sd, ipv6, MFC_ADD, local, 0, ALLVIFS);
  check_fwd(name(ipv6, "link-local group, not forwarded"), ipv6, local,
            0, 0, 0);
  mrt_mfc(sd, ipv6, MFC_DEL, local, 0, 0);

#ifdef CONFIG_NET_STATISTICS
  before = get_dropped(ipv6);
  inject(ipv6, group, HOPLIMIT, count);
  check_value(name(ipv6, "forwarded, not counted as dropped"),
              get_dropped(ipv6) - before, 0);

  if (!ipv6)
    {
      before = get_dropped(false);
      inject(false, "239.9.9.9", HOPLIMIT, count);
      check_value("IPv4: not forwarded, counted as dropped",
                  get_dropped(false) - before, 1);
    }
#endif

  close(sd);
}

/****************************************************************************
 * Name: test_vifs
 *
 * Description:
 *   Check what happens to an entry when its vifs are deleted and added, and
 *   when a device goes down and up.  The entry of the group forwards from
 *   tun0 to tun1 and tun2 on entry and on return.
 *
 ****************************************************************************/

static void test_vifs(bool ipv6, FAR const char *group)
{
  int sd = mrt_route(ipv6, group);
  int ifindex0 = get_ifindex(g_dev[0].name);
  int ifindex2 = get_ifindex(g_dev[2].name);

  mrt_delvif(sd, ipv6, 2);
  check_fwd(name(ipv6, "vif of tun2 deleted, tun1 only"), ipv6, group,
            0, 1, 0);
  mrt_addvif(sd, ipv6, 2, ifindex2);
  check_fwd(name(ipv6, "vif of tun2 added again, both"), ipv6, group,
            0, 1, 1);

  mrt_delvif(sd, ipv6, 0);
  check_fwd(name(ipv6, "arrival device not a vif, not forwarded"), ipv6,
            group, 0, 0, 0);
  mrt_addvif(sd, ipv6, 0, ifindex0);
  check_fwd(name(ipv6, "arrival vif added again, forwarded"), ipv6, group,
            0, 1, 1);

  /* An entry only takes the vifs that exist when it is added */

  mrt_delvif(sd, ipv6, 2);
  mrt_mfc(sd, ipv6, MFC_ADD, group, 0, ALLVIFS);
  mrt_addvif(sd, ipv6, 2, ifindex2);
  check_fwd(name(ipv6, "vif added after the entry, not in it"), ipv6,
            group, 0, 1, 0);
  mrt_mfc(sd, ipv6, MFC_ADD, group, 0, ALLVIFS);
  check_fwd(name(ipv6, "entry added again, the vif is in it"), ipv6,
            group, 0, 1, 1);

  /* A device that goes down keeps its vif and the entries */

  netlib_ifdown(g_dev[1].name);
  check_fwd(name(ipv6, "tun1 down, tun2 only"), ipv6, group, 0, 0, 1);
  netlib_ifup(g_dev[1].name);
  usleep(FORWARD_WAIT);
  drain(1);
  check_fwd(name(ipv6, "tun1 up again, forwarding resumes"), ipv6, group,
            0, 1, 1);
  close(sd);
}

/****************************************************************************
 * Name: test_proxy
 *
 * Description:
 *   Check MRT_DEL_MFC and the _PROXY variants, which match the parent too.
 *
 ****************************************************************************/

static void test_proxy(bool ipv6, FAR const char *group)
{
  int sd = mrt_route(ipv6, group);

  check_value(name(ipv6, "MRT_DEL_MFC"),
              mrt_mfc(sd, ipv6, MFC_DEL, group, 0, 0), 0);
  check_value(name(ipv6, "MRT_DEL_MFC of a missing entry, ENOENT"),
              mrt_mfc(sd, ipv6, MFC_DEL, group, 0, 0), -ENOENT);

  mrt_mfc(sd, ipv6, MFC_ADD_PROXY, group, 0, VIF(0) | VIF(1));
  check_value(name(ipv6, "_PROXY: a second entry with parent tun1"),
              mrt_mfc(sd, ipv6, MFC_ADD_PROXY, group, 1, ALLVIFS), 0);
  check_fwd(name(ipv6, "_PROXY: the entry of the arrival vif is used"),
            ipv6, group, 0, 1, 0);
  check_value(name(ipv6, "_PROXY: delete the entry with parent tun1"),
              mrt_mfc(sd, ipv6, MFC_DEL_PROXY, group, 1, 0), 0);
  check_value(name(ipv6, "_PROXY: delete it again, ENOENT"),
              mrt_mfc(sd, ipv6, MFC_DEL_PROXY, group, 1, 0), -ENOENT);
  check_fwd(name(ipv6, "_PROXY: the entry with parent tun0 is left"),
            ipv6, group, 0, 1, 0);
  close(sd);
}

/****************************************************************************
 * Name: test_vif0
 *
 * Description:
 *   Vif 0 is a valid vif, so a parent of 0 must not mean "any parent", in
 *   the forwarding or in the matching of the _PROXY options, as on Linux.
 *
 ****************************************************************************/

static void test_vif0(bool ipv6, FAR const char *group)
{
  int sd = mrt_route(ipv6, group);

  /* An entry with the parent vif 0 (tun0) to every vif */

  check_fwd_on(1, name(ipv6, "parent vif 0, arrival vif 1, not forwarded"),
               ipv6, group, 0, 0, 0);
  check_fwd_on(2, name(ipv6, "parent vif 0, arrival vif 2, not forwarded"),
               ipv6, group, 0, 0, 0);
  check_fwd_on(0, name(ipv6, "parent vif 0, arrival vif 0, forwarded"),
               ipv6, group, 0, 1, 1);

  /* A _PROXY entry with the parent 0 is a second entry, next to the one
   * with the parent 1, and does not replace it.
   */

  check_value(name(ipv6, "_PROXY: the entry with parent vif 0 is deleted"),
              mrt_mfc(sd, ipv6, MFC_DEL_PROXY, group, 0, 0), 0);
  mrt_mfc(sd, ipv6, MFC_ADD_PROXY, group, 1, ALLVIFS);
  check_value(name(ipv6, "_PROXY: parent vif 0 is added next to parent 1"),
              mrt_mfc(sd, ipv6, MFC_ADD_PROXY, group, 0, ALLVIFS),
              0);
  check_fwd_on(0, name(ipv6, "_PROXY: arrival on vif 0, the entry of vif 0"),
               ipv6, group, 0, 1, 1);
  check_fwd_on(1, name(ipv6, "_PROXY: arrival on vif 1, the entry of vif 1"),
               ipv6, group, 1, 0, 1);
  close(sd);
}

/****************************************************************************
 * Name: test_onevif
 *
 * Description:
 *   A device has at most one vif.  Linux allows several, but then it
 *   compares the device of the parent vif with the receiving device, and
 *   here the parent has to be the arrival vif.  A second vif for tun0 fails
 *   with EADDRINUSE, and the vif that exists keeps working.
 *
 ****************************************************************************/

static void test_onevif(bool ipv6, FAR const char *group)
{
  int sd = mrt_owner(ipv6);

  check_value(name(ipv6, "second vif 3 for tun0, EADDRINUSE"),
              mrt_addvif(sd, ipv6, 3, get_ifindex(g_dev[0].name)),
              -EADDRINUSE);

  mrt_mfc(sd, ipv6, MFC_ADD, group, 0, ALLVIFS);
  check_fwd(name(ipv6, "after the refused vif, vif 0 forwards"), ipv6,
            group, 0, 1, 1);
  close(sd);
}

/****************************************************************************
 * Name: test_ttls
 *
 * Description:
 *   Check the TTL thresholds of the IPv4 entries, as on Linux: a packet is
 *   forwarded to a vif if its TTL is above the threshold of the vif in
 *   mfcc_ttls, and 0 and 255 mean that the vif is not used.  A packet
 *   with a TTL of 1 is never forwarded.
 *
 ****************************************************************************/

static void test_ttls(FAR const char *group)
{
  int sd = mrt_owner(false);

  check_value("IPv4: thresholds 1 1 1, MRT_ADD_MFC",
              mrt_mfc_ttls(sd, group, 0, 1, 1, 1), 0);
  check_fwd_ttl("IPv4: threshold 1, TTL 2, forwarded", group, 2,
                0, 1, 1);

  /* A middle value: tun1 above 5, tun2 above 100 */

  check_value("IPv4: thresholds 1 5 100, MRT_ADD_MFC",
              mrt_mfc_ttls(sd, group, 0, 1, 5, 100), 0);
  check_fwd_ttl("IPv4: threshold 5 and 100, TTL 2, not forwarded", group,
                2, 0, 0, 0);
  check_fwd_ttl("IPv4: TTL equal to the threshold 5, not forwarded", group,
                5, 0, 0, 0);
  check_fwd_ttl("IPv4: TTL above the threshold 5, forwarded", group, 6,
                0, 1, 0);
  check_fwd_ttl("IPv4: TTL equal to the threshold 100, not forwarded",
                group, 100, 0, 1, 0);
  check_fwd_ttl("IPv4: TTL above the threshold 100, forwarded", group, 101,
                0, 1, 1);

  /* The largest threshold, and 0 which is not used */

  check_value("IPv4: thresholds 1 254 0, MRT_ADD_MFC",
              mrt_mfc_ttls(sd, group, 0, 1, 254, 0), 0);
  check_fwd_ttl("IPv4: TTL equal to the threshold 254, not forwarded",
                group, 254, 0, 0, 0);
  check_fwd_ttl("IPv4: TTL 255, threshold 254 forwarded, 0 not used",
                group, 255, 0, 1, 0);

  /* 255 is not used either, whatever the TTL */

  check_value("IPv4: thresholds 1 255 255, MRT_ADD_MFC",
              mrt_mfc_ttls(sd, group, 0, 1, 255, 255), 0);
  check_fwd_ttl("IPv4: threshold 255, TTL 255, not forwarded", group, 255,
                0, 0, 0);

  /* The parent has to be listed (a threshold of 0 is not listed), but its
   * own threshold is not compared with the TTL, as on Linux.
   */

  check_value("IPv4: thresholds 0 5 5, MRT_ADD_MFC",
              mrt_mfc_ttls(sd, group, 0, 0, 5, 5), 0);
  check_fwd_ttl("IPv4: parent with threshold 0, not forwarded", group, 64,
                0, 0, 0);
  check_value("IPv4: thresholds 200 5 5, MRT_ADD_MFC",
              mrt_mfc_ttls(sd, group, 0, 200, 5, 5), 0);
  check_fwd_ttl("IPv4: parent with threshold 200, TTL 64, forwarded",
                group, 64, 0, 1, 1);

  /* Adding the entry again replaces the thresholds */

  check_value("IPv4: thresholds 1 1 1 again, MRT_ADD_MFC",
              mrt_mfc_ttls(sd, group, 0, 1, 1, 1), 0);
  check_fwd_ttl("IPv4: the thresholds were replaced, TTL 2, forwarded",
                group, 2, 0, 1, 1);
  close(sd);
}

/****************************************************************************
 * Name: test_errors
 *
 * Description:
 *   Check the errors of the options, as on Linux.
 *
 ****************************************************************************/

static void test_errors(bool ipv6, FAR const char *group)
{
  FAR const char *errgroup = ipv6 ? ERRGROUP6 : ERRGROUP4;
  int sd = mrt_route(ipv6, group);
  int level = ipv6 ? IPPROTO_IPV6 : IPPROTO_IP;
  int ifindex1 = get_ifindex(g_dev[1].name);
  struct mf6cctl mfc6;
  struct mfcctl mfc;
  struct vifctl vifc;
  socklen_t len;
  short value = 0;

  check_value(name(ipv6, "vif 32, ENFILE"),
              mrt_addvif(sd, ipv6, 32, ifindex1), -ENFILE);
  check_value(name(ipv6, "vif that exists, EADDRINUSE"),
              mrt_addvif(sd, ipv6, 1, ifindex1), -EADDRINUSE);
  check_value(name(ipv6, "unknown interface index, EADDRNOTAVAIL"),
              mrt_addvif(sd, ipv6, 5, 99), -EADDRNOTAVAIL);
  check_value(name(ipv6, "delete a missing vif, EADDRNOTAVAIL"),
              mrt_delvif(sd, ipv6, 5), -EADDRNOTAVAIL);

  if (ipv6)
    {
      check_value("IPv6: MIFF_REGISTER, EINVAL",
                  mrt_addvif_flags(sd, true, 5, ifindex1, MIFF_REGISTER),
                  -EINVAL);
      check_value("IPv6: MRT6_ADD_MIF too short, EINVAL",
                  mrt_set(sd, true, MRT6_ADD_MIF, &value, sizeof(value)),
                  -EINVAL);
      check_value("IPv6: MRT6_DEL_MIF too short, EINVAL",
                  mrt_set(sd, true, MRT6_DEL_MIF, &value, 1), -EINVAL);
      check_value("IPv6: MRT6_DEL_MIF 40, EADDRNOTAVAIL",
                  mrt_delvif(sd, true, 40), -EADDRNOTAVAIL);
    }
  else
    {
      check_value("IPv4: vif by local address (flags 0), EINVAL",
                  mrt_addvif_flags(sd, false, 5, ifindex1, 0), -EINVAL);
      check_value("IPv4: VIFF_TUNNEL, EINVAL",
                  mrt_addvif_flags(sd, false, 5, ifindex1, VIFF_TUNNEL),
                  -EINVAL);
      check_value("IPv4: VIFF_REGISTER, EINVAL",
                  mrt_addvif_flags(sd, false, 5, ifindex1, VIFF_REGISTER),
                  -EINVAL);
      memset(&vifc, 0, sizeof(vifc));
      check_value("IPv4: MRT_ADD_VIF with a wrong length, EINVAL",
                  mrt_set(sd, false, MRT_ADD_VIF, &vifc, sizeof(vifc) - 1),
                  -EINVAL);
      check_value("IPv4: MRT_DEL_VIF 32, ENFILE",
                  mrt_delvif(sd, false, 32), -ENFILE);
    }

  /* Entries */

  check_value(name(ipv6, "group not multicast, EINVAL"),
              mrt_mfc(sd, ipv6, MFC_ADD, ipv6 ? "fd00::1" : "10.0.0.1",
                      0, ALLVIFS), -EINVAL);
  check_value(name(ipv6, "group ANY, EOPNOTSUPP"),
              mrt_mfc(sd, ipv6, MFC_ADD, ipv6 ? "::" : "0.0.0.0",
                      0, ALLVIFS), -EOPNOTSUPP);
  check_value(name(ipv6, "parent 32, ENFILE"),
              mrt_mfc(sd, ipv6, MFC_ADD, errgroup, 32, ALLVIFS), -ENFILE);

  if (ipv6)
    {
      memset(&mfc6, 0, sizeof(mfc6));
      inet_pton(AF_INET6, "fd00::99", &mfc6.mf6cc_origin.sin6_addr);
      inet_pton(AF_INET6, errgroup, &mfc6.mf6cc_mcastgrp.sin6_addr);
      check_value("IPv6: (S,G) entry, EOPNOTSUPP",
                  mrt_set(sd, true, MRT6_ADD_MFC, &mfc6, sizeof(mfc6)),
                  -EOPNOTSUPP);
      check_value("IPv6: MRT6_ADD_MFC too short, EINVAL",
                  mrt_set(sd, true, MRT6_ADD_MFC, &mfc6, sizeof(mfc6) - 1),
                  -EINVAL);
    }
  else
    {
      memset(&mfc, 0, sizeof(mfc));
      inet_pton(AF_INET, errgroup, &mfc.mfcc_mcastgrp);
      mfc.mfcc_ttls[1] = 1;
      inet_pton(AF_INET, SRCADDR4, &mfc.mfcc_origin);
      check_value("IPv4: (S,G) entry, EOPNOTSUPP",
                  mrt_set(sd, false, MRT_ADD_MFC, &mfc, sizeof(mfc)),
                  -EOPNOTSUPP);
      check_value("IPv4: MRT_ADD_MFC with a wrong length, EINVAL",
                  mrt_set(sd, false, MRT_ADD_MFC, &mfc, sizeof(mfc) + 1),
                  -EINVAL);
    }

  /* Other options */

  check_value(name(ipv6, "MRT_INIT with a short argument, EINVAL"),
              mrt_set(sd, ipv6, ipv6 ? MRT6_INIT : MRT_INIT, &value,
                      sizeof(value)), -EINVAL);
  check_value(name(ipv6, "MRT_FLUSH with a short argument, EINVAL"),
              mrt_set(sd, ipv6, ipv6 ? MRT6_FLUSH : MRT_FLUSH, &value,
                      sizeof(value)), -EINVAL);
  check_value(name(ipv6, "MRT_DONE with a NULL argument, EFAULT"),
              setsockopt(sd, level, ipv6 ? MRT6_DONE : MRT_DONE, NULL, 0)
              < 0 ? -errno : 0, -EFAULT);
  check_value(name(ipv6, "MRT_ASSERT, ENOPROTOOPT"),
              mrt_int(sd, ipv6, ipv6 ? MRT6_ASSERT : MRT_ASSERT, 1),
              -ENOPROTOOPT);
  check_value(name(ipv6, "MRT_PIM, ENOPROTOOPT"),
              mrt_int(sd, ipv6, ipv6 ? MRT6_PIM : MRT_PIM, 1),
              -ENOPROTOOPT);
  check_value(name(ipv6, "MRT_TABLE, ENOPROTOOPT"),
              mrt_int(sd, ipv6, ipv6 ? MRT6_TABLE : MRT_TABLE, 1),
              -ENOPROTOOPT);
  check_value(name(ipv6, "set MRT_VERSION, ENOPROTOOPT"),
              mrt_int(sd, ipv6, ipv6 ? MRT6_VERSION : MRT_VERSION, 1),
              -ENOPROTOOPT);
  check_value(name(ipv6, "get MRT_PIM, ENOPROTOOPT"),
              mrt_get(sd, ipv6, ipv6 ? MRT6_PIM : MRT_PIM), -ENOPROTOOPT);

  len = 2;
  value = 0;
  getsockopt(sd, level, ipv6 ? MRT6_VERSION : MRT_VERSION, &value, &len);
  check_value(name(ipv6, "MRT_VERSION into 2 bytes, length 2"), len, 2);

  check_fwd(name(ipv6, "the errors changed nothing"), ipv6, group,
            0, 1, 1);
  check_fwd(name(ipv6, "the errors added no entry"), ipv6, errgroup,
            0, 0, 0);
  close(sd);
}

/****************************************************************************
 * Name: test_flush
 *
 * Description:
 *   Check MRT_FLUSH and MRT_DONE.
 *
 ****************************************************************************/

static void test_flush(bool ipv6, FAR const char *group)
{
  int sd = mrt_route(ipv6, group);
  int ifindex0 = get_ifindex(g_dev[0].name);

  check_value(name(ipv6, "MRT_FLUSH of the static flags only"),
              mrt_flush(sd, ipv6,
                        MRT_FLUSH_MFC_STATIC | MRT_FLUSH_VIFS_STATIC), 0);
  check_fwd(name(ipv6, "static flags only, nothing deleted"), ipv6, group,
            0, 1, 1);

  mrt_flush(sd, ipv6, MRT_FLUSH_MFC);
  check_fwd(name(ipv6, "MRT_FLUSH_MFC, not forwarded"), ipv6, group,
            0, 0, 0);
  check_value(name(ipv6, "MRT_FLUSH_MFC keeps the vifs"),
              mrt_addvif(sd, ipv6, 0, ifindex0), -EADDRINUSE);

  mrt_mfc(sd, ipv6, MFC_ADD, group, 0, ALLVIFS);
  mrt_flush(sd, ipv6, MRT_FLUSH_VIFS);
  check_fwd(name(ipv6, "MRT_FLUSH_VIFS, not forwarded"), ipv6, group,
            0, 0, 0);
  check_value(name(ipv6, "MRT_FLUSH_VIFS, the vifs can be added"),
              mrt_vifs(sd, ipv6), 0);
  check_fwd(name(ipv6, "MRT_FLUSH_VIFS kept the entry"), ipv6, group,
            0, 1, 1);

  check_value(name(ipv6, "MRT_DONE"), mrt_done(sd, ipv6), 0);
  check_fwd(name(ipv6, "after MRT_DONE, not forwarded"), ipv6, group,
            0, 0, 0);
  check_value(name(ipv6, "after MRT_DONE, not the owner"),
              mrt_done(sd, ipv6), -EACCES);
  check_value(name(ipv6, "MRT_INIT after MRT_DONE"), mrt_init(sd, ipv6), 0);
  check_value(name(ipv6, "MRT_DONE deleted the vifs"), mrt_vifs(sd, ipv6),
              0);
  check_fwd(name(ipv6, "MRT_DONE deleted the entries"), ipv6, group,
            0, 0, 0);
  close(sd);
}

/****************************************************************************
 * Name: test_close
 *
 * Description:
 *   Check that closing the last descriptor of the owner releases the
 *   ownership and deletes everything, and only the last one.
 *
 ****************************************************************************/

static void test_close(bool ipv6, FAR const char *group)
{
  int sd = mrt_route(ipv6, group);
  int dupsd;

  dupsd = dup(sd);
  close(sd);
  check_fwd(name(ipv6, "dup: first close keeps the ownership"), ipv6,
            group, 0, 1, 1);
  check_value(name(ipv6, "dup: the duplicate is the owner"),
              mrt_flush(dupsd, ipv6, 0), 0);

  close(dupsd);
  check_fwd(name(ipv6, "owner closed, not forwarded"), ipv6, group,
            0, 0, 0);

  sd = mrt_socket(ipv6);
  check_value(name(ipv6, "owner closed, a new socket is not the owner"),
              mrt_done(sd, ipv6), -EACCES);
  check_value(name(ipv6, "owner closed, a new socket can MRT_INIT"),
              mrt_init(sd, ipv6), 0);
  check_value(name(ipv6, "owner closed, its vifs were deleted"),
              mrt_vifs(sd, ipv6), 0);
  check_fwd(name(ipv6, "owner closed, its entries were deleted"), ipv6,
            group, 0, 0, 0);
  close(sd);
}

/****************************************************************************
 * Name: test_family
 *
 * Description:
 *   Test multicast routing with one address family.
 *
 ****************************************************************************/

static void test_family(bool ipv6)
{
  FAR const char *group = ipv6 ? GROUP6 : GROUP4;

  printf("--- %s, CONFIG_NET_IPFORWARD_MULTICAST=y ---\n",
         ipv6 ? "IPv6" : "IPv4");

  test_owner(ipv6, group);
  test_match(ipv6, group);
  test_vifs(ipv6, group);
  test_proxy(ipv6, group);
  test_vif0(ipv6, group);
  test_onevif(ipv6, group);

  if (!ipv6)
    {
      test_ttls(group);
    }

  test_errors(ipv6, group);
  test_flush(ipv6, group);
  test_close(ipv6, group);
}

/****************************************************************************
 * Name: test_table
 *
 * Description:
 *   Test the size of the table, shared by IPv4 and IPv6, and the
 *   independence from the groups joined on the receiving device.
 *
 ****************************************************************************/

static void test_table(void)
{
  char group[24];
  int ret = 0;
  int sd4;
  int sd6;
  int sd;
  int i;

  printf("--- table and local membership ---\n");

  sd4 = mrt_owner(false);
  sd6 = mrt_owner(true);
  if (sd4 < 0 || sd6 < 0)
    {
      result(false, "table: owners", "");
      goto out;
    }

  sd = join_ipv4(GROUP4, "10.0.0.1");
  mrt_mfc(sd4, false, MFC_ADD, GROUP4, 0, ALLVIFS);
  check_fwd("IPv4: joined on tun0 and entry, forwarded", false, GROUP4,
            0, 1, 1);
  mrt_mfc(sd4, false, MFC_DEL, GROUP4, 0, 0);
  check_fwd("IPv4: joined on tun0, no entry, not forwarded", false, GROUP4,
            0, 0, 0);
  if (sd >= 0)
    {
      close(sd);
    }

  mrt_mfc(sd4, false, MFC_ADD, GROUP4, 0, ALLVIFS);
  check_fwd("IPv4: not joined, entry, forwarded", false, GROUP4, 0, 1, 1);
  mrt_mfc(sd4, false, MFC_DEL, GROUP4, 0, 0);

  for (i = 0; i < CONFIG_NET_IPFORWARD_MULTICAST_NENTRIES && ret == 0; i++)
    {
      snprintf(group, sizeof(group), "239.2.0.%d", i + 1);
      ret = mrt_mfc(sd4, false, MFC_ADD, group, 0, ALLVIFS);
    }

  check_value("fill the table", ret, 0);
  check_value("one more group, ENOMEM",
              mrt_mfc(sd4, false, MFC_ADD, "239.3.0.1", 0, ALLVIFS),
              -ENOMEM);
  check_value("IPv6 shares the table, ENOMEM",
              mrt_mfc(sd6, true, MFC_ADD, GROUP6, 0, ALLVIFS), -ENOMEM);
  check_value("an existing entry can still be updated",
              mrt_mfc(sd4, false, MFC_ADD, "239.2.0.1", 0, VIF(0) | VIF(1)),
              0);
  check_value("a deleted entry frees its slot",
              mrt_mfc(sd4, false, MFC_DEL, "239.2.0.1", 0, 0) ||
              mrt_mfc(sd6, true, MFC_ADD, GROUP6, 0, ALLVIFS), 0);
  check_fwd("IPv6: entry in the freed slot, forwarded", true, GROUP6,
            0, 1, 1);

  close(sd4);
  close(sd6);

  sd4 = mrt_owner(false);
  sd6 = -1;
  check_value("closing the owners freed the table",
              mrt_mfc(sd4, false, MFC_ADD, "239.3.0.1", 0, ALLVIFS), 0);

out:
  if (sd4 >= 0)
    {
      close(sd4);
    }

  if (sd6 >= 0)
    {
      close(sd6);
    }
}

/****************************************************************************
 * Name: stress_thread
 *
 * Description:
 *   Replace the entries of GROUP4 and GROUP6, with and without tun2, and
 *   add and delete other groups, until told to stop.  Every request must
 *   succeed.
 *
 ****************************************************************************/

static FAR void *stress_thread(FAR void *arg)
{
  FAR struct stress_s *st = arg;
  char group[24];

  while (!st->stop)
    {
      snprintf(group, sizeof(group), "239.9.0.%d", st->loops % 4 + 1);

      st->errors += mrt_mfc(st->sd4, false, MFC_ADD, GROUP4, 0,
                            ALLVIFS) != 0;
      st->errors += mrt_mfc(st->sd6, true, MFC_ADD, GROUP6, 0,
                            ALLVIFS) != 0;
      st->errors += mrt_mfc(st->sd4, false, MFC_ADD, group, 0,
                            ALLVIFS) != 0;

      /* Keep tun2 in the entries for a while, so that some packets are
       * forwarded through it and some are not.
       */

      usleep((st->loops % 7) * 1000);

      st->errors += mrt_mfc(st->sd4, false, MFC_ADD, GROUP4, 0,
                            VIF(0) | VIF(1)) != 0;
      st->errors += mrt_mfc(st->sd6, true, MFC_ADD, GROUP6, 0,
                            VIF(0) | VIF(1)) != 0;
      st->errors += mrt_mfc(st->sd4, false, MFC_DEL, group, 0, 0) != 0;
      st->loops++;
      usleep((st->loops % 3) * 1000);
    }

  return NULL;
}

/****************************************************************************
 * Name: test_stress
 *
 * Description:
 *   Forward multicast packets while another thread keeps changing the
 *   entries.  tun1 stays in the entries of GROUP4 and GROUP6 all the time,
 *   so it must get every packet, tun0 none, and a group without an entry
 *   must never be forwarded, whatever happens to tun2.
 *
 ****************************************************************************/

static void test_stress(void)
{
  struct stress_s st;
  pthread_t thread;
  char detail[96];
  int total[NDEVS];
  int count[NDEVS];
  int other = 0;
  int left = 0;
  int npkts = 0;
  int i;
  int j;

  printf("--- entries changed while packets are forwarded ---\n");

  memset(&st, 0, sizeof(st));
  memset(total, 0, sizeof(total));
  st.sd4 = mrt_owner(false);
  st.sd6 = mrt_owner(true);
  if (st.sd4 < 0 || st.sd6 < 0)
    {
      result(false, "stress: owners", "");
      goto out;
    }

  mrt_mfc(st.sd4, false, MFC_ADD, GROUP4, 0, VIF(0) | VIF(1));
  mrt_mfc(st.sd6, true, MFC_ADD, GROUP6, 0, VIF(0) | VIF(1));

  if (pthread_create(&thread, NULL, stress_thread, &st) != 0)
    {
      result(false, "stress: cannot create the thread", "");
      goto out;
    }

  for (i = 0; i < STRESS_PACKETS; i++)
    {
      uint8_t pkt[PKTSIZE];
      int len;

      if (i % 5 == 4)
        {
          /* A group without an entry, never configured by the thread */

          len = build_ipv4(pkt, STRESS_OTHER, HOPLIMIT);
          write(g_dev[0].fd, pkt, len);
          usleep(STRESS_WAIT);
          for (j = 0; j < NDEVS; j++)
            {
              other += drain(j);
            }

          continue;
        }

      len = (i & 1) != 0 ? build_ipv6(pkt, GROUP6, HOPLIMIT) :
                           build_ipv4(pkt, GROUP4, HOPLIMIT);
      if (write(g_dev[0].fd, pkt, len) == len)
        {
          npkts++;
        }

      usleep(STRESS_WAIT);
      for (j = 0; j < NDEVS; j++)
        {
          total[j] += drain(j);
        }
    }

  st.stop = true;
  pthread_join(thread, NULL);

  usleep(FORWARD_WAIT);
  for (j = 0; j < NDEVS; j++)
    {
      total[j] += drain(j);
    }

  snprintf(detail, sizeof(detail), "%d %d %d (expect 0 %d 0..%d)",
           total[0], total[1], total[2], npkts, npkts);
  result(total[0] == 0 && total[1] == npkts && total[2] <= npkts,
         "stress: tun1 gets every packet, tun0 none", detail);

  check_value("stress: group without an entry, not forwarded", other, 0);

  snprintf(detail, sizeof(detail), "%d in %d loops (expect 0)",
           st.errors, st.loops);
  result(st.errors == 0 && st.loops > 0, "stress: every request succeeded",
         detail);

  /* The thread left the entries without tun2 and deleted its groups */

  check_fwd("stress: afterwards tun1 only", false, GROUP4, 0, 1, 0);
  for (i = 0; i < 4; i++)
    {
      snprintf(detail, sizeof(detail), "239.9.0.%d", i + 1);
      inject(false, detail, HOPLIMIT, count);
      left += count[0] + count[1] + count[2];
    }

  check_value("stress: churned groups left no entry", left, 0);

out:
  if (st.sd4 >= 0)
    {
      close(st.sd4);
    }

  if (st.sd6 >= 0)
    {
      close(st.sd6);
    }
}

/****************************************************************************
 * Name: close_thread
 *
 * Description:
 *   Inject IPv4 and IPv6 packets of GROUP4 and GROUP6 as fast as the test
 *   allows, while the owners are closed.
 *
 ****************************************************************************/

static FAR void *close_thread(FAR void *arg)
{
  uint8_t pkt[PKTSIZE];
  int len;
  int i;

  for (i = 0; i < CLOSE_PACKETS; i++)
    {
      len = (i & 1) != 0 ? build_ipv6(pkt, GROUP6, HOPLIMIT) :
                           build_ipv4(pkt, GROUP4, HOPLIMIT);
      write(g_dev[0].fd, pkt, len);
      usleep(CLOSE_WAIT);
    }

  return NULL;
}

/****************************************************************************
 * Name: test_close_race
 *
 * Description:
 *   Close the owners while packets of their groups are being forwarded.
 *   Nothing must crash, no IOB must be lost, and nothing must be forwarded
 *   once the close has returned.
 *
 ****************************************************************************/

static void test_close_race(void)
{
  pthread_t thread;
  char detail[64];
  int count[NDEVS];
  int before;
  int after;
  int sd4;
  int sd6;
  int i;

  printf("--- owners closed while packets are forwarded ---\n");

  for (i = 0; i < NDEVS; i++)
    {
      drain(i);
    }

  before = get_iobfree();
  sd4 = mrt_owner(false);
  sd6 = mrt_owner(true);
  mrt_mfc(sd4, false, MFC_ADD, GROUP4, 0, ALLVIFS);
  mrt_mfc(sd6, true, MFC_ADD, GROUP6, 0, ALLVIFS);

  if (pthread_create(&thread, NULL, close_thread, NULL) != 0)
    {
      result(false, "close: cannot create the thread", "");
      close(sd4);
      close(sd6);
      return;
    }

  usleep(CLOSE_PACKETS * CLOSE_WAIT / 2);
  close(sd4);
  close(sd6);
  pthread_join(thread, NULL);

  usleep(FORWARD_WAIT);
  for (i = 0; i < NDEVS; i++)
    {
      drain(i);
    }

  inject(false, GROUP4, HOPLIMIT, count);
  check_value("close: IPv4 not forwarded after the close",
              count[0] + count[1] + count[2], 0);
  inject(true, GROUP6, HOPLIMIT, count);
  check_value("close: IPv6 not forwarded after the close",
              count[0] + count[1] + count[2], 0);

  usleep(FORWARD_WAIT);
  for (i = 0; i < NDEVS; i++)
    {
      drain(i);
    }

  after = get_iobfree();
  snprintf(detail, sizeof(detail), "%d free before, %d after", before,
           after);
  if (before < 0)
    {
      printf("SKIP %-56s %s\n", "close: no IOB lost",
             "the free IOBs cannot be counted in this build");
    }
  else
    {
      result(after == before, "close: no IOB lost", detail);
    }
}

/****************************************************************************
 * Name: test_unregister
 *
 * Description:
 *   A device that gets the interface index of an unregistered device must
 *   not inherit its vifs.  Devices are created and deleted until the index
 *   of the old tun2 is assigned again.
 *
 ****************************************************************************/

static void test_unregister(void)
{
  struct ipfwdmcast_dev_s dev;
  int oldindex;
  int newindex = 0;
  int tries;
  int sd4;
  int sd6;

  printf("--- unregister ---\n");

  sd4 = mrt_owner(false);
  sd6 = mrt_owner(true);
  mrt_mfc(sd4, false, MFC_ADD, GROUP4, 0, VIF(0) | VIF(2));
  mrt_mfc(sd6, true, MFC_ADD, GROUP6, 0, VIF(0) | VIF(2));
  check_fwd("IPv4: entry to {tun2} before tun2 is removed", false, GROUP4,
            0, 0, 1);
  check_fwd("IPv6: entry to {tun2} before tun2 is removed", true, GROUP6,
            0, 0, 1);

  oldindex = get_ifindex(g_dev[2].name);
  close(g_dev[2].fd);
  usleep(200 * 1000);

  for (tries = 0; tries < 80 && newindex != oldindex; tries++)
    {
      if (tun_create(&dev) < 0)
        {
          break;
        }

      newindex = get_ifindex(dev.name);
      if (newindex != oldindex)
        {
          close(dev.fd);
          usleep(50 * 1000);
        }
    }

  printf("  old tun2 had index %d, %s got index %d after %d devices\n",
         oldindex, dev.name, newindex, tries);
  if (newindex != oldindex)
    {
      result(false, "the old interface index was not assigned again", "");
      close(sd4);
      close(sd6);
      return;
    }

  g_dev[2] = dev;
  tun_config(&g_dev[2], 2);
  usleep(FORWARD_WAIT);
  drain(2);

  check_fwd("IPv4: new device with the old index gets nothing", false,
            GROUP4, 0, 0, 0);
  check_fwd("IPv6: new device with the old index gets nothing", true,
            GROUP6, 0, 0, 0);
  check_value("IPv4: the vif of the old device was deleted",
              mrt_addvif(sd4, false, 2, newindex), 0);
  check_value("IPv6: the mif of the old device was deleted",
              mrt_addvif(sd6, true, 2, newindex), 0);
  check_fwd("IPv4: vif added for the new device, forwarded", false, GROUP4,
            0, 0, 1);
  check_fwd("IPv6: mif added for the new device, forwarded", true, GROUP6,
            0, 0, 1);

  close(sd4);
  close(sd6);
}

/****************************************************************************
 * Name: route
 *
 * Description:
 *   Own the multicast routing of the family of a group and forward it from
 *   one device to the others, until the program is killed.
 *
 ****************************************************************************/

static int route(FAR const char *group, FAR const char *inif,
                 FAR char *outifs)
{
  bool ipv6 = strchr(group, ':') != NULL;
  FAR char *outif;
  FAR char *save;
  uint32_t vifs = VIF(0);
  int ifindex;
  int nvifs = 1;
  int ret;
  int sd;

  g_ctl = socket(AF_INET, SOCK_DGRAM, 0);
  sd = mrt_socket(ipv6);
  ret = sd < 0 ? sd : mrt_init(sd, ipv6);
  if (ret == 0)
    {
      ifindex = get_ifindex(inif);
      ret = ifindex < 0 ? ifindex : mrt_addvif(sd, ipv6, 0, ifindex);
    }

  for (outif = strtok_r(outifs, ",", &save); outif != NULL && ret == 0;
       outif = strtok_r(NULL, ",", &save))
    {
      ifindex = get_ifindex(outif);
      ret = ifindex < 0 ? ifindex : mrt_addvif(sd, ipv6, nvifs, ifindex);
      vifs |= VIF(nvifs++);
    }

  if (ret == 0)
    {
      ret = mrt_mfc(sd, ipv6, MFC_ADD, group, 0, vifs);
    }

  printf("route %s from %s: %d\n", group, inif, ret);
  if (ret < 0)
    {
      if (sd >= 0)
        {
          close(sd);
        }

      close(g_ctl);
      return EXIT_FAILURE;
    }

  /* The routes go away with the owner, when the program is killed */

  for (; ; )
    {
      sleep(60);
    }

  return EXIT_SUCCESS;
}

#else /* CONFIG_NET_IPFORWARD_MULTICAST */

/****************************************************************************
 * Name: test_flood
 *
 * Description:
 *   Without multicast routing, multicast packets are flooded through all
 *   the other devices.  IPv4 packets are only forwarded if their group was
 *   joined on the receiving device.  The MRT_* options are not handled.
 *
 ****************************************************************************/

static void test_flood(void)
{
  int one = 1;
  int sd;

  printf("--- CONFIG_NET_IPFORWARD_MULTICAST is not set ---\n");

  check_fwd("IPv4: group not joined on tun0, not forwarded", false,
            GROUP4, 0, 0, 0);

  sd = join_ipv4(GROUP4, "10.0.0.1");
  check_fwd("IPv4: group joined on tun0, flooded", false, GROUP4, 0, 1, 1);
  if (sd >= 0)
    {
      close(sd);
    }

  check_fwd("IPv6: flooded", true, GROUP6, 0, 1, 1);

  sd = socket(AF_INET, SOCK_DGRAM, 0);
  check_value("IPv4: MRT_INIT, ENOPROTOOPT",
              setsockopt(sd, IPPROTO_IP, MRT_INIT, &one, sizeof(one)) < 0 ?
              -errno : 0, -ENOPROTOOPT);
  close(sd);

  sd = socket(AF_INET6, SOCK_DGRAM, 0);
  check_value("IPv6: MRT6_INIT, ENOPROTOOPT",
              setsockopt(sd, IPPROTO_IPV6, MRT6_INIT, &one, sizeof(one)) < 0
              ? -errno : 0, -ENOPROTOOPT);
  close(sd);
}

#endif /* CONFIG_NET_IPFORWARD_MULTICAST */

/****************************************************************************
 * Name: show_usage
 ****************************************************************************/

static void show_usage(FAR const char *progname)
{
  printf("Usage:\n");
  printf("  %s                  Run the test with three TUN devices\n",
         progname);
#ifdef CONFIG_NET_IPFORWARD_MULTICAST
  printf("  %s route <group> <inif> <outif>[,<outif>...]\n", progname);
  printf("      Forward a group from one device to the others until the\n"
         "      program is killed, for example in the background with &\n");
#endif
  printf("  %s join <group> <ifaddr>\n", progname);
  printf("      Join an IPv4 group on the interface with that address and\n"
         "      keep the membership until the program is killed\n");
}

/****************************************************************************
 * Name: command
 *
 * Description:
 *   Handle the command line mode.
 *
 ****************************************************************************/

static int command(int argc, FAR char *argv[])
{
  int ret;

  if (argc >= 4 && strcmp(argv[1], "join") == 0)
    {
      ret = join_ipv4(argv[2], argv[3]);
      if (ret < 0)
        {
          printf("join %s on %s failed: %d\n", argv[2], argv[3], ret);
          return EXIT_FAILURE;
        }

      printf("joined %s on %s\n", argv[2], argv[3]);
      for (; ; )
        {
          sleep(60);
        }
    }

#ifdef CONFIG_NET_IPFORWARD_MULTICAST
  if (argc >= 5 && strcmp(argv[1], "route") == 0)
    {
      return route(argv[2], argv[3], argv[4]);
    }
#endif

  show_usage(argv[0]);
  return EXIT_FAILURE;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * ipfwdmcast_main
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  int ret;
  int i;

  if (argc > 1)
    {
      return command(argc, argv);
    }

  g_ctl = socket(AF_INET, SOCK_DGRAM, 0);
  if (g_ctl < 0)
    {
      printf("socket failed: %d\n", errno);
      return EXIT_FAILURE;
    }

  for (i = 0; i < NDEVS; i++)
    {
      ret = tun_create(&g_dev[i]);
      if (ret < 0)
        {
          printf("cannot create TUN device %d: %d\n", i, ret);
          return EXIT_FAILURE;
        }

      tun_config(&g_dev[i], i);
    }

  usleep(500 * 1000);
  for (i = 0; i < NDEVS; i++)
    {
      printf("%s ready\n", g_dev[i].name);
      drain(i);
    }

#ifdef CONFIG_NET_IPFORWARD_MULTICAST
  test_family(false);
  test_family(true);
  test_table();
  test_stress();
  test_close_race();
  test_unregister();
#else
  test_flood();
#endif

  printf("RESULT: %d passed, %d failed\n", g_pass, g_fail);

  for (i = 0; i < NDEVS; i++)
    {
      close(g_dev[i].fd);
    }

  close(g_ctl);
  return g_fail == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
