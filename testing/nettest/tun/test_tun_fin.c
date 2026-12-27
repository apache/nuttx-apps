/****************************************************************************
 * apps/testing/nettest/tun/test_tun_fin.c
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
#include <pthread.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <cmocka.h>
#include <arpa/inet.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <nuttx/net/tun.h>

#include "test_tun.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define FIN_ADDR_A      0x0a4d0001  /* 10.77.0.1: the TUN interface */
#define FIN_ADDR_P      0x0a4d0002  /* 10.77.0.2: the peer */
#define FIN_LEN         200         /* Data bytes of a segment */
#define FIN_HDRLEN      40          /* IPv4 and TCP headers */
#define FIN_WAIT_MS     3000        /* For a segment or an event */
#define FIN_QUIET_MS    300         /* No segment this long: no more replies */
#define FIN_RECVTIMEO   10          /* Seconds: a receive that hangs ends */

/* More segments than the I/O buffers can hold */

#define FIN_FILL        (CONFIG_IOB_NBUFFERS * CONFIG_IOB_BUFSIZE / \
                         FIN_LEN + CONFIG_IOB_NBUFFERS + 1)

#define TCP_FIN         0x01
#define TCP_SYN         0x02
#define TCP_RST         0x04
#define TCP_ACK         0x10

/****************************************************************************
 * Private Types
 ****************************************************************************/

/* A connection of a socket (the client) to the peer that the case plays */

struct fin_conn_s
{
  int      sd;                      /* The socket of the client */
  uint16_t lport;                   /* The port of the client */
  uint16_t pport;                   /* The port of the peer */
  uint32_t pseq;                    /* The first data byte of the peer */
  uint32_t ack;                     /* The next byte the peer expects */
};

struct fin_state_s
{
  int               fd;             /* The TUN device */
  uint16_t          port;
  struct fin_conn_s conn[2];
  uint8_t           pkt[CONFIG_NET_TUN_PKTSIZE];

  /* The thread that waits in recv() */

  pthread_t         waiter;
  bool              started;
  volatile bool     done;
  int               flags;
  ssize_t           ret;
  uint8_t           buf[2 * FIN_LEN];
};

/* What the client did before the peer sends its data and its FIN */

enum fin_mode_e
{
  FIN_WAIT_1_NOACK = 0,             /* The FIN of the client has no ACK */
  FIN_WAIT_1_ACK,                   /* The segment of the peer has the ACK */
  FIN_WAIT_2_ACK                    /* The ACK came before */
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

static struct fin_state_s g_fin;

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static uint32_t fin_now_ms(void)
{
  struct timespec ts;

  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint32_t)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}

/* The byte of the stream of the peer at an offset */

static uint8_t fin_pattern(uint32_t off)
{
  return (uint8_t)(off % 251);
}

static void fin_put16(FAR uint8_t *p, uint16_t v)
{
  p[0] = v >> 8;
  p[1] = v & 0xff;
}

static void fin_put32(FAR uint8_t *p, uint32_t v)
{
  fin_put16(p, v >> 16);
  fin_put16(p + 2, v & 0xffff);
}

static uint16_t fin_get16(FAR const uint8_t *p)
{
  return (uint16_t)((p[0] << 8) | p[1]);
}

static uint32_t fin_get32(FAR const uint8_t *p)
{
  return ((uint32_t)fin_get16(p) << 16) | fin_get16(p + 2);
}

/* The Internet checksum of n bytes at p, added to sum */

static uint16_t fin_csum(FAR const uint8_t *p, int n, uint32_t sum)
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

/* Open the TUN device and set up its interface 10.77.0.1/24.  Returns 0
 * or an errno value.
 */

static int fin_open(FAR struct fin_state_s *st)
{
  FAR struct sockaddr_in *sin;
  struct ifreq ifr;
  int err = 0;
  int sd;

  st->fd = open("/dev/tun", O_RDWR | O_CLOEXEC);
  if (st->fd < 0)
    {
      return errno;
    }

  memset(&ifr, 0, sizeof(ifr));
  ifr.ifr_flags = IFF_TUN;
  if (ioctl(st->fd, TUNSETIFF, (unsigned long)&ifr) < 0)
    {
      return errno;
    }

  sd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  if (sd < 0)
    {
      return errno;
    }

  sin                  = (FAR struct sockaddr_in *)&ifr.ifr_addr;
  sin->sin_family      = AF_INET;
  sin->sin_addr.s_addr = htonl(FIN_ADDR_A);
  if (ioctl(sd, SIOCSIFADDR, (unsigned long)&ifr) < 0)
    {
      err = errno;
    }

  sin                  = (FAR struct sockaddr_in *)&ifr.ifr_netmask;
  sin->sin_family      = AF_INET;
  sin->sin_addr.s_addr = htonl(0xffffff00);
  if (err == 0 && ioctl(sd, SIOCSIFNETMASK, (unsigned long)&ifr) < 0)
    {
      err = errno;
    }

  if (err == 0 && ioctl(sd, SIOCGIFFLAGS, (unsigned long)&ifr) < 0)
    {
      err = errno;
    }

  ifr.ifr_flags |= IFF_UP;
  if (err == 0 && ioctl(sd, SIOCSIFFLAGS, (unsigned long)&ifr) < 0)
    {
      err = errno;
    }

  close(sd);
  return err;
}

/* Write a segment of the peer to the TUN device: len bytes of its stream
 * from the offset off.
 */

static void fin_send(FAR struct fin_state_s *st, FAR struct fin_conn_s *conn,
                     uint32_t off, int len, uint8_t flags)
{
  FAR uint8_t *pkt = st->pkt;
  FAR uint8_t *tcp = pkt + 20;
  uint32_t sum;
  int i;

  memset(pkt, 0, FIN_HDRLEN);
  pkt[0] = 0x45;                    /* IPv4, a header of 20 bytes */
  fin_put16(pkt + 2, FIN_HDRLEN + len);
  pkt[8] = 64;                      /* TTL */
  pkt[9] = IPPROTO_TCP;
  fin_put32(pkt + 12, FIN_ADDR_P);
  fin_put32(pkt + 16, FIN_ADDR_A);
  fin_put16(pkt + 10, fin_csum(pkt, 20, 0));

  fin_put16(tcp, conn->pport);
  fin_put16(tcp + 2, conn->lport);
  fin_put32(tcp + 4, conn->pseq + off);
  fin_put32(tcp + 8, conn->ack);
  tcp[12] = 5 << 4;                 /* A header of 20 bytes */
  tcp[13] = flags;
  fin_put16(tcp + 14, 8192);        /* Window */
  for (i = 0; i < len; i++)
    {
      tcp[20 + i] = fin_pattern(off + i);
    }

  /* The pseudo header: addresses, protocol and TCP length */

  sum = (FIN_ADDR_P >> 16) + (FIN_ADDR_P & 0xffff) +
        (FIN_ADDR_A >> 16) + (FIN_ADDR_A & 0xffff) +
        IPPROTO_TCP + 20 + len;
  fin_put16(tcp + 16, fin_csum(tcp, 20 + len, sum));

  assert_int_equal(write(st->fd, pkt, FIN_HDRLEN + len), FIN_HDRLEN + len);
}

/* Read the next segment of the client from the TUN device.  Returns its
 * TCP header, or NULL if none came within timeout_ms.
 */

static FAR uint8_t *fin_recv(FAR struct fin_state_s *st,
                             FAR struct fin_conn_s *conn, int timeout_ms)
{
  uint32_t end = fin_now_ms() + timeout_ms;
  FAR uint8_t *tcp = st->pkt + 20;
  struct pollfd pfd;
  int left;

  while ((left = (int)(end - fin_now_ms())) > 0)
    {
      pfd.fd      = st->fd;
      pfd.events  = POLLIN;
      pfd.revents = 0;
      if (poll(&pfd, 1, left) > 0 &&
          read(st->fd, st->pkt, sizeof(st->pkt)) >= FIN_HDRLEN &&
          st->pkt[0] == 0x45 && st->pkt[9] == IPPROTO_TCP &&
          fin_get16(tcp + 2) == conn->pport)
        {
          return tcp;
        }
    }

  return NULL;
}

/* Read all the segments of the client.  Returns the stream offset that the
 * last one acknowledges.
 */

static uint32_t fin_acked(FAR struct fin_state_s *st,
                          FAR struct fin_conn_s *conn)
{
  FAR uint8_t *tcp;
  uint32_t ack = 0;
  int timeout = FIN_WAIT_MS;

  while ((tcp = fin_recv(st, conn, timeout)) != NULL)
    {
      assert_int_equal(tcp[13] & TCP_RST, 0);
      ack     = fin_get32(tcp + 8);
      timeout = FIN_QUIET_MS;
    }

  assert_int_equal(timeout, FIN_QUIET_MS);
  return ack - conn->pseq;
}

/* Connect a socket to the peer */

static void fin_connect(FAR struct fin_state_s *st,
                        FAR struct fin_conn_s *conn)
{
  struct sockaddr_in addr;
  struct timeval tv;
  struct pollfd pfd;
  FAR uint8_t *tcp;

  conn->sd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
  assert_true(conn->sd >= 0);

  tv.tv_sec  = FIN_RECVTIMEO;
  tv.tv_usec = 0;
  assert_return_code(setsockopt(conn->sd, SOL_SOCKET, SO_RCVTIMEO, &tv,
                                sizeof(tv)), errno);

  conn->pport = st->port++;
  conn->pseq  = fin_now_ms() * 64;

  memset(&addr, 0, sizeof(addr));
  addr.sin_family      = AF_INET;
  addr.sin_port        = htons(conn->pport);
  addr.sin_addr.s_addr = htonl(FIN_ADDR_P);
  assert_int_equal(connect(conn->sd, (FAR struct sockaddr *)&addr,
                           sizeof(addr)), -1);
  assert_int_equal(errno, EINPROGRESS);

  tcp = fin_recv(st, conn, FIN_WAIT_MS);
  assert_non_null(tcp);
  assert_int_equal(tcp[13] & (TCP_SYN | TCP_ACK | TCP_RST), TCP_SYN);
  conn->lport = fin_get16(tcp);
  conn->ack   = fin_get32(tcp + 4) + 1;

  /* The SYN of the peer is in front of its first data byte */

  fin_send(st, conn, -1, 0, TCP_SYN | TCP_ACK);
  assert_int_equal(fin_acked(st, conn), 0);

  pfd.fd      = conn->sd;
  pfd.events  = POLLOUT;
  pfd.revents = 0;
  assert_int_equal(poll(&pfd, 1, FIN_WAIT_MS), 1);
  assert_int_equal(pfd.revents, POLLOUT);
  assert_return_code(fcntl(conn->sd, F_SETFL, 0), errno);
}

/* Send data to a connection that nobody reads, until the network does not
 * take a segment because the free I/O buffers are below
 * CONFIG_IOB_THROTTLE.  Returns the length of the data that was taken.  A
 * segment of FIN_LEN bytes is then refused also when it comes again.
 */

static uint32_t fin_fill(FAR struct fin_state_s *st,
                         FAR struct fin_conn_s *conn)
{
  FAR uint8_t *tcp;
  uint32_t off = 0;
  int i;

  for (i = 0; i < FIN_FILL; i++)
    {
      fin_send(st, conn, off, FIN_LEN, TCP_ACK);
      tcp = fin_recv(st, conn, FIN_WAIT_MS);
      assert_non_null(tcp);
      if (fin_get32(tcp + 8) == conn->pseq + off)
        {
          assert_null(fin_recv(st, conn, FIN_QUIET_MS));
          return off;
        }

      off += FIN_LEN;
      assert_int_equal(fin_get32(tcp + 8), conn->pseq + off);
    }

  fail_msg("the network took %d segments", i);
  return 0;
}

/* Read the data of the peer from the offset off to end.  Then the socket
 * has no more data (eof false) or is at the end of file (eof true).
 */

static void fin_read(FAR struct fin_state_s *st, FAR struct fin_conn_s *conn,
                     uint32_t off, uint32_t end, bool eof)
{
  ssize_t ret;
  int i;

  while ((ret = recv(conn->sd, st->buf, sizeof(st->buf),
                     MSG_DONTWAIT)) > 0)
    {
      for (i = 0; i < ret; i++)
        {
          assert_int_equal(st->buf[i], fin_pattern(off + i));
        }

      off += ret;
    }

  if (ret < 0)
    {
      assert_int_equal(errno, EAGAIN);
    }

  assert_int_equal(off, end);
  assert_int_equal(ret, eof ? 0 : -1);
}

/* The thread that waits for data */

static FAR void *fin_waiter(FAR void *arg)
{
  FAR struct fin_state_s *st = arg;

  st->ret  = recv(st->conn[0].sd, st->buf, sizeof(st->buf), st->flags);
  st->done = true;
  return NULL;
}

/* Start the thread and give it the time to wait in recv() */

static void fin_wait_start(FAR struct fin_state_s *st, int flags)
{
  st->done  = false;
  st->flags = flags;
  assert_int_equal(pthread_create(&st->waiter, NULL, fin_waiter, st), 0);
  st->started = true;
  usleep(FIN_QUIET_MS * 1000);
  assert_false(st->done);
}

/* The recv() of the thread ends before its timeout, with one segment */

static void fin_wait_end(FAR struct fin_state_s *st, uint32_t off)
{
  int i;

  for (i = 0; i < FIN_WAIT_MS / 10 && !st->done; i++)
    {
      usleep(10000);
    }

  assert_true(st->done);
  pthread_join(st->waiter, NULL);
  st->started = false;

  assert_int_equal(st->ret, FIN_LEN);
  for (i = 0; i < FIN_LEN; i++)
    {
      assert_int_equal(st->buf[i], fin_pattern(off + i));
    }
}

/* The client sends its FIN.  how: shutdown() or close() */

static void fin_client_fin(FAR struct fin_state_s *st,
                           FAR struct fin_conn_s *conn, bool closes,
                           enum fin_mode_e mode)
{
  FAR uint8_t *tcp;

  if (closes)
    {
      close(conn->sd);
      conn->sd = -1;
    }
  else
    {
      assert_return_code(shutdown(conn->sd, SHUT_WR), errno);
    }

  do
    {
      tcp = fin_recv(st, conn, FIN_WAIT_MS);
      assert_non_null(tcp);
    }
  while ((tcp[13] & TCP_FIN) == 0);

  assert_int_equal(fin_get32(tcp + 4), conn->ack);
  if (mode != FIN_WAIT_1_NOACK)
    {
      conn->ack++;
    }

  if (mode == FIN_WAIT_2_ACK)
    {
      fin_send(st, conn, 0, 0, TCP_ACK);
    }
}

/* The peer sends data and its FIN in one segment after the client sent its
 * FIN.
 */

static void fin_halfclose(FAR struct fin_state_s *st, enum fin_mode_e mode)
{
  FAR struct fin_conn_s *conn = &st->conn[0];
  struct pollfd pfd;

  fin_connect(st, conn);
  fin_client_fin(st, conn, false, mode);

  fin_send(st, conn, 0, FIN_LEN, TCP_FIN | TCP_ACK);
  assert_int_equal(fin_acked(st, conn), FIN_LEN + 1);

  pfd.fd      = conn->sd;
  pfd.events  = POLLIN | POLLRDHUP;
  pfd.revents = 0;
  assert_int_equal(poll(&pfd, 1, 0), 1);
  assert_int_equal(pfd.revents & (POLLIN | POLLRDHUP | POLLHUP),
                   POLLIN | POLLRDHUP | POLLHUP);

  /* The ACK was lost: the same segment comes again */

  fin_send(st, conn, 0, FIN_LEN, TCP_FIN | TCP_ACK);
  assert_int_equal(fin_acked(st, conn), FIN_LEN + 1);
  fin_read(st, conn, 0, FIN_LEN, true);
}

/* The same after close(): nobody can read the data */

static void fin_closed(FAR struct fin_state_s *st, enum fin_mode_e mode)
{
  FAR struct fin_conn_s *conn = &st->conn[0];
  FAR uint8_t *tcp;

  fin_connect(st, conn);
  fin_client_fin(st, conn, true, mode);

  fin_send(st, conn, 0, FIN_LEN, TCP_FIN | TCP_ACK);
  tcp = fin_recv(st, conn, FIN_WAIT_MS);
  assert_non_null(tcp);
  assert_int_equal(tcp[13] & TCP_RST, TCP_RST);
}

/* No free I/O buffers: the network refuses data with a FIN.  After the
 * program read the data that holds the buffers, the segment comes again.
 */

static void fin_noiob(FAR struct fin_state_s *st, bool halfclose)
{
  FAR struct fin_conn_s *conn = &st->conn[0];
  uint32_t off;

  if (CONFIG_IOB_THROTTLE == 0)
    {
      skip();
    }

  fin_connect(st, conn);
  if (halfclose)
    {
      fin_client_fin(st, conn, false, FIN_WAIT_2_ACK);
    }

  off = fin_fill(st, conn);
  fin_send(st, conn, off, FIN_LEN, TCP_FIN | TCP_ACK);
  assert_int_equal(fin_acked(st, conn), off);
  fin_read(st, conn, 0, off, false);

  fin_send(st, conn, off, FIN_LEN, TCP_FIN | TCP_ACK);
  assert_int_equal(fin_acked(st, conn), off + FIN_LEN + 1);
  fin_read(st, conn, off, off + FIN_LEN, true);
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_tun_fin_setup
 ****************************************************************************/

int test_tun_fin_setup(FAR void **state)
{
  FAR struct fin_state_s *st = &g_fin;
  int ret;

  memset(st, 0, sizeof(*st));
  st->port       = 40000 + fin_now_ms() % 20000;
  st->conn[0].sd = -1;
  st->conn[1].sd = -1;
  *state         = st;

  /* No assert here: cmocka does not run the teardown after a failed
   * setup.  Undo the setup instead.
   */

  ret = fin_open(st);
  if (ret != 0)
    {
      printf("test_tun_fin_setup: error %d\n", ret);
      test_tun_fin_teardown(state);
      return -1;
    }

  return 0;
}

/****************************************************************************
 * Name: test_tun_fin_teardown
 ****************************************************************************/

int test_tun_fin_teardown(FAR void **state)
{
  FAR struct fin_state_s *st = *state;
  int i;

  /* The receive of the thread has a timeout */

  if (st->started)
    {
      pthread_join(st->waiter, NULL);
      st->started = false;
    }

  for (i = 0; i < 2; i++)
    {
      if (st->conn[i].sd >= 0)
        {
          close(st->conn[i].sd);
          st->conn[i].sd = -1;
        }
    }

  if (st->fd >= 0)
    {
      close(st->fd);
      st->fd = -1;
    }

  return 0;
}

/****************************************************************************
 * Name: test_tun_fin_data
 *
 * Description:
 *   Data and a FIN in one segment: the ACK covers both, and the program
 *   gets the data, then the end of file.
 *
 ****************************************************************************/

void test_tun_fin_data(FAR void **state)
{
  FAR struct fin_state_s *st = *state;
  FAR struct fin_conn_s *conn = &st->conn[0];
  struct pollfd pfd;

  fin_connect(st, conn);
  fin_send(st, conn, 0, FIN_LEN, TCP_FIN | TCP_ACK);
  assert_int_equal(fin_acked(st, conn), FIN_LEN + 1);

  pfd.fd      = conn->sd;
  pfd.events  = POLLIN | POLLRDHUP;
  pfd.revents = 0;
  assert_int_equal(poll(&pfd, 1, 0), 1);
  assert_int_equal(pfd.revents, POLLIN | POLLRDHUP);

  fin_send(st, conn, 0, FIN_LEN, TCP_FIN | TCP_ACK);
  assert_int_equal(fin_acked(st, conn), FIN_LEN + 1);
  fin_read(st, conn, 0, FIN_LEN, true);
}

/****************************************************************************
 * Name: test_tun_fin_waitall
 *
 * Description:
 *   A recv() with MSG_WAITALL waits for more than the peer sends.  Data and
 *   a FIN in one segment end it with the data.
 *
 ****************************************************************************/

void test_tun_fin_waitall(FAR void **state)
{
  FAR struct fin_state_s *st = *state;
  FAR struct fin_conn_s *conn = &st->conn[0];

  fin_connect(st, conn);
  fin_wait_start(st, MSG_WAITALL);
  fin_send(st, conn, 0, FIN_LEN, TCP_FIN | TCP_ACK);
  assert_int_equal(fin_acked(st, conn), FIN_LEN + 1);
  fin_wait_end(st, 0);
  fin_read(st, conn, FIN_LEN, FIN_LEN, true);
}

/****************************************************************************
 * Name: test_tun_fin_noiob
 *
 * Description:
 *   Data and a FIN in one segment while the network has no I/O buffers for
 *   the data.  The ACK must not cover the segment and the program must not
 *   see the end of file.  When buffers are free, the segment comes again:
 *   the program gets the data, then the end of file.
 *
 ****************************************************************************/

void test_tun_fin_noiob(FAR void **state)
{
  fin_noiob(*state, false);
}

/****************************************************************************
 * Name: test_tun_fin_noiob_halfclose
 *
 * Description:
 *   As test_tun_fin_noiob, after a shutdown(SHUT_WR) of the program.
 *
 ****************************************************************************/

void test_tun_fin_noiob_halfclose(FAR void **state)
{
  fin_noiob(*state, true);
}

/****************************************************************************
 * Name: test_tun_fin_noiob_wait
 *
 * Description:
 *   As test_tun_fin_noiob, but another connection holds the I/O buffers and
 *   a thread waits in recv().  It waits until the segment comes again.
 *
 ****************************************************************************/

void test_tun_fin_noiob_wait(FAR void **state)
{
  FAR struct fin_state_s *st = *state;
  FAR struct fin_conn_s *conn = &st->conn[0];
  FAR struct fin_conn_s *hog = &st->conn[1];
  uint32_t off;

  if (CONFIG_IOB_THROTTLE == 0)
    {
      skip();
    }

  fin_connect(st, conn);
  fin_connect(st, hog);
  fin_wait_start(st, 0);
  off = fin_fill(st, hog);

  fin_send(st, conn, 0, FIN_LEN, TCP_FIN | TCP_ACK);
  assert_int_equal(fin_acked(st, conn), 0);
  assert_false(st->done);

  close(hog->sd);
  hog->sd = -1;
  assert_true(off > 0);
  assert_non_null(fin_recv(st, hog, FIN_WAIT_MS));

  fin_send(st, conn, 0, FIN_LEN, TCP_FIN | TCP_ACK);
  assert_int_equal(fin_acked(st, conn), FIN_LEN + 1);
  fin_wait_end(st, 0);
  fin_read(st, conn, FIN_LEN, FIN_LEN, true);
}

/****************************************************************************
 * Name: test_tun_fin_wait1, test_tun_fin_wait1_ack and test_tun_fin_wait2
 *
 * Description:
 *   After a shutdown(SHUT_WR) of the program, the peer sends its answer and
 *   its FIN in one segment.  The FIN of the program has no ACK yet, gets it
 *   in this segment, or got it before.  The program gets the answer, then
 *   the end of file.
 *
 ****************************************************************************/

void test_tun_fin_wait1(FAR void **state)
{
  fin_halfclose(*state, FIN_WAIT_1_NOACK);
}

void test_tun_fin_wait1_ack(FAR void **state)
{
  fin_halfclose(*state, FIN_WAIT_1_ACK);
}

void test_tun_fin_wait2(FAR void **state)
{
  fin_halfclose(*state, FIN_WAIT_2_ACK);
}

/****************************************************************************
 * Name: test_tun_fin_closed1 and test_tun_fin_closed2
 *
 * Description:
 *   After a close() of the program, data with a FIN gets a RST, as data
 *   without a FIN.
 *
 ****************************************************************************/

void test_tun_fin_closed1(FAR void **state)
{
  fin_closed(*state, FIN_WAIT_1_NOACK);
}

void test_tun_fin_closed2(FAR void **state)
{
  fin_closed(*state, FIN_WAIT_2_ACK);
}

/****************************************************************************
 * Name: test_tun_fin_gap
 *
 * Description:
 *   The segment before the data and the FIN is lost.  The FIN is not
 *   acknowledged before the peer sends the two segments again.
 *
 ****************************************************************************/

void test_tun_fin_gap(FAR void **state)
{
  FAR struct fin_state_s *st = *state;
  FAR struct fin_conn_s *conn = &st->conn[0];
  uint32_t acked;

  fin_connect(st, conn);
  fin_send(st, conn, FIN_LEN, FIN_LEN, TCP_FIN | TCP_ACK);
  assert_int_equal(fin_acked(st, conn), 0);
  fin_read(st, conn, 0, 0, false);

  /* The network can keep the data after the gap, but not the FIN */

  fin_send(st, conn, 0, FIN_LEN, TCP_ACK);
  acked = fin_acked(st, conn);
  assert_true(acked == FIN_LEN || acked == 2 * FIN_LEN);
  fin_read(st, conn, 0, acked, false);

  fin_send(st, conn, FIN_LEN, FIN_LEN, TCP_FIN | TCP_ACK);
  assert_int_equal(fin_acked(st, conn), 2 * FIN_LEN + 1);
  fin_read(st, conn, acked, 2 * FIN_LEN, true);
}

/****************************************************************************
 * Name: test_tun_fin_overlap
 *
 * Description:
 *   A segment with a FIN that starts with old data, and that fills the gap
 *   in front of a segment that came before.  Then the same after a
 *   shutdown(SHUT_WR) of the program.
 *
 ****************************************************************************/

void test_tun_fin_overlap(FAR void **state)
{
  FAR struct fin_state_s *st = *state;
  FAR struct fin_conn_s *conn;
  int i;

  for (i = 0; i < 2; i++)
    {
      conn = &st->conn[i];
      fin_connect(st, conn);
      if (i > 0)
        {
          fin_client_fin(st, conn, false, FIN_WAIT_2_ACK);
        }

      fin_send(st, conn, 0, FIN_LEN / 4, TCP_ACK);
      assert_int_equal(fin_acked(st, conn), FIN_LEN / 4);
      fin_send(st, conn, FIN_LEN / 2, FIN_LEN / 4, TCP_ACK);
      assert_int_equal(fin_acked(st, conn), FIN_LEN / 4);

      fin_send(st, conn, 0, FIN_LEN, TCP_FIN | TCP_ACK);
      assert_int_equal(fin_acked(st, conn), FIN_LEN + 1);
      fin_read(st, conn, 0, FIN_LEN, true);
    }
}
