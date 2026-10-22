/****************************************************************************
 * apps/wireless/ieee802154/i8sak/i8sak_acceptassoc.c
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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <assert.h>
#include <errno.h>
#include <unistd.h>

#include <nuttx/fs/ioctl.h>

#include "i8sak.h"

#include <nuttx/wireless/ieee802154/ieee802154_mac.h>
#include "wireless/ieee802154.h"

/****************************************************************************
 * Private Function Prototypes
 ****************************************************************************/

static void acceptassoc_eventcb(FAR struct ieee802154_primitive_s *primitive,
                                FAR void *arg);
static void orphan_eventcb(FAR struct ieee802154_primitive_s *primitive,
                           FAR void *arg);
static void acceptassoc_adddevice(FAR struct i8sak_s *i8sak,
                                  FAR const uint8_t *eaddr,
                                  FAR const uint8_t *saddr);

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: i8sak_acceptassoc_cmd
 *
 * Description:
 *   Start accepting association requests.
 *
 ****************************************************************************/

void i8sak_acceptassoc_cmd(FAR struct i8sak_s *i8sak, int argc,
                           FAR char *argv[])
{
  struct i8sak_eventfilter_s filter;
  bool acceptall = true; /* Start off assuming we are going to allow all
                          * connections */
  int option;
  int optcnt;
  int fd;

  optcnt = 0;
  while ((option = getopt(argc, argv, ":he:")) != ERROR)
    {
      optcnt++;
      switch (option)
        {
          case 'h':
            fprintf(stderr, "Starts accepting association requests\n"
                    "Usage: %s [-h|e <extended address>]\n"
                    "    -h = this help menu\n"
                    "    -e = only accept requests from eaddr\n"
                    "Note: No option accepts all requests\n"
                    "Orphan notifications of the devices that "
                    "associated are answered\n"
                    , argv[0]);

            /* Must manually reset optind if we are going to exit early */

            optind = -1;
            return;

          case 'e': /* Accept only this extended address */
            i8sak_str2eaddr(optarg, &i8sak->ep_addr.eaddr[0]);
            acceptall = false;
            break;

          case ':':
            fprintf(stderr, "ERROR: missing argument\n");

            /* Must manually reset optind if we are going to exit early */

            optind = -1;
            i8sak_cmd_error(i8sak); /* This exits for us */

          case '?':
            fprintf(stderr, "ERROR: invalid argument\n");

            /* Must manually reset optind if we are going to exit early */

            optind = -1;
            i8sak_cmd_error(i8sak); /* This exits for us */
        }
    }

  if (i8sak->mode == I8SAK_MODE_CHAR)
    {
      fd = open(i8sak->ifname, O_RDWR);
      if (fd < 0)
        {
          fprintf(stderr, "ERROR: cannot open %s, errno=%d\n",
                  i8sak->ifname, errno);
          i8sak_cmd_error(i8sak);
        }

      ieee802154_setassocpermit(fd, true);
    }
#ifdef CONFIG_NET_6LOWPAN
  else if (i8sak->mode == I8SAK_MODE_NETIF)
    {
      fd = socket(PF_INET6, SOCK_DGRAM, 0);
      if (fd < 0)
        {
          fprintf(stderr, "ERROR: failed to open socket, errno=%d\n", errno);
          i8sak_cmd_error(i8sak);
        }

      sixlowpan_setassocpermit(fd, i8sak->ifname, true);
    }
#endif

  if (!optcnt)
    {
      i8sak->acceptall = acceptall;
      printf("i8sak: accepting all assoc requests\n");
    }

  i8sak_requestdaemon(i8sak);

  /* Replace the receiver of a previous acceptassoc */

  if (i8sak_eventlistener_removereceiver(i8sak, acceptassoc_eventcb) == OK)
    {
      i8sak_releasedaemon(i8sak);
    }

  /* Register new callback for receiving the association notifications */

  memset(&filter, 0, sizeof(struct i8sak_eventfilter_s));
  filter.indevents.assoc = true;

  i8sak_eventlistener_addreceiver(i8sak, acceptassoc_eventcb, &filter,
                                  !i8sak->acceptall);

  /* Answer the orphan notifications, with the daemon of acceptassoc */

  i8sak_eventlistener_removereceiver(i8sak, orphan_eventcb);

  memset(&filter, 0, sizeof(struct i8sak_eventfilter_s));
  filter.indevents.orphan = true;

  i8sak_eventlistener_addreceiver(i8sak, orphan_eventcb, &filter, false);
}

static void acceptassoc_eventcb(FAR struct ieee802154_primitive_s *primitive,
                                FAR void *arg)
{
  FAR struct i8sak_s *i8sak = (FAR struct i8sak_s *)arg;
  struct ieee802154_assoc_resp_s assocresp;

  printf("i8sak: a device is trying to associate\n");

  /* Send a ASSOC.resp primitive to the MAC. Copy the association
   * indication address into the association response primitive
   */

  IEEE802154_EADDRCOPY(assocresp.devaddr, primitive->u.assocind.devaddr);

  /* If the address matches our device, accept the association.
   * Otherwise, reject the association.
   */

  if (i8sak->acceptall ||
      IEEE802154_EADDRCMP(primitive->u.assocind.devaddr,
                          i8sak->ep_addr.eaddr))
    {
      /* Assign the short address */

      IEEE802154_SADDRCOPY(assocresp.assocsaddr, i8sak->next_saddr);

      /* Select a short address for the next association */

      i8sak->next_saddr[0]++;
      if (i8sak->next_saddr[0] == 0)
        {
          /* Handle the carry */

          i8sak->next_saddr[1]++;
          DEBUGASSERT(i8sak->next_saddr[1] != 0);
        }

      assocresp.status = IEEE802154_STATUS_SUCCESS;
      printf("i8sak: accepting association request\n");

      acceptassoc_adddevice(i8sak, assocresp.devaddr,
                            assocresp.assocsaddr);
    }
  else
    {
      assocresp.status = IEEE802154_STATUS_DENIED;
      printf("i8sak: rejecting association request\n");
    }

  if (i8sak->mode == I8SAK_MODE_CHAR)
    {
      ieee802154_assoc_resp(i8sak->fd, &assocresp);
    }
#ifdef CONFIG_NET_6LOWPAN
  else if (i8sak->mode == I8SAK_MODE_NETIF)
    {
      sixlowpan_assoc_resp(i8sak->fd, i8sak->ifname, &assocresp);
    }
#endif
}

static void acceptassoc_adddevice(FAR struct i8sak_s *i8sak,
                                  FAR const uint8_t *eaddr,
                                  FAR const uint8_t *saddr)
{
  FAR struct i8sak_device_s *dev = NULL;
  int i;

  for (i = 0; i < I8SAK_MAX_DEVICES; i++)
    {
      if (i8sak->devices[i].used &&
          IEEE802154_EADDRCMP(i8sak->devices[i].eaddr, eaddr))
        {
          dev = &i8sak->devices[i];
          break;
        }

      if (!i8sak->devices[i].used && dev == NULL)
        {
          dev = &i8sak->devices[i];
        }
    }

  if (dev == NULL)
    {
      printf("i8sak: device list full, orphan not answered\n");
      return;
    }

  dev->used = true;
  IEEE802154_EADDRCOPY(dev->eaddr, eaddr);
  IEEE802154_SADDRCOPY(dev->saddr, saddr);
}

static void orphan_eventcb(FAR struct ieee802154_primitive_s *primitive,
                           FAR void *arg)
{
  FAR struct i8sak_s *i8sak = (FAR struct i8sak_s *)arg;
  struct ieee802154_orphan_resp_s orphanresp;
  int i;

  printf("i8sak: orphan notification from ");
  printf(PRINTF_FORMAT_EADDR(primitive->u.orphanind.orphan_addr));

  memset(&orphanresp, 0, sizeof(struct ieee802154_orphan_resp_s));
  IEEE802154_EADDRCOPY(orphanresp.orphan_addr,
                       primitive->u.orphanind.orphan_addr);
  IEEE802154_SADDRCOPY(orphanresp.short_addr, IEEE802154_SADDR_UNSPEC);

  for (i = 0; i < I8SAK_MAX_DEVICES; i++)
    {
      if (i8sak->devices[i].used &&
          IEEE802154_EADDRCMP(i8sak->devices[i].eaddr,
                              orphanresp.orphan_addr))
        {
          IEEE802154_SADDRCOPY(orphanresp.short_addr,
                               i8sak->devices[i].saddr);
          orphanresp.assoc_member = true;
          break;
        }
    }

  if (orphanresp.assoc_member)
    {
      printf("i8sak: realigning orphan, short address "
             PRINTF_FORMAT_SADDR(orphanresp.short_addr));
    }
  else
    {
      printf("i8sak: orphan not associated\n");
    }

  if (i8sak->mode == I8SAK_MODE_CHAR)
    {
      ieee802154_orphan_resp(i8sak->fd, &orphanresp);
    }
#ifdef CONFIG_NET_6LOWPAN
  else if (i8sak->mode == I8SAK_MODE_NETIF)
    {
      sixlowpan_orphan_resp(i8sak->fd, i8sak->ifname, &orphanresp);
    }
#endif
}
