/****************************************************************************
 * apps/testing/nettest/bindtodev/test_bindtodev_common.c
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
#include <string.h>
#include <unistd.h>
#include <cmocka.h>
#include <arpa/inet.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <nuttx/net/tun.h>

#include "test_bindtodev.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define BINDTODEV_PORT      5480      /* The first local port */

/****************************************************************************
 * Private Data
 ****************************************************************************/

static struct bindtodev_s g_bindtodev;

/* A new local port for each case */

static uint16_t g_ncases;

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void bindtodev_put16(FAR uint8_t *p, uint16_t v)
{
  p[0] = v >> 8;
  p[1] = v & 0xff;
}

/* The Internet checksum of n bytes at p, added to sum */

static uint16_t bindtodev_csum(FAR const uint8_t *p, int n, uint32_t sum)
{
  int i;

  for (i = 0; i < n; i++)
    {
      sum += (i & 1) != 0 ? p[i] : p[i] << 8;
    }

  while ((sum >> 16) != 0)
    {
      sum = (sum & 0xffff) + (sum >> 16);
    }

  return ~sum & 0xffff;
}

/* Open a TUN or TAP device and set up its interface.  The TAP devices are
 * in one network, so the route to a peer does not depend on its address.
 * Returns 0 or an errno value.
 */

static int bindtodev_open(FAR struct bindtodev_s *st, int dev, bool tap)
{
  struct sockaddr_storage addr;
  FAR struct sockaddr_in *sin;
  struct lifreq lifr;
  struct ifreq ifr;
  socklen_t addrlen;
  int ret;
  int sd;

  st->tun[dev] = open("/dev/tun", O_RDWR | O_NONBLOCK | O_CLOEXEC);
  if (st->tun[dev] < 0)
    {
      return errno;
    }

  memset(&ifr, 0, sizeof(ifr));
  ifr.ifr_flags = tap ? IFF_TAP : IFF_TUN;
  if (ioctl(st->tun[dev], TUNSETIFF, (unsigned long)&ifr) < 0)
    {
      return errno;
    }

  strlcpy(st->ifname[dev], ifr.ifr_name, IFNAMSIZ);

  sd = socket(st->family, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  if (sd < 0)
    {
      return errno;
    }

  test_bindtodev_addr(st, dev, 0, &addr, &addrlen);
  if (st->family == AF_INET)
    {
      memcpy(&ifr.ifr_addr, &addr, addrlen);
      ret = ioctl(sd, SIOCSIFADDR, (unsigned long)&ifr);
      if (ret >= 0)
        {
          sin                  = (FAR struct sockaddr_in *)&ifr.ifr_netmask;
          sin->sin_family      = AF_INET;
          sin->sin_addr.s_addr = htonl(tap ? 0xffff0000 : 0xffffff00);
          ret = ioctl(sd, SIOCSIFNETMASK, (unsigned long)&ifr);
        }
    }
  else
    {
      memset(&lifr, 0, sizeof(lifr));
      strlcpy(lifr.lifr_name, st->ifname[dev], IFNAMSIZ);
      memcpy(&lifr.lifr_addr, &addr, addrlen);
      ret = ioctl(sd, SIOCSLIFADDR, (unsigned long)&lifr);
      if (ret >= 0)
        {
          inet_pton(AF_INET6, tap ? "ffff:ffff::" : "ffff:ffff:ffff::",
                    &((FAR struct sockaddr_in6 *)
                      &lifr.lifr_netmask)->sin6_addr);
          ret = ioctl(sd, SIOCSLIFNETMASK, (unsigned long)&lifr);
        }
    }

  if (ret >= 0)
    {
      ifr.ifr_flags = IFF_UP;
      ret = ioctl(sd, SIOCSIFFLAGS, (unsigned long)&ifr);
    }

  ret = ret < 0 ? errno : 0;
  close(sd);
  return ret;
}

/* Discard what the network wants to send on the TUN devices */

static void bindtodev_drain(FAR struct bindtodev_s *st)
{
  int i;

  for (i = 0; i < BINDTODEV_NTUN; i++)
    {
      if (st->tun[i] >= 0)
        {
          while (read(st->tun[i], st->pkt, sizeof(st->pkt)) > 0)
            {
            }
        }
    }
}

static int bindtodev_setup(FAR void **state, sa_family_t family, bool tap)
{
  FAR struct bindtodev_s *st = &g_bindtodev;
  int ret = 0;
  int i;

  memset(st, 0, sizeof(*st));
  st->family = family;
  st->port   = BINDTODEV_PORT + g_ncases++;
  st->pport  = 40000;
  *state     = st;

  for (i = 0; i < BINDTODEV_NSOCK; i++)
    {
      st->sd[i] = -1;
    }

  for (i = 0; i < BINDTODEV_NTUN; i++)
    {
      st->tun[i] = -1;
    }

  /* No assert here: cmocka does not run the teardown after a failed
   * setup.  Undo the setup instead.
   */

  for (i = 0; i < BINDTODEV_NTUN && ret == 0; i++)
    {
      ret = bindtodev_open(st, i, tap);
    }

  if (ret != 0)
    {
      printf("test_bindtodev_setup: error %d\n", ret);
      test_bindtodev_teardown(state);
      return -1;
    }

  return 0;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_bindtodev_setup_*
 *
 * Description:
 *   Open the TUN or TAP devices with addresses of one IP domain
 *
 ****************************************************************************/

int test_bindtodev_setup_ipv4(FAR void **state)
{
  return bindtodev_setup(state, AF_INET, false);
}

int test_bindtodev_setup_ipv6(FAR void **state)
{
  return bindtodev_setup(state, AF_INET6, false);
}

int test_bindtodev_setup_tap_ipv4(FAR void **state)
{
  return bindtodev_setup(state, AF_INET, true);
}

int test_bindtodev_setup_tap_ipv6(FAR void **state)
{
  return bindtodev_setup(state, AF_INET6, true);
}

/****************************************************************************
 * Name: test_bindtodev_teardown
 *
 * Description:
 *   Close the sockets that are still open and the TUN devices
 *
 ****************************************************************************/

int test_bindtodev_teardown(FAR void **state)
{
  FAR struct bindtodev_s *st = *state;
  int i;

  for (i = 0; i < BINDTODEV_NSOCK; i++)
    {
      if (st->sd[i] >= 0)
        {
          test_bindtodev_close(st, st->sd[i]);
        }
    }

  for (i = 0; i < BINDTODEV_NTUN; i++)
    {
      if (st->tun[i] >= 0)
        {
          close(st->tun[i]);
          st->tun[i] = -1;
        }
    }

  return 0;
}

/****************************************************************************
 * Name: test_bindtodev_host
 *
 * Description:
 *   The address of a TUN device (host 1) or of a peer on it (host 2):
 *   10.78.<dev>.<host> or fd00:78:<dev>::<host>.  Returns its length.
 *
 ****************************************************************************/

int test_bindtodev_host(FAR struct bindtodev_s *st, int dev, int host,
                        FAR uint8_t *addr)
{
  if (st->family == AF_INET)
    {
      addr[0] = 10;
      addr[1] = 78;
      addr[2] = dev;
      addr[3] = host;
      return 4;
    }

  memset(addr, 0, 16);
  addr[0]  = 0xfd;
  addr[3]  = 0x78;
  addr[5]  = dev;
  addr[15] = host;
  return 16;
}

/****************************************************************************
 * Name: test_bindtodev_addr
 *
 * Description:
 *   The socket address of a TUN device with a port
 *
 ****************************************************************************/

void test_bindtodev_addr(FAR struct bindtodev_s *st, int dev, uint16_t port,
                         FAR struct sockaddr_storage *addr,
                         FAR socklen_t *addrlen)
{
  FAR struct sockaddr_in6 *sin6 = (FAR struct sockaddr_in6 *)addr;
  FAR struct sockaddr_in *sin = (FAR struct sockaddr_in *)addr;

  memset(addr, 0, sizeof(*addr));
  addr->ss_family = st->family;
  if (st->family == AF_INET)
    {
      sin->sin_port = htons(port);
      test_bindtodev_host(st, dev, 1, (FAR uint8_t *)&sin->sin_addr);
      *addrlen = sizeof(*sin);
    }
  else
    {
      sin6->sin6_port = htons(port);
      test_bindtodev_host(st, dev, 1, (FAR uint8_t *)&sin6->sin6_addr);
      *addrlen = sizeof(*sin6);
    }
}

/****************************************************************************
 * Name: test_bindtodev_socket
 *
 * Description:
 *   Create a socket that does not block, and that the teardown closes
 *
 ****************************************************************************/

int test_bindtodev_socket(FAR struct bindtodev_s *st, int type)
{
  int i;

  for (i = 0; i < BINDTODEV_NSOCK; i++)
    {
      if (st->sd[i] < 0)
        {
          st->sd[i] = socket(st->family,
                             type | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
          assert_true(st->sd[i] >= 0);
          return st->sd[i];
        }
    }

  fail_msg("too many sockets");
  return -1;
}

/****************************************************************************
 * Name: test_bindtodev_close
 *
 * Description:
 *   Close a socket of test_bindtodev_socket()
 *
 ****************************************************************************/

void test_bindtodev_close(FAR struct bindtodev_s *st, int sd)
{
  int i;

  /* A close() can wait until the network has sent a message on the TUN
   * device: make room for it.
   */

  bindtodev_drain(st);
  close(sd);
  for (i = 0; i < BINDTODEV_NSOCK; i++)
    {
      if (st->sd[i] == sd)
        {
          st->sd[i] = -1;
        }
    }
}

/****************************************************************************
 * Name: test_bindtodev_option
 *
 * Description:
 *   Set SO_BINDTODEVICE.  An empty name removes the binding.  Returns 0 or
 *   an errno value.
 *
 ****************************************************************************/

int test_bindtodev_option(int sd, FAR const char *ifname)
{
  return setsockopt(sd, SOL_SOCKET, SO_BINDTODEVICE, ifname,
                    strlen(ifname) + 1) < 0 ? errno : 0;
}

/****************************************************************************
 * Name: test_bindtodev_bind
 *
 * Description:
 *   Bind a socket to the port of the case and to any address.  Returns 0 or
 *   an errno value.
 *
 ****************************************************************************/

int test_bindtodev_bind(FAR struct bindtodev_s *st, int sd)
{
  struct sockaddr_storage addr;
  socklen_t addrlen;

  test_bindtodev_addr(st, 0, st->port, &addr, &addrlen);
  if (st->family == AF_INET)
    {
      ((FAR struct sockaddr_in *)&addr)->sin_addr.s_addr = INADDR_ANY;
    }
  else
    {
      ((FAR struct sockaddr_in6 *)&addr)->sin6_addr = in6addr_any;
    }

  return bind(sd, (FAR struct sockaddr *)&addr, addrlen) < 0 ? errno : 0;
}

/****************************************************************************
 * Name: test_bindtodev_listener
 *
 * Description:
 *   Create a TCP socket that is bound to a device and listens on the port of
 *   the case.
 *
 ****************************************************************************/

int test_bindtodev_listener(FAR struct bindtodev_s *st,
                            FAR const char *ifname)
{
  int sd = test_bindtodev_socket(st, SOCK_STREAM);

  assert_int_equal(test_bindtodev_option(sd, ifname), 0);
  assert_int_equal(test_bindtodev_bind(st, sd), 0);
  assert_return_code(listen(sd, 4), errno);
  return sd;
}

/****************************************************************************
 * Name: test_bindtodev_header
 *
 * Description:
 *   Return the place of the TCP or UDP header in the packet buffer
 *
 ****************************************************************************/

FAR uint8_t *test_bindtodev_header(FAR struct bindtodev_s *st)
{
  return st->pkt + (st->family == AF_INET ? 20 : 40);
}

/****************************************************************************
 * Name: test_bindtodev_inject
 *
 * Description:
 *   Let a packet arrive on a TUN device.  The TCP or UDP header and the data
 *   (len bytes) are in the packet buffer.  src and dest are its addresses.
 *   NULL is the address of the peer on the device and of the device.  The
 *   network handles the packet before this function returns.
 *
 ****************************************************************************/

void test_bindtodev_inject(FAR struct bindtodev_s *st, int dev, int proto,
                           FAR const uint8_t *src, FAR const uint8_t *dest,
                           int len)
{
  FAR uint8_t *l4 = test_bindtodev_header(st);
  FAR uint8_t *sum = l4 + (proto == IPPROTO_TCP ? 16 : 6);
  FAR uint8_t *pkt = st->pkt;
  uint8_t discard[128];               /* An ICMPv6 error is 97 bytes */
  int hdrlen = l4 - pkt;
  int addrlen;
  int i;

  memset(pkt, 0, hdrlen);
  if (st->family == AF_INET)
    {
      pkt[0]  = 0x45;                 /* A header of 20 bytes */
      pkt[8]  = 64;                   /* TTL */
      pkt[9]  = proto;
      bindtodev_put16(pkt + 2, hdrlen + len);
      addrlen = test_bindtodev_host(st, dev, 2, pkt + 12);
      test_bindtodev_host(st, dev, 1, pkt + 16);
    }
  else
    {
      pkt[0]  = 0x60;
      pkt[6]  = proto;
      pkt[7]  = 64;                   /* Hop limit */
      bindtodev_put16(pkt + 4, len);
      addrlen = test_bindtodev_host(st, dev, 2, pkt + 8);
      test_bindtodev_host(st, dev, 1, pkt + 24);
    }

  if (src != NULL)
    {
      memcpy(l4 - 2 * addrlen, src, addrlen);
    }

  if (dest != NULL)
    {
      memcpy(l4 - addrlen, dest, addrlen);
    }

  if (st->family == AF_INET)
    {
      bindtodev_put16(pkt + 10, bindtodev_csum(pkt, hdrlen, 0));
    }

  /* The pseudo header is the two addresses, the protocol and the length */

  bindtodev_put16(sum, 0);
  bindtodev_put16(sum, bindtodev_csum(l4 - 2 * addrlen, 2 * addrlen + len,
                                      proto + len));

  /* A packet that nobody has read yet, such as a multicast report, keeps
   * the TUN device busy.
   */

  for (i = 0; write(st->tun[dev], pkt, hdrlen + len) != hdrlen + len; i++)
    {
      assert_int_equal(errno, EAGAIN);
      assert_true(i < 1000);
      if (read(st->tun[dev], discard, sizeof(discard)) < 0)
        {
          usleep(1000);
        }
    }
}

/****************************************************************************
 * Name: test_bindtodev_reply
 *
 * Description:
 *   Read the next packet of a protocol that the network sends on a TUN
 *   device.  Returns its TCP or UDP header, or NULL if none comes in time.
 *
 ****************************************************************************/

FAR const uint8_t *test_bindtodev_reply(FAR struct bindtodev_s *st, int dev,
                                        int proto, int timeout_ms)
{
  FAR uint8_t *l4 = test_bindtodev_header(st);
  struct pollfd pfd;

  for (; ; )
    {
      pfd.fd      = st->tun[dev];
      pfd.events  = POLLIN;
      pfd.revents = 0;
      if (poll(&pfd, 1, timeout_ms) <= 0)
        {
          return NULL;
        }

      if (read(st->tun[dev], st->pkt, sizeof(st->pkt)) > l4 - st->pkt &&
          st->pkt[0] >> 4 == (st->family == AF_INET ? 4 : 6) &&
          st->pkt[st->family == AF_INET ? 9 : 6] == proto)
        {
          return l4;
        }
    }
}
