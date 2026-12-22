/****************************************************************************
 * apps/testing/nettest/igmpproxy/test_igmpproxy_common.c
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
#include <signal.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <cmocka.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <nuttx/net/tun.h>

#include "builtin/builtin.h"
#include "test_igmpproxy.h"

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static uint32_t proxy_ms(void)
{
  struct timespec ts;

  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void proxy_put16(FAR uint8_t *buf, uint16_t value)
{
  buf[0] = value >> 8;
  buf[1] = value & 0xff;
}

static uint32_t proxy_addr(FAR const char *addr)
{
  struct in_addr in;

  inet_pton(AF_INET, addr, &in);
  return ntohl(in.s_addr);
}

/* Log what the router sends.  The TUN device holds one packet: the router
 * waits while it is not read.
 */

static void proxy_log(FAR struct proxy_test_s *fx, int tun,
                      FAR const uint8_t *data, int len)
{
  FAR struct proxy_pkt_s *pkt;
  int hl = (data[0] & 0x0f) * 4;
  int off = 16;

  if (len < 28 || (data[0] >> 4) != 4 || len > PROXY_PKTLEN)
    {
      return;
    }

  pthread_mutex_lock(&fx->lock);
  if (fx->nlog < PROXY_NLOG)
    {
      pkt       = &fx->log[fx->nlog++];
      pkt->tun  = tun;
      pkt->type = data[9] == IPPROTO_UDP ? PROXY_DATA : 0;
      pkt->ms   = proxy_ms();
      if (data[9] == IPPROTO_IGMP)
        {
          pkt->type = data[hl];
          off       = hl + 4;
        }

      pkt->group = (uint32_t)data[off] << 24 | data[off + 1] << 16 |
                   data[off + 2] << 8 | data[off + 3];
      memcpy(pkt->data, data, len);
    }

  pthread_mutex_unlock(&fx->lock);
}

static FAR void *proxy_reader(FAR void *arg)
{
  FAR struct proxy_test_s *fx = arg;
  struct pollfd pfd[PROXY_NTUNS];
  uint8_t buf[2 * PROXY_PKTLEN];
  int len;
  int i;

  for (i = 0; i < PROXY_NTUNS; i++)
    {
      pfd[i].fd     = fx->tun[i];
      pfd[i].events = POLLIN;
    }

  while (!fx->stop)
    {
      if (poll(pfd, PROXY_NTUNS, 50) <= 0)
        {
          continue;
        }

      for (i = 0; i < PROXY_NTUNS; i++)
        {
          len = read(fx->tun[i], buf, sizeof(buf));
          if (len > 0)
            {
              proxy_log(fx, i, buf, len);
            }
        }
    }

  return NULL;
}

static int proxy_ioctl(int cmd, FAR struct ifreq *ifr)
{
  int sd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  int ret;

  if (sd < 0)
    {
      return -errno;
    }

  ret = ioctl(sd, cmd, (unsigned long)(uintptr_t)ifr) < 0 ? -errno : 0;
  close(sd);
  return ret;
}

static int proxy_tun(FAR struct proxy_test_s *fx, int tun)
{
  struct ifreq ifr;
  char addr[16];
  int ret;

  fx->tun[tun] = open("/dev/tun", O_RDWR | O_NONBLOCK | O_CLOEXEC);
  if (fx->tun[tun] < 0)
    {
      return -errno;
    }

  memset(&ifr, 0, sizeof(ifr));
  ifr.ifr_flags = IFF_TUN;
  if (ioctl(fx->tun[tun], TUNSETIFF, (unsigned long)(uintptr_t)&ifr) < 0)
    {
      return -errno;
    }

  strlcpy(fx->ifname[tun], ifr.ifr_name, IFNAMSIZ);
  snprintf(addr, sizeof(addr), "10.1.%d.5", tun);
  ret = proxy_setaddr(fx, tun, -1, addr);
  if (ret < 0)
    {
      return ret;
    }

  memset(&ifr, 0, sizeof(ifr));
  strlcpy(ifr.ifr_name, fx->ifname[tun], IFNAMSIZ);
  ret = proxy_ioctl(SIOCGIFFLAGS, &ifr);
  ifr.ifr_flags |= IFF_UP;
  return ret < 0 ? ret : proxy_ioctl(SIOCSIFFLAGS, &ifr);
}

/* Build an IPv4 packet with a payload that has its checksum */

static int proxy_ip(FAR uint8_t *pkt, FAR const char *src,
                    FAR const char *dst, int proto, int ttl,
                    FAR const uint8_t *payload, int len)
{
  static uint16_t id;
  int hl = proto == IPPROTO_IGMP ? 24 : 20;

  memset(pkt, 0, hl);
  pkt[0] = 0x40 | (hl / 4);
  proxy_put16(&pkt[2], hl + len);
  proxy_put16(&pkt[4], ++id);
  pkt[8] = ttl;
  pkt[9] = proto;
  inet_pton(AF_INET, src, &pkt[12]);
  inet_pton(AF_INET, dst, &pkt[16]);
  if (hl > 20)
    {
      pkt[20] = 0x94;           /* Router Alert */
      pkt[21] = 0x04;
    }

  proxy_put16(&pkt[10], proxy_chksum(pkt, hl));
  memcpy(&pkt[hl], payload, len);
  return hl + len;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int test_igmpproxy_setup(FAR void **state)
{
  FAR struct proxy_test_s *fx = zalloc(sizeof(*fx));
  int ret = 0;
  int i;

  if (fx == NULL)
    {
      return -1;
    }

  *state  = fx;
  fx->pid = -1;
  pthread_mutex_init(&fx->lock, NULL);
  for (i = 0; i < PROXY_NTUNS; i++)
    {
      fx->tun[i] = -1;
    }

  for (i = 0; i < PROXY_NTUNS && ret == 0; i++)
    {
      ret = proxy_tun(fx, i);
    }

  if (ret == 0)
    {
      ret = -pthread_create(&fx->reader, NULL, proxy_reader, fx);
      fx->reading = ret == 0;
    }

  if (ret < 0)
    {
      printf("test_igmpproxy_setup: error %d\n", ret);
      test_igmpproxy_teardown(state);
      return -1;
    }

  return 0;
}

int test_igmpproxy_teardown(FAR void **state)
{
  FAR struct proxy_test_s *fx = *state;
  int i;

  /* The reader last: the daemon sends when it leaves the groups */

  if (fx->pid > 0)
    {
      proxy_daemon_stop(fx, SIGTERM);
    }

  if (fx->reading)
    {
      fx->stop = true;
      pthread_join(fx->reader, NULL);
    }

  for (i = 0; i < PROXY_NTUNS; i++)
    {
      if (fx->tun[i] >= 0)
        {
          close(fx->tun[i]);
        }
    }

  pthread_mutex_destroy(&fx->lock);
  free(fx);
  return 0;
}

int proxy_setaddr(FAR struct proxy_test_s *fx, int tun, int label,
                  FAR const char *addr)
{
  FAR struct sockaddr_in *sin;
  struct ifreq ifr;
  char name[2 * IFNAMSIZ];
  int ret;

  strlcpy(name, fx->ifname[tun], sizeof(name));
  if (label >= 0)
    {
      snprintf(name, sizeof(name), "%s:%d", fx->ifname[tun], label);
    }

  memset(&ifr, 0, sizeof(ifr));
  strlcpy(ifr.ifr_name, name, sizeof(ifr.ifr_name));

  if (addr == NULL)
    {
      return proxy_ioctl(SIOCDIFADDR, &ifr);
    }

  sin             = (FAR struct sockaddr_in *)&ifr.ifr_addr;
  sin->sin_family = AF_INET;
  inet_pton(AF_INET, addr, &sin->sin_addr);
  ret = proxy_ioctl(SIOCSIFADDR, &ifr);

  /* The ioctl removes the label from the name */

  strlcpy(ifr.ifr_name, name, sizeof(ifr.ifr_name));
  inet_pton(AF_INET, "255.255.255.0", &sin->sin_addr);
  return ret < 0 ? ret : proxy_ioctl(SIOCSIFNETMASK, &ifr);
}

void proxy_daemon(FAR struct proxy_test_s *fx, FAR const char *opt1,
                  FAR const char *opt2)
{
  FAR char *argv[] =
    {
      CONFIG_NETUTILS_IGMPPROXY_PROGNAME,
      "-u", fx->ifname[PROXY_UP],
      "-d", fx->ifname[PROXY_D1],
      "-d", fx->ifname[PROXY_D2],
      (FAR char *)opt1, opt1 != NULL ? (FAR char *)opt2 : NULL, NULL
    };

  proxy_clear(fx);
  fx->pid = exec_builtin(argv[0], argv, NULL);
  assert_true(fx->pid > 0);
  usleep(2 * PROXY_WAIT);
}

int proxy_daemon_stop(FAR struct proxy_test_s *fx, int signo)
{
  pid_t pid = fx->pid;
  int status = 0;

  fx->pid = -1;
  kill(pid, signo);
  return waitpid(pid, &status, 0) == pid ? status : -errno;
}

int proxy_run(FAR char * const *argv)
{
  int status = 0;
  pid_t pid = exec_builtin(argv[0], argv, NULL);

  assert_true(pid > 0);
  assert_int_equal(waitpid(pid, &status, 0), pid);
  return WEXITSTATUS(status);
}

void proxy_inject(FAR struct proxy_test_s *fx, int tun,
                  FAR const uint8_t *pkt, int len)
{
  int tries;

  /* EAGAIN: the reader has not read the last packet yet */

  for (tries = 0; tries < 200; tries++)
    {
      if (write(fx->tun[tun], pkt, len) == len)
        {
          return;
        }

      usleep(2000);
    }

  fail_msg("write to %s: %d", fx->ifname[tun], errno);
}

int proxy_igmp(FAR uint8_t *pkt, FAR const char *src, FAR const char *dst,
               FAR const uint8_t *msg, int msglen)
{
  int len = proxy_ip(pkt, src, dst, IPPROTO_IGMP, 1, msg, msglen);

  proxy_put16(&pkt[len - msglen + 2], 0);
  proxy_put16(&pkt[len - msglen + 2],
              proxy_chksum(&pkt[len - msglen], msglen));
  return len;
}

void proxy_v2(FAR struct proxy_test_s *fx, int tun, FAR const char *src,
              int type, FAR const char *group)
{
  uint8_t pkt[PROXY_PKTLEN];
  uint8_t msg[8];
  FAR const char *dst = group;

  memset(msg, 0, sizeof(msg));
  msg[0] = type;
  if (type == PROXY_V2LEAVE)
    {
      dst = PROXY_ALLROUTERS;
    }

  if (type == PROXY_QUERY)
    {
      msg[1] = 10;
      dst    = group == NULL ? PROXY_ALLHOSTS : group;
    }

  if (group != NULL)
    {
      inet_pton(AF_INET, group, &msg[4]);
    }

  proxy_inject(fx, tun, pkt, proxy_igmp(pkt, src, dst, msg, sizeof(msg)));
  usleep(PROXY_WAIT);
}

void proxy_v3(FAR struct proxy_test_s *fx, int tun, FAR const char *src,
              int record, FAR const char *group, int nsrcs)
{
  uint8_t pkt[PROXY_PKTLEN];
  uint8_t msg[64];
  int len = 8;

  /* Two records: the first one is for a group that is not used */

  memset(msg, 0, sizeof(msg));
  msg[0]       = PROXY_V3REPORT;
  msg[7]       = 2;
  msg[len]     = PROXY_BLOCK;
  msg[len + 1] = 1;             /* Auxiliary data */
  msg[len + 3] = 1;
  inet_pton(AF_INET, "239.7.7.7", &msg[len + 4]);
  len         += 16;

  msg[len]     = record;
  msg[len + 3] = nsrcs;
  inet_pton(AF_INET, group, &msg[len + 4]);
  memset(&msg[len + 8], 10, 4 * nsrcs);
  len         += 8 + 4 * nsrcs;

  proxy_inject(fx, tun, pkt,
               proxy_igmp(pkt, src, PROXY_V3ROUTERS, msg, len));
  usleep(PROXY_WAIT);
}

void proxy_clear(FAR struct proxy_test_s *fx)
{
  pthread_mutex_lock(&fx->lock);
  fx->nlog = 0;
  pthread_mutex_unlock(&fx->lock);
}

bool proxy_get(FAR struct proxy_test_s *fx, int tun, int type,
               FAR const char *group, int index,
               FAR struct proxy_pkt_s *pkt)
{
  uint32_t addr = group != NULL ? proxy_addr(group) : 0;
  bool found = false;
  int i;

  pthread_mutex_lock(&fx->lock);
  for (i = 0; i < fx->nlog && !found; i++)
    {
      found = fx->log[i].tun == tun && fx->log[i].type == type &&
              fx->log[i].group == addr && index-- == 0;
      if (found && pkt != NULL)
        {
          *pkt = fx->log[i];
        }
    }

  pthread_mutex_unlock(&fx->lock);
  return found;
}

int proxy_count(FAR struct proxy_test_s *fx, int tun, int type,
                FAR const char *group)
{
  int count = 0;

  while (proxy_get(fx, tun, type, group, count, NULL))
    {
      count++;
    }

  return count;
}

int proxy_forwarded(FAR struct proxy_test_s *fx, FAR const char *group)
{
  uint8_t pkt[PROXY_PKTLEN];
  uint8_t udp[12];
  int n1 = proxy_count(fx, PROXY_D1, PROXY_DATA, group);
  int n2 = proxy_count(fx, PROXY_D2, PROXY_DATA, group);

  memset(udp, 0, sizeof(udp));
  proxy_put16(&udp[0], 4000);
  proxy_put16(&udp[2], 5000);
  proxy_put16(&udp[4], sizeof(udp));
  proxy_inject(fx, PROXY_UP, pkt,
               proxy_ip(pkt, PROXY_SENDER, group, IPPROTO_UDP, 8, udp,
                        sizeof(udp)));
  usleep(PROXY_WAIT);

  n1 = proxy_count(fx, PROXY_D1, PROXY_DATA, group) - n1;
  n2 = proxy_count(fx, PROXY_D2, PROXY_DATA, group) - n2;
  assert_true(n1 <= 1 && n2 <= 1);
  return n1 | n2 << 1;
}

uint16_t proxy_chksum(FAR const uint8_t *buf, int len)
{
  uint32_t sum = 0;
  int i;

  for (i = 0; i < len; i++)
    {
      sum += (i & 1) != 0 ? buf[i] : buf[i] << 8;
    }

  while ((sum >> 16) != 0)
    {
      sum = (sum & 0xffff) + (sum >> 16);
    }

  return ~sum & 0xffff;
}
