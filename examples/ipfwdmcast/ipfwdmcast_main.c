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
#include <sys/socket.h>
#include <sys/types.h>
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <nuttx/net/ioctl.h>
#include <nuttx/net/tun.h>

#ifdef CONFIG_NET_IPFORWARD_MCAST
#  include <nuttx/net/netfwd_mcast.h>
#endif

#include "netutils/netlib.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

/* tun0 is the receiving device, tun1 and tun2 are the egress devices */

#define NDEVS           3
#define PKTSIZE         512

#define GROUP4          "239.1.1.1"
#define GROUP6          "ff05::1234"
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
  int loops;              /* Rounds of requests done */
  int errors;             /* Requests that failed */
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

static struct ipfwdmcast_dev_s g_dev[NDEVS];
static int g_ctl = -1;    /* Socket for the ioctl commands */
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
 *   Inject one packet as if it was received on tun0, then count the copies
 *   that each device sent out.
 *
 ****************************************************************************/

static void inject(bool ipv6, FAR const char *group, uint8_t ttl,
                   FAR int *count)
{
  uint8_t pkt[PKTSIZE];
  int len;
  int i;

  for (i = 0; i < NDEVS; i++)
    {
      drain(i);
    }

  len = ipv6 ? build_ipv6(pkt, group, ttl) : build_ipv4(pkt, group, ttl);
  if (write(g_dev[0].fd, pkt, len) != len)
    {
      printf("  write to %s failed: %d\n", g_dev[0].name, errno);
    }

  usleep(FORWARD_WAIT);

  for (i = 0; i < NDEVS; i++)
    {
      count[i] = drain(i);
    }
}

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

/****************************************************************************
 * Name: check_fwd
 *
 * Description:
 *   Inject a packet and check how many copies each device sent out.
 *
 ****************************************************************************/

static void check_fwd(FAR const char *what, bool ipv6, FAR const char *group,
                      int exp0, int exp1, int exp2)
{
  char detail[64];
  int count[NDEVS];

  inject(ipv6, group, HOPLIMIT, count);
  snprintf(detail, sizeof(detail), "%d %d %d (expect %d %d %d)",
           count[0], count[1], count[2], exp0, exp1, exp2);
  result(count[0] == exp0 && count[1] == exp1 && count[2] == exp2,
         what, detail);
}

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

#ifdef CONFIG_NET_IPFORWARD_MCAST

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

/****************************************************************************
 * Name: mcfwd
 *
 * Description:
 *   Add (SIOCADDMCFWD) or remove (SIOCDELMCFWD) an egress interface of a
 *   group in the multicast forwarding table.
 *
 ****************************************************************************/

static int mcfwd(int cmd, FAR const char *group, FAR const char *ifname,
                 uint32_t lifetime)
{
  struct netfwd_mcastreq_s req;

  memset(&req, 0, sizeof(req));
  if (strchr(group, ':') != NULL)
    {
      FAR struct sockaddr_in6 *addr =
        (FAR struct sockaddr_in6 *)&req.imr_group;

      addr->sin6_family = AF_INET6;
      inet_pton(AF_INET6, group, &addr->sin6_addr);
    }
  else
    {
      FAR struct sockaddr_in *addr =
        (FAR struct sockaddr_in *)&req.imr_group;

      addr->sin_family = AF_INET;
      inet_pton(AF_INET, group, &addr->sin_addr);
    }

  strlcpy(req.imr_ifname, ifname, IFNAMSIZ);
  req.imr_lifetime = lifetime;
  return ioctl(g_ctl, cmd, (unsigned long)&req) < 0 ? -errno : 0;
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
 * Name: test_family
 *
 * Description:
 *   Test the forwarding table with one address family.
 *
 ****************************************************************************/

static void test_family(bool ipv6)
{
  FAR const char *group = ipv6 ? GROUP6 : GROUP4;
  FAR const char *af = ipv6 ? "IPv6" : "IPv4";
  char what[80];
  int count[NDEVS];
  int i;
#ifdef CONFIG_NET_STATISTICS
  int before;
#endif

  printf("--- %s, CONFIG_NET_IPFORWARD_MCAST=y ---\n", af);

  snprintf(what, sizeof(what), "%s: no entry, not forwarded", af);
  check_fwd(what, ipv6, group, 0, 0, 0);

  snprintf(what, sizeof(what), "%s: entry {tun1}, tun1 only", af);
  mcfwd(SIOCADDMCFWD, group, g_dev[1].name, 0);
  check_fwd(what, ipv6, group, 0, 1, 0);

  snprintf(what, sizeof(what), "%s: entry {tun1,tun2}, both", af);
  mcfwd(SIOCADDMCFWD, group, g_dev[2].name, 0);
  check_fwd(what, ipv6, group, 0, 1, 1);

  snprintf(what, sizeof(what), "%s: entry with tun0, never back out", af);
  mcfwd(SIOCADDMCFWD, group, g_dev[0].name, 0);
  check_fwd(what, ipv6, group, 0, 1, 1);

  snprintf(what, sizeof(what), "%s: tun0 and tun2 removed, tun1 only", af);
  mcfwd(SIOCDELMCFWD, group, g_dev[2].name, 0);
  mcfwd(SIOCDELMCFWD, group, g_dev[0].name, 0);
  check_fwd(what, ipv6, group, 0, 1, 0);

  snprintf(what, sizeof(what), "%s: other group, not forwarded", af);
  check_fwd(what, ipv6, ipv6 ? "ff05::9999" : "239.9.9.9", 0, 0, 0);

  snprintf(what, sizeof(what), "%s: TTL or hop limit 1, not forwarded", af);
  inject(ipv6, group, 1, count);
  check_value(what, count[1] + count[2], 0);

  snprintf(what, sizeof(what), "%s: link-local group, not forwarded", af);
  mcfwd(SIOCADDMCFWD, ipv6 ? "ff02::9" : "224.0.0.9", g_dev[1].name, 0);
  check_fwd(what, ipv6, ipv6 ? "ff02::9" : "224.0.0.9", 0, 0, 0);
  mcfwd(SIOCDELMCFWD, ipv6 ? "ff02::9" : "224.0.0.9", g_dev[1].name, 0);

#ifdef CONFIG_NET_STATISTICS
  /* A forwarded packet is not a dropped packet */

  before = get_dropped(ipv6);
  inject(ipv6, group, HOPLIMIT, count);
  snprintf(what, sizeof(what), "%s: forwarded, not counted as dropped", af);
  check_value(what, get_dropped(ipv6) - before, 0);

  if (!ipv6)
    {
      before = get_dropped(false);
      inject(false, "239.9.9.9", HOPLIMIT, count);
      check_value("IPv4: not forwarded, counted as dropped",
                  get_dropped(false) - before, 1);
    }
#endif

  /* Expiry */

  mcfwd(SIOCDELMCFWD, group, g_dev[1].name, 0);
  mcfwd(SIOCADDMCFWD, group, g_dev[1].name, 2);
  snprintf(what, sizeof(what), "%s: entry with 2 s lifetime, forwarded", af);
  check_fwd(what, ipv6, group, 0, 1, 0);
  sleep(3);
  snprintf(what, sizeof(what), "%s: entry expired, not forwarded", af);
  check_fwd(what, ipv6, group, 0, 0, 0);

  /* Interface down */

  mcfwd(SIOCADDMCFWD, group, g_dev[1].name, 0);
  mcfwd(SIOCADDMCFWD, group, g_dev[2].name, 0);
  snprintf(what, sizeof(what), "%s: entry {tun1,tun2}, both", af);
  check_fwd(what, ipv6, group, 0, 1, 1);
  netlib_ifdown(g_dev[1].name);
  snprintf(what, sizeof(what), "%s: tun1 down, tun2 only", af);
  check_fwd(what, ipv6, group, 0, 0, 1);
  netlib_ifup(g_dev[1].name);
  snprintf(what, sizeof(what), "%s: tun1 up again, still removed", af);
  check_fwd(what, ipv6, group, 0, 0, 1);

  /* Errors of the ioctl commands */

  snprintf(what, sizeof(what), "%s: unknown interface, ENODEV", af);
  check_value(what, mcfwd(SIOCADDMCFWD, group, "nodev9", 0), -ENODEV);
  snprintf(what, sizeof(what), "%s: not a multicast group, EINVAL", af);
  check_value(what, mcfwd(SIOCADDMCFWD, ipv6 ? "fd00::1" : "10.0.0.1",
                          g_dev[1].name, 0), -EINVAL);
  snprintf(what, sizeof(what), "%s: delete a missing entry, ENOENT", af);
  check_value(what, mcfwd(SIOCDELMCFWD, ipv6 ? "ff05::7777" : "239.7.7.7",
                          g_dev[1].name, 0), -ENOENT);

  for (i = 1; i < NDEVS; i++)
    {
      mcfwd(SIOCDELMCFWD, group, g_dev[i].name, 0);
    }
}

/****************************************************************************
 * Name: test_table
 *
 * Description:
 *   Test the table limits, the request checks and the independence from
 *   the groups joined on the receiving device.
 *
 ****************************************************************************/

static void test_table(void)
{
  struct netfwd_mcastreq_s req;
  char group[24];
  int ret = 0;
  int sd;
  int i;

  printf("--- table, ioctl and local membership ---\n");

  sd = join_ipv4(GROUP4, "10.0.0.1");
  mcfwd(SIOCADDMCFWD, GROUP4, g_dev[1].name, 0);
  check_fwd("IPv4: joined on tun0 and entry, forwarded", false, GROUP4,
            0, 1, 0);
  mcfwd(SIOCDELMCFWD, GROUP4, g_dev[1].name, 0);
  check_fwd("IPv4: joined on tun0, no entry, not forwarded", false, GROUP4,
            0, 0, 0);
  if (sd >= 0)
    {
      close(sd);
    }

  mcfwd(SIOCADDMCFWD, GROUP4, g_dev[1].name, 0);
  check_fwd("IPv4: not joined, entry, forwarded", false, GROUP4, 0, 1, 0);
  mcfwd(SIOCDELMCFWD, GROUP4, g_dev[1].name, 0);

  memset(&req, 0, sizeof(req));
  req.imr_group.ss_family = AF_UNIX;
  strlcpy(req.imr_ifname, g_dev[1].name, IFNAMSIZ);
  check_value("AF_UNIX group, EAFNOSUPPORT",
              ioctl(g_ctl, SIOCADDMCFWD, (unsigned long)&req) < 0 ?
              -errno : 0, -EAFNOSUPPORT);

  for (i = 0; i < CONFIG_NET_IPFORWARD_MCAST_NENTRIES && ret == 0; i++)
    {
      snprintf(group, sizeof(group), "239.2.0.%d", i + 1);
      ret = mcfwd(SIOCADDMCFWD, group, g_dev[1].name, 0);
    }

  check_value("fill the table", ret, 0);
  check_value("one more group, ENOSPC",
              mcfwd(SIOCADDMCFWD, "239.3.0.1", g_dev[1].name, 0), -ENOSPC);
  check_value("an existing entry still takes an interface",
              mcfwd(SIOCADDMCFWD, "239.2.0.1", g_dev[2].name, 0), 0);

  for (i = 0; i < CONFIG_NET_IPFORWARD_MCAST_NENTRIES; i++)
    {
      snprintf(group, sizeof(group), "239.2.0.%d", i + 1);
      mcfwd(SIOCDELMCFWD, group, g_dev[1].name, 0);
      mcfwd(SIOCDELMCFWD, group, g_dev[2].name, 0);
    }

  check_value("empty entries are freed",
              mcfwd(SIOCADDMCFWD, "239.3.0.1", g_dev[1].name, 0), 0);
  mcfwd(SIOCDELMCFWD, "239.3.0.1", g_dev[1].name, 0);
}

/****************************************************************************
 * Name: stress_thread
 *
 * Description:
 *   Add and remove tun2 to and from the entries of GROUP4 and GROUP6, and
 *   add and remove other groups so that entries are allocated and freed,
 *   until told to stop.  Every request must succeed.
 *
 ****************************************************************************/

static FAR void *stress_thread(FAR void *arg)
{
  FAR struct stress_s *st = arg;
  char group[24];

  while (!st->stop)
    {
      snprintf(group, sizeof(group), "239.9.0.%d", st->loops % 4 + 1);

      st->errors += mcfwd(SIOCADDMCFWD, GROUP4, g_dev[2].name, 0) != 0;
      st->errors += mcfwd(SIOCADDMCFWD, GROUP6, g_dev[2].name, 0) != 0;
      st->errors += mcfwd(SIOCADDMCFWD, group, g_dev[2].name, 0) != 0;

      /* Keep tun2 in the entries for a while, so that some packets are
       * forwarded through it and some are not.
       */

      usleep((st->loops % 7) * 1000);

      st->errors += mcfwd(SIOCDELMCFWD, GROUP4, g_dev[2].name, 0) != 0;
      st->errors += mcfwd(SIOCDELMCFWD, GROUP6, g_dev[2].name, 0) != 0;
      st->errors += mcfwd(SIOCDELMCFWD, group, g_dev[2].name, 0) != 0;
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
 *   table.  tun1 stays in the entries of GROUP4 and GROUP6 all the time,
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

  printf("--- table changed while packets are forwarded ---\n");

  memset(&st, 0, sizeof(st));
  memset(total, 0, sizeof(total));
  mcfwd(SIOCADDMCFWD, GROUP4, g_dev[1].name, 0);
  mcfwd(SIOCADDMCFWD, GROUP6, g_dev[1].name, 0);

  if (pthread_create(&thread, NULL, stress_thread, &st) != 0)
    {
      result(false, "stress: cannot create the thread", "");
      return;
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
  result(st.errors == 0 && st.loops > 0, "stress: every ioctl succeeded",
         detail);

  /* The thread removed everything it added: only tun1 is left */

  check_fwd("stress: afterwards tun1 only", false, GROUP4, 0, 1, 0);
  for (i = 0; i < 4; i++)
    {
      snprintf(detail, sizeof(detail), "239.9.0.%d", i + 1);
      inject(false, detail, HOPLIMIT, count);
      left += count[0] + count[1] + count[2];
    }

  check_value("stress: churned groups left no entry", left, 0);

  mcfwd(SIOCDELMCFWD, GROUP4, g_dev[1].name, 0);
  mcfwd(SIOCDELMCFWD, GROUP6, g_dev[1].name, 0);
}

/****************************************************************************
 * Name: get_ifindex
 ****************************************************************************/

static int get_ifindex(FAR const char *name)
{
  struct ifreq ifr;

  memset(&ifr, 0, sizeof(ifr));
  strlcpy(ifr.ifr_name, name, IFNAMSIZ);
  if (ioctl(g_ctl, SIOCGIFINDEX, (unsigned long)&ifr) < 0)
    {
      return -errno;
    }

  return ifr.ifr_ifindex;
}

/****************************************************************************
 * Name: test_unregister
 *
 * Description:
 *   A device that gets the interface index of an unregistered device must
 *   not inherit its entries.  Devices are created and deleted until the
 *   index of the old tun2 is assigned again.
 *
 ****************************************************************************/

static void test_unregister(void)
{
  struct ipfwdmcast_dev_s dev;
  int oldindex;
  int newindex = 0;
  int tries;

  printf("--- unregister ---\n");

  oldindex = get_ifindex(g_dev[2].name);
  mcfwd(SIOCADDMCFWD, GROUP4, g_dev[2].name, 0);
  check_fwd("IPv4: entry {tun2} before tun2 is removed", false, GROUP4,
            0, 0, 1);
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
      return;
    }

  g_dev[2] = dev;
  tun_config(&g_dev[2], 2);
  drain(2);
  check_fwd("IPv4: new device with the old index has no entry", false,
            GROUP4, 0, 0, 0);
}

#else /* CONFIG_NET_IPFORWARD_MCAST */

/****************************************************************************
 * Name: test_flood
 *
 * Description:
 *   Without the forwarding table, multicast packets are flooded through all
 *   the other devices.  IPv4 packets are only forwarded if their group was
 *   joined on the receiving device.
 *
 ****************************************************************************/

static void test_flood(void)
{
  int sd;

  printf("--- CONFIG_NET_IPFORWARD_MCAST is not set ---\n");

  check_fwd("IPv4: group not joined on tun0, not forwarded", false,
            GROUP4, 0, 0, 0);

  sd = join_ipv4(GROUP4, "10.0.0.1");
  check_fwd("IPv4: group joined on tun0, flooded", false, GROUP4, 0, 1, 1);
  if (sd >= 0)
    {
      close(sd);
    }

  check_fwd("IPv6: flooded", true, GROUP6, 0, 1, 1);
}

#endif /* CONFIG_NET_IPFORWARD_MCAST */

/****************************************************************************
 * Name: show_usage
 ****************************************************************************/

static void show_usage(FAR const char *progname)
{
  printf("Usage:\n");
  printf("  %s                  Run the test with three TUN devices\n",
         progname);
#ifdef CONFIG_NET_IPFORWARD_MCAST
  printf("  %s add <group> <ifname> [<seconds>]\n", progname);
  printf("  %s del <group> <ifname>\n", progname);
  printf("      Add or remove an egress interface of a group\n");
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

#ifdef CONFIG_NET_IPFORWARD_MCAST
  if (argc >= 4 &&
      (strcmp(argv[1], "add") == 0 || strcmp(argv[1], "del") == 0))
    {
      uint32_t lifetime = 0;

      if (argc > 4)
        {
          lifetime = strtoul(argv[4], NULL, 0);
        }

      g_ctl = socket(AF_INET, SOCK_DGRAM, 0);
      ret = mcfwd(argv[1][0] == 'a' ? SIOCADDMCFWD : SIOCDELMCFWD,
                  argv[2], argv[3], lifetime);
      printf("%s %s %s: %d\n", argv[1], argv[2], argv[3], ret);
      close(g_ctl);
      return ret < 0 ? EXIT_FAILURE : EXIT_SUCCESS;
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

#ifdef CONFIG_NET_IPFORWARD_MCAST
  test_family(false);
  test_family(true);
  test_table();
  test_stress();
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
