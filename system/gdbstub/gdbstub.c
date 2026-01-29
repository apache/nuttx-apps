/****************************************************************************
 * apps/system/gdbstub/gdbstub.c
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

#include <fcntl.h>
#include <getopt.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <poll.h>
#include <unistd.h>
#include <errno.h>

#include <nuttx/gdbstub.h>

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static int gdb_monitor(FAR struct gdb_state_s *state, FAR const char *cmd)
{
#if defined(CONFIG_PIPES) && defined(CONFIG_LIBC_EXECFUNCS) && \
    defined(CONFIG_SCHED_WAITPID)
  FAR FILE *file;

  file = popen(cmd, "r");
  if (file != NULL)
    {
      char buf[128];

      while (1)
        {
          size_t len = fread(buf, 1, sizeof(buf) - 1, file);

          if (len == 0 && (feof(file) || ferror(file)))
            {
              break;
            }

          buf[len] = '\0';
          gdb_console_message(state, buf);
        }

      pclose(file);
      return 0;
    }
  else
    {
      return -errno;
    }
#else
  return -EPROTONOSUPPORT;
#endif
}

static ssize_t gdb_write(FAR void *priv, FAR const char *buf, size_t len)
{
  int fd = *(FAR int *)priv;
  size_t i = 0;

  while (i < len)
    {
      ssize_t ret = write(fd, buf + i, len - i);

      if (ret < 0)
        {
          return -errno;
        }

      i += ret;
    }

  return len;
}

#ifdef CONFIG_NET
static ssize_t gdb_send(FAR void *priv, FAR const char *buf, size_t len)
{
  int fd = *(FAR int *)priv;
  size_t i = 0;

  while (i < len)
    {
      ssize_t ret = send(fd, buf + i, len - i, MSG_NOSIGNAL);

      if (ret < 0)
        {
          return -errno;
        }

      i += ret;
    }

  return len;
}
#endif

static ssize_t gdb_recv(FAR void *priv, FAR void *buf,
                        size_t len)
{
  ssize_t ret = read(*(FAR int *)priv, buf, len);

  if (ret == 0)
    {
      return -ECONNRESET; /* The peer closed the connection */
    }
  else if (ret < 0)
    {
      return -errno;
    }

  return ret;
}

static void usage(FAR const char *progname)
{
  fprintf(stderr, "USAGE: %s [tty Options | Net Options] \n", progname);
  fprintf(stderr, "tty Options:\n");
  fprintf(stderr, "   -d [tty device path]  etc:/dev/ttyS0\n");
  fprintf(stderr, "Net Options:\n");
  fprintf(stderr, "   -p [Port]  etc:1234\n");
  fprintf(stderr, "   -u Use UDP (default TCP when -p is used)\n");
  fprintf(stderr, "Common Options:\n");
  fprintf(stderr, "   -s [size]  packet buffer size (default: %d)\n",
                  CONFIG_LIBC_GDBSTUB_PKTSIZE);
  fprintf(stderr, "   -h: show help message and exit\n");
  fprintf(stderr, "Choose one of the two modes of tty and net\n");

  exit(EXIT_FAILURE);
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  struct gdb_state_init_s init =
    {
      0
    };

#ifdef CONFIG_NET
  FAR char *port = NULL;
  int sock = -1;
#endif
  FAR struct gdb_state_s *state;
  FAR char *dev = NULL;
  bool packet = false;
  int ret;
  int fd = -1;

#ifdef CONFIG_NET
  while ((ret = getopt_long(argc, argv, "d:p:s:uh", NULL, NULL)) != ERROR)
#else
  while ((ret = getopt_long(argc, argv, "d:s:h", NULL, NULL)) != ERROR)
#endif
    {
      switch (ret)
        {
          case 'd':
            dev = optarg;
            break;
#ifdef CONFIG_NET
          case 'p':
            port = optarg;
            break;

          case 'u':
            packet = true;
            break;
#endif
          case 's':
            init.pkt_size = strtoul(optarg, NULL, 0);
            break;

          case 'h':
          case '?':
          default:
            usage(argv[0]);
            break;
        }
    }

#ifdef CONFIG_NET
  if (port)
    {
      struct sockaddr_in addr;
      int type = packet ? SOCK_DGRAM : SOCK_STREAM;

      if (((sock = socket(AF_INET, type, 0)) < 0))
        {
          fprintf(stderr, "ERROR: Failed to open socket: %d\n", errno);
          return -errno;
        }

      memset(&addr, 0, sizeof(addr));
      addr.sin_family = AF_INET;
      addr.sin_addr.s_addr = htonl(INADDR_ANY);
      addr.sin_port = htons(atoi(port));
      if ((bind(sock, (FAR struct sockaddr *)&addr, sizeof(addr)) < 0))
        {
          fprintf(stderr, "ERROR: Failed to bind socket: %d\n", errno);
          ret = -errno;
          goto errout;
        }

      if (!packet && listen(sock, 1) < 0)
        {
          fprintf(stderr, "ERROR: Failed to listen socket: %d\n", errno);
          ret = -errno;
          goto errout;
        }

reconnect:
      if (packet)
        {
          struct pollfd pfd;
          struct sockaddr_in peer;
          socklen_t peerlen = sizeof(peer);
          char ch;

          /* UDP: wait for first packet, learn peer, then connect once. */

          memset(&pfd, 0, sizeof(pfd));
          pfd.fd = sock;
          pfd.events = POLLIN;

          if (poll(&pfd, 1, -1) < 0)
            {
              fprintf(stderr, "ERROR: Failed to poll socket: %d\n", errno);
              ret = -errno;
              goto errout;
            }

          if ((pfd.revents & POLLIN) == 0)
            {
              fprintf(stderr, "ERROR: poll returned without POLLIN\n");
              ret = -EIO;
              goto errout;
            }

          if (recvfrom(sock, &ch, 1, MSG_PEEK,
                      (FAR struct sockaddr *)&peer, &peerlen) < 0)
            {
              fprintf(stderr, "ERROR: Recvfrom failed : %d\n", errno);
              ret = -errno;
              goto errout;
            }

          if (connect(sock, (FAR struct sockaddr *)&peer, peerlen) < 0)
            {
              fprintf(stderr, "ERROR: Connect socket Failed : %d\n", errno);
              ret = -errno;
              goto errout;
            }

          fd = sock;
        }
      else if (((fd = accept4(sock, NULL, NULL, SOCK_CLOEXEC)) < 0))
        {
          fprintf(stderr, "ERROR: Failed to accept socket: %d\n", errno);
          return -errno;
        }
    }
  else
#endif
  if (dev)
    {
      fd = open(dev, O_RDWR);
      if (fd < 0)
        {
          fprintf(stderr, "ERROR: Failed to open %s: %d\n", dev, errno);
          return -errno;
        }
    }
  else
    {
      usage(argv[0]);
    }

  init.recv    = gdb_recv;
  init.monitor = gdb_monitor;
  init.packet  = packet;
  init.priv    = &fd;

#ifdef CONFIG_NET
  if (port)
    {
      init.send = gdb_send;
    }
  else
#endif
    {
      init.send = gdb_write;
    }

  state = gdb_state_init(&init);

  if (state == NULL)
    {
      ret = -ENOMEM;
      goto errout;
    }

  do
    {
      ret = gdb_process(state, 0, NULL);
#ifdef CONFIG_NET
      if (ret < 0 && port)
        {
          /* The session ended: wait for the next client */

          gdb_state_uninit(state);
          if (fd != sock)
            {
              close(fd);
            }

          goto reconnect;
        }
#endif
    }
  while (ret >= 0);

  gdb_state_uninit(state);

errout:
  if (fd >= 0)
    {
      close(fd);
    }

#ifdef CONFIG_NET
  if (sock >= 0 && sock != fd)
    {
      close(sock);
    }
#endif

  return ret;
}
