/****************************************************************************
 * apps/wireless/ieee802154/i8sak/i8sak_disassoc.c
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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>

#include <nuttx/fs/ioctl.h>
#include <nuttx/wireless/ieee802154/ieee802154_mac.h>

#include "wireless/ieee802154.h"
#include "i8sak.h"

/****************************************************************************
 * Private Function Prototypes
 ****************************************************************************/

static void disassoc_eventcb(FAR struct ieee802154_primitive_s *primitive,
                             FAR void *arg);
static void disassocind_eventcb(FAR struct ieee802154_primitive_s *primitive,
                                FAR void *arg);

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: i8sak_disassoc_cmd
 *
 * Description:
 *   Disassociate the endpoint, or listen for disassociation notifications
 *
 ****************************************************************************/

void i8sak_disassoc_cmd(FAR struct i8sak_s *i8sak, int argc,
                        FAR char *argv[])
{
  struct ieee802154_disassoc_req_s req;
  struct i8sak_eventfilter_s filter;
  bool listen = false;
  int option;
  int ret;
  int fd;

  memset(&req, 0, sizeof(struct ieee802154_disassoc_req_s));
  req.disassoc_reason = IEEE802154_DISASSOC_DEVICE_LEAVE;

  while ((option = getopt(argc, argv, ":hilr:")) != ERROR)
    {
      switch (option)
        {
          case 'h':
            fprintf(stderr, "Disassociates the endpoint\n"
                    "Usage: %s [-h|i|l] [-r <reason>]\n"
                    "    -h = this help menu\n"
                    "    -i = send indirect, from the coordinator\n"
                    "    -l = print the notifications received\n"
                    "    -r = reason, 1: the coordinator wishes the device\n"
                    "         to leave, 2: the device leaves (default)\n"
                    , argv[0]);

            /* Must manually reset optind if we are going to exit early */

            optind = -1;
            return;

          case 'i':
            req.tx_indirect = 1;
            break;

          case 'l':
            listen = true;
            break;

          case 'r':
            req.disassoc_reason = i8sak_str2luint8(optarg);
            if (req.disassoc_reason < 1 || req.disassoc_reason > 2)
              {
                fprintf(stderr, "ERROR: invalid reason\n");
                i8sak_cmd_error(i8sak);
              }
            break;

          case ':':
            fprintf(stderr, "ERROR: missing argument\n");

            /* Must manually reset optind if we are going to exit early */

            optind = -1;
            i8sak_cmd_error(i8sak); /* This exits for us */

          case '?':
            fprintf(stderr, "ERROR: unknown argument\n");

            /* Must manually reset optind if we are going to exit early */

            optind = -1;
            i8sak_cmd_error(i8sak); /* This exits for us */
        }
    }

  i8sak_requestdaemon(i8sak);

  if (listen)
    {
      /* Replace the receiver of a previous listen */

      if (i8sak_eventlistener_removereceiver(i8sak,
                                             disassocind_eventcb) == OK)
        {
          i8sak_releasedaemon(i8sak);
        }

      memset(&filter, 0, sizeof(struct i8sak_eventfilter_s));
      filter.indevents.disassoc = true;

      i8sak_eventlistener_addreceiver(i8sak, disassocind_eventcb, &filter,
                                      false);
      printf("i8sak: listening for disassociation notifications\n");
      return;
    }

  memset(&filter, 0, sizeof(struct i8sak_eventfilter_s));
  filter.confevents.disassoc = true;

  ret = i8sak_eventlistener_addreceiver(i8sak, disassoc_eventcb, &filter,
                                        true);
  if (ret < 0)
    {
      i8sak_releasedaemon(i8sak);
      return;
    }

  memcpy(&req.dev_addr, &i8sak->ep_addr, sizeof(struct ieee802154_addr_s));

  printf("i8sak: disassociating ");

  if (req.dev_addr.mode == IEEE802154_ADDRMODE_SHORT)
    {
      printf(PRINTF_FORMAT_SADDR(req.dev_addr.saddr));
    }
  else
    {
      printf(PRINTF_FORMAT_EADDR(req.dev_addr.eaddr));
    }

  if (i8sak->mode == I8SAK_MODE_CHAR)
    {
      fd = open(i8sak->ifname, O_RDWR);
      if (fd < 0)
        {
          fprintf(stderr, "ERROR: cannot open %s, errno=%d\n",
                  i8sak->ifname, errno);
          i8sak_cmd_abort(i8sak, disassoc_eventcb);
        }

      ret = ieee802154_disassoc_req(fd, &req);
      close(fd);
    }
#ifdef CONFIG_NET_6LOWPAN
  else if (i8sak->mode == I8SAK_MODE_NETIF)
    {
      fd = socket(PF_INET6, SOCK_DGRAM, 0);
      if (fd < 0)
        {
          fprintf(stderr, "ERROR: failed to open socket, errno=%d\n", errno);
          i8sak_cmd_abort(i8sak, disassoc_eventcb);
        }

      ret = sixlowpan_disassoc_req(fd, i8sak->ifname, &req);
      close(fd);
    }
#endif
  else
    {
      ret = -EINVAL;
    }

  /* No confirm follows a rejected request */

  if (ret < 0)
    {
      i8sak_eventlistener_removereceiver(i8sak, disassoc_eventcb);
      i8sak_releasedaemon(i8sak);
    }
}

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void disassoc_eventcb(FAR struct ieee802154_primitive_s *primitive,
                             FAR void *arg)
{
  FAR struct i8sak_s *i8sak = (FAR struct i8sak_s *)arg;

  if (primitive->u.disassocconf.status == IEEE802154_STATUS_SUCCESS)
    {
      printf("i8sak: DISASSOC.request succeeded\n");
    }
  else
    {
      printf("i8sak: DISASSOC.request failed: %s\n",
             g_ieee802154_status_string[primitive->u.disassocconf.status]);
    }

  i8sak_releasedaemon(i8sak);
}

static void disassocind_eventcb(FAR struct ieee802154_primitive_s *primitive,
                                FAR void *arg)
{
  FAR struct ieee802154_disassoc_ind_s *ind = &primitive->u.disassocind;

  printf("i8sak: disassociation notification, reason %u, from ",
         (unsigned int)ind->disassoc_reason);
  printf(PRINTF_FORMAT_EADDR(ind->dev_addr.eaddr));
}
