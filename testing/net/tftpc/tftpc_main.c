/****************************************************************************
 * apps/testing/net/tftpc/tftpc_main.c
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

#include <sys/socket.h>
#include <sys/time.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "netutils/tftp.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define TFTP_PORT    69
#define TFTP_DATA    3
#define TFTP_ACK     4
#define TFTP_ERR     5

#define BLOCKSIZE    512
#define LASTSIZE     10

/****************************************************************************
 * Private Data
 ****************************************************************************/

static int g_nerrors;
static int g_listen;                    /* Socket for the requests */
static bool g_error_sent;               /* The stray sender got an error */
static uint8_t g_packet[BLOCKSIZE + 4]; /* Buffer of the server */

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void check(FAR const char *name, bool ok)
{
  printf("%s: %s\n", name, ok ? "OK" : "FAILED");
  if (!ok)
    {
      g_nerrors++;
    }
}

static int open_socket(int port)
{
  struct sockaddr_in addr;
  struct timeval timeo;
  int sd;

  memset(&addr, 0, sizeof(addr));
  addr.sin_family      = AF_INET;
  addr.sin_port        = htons(port);
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

  timeo.tv_sec  = 2;
  timeo.tv_usec = 0;

  sd = socket(AF_INET, SOCK_DGRAM, 0);
  if (sd >= 0)
    {
      setsockopt(sd, SOL_SOCKET, SO_RCVTIMEO, &timeo, sizeof(timeo));
      if (bind(sd, (FAR struct sockaddr *)&addr, sizeof(addr)) < 0)
        {
          close(sd);
          sd = -1;
        }
    }

  return sd;
}

/* Receive a packet and return its opcode, or -1 */

static int receive(int sd, FAR struct sockaddr_in *from, FAR int *block)
{
  socklen_t len = sizeof(*from);

  if (recvfrom(sd, g_packet, sizeof(g_packet), 0,
               (FAR struct sockaddr *)from, &len) < 4)
    {
      return -1;
    }

  *block = g_packet[2] << 8 | g_packet[3];
  return g_packet[0] << 8 | g_packet[1];
}

static void transmit(int sd, FAR const struct sockaddr_in *to, int opcode,
                     int block, size_t datalen)
{
  memset(g_packet, block, sizeof(g_packet));
  g_packet[0] = 0;
  g_packet[1] = opcode;
  g_packet[2] = 0;
  g_packet[3] = block;
  sendto(sd, g_packet, datalen + 4, 0, (FAR const struct sockaddr *)to,
         sizeof(*to));
}

/* Send two blocks.  The first ACK of block 1 is treated as lost. */

static FAR void *get_server(FAR void *arg)
{
  struct sockaddr_in client;
  int block;
  int sd;

  sd = open_socket(0);
  if (receive(g_listen, &client, &block) > 0)
    {
      transmit(sd, &client, TFTP_DATA, 1, BLOCKSIZE);
      receive(sd, &client, &block);

      transmit(sd, &client, TFTP_DATA, 1, BLOCKSIZE);
      if (receive(sd, &client, &block) == TFTP_ACK && block == 1)
        {
          transmit(sd, &client, TFTP_DATA, 2, LASTSIZE);
          receive(sd, &client, &block);
        }
    }

  close(sd);
  return NULL;
}

/* Another socket sends an ACK for block 1 before the server does */

static FAR void *put_server(FAR void *arg)
{
  struct sockaddr_in client;
  struct sockaddr_in from;
  int stray;
  int block;
  int sd;

  sd    = open_socket(0);
  stray = open_socket(0);
  if (receive(g_listen, &client, &block) > 0)
    {
      transmit(sd, &client, TFTP_ACK, 0, 0);
      if (receive(sd, &client, &block) == TFTP_DATA && block == 1)
        {
          transmit(stray, &client, TFTP_ACK, 1, 0);
          g_error_sent = receive(stray, &from, &block) == TFTP_ERR;
          transmit(sd, &client, TFTP_ACK, 1, 0);
        }
    }

  close(stray);
  close(sd);
  return NULL;
}

static ssize_t get_callback(FAR void *ctx, uint32_t offset,
                            FAR uint8_t *buf, size_t len)
{
  *(FAR size_t *)ctx += len;
  return len;
}

static ssize_t put_callback(FAR void *ctx, uint32_t offset,
                            FAR uint8_t *buf, size_t len)
{
  memset(buf, 0, LASTSIZE);
  return offset == 0 ? LASTSIZE : 0;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  pthread_t thread;
  size_t total = 0;
  int ret;

  g_nerrors    = 0;
  g_error_sent = false;
  g_listen     = open_socket(TFTP_PORT);
  if (g_listen < 0)
    {
      printf("tftpc test: cannot open the server port\n");
      return EXIT_FAILURE;
    }

  pthread_create(&thread, NULL, get_server, NULL);
  ret = tftpget_cb("file", htonl(INADDR_LOOPBACK), true, get_callback,
                   &total);
  pthread_join(thread, NULL);
  check("get with a lost ACK", ret == 0 && total == BLOCKSIZE + LASTSIZE);

  pthread_create(&thread, NULL, put_server, NULL);
  ret = tftpput_cb("file", htonl(INADDR_LOOPBACK), true, put_callback, NULL);
  pthread_join(thread, NULL);
  check("put", ret == 0);
  check("ACK from another port is refused", g_error_sent);

  close(g_listen);
  printf("tftpc test: %d errors\n", g_nerrors);
  return g_nerrors > 0 ? EXIT_FAILURE : EXIT_SUCCESS;
}
