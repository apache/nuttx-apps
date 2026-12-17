/****************************************************************************
 * apps/testing/nettest/igmpraw/test_igmpraw_common.c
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
#include <fcntl.h>
#include <poll.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <cmocka.h>
#include <arpa/inet.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <nuttx/net/tun.h>

#include "test_igmpraw.h"

/****************************************************************************
 * Private Data
 ****************************************************************************/

static uint16_t g_ipid;

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static uint16_t igmpraw_chksum(FAR const uint8_t *buf, size_t len)
{
  uint32_t sum = 0;
  size_t i;

  for (i = 0; i + 1 < len; i += 2)
    {
      sum += (uint32_t)((buf[i] << 8) | buf[i + 1]);
    }

  if ((len & 1) != 0)
    {
      sum += (uint32_t)(buf[len - 1] << 8);
    }

  while ((sum >> 16) != 0)
    {
      sum = (sum & 0xffff) + (sum >> 16);
    }

  return (uint16_t)~sum;
}

static void igmpraw_put16(FAR uint8_t *buf, uint16_t value)
{
  buf[0] = value >> 8;
  buf[1] = value & 0xff;
}

/* Build an IPv4 header from the source address.  hdrlen is 20, or 24 with
 * the Router Alert option.
 */

static void igmpraw_ip(FAR uint8_t *pkt, int hdrlen, int len, uint8_t ttl,
                       uint8_t proto, FAR const char *dst)
{
  memset(pkt, 0, hdrlen);
  pkt[0] = 0x40 | (hdrlen / 4);
  igmpraw_put16(&pkt[2], len);
  igmpraw_put16(&pkt[4], ++g_ipid);
  pkt[8] = ttl;
  pkt[9] = proto;
  inet_pton(AF_INET, IGMPRAW_SRCADDR, &pkt[12]);
  inet_pton(AF_INET, dst, &pkt[16]);
  if (hdrlen > 20)
    {
      pkt[20] = 0x94;   /* Router Alert */
      pkt[21] = 0x04;
    }

  igmpraw_put16(&pkt[10], igmpraw_chksum(pkt, hdrlen));
}

/* Set the flags of the interface: up. Returns 0 or an errno value. */

static int igmpraw_ifup(FAR const char *ifname)
{
  struct ifreq ifr;
  int err = 0;
  int sd;

  sd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  if (sd < 0)
    {
      return errno;
    }

  memset(&ifr, 0, sizeof(ifr));
  strlcpy(ifr.ifr_name, ifname, sizeof(ifr.ifr_name));
  if (ioctl(sd, SIOCGIFFLAGS, (unsigned long)&ifr) < 0)
    {
      err = errno;
    }
  else
    {
      ifr.ifr_flags |= IFF_UP;
      if (ioctl(sd, SIOCSIFFLAGS, (unsigned long)&ifr) < 0)
        {
          err = errno;
        }
    }

  close(sd);
  return err;
}

/* Open a TUN device, give its interface the address addr/24 and bring it
 * up.  Returns 0 or an errno value.
 */

static int igmpraw_tun_create(FAR int *tun, FAR char *ifname,
                              FAR const char *addr)
{
  FAR struct sockaddr_in *sin;
  struct ifreq ifr;
  int err;
  int sd;

  *tun = open("/dev/tun", O_RDWR | O_NONBLOCK | O_CLOEXEC);
  if (*tun < 0)
    {
      return errno;
    }

  memset(&ifr, 0, sizeof(ifr));
  ifr.ifr_flags = IFF_TUN;
  if (ioctl(*tun, TUNSETIFF, (unsigned long)&ifr) < 0)
    {
      return errno;
    }

  strlcpy(ifname, ifr.ifr_name, IFNAMSIZ);

  sd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  if (sd < 0)
    {
      return errno;
    }

  memset(&ifr, 0, sizeof(ifr));
  strlcpy(ifr.ifr_name, ifname, sizeof(ifr.ifr_name));
  sin             = (FAR struct sockaddr_in *)&ifr.ifr_addr;
  sin->sin_family = AF_INET;
  inet_pton(AF_INET, addr, &sin->sin_addr);
  err = ioctl(sd, SIOCSIFADDR, (unsigned long)&ifr) < 0 ? errno : 0;
  if (err == 0)
    {
      sin             = (FAR struct sockaddr_in *)&ifr.ifr_netmask;
      sin->sin_family = AF_INET;
      inet_pton(AF_INET, "255.255.255.0", &sin->sin_addr);
      err = ioctl(sd, SIOCSIFNETMASK, (unsigned long)&ifr) < 0 ? errno : 0;
    }

  close(sd);
  return err != 0 ? err : igmpraw_ifup(ifname);
}

/* Join the group on the interface, with a socket that stays open */

static int igmpraw_join(FAR struct igmpraw_s *fx)
{
  struct ip_mreq mreq;

  fx->join = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  if (fx->join < 0)
    {
      return errno;
    }

  inet_pton(AF_INET, IGMPRAW_GROUP, &mreq.imr_multiaddr);
  inet_pton(AF_INET, IGMPRAW_IFADDR, &mreq.imr_interface);
  if (setsockopt(fx->join, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mreq,
                 sizeof(mreq)) < 0)
    {
      return errno;
    }

  return 0;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_igmpraw_setup
 ****************************************************************************/

int test_igmpraw_setup(FAR void **state)
{
  FAR struct igmpraw_s *fx;
  int ret;
  int i;

  fx = zalloc(sizeof(*fx));
  if (fx == NULL)
    {
      return -1;
    }

  fx->tun  = -1;
  fx->tun2 = -1;
  fx->join = -1;
  for (i = 0; i < IGMPRAW_NRAW; i++)
    {
      fx->raw[i] = -1;
    }

  *state = fx;

  /* No assert here: cmocka does not run the teardown after a failed
   * setup.  Undo the setup instead.
   */

  ret = igmpraw_tun_create(&fx->tun, fx->ifname, IGMPRAW_IFADDR);
  if (ret == 0)
    {
      ret = igmpraw_join(fx);
    }

  if (ret != 0)
    {
      printf("test_igmpraw_setup: error %d\n", ret);
      test_igmpraw_teardown(state);
      return -1;
    }

  /* Let the stack send its report for the group, and discard it */

  usleep(IGMPRAW_INPUT_WAIT);
  test_igmpraw_drain(fx);
  return 0;
}

/****************************************************************************
 * Name: test_igmpraw_teardown
 ****************************************************************************/

int test_igmpraw_teardown(FAR void **state)
{
  FAR struct igmpraw_s *fx = *state;
  int i;

  for (i = 0; i < IGMPRAW_NRAW; i++)
    {
      if (fx->raw[i] >= 0)
        {
          close(fx->raw[i]);
        }
    }

  /* Leaving the group waits until the stack can send the leave message:
   * discard what a case left in the TUN device first.
   */

  if (fx->tun >= 0)
    {
      test_igmpraw_drain(fx);
    }

  if (fx->join >= 0)
    {
      close(fx->join);
    }

  if (fx->tun >= 0)
    {
      close(fx->tun);
    }

  if (fx->tun2 >= 0)
    {
      close(fx->tun2);
    }

  free(fx);
  *state = NULL;
  return 0;
}

/****************************************************************************
 * Name: test_igmpraw_tun2
 ****************************************************************************/

int test_igmpraw_tun2(FAR struct igmpraw_s *fx)
{
  return igmpraw_tun_create(&fx->tun2, fx->ifname2, IGMPRAW_IFADDR2);
}

/****************************************************************************
 * Name: test_igmpraw_open
 ****************************************************************************/

int test_igmpraw_open(FAR struct igmpraw_s *fx, int proto)
{
  int sd;
  int i;

  for (i = 0; i < IGMPRAW_NRAW; i++)
    {
      if (fx->raw[i] < 0)
        {
          break;
        }
    }

  if (i == IGMPRAW_NRAW)
    {
      return -EMFILE;
    }

  sd = socket(AF_INET, SOCK_RAW, proto);
  if (sd < 0)
    {
      return -errno;
    }

  fx->raw[i] = sd;
  return sd;
}

/****************************************************************************
 * Name: test_igmpraw_recv
 ****************************************************************************/

int test_igmpraw_recv(int sd, FAR uint8_t *buf, size_t len,
                      FAR struct sockaddr_storage *from,
                      FAR socklen_t *fromlen, FAR int *msgflags)
{
  struct msghdr msg;
  struct iovec iov;
  ssize_t ret;

  memset(&msg, 0, sizeof(msg));
  iov.iov_base    = buf;
  iov.iov_len     = len;
  msg.msg_iov     = &iov;
  msg.msg_iovlen  = 1;
  msg.msg_name    = from;
  msg.msg_namelen = from != NULL ? *fromlen : 0;

  ret = recvmsg(sd, &msg, MSG_DONTWAIT);
  if (ret < 0)
    {
      return -errno;
    }

  if (fromlen != NULL)
    {
      *fromlen = msg.msg_namelen;
    }

  if (msgflags != NULL)
    {
      *msgflags = msg.msg_flags;
    }

  return ret;
}

/****************************************************************************
 * Name: test_igmpraw_count
 ****************************************************************************/

int test_igmpraw_count(int sd, FAR int *nigmp)
{
  uint8_t buf[IGMPRAW_PKTSIZE];
  int count = 0;
  int igmp = 0;

  while (test_igmpraw_recv(sd, buf, sizeof(buf), NULL, NULL, NULL) > 0)
    {
      count++;
      if (buf[9] == IGMPRAW_PROTO_IGMP)
        {
          igmp++;
        }
    }

  if (nigmp != NULL)
    {
      *nigmp = igmp;
    }

  return count;
}

/****************************************************************************
 * Name: test_igmpraw_igmp
 ****************************************************************************/

int test_igmpraw_igmp(FAR uint8_t *pkt, FAR const char *dst, uint8_t type,
                      uint8_t maxresp, FAR const char *group, bool badsum)
{
  FAR uint8_t *igmp = &pkt[IGMPRAW_IPHDRLEN];

  igmpraw_ip(pkt, IGMPRAW_IPHDRLEN, IGMPRAW_IGMPLEN, 1, IGMPRAW_PROTO_IGMP,
             dst);
  memset(igmp, 0, IGMPRAW_LEN);
  igmp[0] = type;
  igmp[1] = maxresp;
  if (group != NULL)
    {
      inet_pton(AF_INET, group, &igmp[4]);
    }

  igmpraw_put16(&igmp[2],
                igmpraw_chksum(igmp, IGMPRAW_LEN) ^ (badsum ? 0x5555 : 0));
  return IGMPRAW_IGMPLEN;
}

/****************************************************************************
 * Name: test_igmpraw_udp
 ****************************************************************************/

int test_igmpraw_udp(FAR uint8_t *pkt, FAR const char *dst)
{
  FAR uint8_t *udp = &pkt[20];

  memset(udp, 0, 12);
  igmpraw_put16(&udp[0], 4000);
  igmpraw_put16(&udp[2], 5000);
  igmpraw_put16(&udp[4], 12);
  memcpy(&udp[8], "igmp", 4);
  igmpraw_ip(pkt, 20, 32, 8, IGMPRAW_PROTO_UDP, dst);
  return 32;
}

/****************************************************************************
 * Name: test_igmpraw_echo
 ****************************************************************************/

int test_igmpraw_echo(FAR uint8_t *pkt)
{
  FAR uint8_t *icmp = &pkt[20];

  memset(icmp, 0, 12);
  icmp[0] = 8;   /* Echo request */
  igmpraw_put16(&icmp[4], 0x1234);
  igmpraw_put16(&icmp[6], 1);
  memcpy(&icmp[8], "igmp", 4);
  igmpraw_put16(&icmp[2], igmpraw_chksum(icmp, 12));
  igmpraw_ip(pkt, 20, 32, 64, IGMPRAW_PROTO_ICMP, IGMPRAW_IFADDR);
  return 32;
}

/****************************************************************************
 * Name: test_igmpraw_inject
 *
 * Description:
 *   The TUN device holds one outgoing packet: while it is not read, a write
 *   fails with EAGAIN.  Discard it and retry.
 *
 ****************************************************************************/

void test_igmpraw_inject(FAR struct igmpraw_s *fx, FAR const uint8_t *pkt,
                         int len)
{
  int tries;

  for (tries = 0; tries < 100; tries++)
    {
      if (write(fx->tun, pkt, len) == len)
        {
          return;
        }

      if (errno != EAGAIN)
        {
          break;
        }

      test_igmpraw_drain(fx);
      usleep(1000);
    }

  printf("  write to %s failed: %d\n", fx->ifname, errno);
}

/****************************************************************************
 * Name: test_igmpraw_inject_wait
 ****************************************************************************/

void test_igmpraw_inject_wait(FAR struct igmpraw_s *fx,
                              FAR const uint8_t *pkt, int len)
{
  test_igmpraw_inject(fx, pkt, len);
  usleep(IGMPRAW_INPUT_WAIT);
}

/****************************************************************************
 * Name: test_igmpraw_reports
 ****************************************************************************/

int test_igmpraw_reports(FAR struct igmpraw_s *fx)
{
  uint8_t buf[IGMPRAW_PKTSIZE];
  struct pollfd pfd;
  uint8_t group[4];
  int count = 0;
  int hl;

  inet_pton(AF_INET, IGMPRAW_GROUP, group);
  pfd.fd     = fx->tun;
  pfd.events = POLLIN;

  while (poll(&pfd, 1, 0) > 0 && (pfd.revents & POLLIN) != 0)
    {
      if (read(fx->tun, buf, sizeof(buf)) <= 0)
        {
          break;
        }

      hl = (buf[0] & 0x0f) * 4;
      if ((buf[0] >> 4) == 4 && buf[9] == IGMPRAW_PROTO_IGMP &&
          buf[hl] == IGMPRAW_V2REPORT && memcmp(&buf[hl + 4], group, 4) == 0)
        {
          count++;
        }
    }

  return count;
}

/****************************************************************************
 * Name: test_igmpraw_replies
 ****************************************************************************/

int test_igmpraw_replies(FAR struct igmpraw_s *fx)
{
  uint8_t buf[IGMPRAW_PKTSIZE];
  struct pollfd pfd;
  int count = 0;

  pfd.fd     = fx->tun;
  pfd.events = POLLIN;

  while (poll(&pfd, 1, 0) > 0 && (pfd.revents & POLLIN) != 0)
    {
      if (read(fx->tun, buf, sizeof(buf)) <= 0)
        {
          break;
        }

      if ((buf[0] >> 4) == 4 && buf[9] == IGMPRAW_PROTO_ICMP &&
          buf[(buf[0] & 0x0f) * 4] == 0)
        {
          count++;
        }
    }

  return count;
}

/****************************************************************************
 * Name: test_igmpraw_drain
 ****************************************************************************/

void test_igmpraw_drain(FAR struct igmpraw_s *fx)
{
  test_igmpraw_reports(fx);
}

/****************************************************************************
 * Name: test_igmpraw_settle
 ****************************************************************************/

void test_igmpraw_settle(FAR struct igmpraw_s *fx)
{
  usleep(IGMPRAW_ANSWER_WAIT);
  test_igmpraw_drain(fx);
}

/****************************************************************************
 * Name: test_igmpraw_check_addr
 ****************************************************************************/

void test_igmpraw_check_addr(FAR const struct sockaddr_storage *ss,
                             socklen_t fromlen)
{
  FAR const struct sockaddr_in *sin = (FAR const struct sockaddr_in *)ss;
  struct in_addr src;
  bool zero;
  int i;

  /* The length of a struct sockaddr_in */

  assert_int_equal(fromlen, sizeof(struct sockaddr_in));

  /* AF_INET, the source address, port 0, and sin_zero cleared */

  inet_pton(AF_INET, IGMPRAW_SRCADDR, &src);
  zero = true;
  for (i = 0; i < sizeof(sin->sin_zero); i++)
    {
      zero = zero && sin->sin_zero[i] == 0;
    }

  assert_true(sin->sin_family == AF_INET && sin->sin_port == 0 &&
              sin->sin_addr.s_addr == src.s_addr && zero);
}

/****************************************************************************
 * Name: test_igmpraw_iobfree
 ****************************************************************************/

int test_igmpraw_iobfree(FAR struct igmpraw_s *fx)
{
  char line[64];
  int ntotal;
  int nfree;
  FILE *fp;
  int i;

  for (i = 0; i < 5; i++)
    {
      test_igmpraw_drain(fx);
      usleep(IGMPRAW_INPUT_WAIT);
    }

  test_igmpraw_drain(fx);

  fp = fopen("/proc/iobinfo", "r");
  if (fp == NULL)
    {
      return -1;
    }

  nfree = -1;
  if (fgets(line, sizeof(line), fp) != NULL &&
      fgets(line, sizeof(line), fp) != NULL &&
      sscanf(line, "%d%d", &ntotal, &nfree) != 2)
    {
      nfree = -1;
    }

  fclose(fp);
  return nfree;
}
