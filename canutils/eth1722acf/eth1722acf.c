/****************************************************************************
 * apps/canutils/eth1722acf/eth1722acf.c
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

#include <errno.h>
#include <libgen.h>
#include <nuttx/can.h>
#include <nuttx/net/cangw.h>
#include <netpacket/cangw.h>
#include <netpacket/rtnetlink.h>
#include <net/if.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include <stdint.h>

/****************************************************************************
 * Pre-processor definitions
 ****************************************************************************/

#define RTCAN_RTA(r)  ((struct rtattr *)(((char *)(r)) + \
                      NLMSG_ALIGN(sizeof(struct rtcanmsg))))
#define RTCAN_PAYLOAD(n) NLMSG_PAYLOAD(n, sizeof(struct rtcanmsg))

/* Some netlink helpers stolen from iproute2 package */

#define NLMSG_TAIL(nmsg) \
  ((struct rtattr *)(((char *)(nmsg)) + NLMSG_ALIGN((nmsg)->nlmsg_len)))

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct eth1722acf_sendto_request_s
{
  struct nlmsghdr hdr;
  struct rtgenmsg gen;
  char buf[128];
};

enum
{
  UNSPEC,
  ADD,
  DEL,
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: addattr_l
 *
 * Description:
 *   Add a routing attribute to a Netlink message. This function appends
 *   a new rtattr structure to the end of an existing Netlink message,
 *   handling memory alignment and boundary checking automatically.
 *
 * Input Parameters:
 *   n         Pointer to the Netlink message header structure
 *   maxlen    Maximum allowed length of the Netlink message buffer
 *   type      Attribute type identifier (e.g., RTA_DST, RTA_GATEWAY, etc.)
 *   data      Pointer to the data to be added as attribute payload
 *   alen      Length of the data in bytes
 *
 * Returned Value:
 *   On success, returns 0. On error, returns -EINVAL if the operation
 *   would exceed the buffer bounds.
 *
 * Assumptions:
 *   The Netlink message buffer must have sufficient space for the new
 *   attribute. The function automatically handles memory alignment.
 *
 ****************************************************************************/

static int addattr_l(struct nlmsghdr *n, size_t maxlen, int type,
                     const void *data, int alen)
{
  size_t len = RTA_LENGTH(alen);
  struct rtattr *rta;

  if (NLMSG_ALIGN(n->nlmsg_len) + RTA_ALIGN(len) > maxlen)
    {
      fprintf(stderr, "addattr_l: message exceeded bound of %zu\n",
              maxlen);
      return -EINVAL;
    }

  rta = NLMSG_TAIL(n);
  rta->rta_type = type;
  rta->rta_len = len;

  memcpy(RTA_DATA(rta), data, alen);

  n->nlmsg_len = NLMSG_ALIGN(n->nlmsg_len) + RTA_ALIGN(len);

  return 0;
}

static void print_usage(char *prg)
{
  fprintf(stderr, "%s - manage eth1722acf stream netlink tool.\n", prg);
  fprintf(stderr, "\nUsage: %s [options]\n\n", prg);
  fprintf(stderr, "Commands:\n");
  fprintf(stderr, "          -A  (add a new acf stream)\n");
  fprintf(stderr, "          -D  (delete a acf stream)\n");
  fprintf(stderr, "Mandatory:\n");
  fprintf(stderr, "          -d <dst_dev> (packet send target netdevice)\n");
  fprintf(stderr, "Options:\n");
  fprintf(stderr, "          -i  <index> (stream index, default 0)\n");
  fprintf(stderr, "          -c  <cycle time/us> (cyclical send interval"
                  " in microseconds)\n");
  fprintf(stderr, "          -l  <limit> (max CAN msg count per ACF frame,"
                  " only valid when -c not set)\n");
  fprintf(stderr, "          -t  <stream type> (set type of stream)\n");
  fprintf(stderr, "          -M  <mac> (destination MAC address,"
                  " e.g. 01:02:03:04:05:06)\n");
  fprintf(stderr, "          -I  <stream_id> (64-bit IEEE 1722 stream"
                  " identifier, decimal or 0x hex, default 0)\n");
  fprintf(stderr, "\n");
  fprintf(stderr, "<stream type> is one of the:\n");
  fprintf(stderr, "  '0x05'-TSCF / '0x82'-NTSCF \n");
  fprintf(stderr, "\n");
  fprintf(stderr, "Examples:\n");
  fprintf(stderr, "   %s -A -d eth0 -i 1 -c 1000 -t 0x82"
                  " -M 01:00:5e:00:00:01 -I 0x020000000001c001\n", prg);
  fprintf(stderr, "   %s -D -d eth0 -i 1\n", prg);
  fprintf(stderr, "\n");
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, char **argv)
{
  struct sockaddr_nl nladdr;
  struct eth1722acf_sendto_request_s req;
  struct nlmsghdr *nlh;
  struct nlmsgerr *rte;
  int i;
  int s;
  int opt;
  int err = 0;
  int cmd = UNSPEC;
  uint32_t dst_if = 0;
  uint8_t id = 0;
  uint8_t msgcnt_limit = 0;
  uint8_t stream_type = 0;
  uint16_t stream_send_cycletime = 0;
  uint64_t stream_id_val = 0;
  char *end;
  uint8_t dest_mac[6];
  int have_mac = 0;
  int have_stream_id = 0;
  int have_id = 0;

  memset(&req, 0, sizeof(req));
  memset(dest_mac, 0, sizeof(dest_mac));

  while ((opt = getopt(argc, argv, "ADd:i:c:l:t:M:I:?")) != -1)
    {
      switch (opt)
        {
          case 'A':
            if (cmd == UNSPEC)
              {
                cmd = ADD;
              }
            break;

          case 'D':
            if (cmd == UNSPEC)
              {
                cmd = DEL;
              }
            break;

          case 'd':
            dst_if = if_nametoindex(optarg);
            if (!dst_if)
              {
                perror("dst if_nametoindex");
                exit(1);
              }
            break;

          case 'i':
            if (sscanf(optarg, "%hhu", &id) != 1)
              {
                fprintf(stderr, "Invalid stream index: '%s'\n", optarg);
                exit(1);
              }

            have_id = 1;
            break;

          case 'c':
            if (sscanf(optarg, "%hu", &stream_send_cycletime) != 1)
              {
                fprintf(stderr, "Invalid cycle time: '%s'\n", optarg);
                exit(1);
              }
            break;

          case 'l':
            if (sscanf(optarg, "%hhu", &msgcnt_limit) != 1)
              {
                fprintf(stderr, "Invalid msg count limit: '%s'\n", optarg);
                exit(1);
              }
            break;

          case 't':
            if (sscanf(optarg, "%hhx", &stream_type) != 1)
              {
                fprintf(stderr, "Invalid stream type: '%s'\n", optarg);
                exit(1);
              }
            break;

          case 'M':
            if (sscanf(optarg, "%hhx:%hhx:%hhx:%hhx:%hhx:%hhx",
                       &dest_mac[0], &dest_mac[1], &dest_mac[2],
                       &dest_mac[3], &dest_mac[4], &dest_mac[5]) != 6)
              {
                fprintf(stderr, "Invalid MAC address: '%s'\n", optarg);
                exit(1);
              }

            have_mac = 1;
            break;

          case 'I':
            errno = 0;
            stream_id_val = strtoull(optarg, &end, 0);
            if (errno != 0 || end == optarg || *end != '\0' ||
                strchr(optarg, '-') != NULL)
              {
                fprintf(stderr, "Invalid stream ID: '%s'\n", optarg);
                exit(1);
              }

            have_stream_id = 1;
            break;

          case '?':
            print_usage(basename(argv[0]));
            exit(0);
            break;

          default:
            fprintf(stderr, "Unknown option %c\n", opt);
            print_usage(basename(argv[0]));
            exit(0);
            break;
        }
    }

  if ((argc - optind > 0) || (cmd == UNSPEC))
    {
      if (argc - optind != 0)
        {
          printf("ERROR: Too many arguments. Remaining: ");
          for (i = optind; i < argc; i++)
            {
              printf("'%s' ", argv[i]);
            }

          printf("\n");
        }

      if (cmd == UNSPEC)
        {
          printf("ERROR: No command specified (use -A, -D)\n");
        }

      print_usage(basename(argv[0]));
      exit(1);
    }

  switch (cmd)
    {
      case ADD:
        if (!dst_if)
          {
            fprintf(stderr, "ERROR: -d <dst_dev> is mandatory for -A\n");
            print_usage(basename(argv[0]));
            exit(1);
          }

        req.hdr.nlmsg_flags = NLM_F_REQUEST | NLM_F_ACK;
        req.hdr.nlmsg_type  = RTM_NEWROUTE;
        break;

      case DEL:
        if (!dst_if)
          {
            fprintf(stderr, "ERROR: -d <dst_dev> is mandatory for -D\n");
            print_usage(basename(argv[0]));
            exit(1);
          }

        req.hdr.nlmsg_flags = NLM_F_REQUEST | NLM_F_ACK;
        req.hdr.nlmsg_type  = RTM_DELROUTE;
        break;
    }

  s = socket(PF_NETLINK, SOCK_RAW, NETLINK_ROUTE);
  if (s < 0)
    {
      err = -errno;
      fprintf(stderr, "ERROR: socket() failed: %d\n", err);
      return err;
    }

  req.hdr.nlmsg_len    = NLMSG_LENGTH(sizeof(struct rtgenmsg));
  req.hdr.nlmsg_seq    = 0;
  req.hdr.nlmsg_pid    = 0;
  req.gen.rtgen_family = AF_PACKET;

  addattr_l(&req.hdr, sizeof(req), ETH1722ACF_DST_IF,
            &dst_if, sizeof(dst_if));

  if (have_id)
    {
      addattr_l(&req.hdr, sizeof(req), ETH1722ACF_STREAM_ID,
                &id, sizeof(id));
    }

  addattr_l(&req.hdr, sizeof(req), ETH1722ACF_STREAM_SENDCYCLE,
            &stream_send_cycletime, sizeof(stream_send_cycletime));

  addattr_l(&req.hdr, sizeof(req), ETH1722ACF_MSGCNT_LIMIT,
            &msgcnt_limit, sizeof(msgcnt_limit));

  addattr_l(&req.hdr, sizeof(req), ETH1722ACF_STREAM_TYPE,
            &stream_type, sizeof(stream_type));

  if (have_mac)
    {
      addattr_l(&req.hdr, sizeof(req), ETH1722ACF_DST_MAC,
                dest_mac, sizeof(dest_mac));
    }

  if (have_stream_id)
    {
      addattr_l(&req.hdr, sizeof(req), ETH1722ACF_STREAM_ID_VAL,
                &stream_id_val, sizeof(stream_id_val));
    }

  memset(&nladdr, 0, sizeof(nladdr));
  nladdr.nl_family = AF_NETLINK;
  nladdr.nl_pid = 0;
  nladdr.nl_groups = 0;

  err = sendto(s, &req, req.hdr.nlmsg_len, 0,
               (struct sockaddr *)&nladdr, sizeof(nladdr));
  if (err < 0)
    {
      err = -errno;
      perror("netlink sendto");
      close(s);
      return err;
    }

  /* Parse the requested netlink acknowledge return values */

  memset(&req, 0, sizeof(req));
  err = recv(s, &req, sizeof(req), 0);
  if (err < 0)
    {
      err = -errno;
      perror("netlink recv");
      close(s);
      return err;
    }

  nlh = &req.hdr;
  if (nlh->nlmsg_type != NLMSG_ERROR)
    {
      fprintf(stderr, "unexpected netlink answer of type %d\n",
              nlh->nlmsg_type);
      close(s);
      return -EINVAL;
    }

  rte = (struct nlmsgerr *)NLMSG_DATA(nlh);
  err = rte->error;
  if (err < 0)
    {
      fprintf(stderr, "netlink error %d (%s)\n",
              err, strerror(-err));
    }

  close(s);
  return err;
}
