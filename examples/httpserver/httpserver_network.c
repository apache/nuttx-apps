/****************************************************************************
 * apps/examples/httpserver/httpserver_network.c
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

#include <arpa/inet.h>
#include <net/ethernet.h>
#include <netinet/in.h>
#include <sys/param.h>

#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <nuttx/net/dns.h>

#ifdef CONFIG_NETDEV_WIRELESS_IOCTL
#  include <nuttx/wireless/wireless.h>
#endif

#include "netutils/netlib.h"
#ifdef CONFIG_EXAMPLES_HTTPSERVER_WIFI_SCAN
#  include "wireless/wapi.h"
#endif

#include "httpserver.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define IFNAME        CONFIG_EXAMPLES_HTTPSERVER_IFNAME

/* The longest text of a network from a scan */

#define AP_LEN        (48 + 2 * WAPI_ESSID_MAX_SIZE)

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct network_field_s
{
  FAR const char *name;
  CODE int (*get)(FAR const char *ifname, FAR struct in_addr *addr);
};

#ifdef CONFIG_EXAMPLES_HTTPSERVER_WIFI_SCAN
struct scan_s
{
  struct wapi_list_s list;
  FAR struct wapi_scan_info_s *next;
};
#endif

/****************************************************************************
 * Private Data
 ****************************************************************************/

static const struct network_field_s g_fields[] =
{
  { "ip",      netlib_get_ipv4addr    },
  { "netmask", netlib_get_ipv4netmask },
  { "gateway", netlib_get_dripv4addr  }
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: network_dns
 *
 * Description:
 *   Get the first name server, from dns_foreach_nameserver().
 *
 ****************************************************************************/

#ifdef CONFIG_NETDB_DNSCLIENT
static int network_dns(FAR void *arg, FAR struct sockaddr *addr,
                       socklen_t addrlen)
{
  FAR struct in_addr *dns = arg;

  if (addr->sa_family == AF_INET)
    {
      *dns = ((FAR struct sockaddr_in *)addr)->sin_addr;
      return 1;
    }

  return 0;
}
#endif

/****************************************************************************
 * Name: network_address
 *
 * Description:
 *   Write a field with an address, or nothing if there is none.
 *
 ****************************************************************************/

static size_t network_address(FAR char *buffer, FAR const char *name,
                              FAR const struct in_addr *addr)
{
  char text[INET_ADDRSTRLEN];

  if (addr->s_addr == INADDR_ANY)
    {
      return 0;
    }

  return sprintf(buffer, ",\"%s\":\"%s\"", name,
                 inet_ntop(AF_INET, addr, text, sizeof(text)));
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: network_handler
 *
 * Description:
 *   Send the state of the network interface.  What it does not have, such
 *   as the name of a Wi-Fi network in an Ethernet interface, is not sent.
 *
 ****************************************************************************/

int network_handler(FAR struct http_request_s *req, enum http_event_e event,
                    FAR struct http_response_s *resp)
{
  FAR char *buffer = resp->buffer;
  struct in_addr addr;
#ifdef CONFIG_NET_ETHERNET
  uint8_t mac[ETHER_ADDR_LEN];
#endif
#ifdef CONFIG_NETDEV_WIRELESS_IOCTL
  char essid[IW_ESSID_MAX_SIZE + 1];
#endif
  size_t len;
  size_t i;

  if (event != HTTP_EVENT_FINAL)
    {
      return 0;
    }

  /* All the fields take less than this.  A long query leaves less. */

  if (resp->buflen < 300)
    {
      return 414;
    }

  len = sprintf(buffer, "{\"interface\":\"%s\"", IFNAME);

#ifdef CONFIG_NETDEV_WIRELESS_IOCTL
  /* The driver does not write the NUL */

  memset(essid, 0, sizeof(essid));
  if (netlib_getessid(IFNAME, essid, sizeof(essid)) >= 0 &&
      essid[0] != '\0')
    {
      len += sprintf(&buffer[len], ",\"ssid\":");
      len += json_string(&buffer[len], essid);
    }
#endif

  for (i = 0; i < nitems(g_fields); i++)
    {
      addr.s_addr = INADDR_ANY;
      if (g_fields[i].get(IFNAME, &addr) >= 0)
        {
          len += network_address(&buffer[len], g_fields[i].name, &addr);
        }
    }

#ifdef CONFIG_NETDB_DNSCLIENT
  addr.s_addr = INADDR_ANY;
  dns_foreach_nameserver(network_dns, &addr);
  len += network_address(&buffer[len], "dns", &addr);
#endif

#ifdef CONFIG_NET_ETHERNET
  if (netlib_getmacaddr(IFNAME, mac) >= 0)
    {
      len += sprintf(&buffer[len],
                     ",\"mac\":\"%02x:%02x:%02x:%02x:%02x:%02x\"",
                     mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    }
#endif

  buffer[len++] = '}';
  resp->type    = "application/json";
  resp->body    = buffer;
  resp->len     = len;
  return 0;
}

/****************************************************************************
 * Name: scan_handler
 *
 * Description:
 *   PUT starts a scan of the Wi-Fi networks, and GET sends the result, or
 *   the status 202 while the scan is running.  With some drivers the PUT
 *   takes the whole time of the scan, and the other clients wait.
 *
 ****************************************************************************/

#ifdef CONFIG_EXAMPLES_HTTPSERVER_WIFI_SCAN
int scan_handler(FAR struct http_request_s *req, enum http_event_e event,
                 FAR struct http_response_s *resp)
{
  FAR struct scan_s *scan = req->priv;
  FAR struct wapi_scan_info_s *ap;
  FAR char *buffer = resp->buffer;
  size_t len = 0;
  int ret;
  int sd;

  if (event == HTTP_EVENT_COMPLETE || event == HTTP_EVENT_ABORTED)
    {
      if (scan != NULL)
        {
          wapi_scan_coll_free(&scan->list);
          free(scan);
        }

      return 0;
    }

  if (event != HTTP_EVENT_FINAL)
    {
      return 0;
    }

  if (scan == NULL)
    {
      if (resp->buflen < AP_LEN)
        {
          return 414;
        }

      sd = wapi_make_socket();
      if (sd < 0)
        {
          return 503;
        }

      if (req->method == HTTP_PUT)
        {
          ret = wapi_scan_init(sd, IFNAME, NULL);
          close(sd);
          resp->status = 202;
          return ret < 0 ? 503 : 0;
        }

      ret = wapi_scan_stat(sd, IFNAME);
      if (ret != 0)
        {
          close(sd);
          resp->status = 202;
          return ret < 0 ? 503 : 0;
        }

      scan = calloc(1, sizeof(*scan));
      if (scan == NULL)
        {
          close(sd);
          return 503;
        }

      req->priv = scan;
      ret = wapi_scan_coll(sd, IFNAME, &scan->list);
      close(sd);
      if (ret < 0)
        {
          return 503;
        }

      scan->next    = scan->list.head.scan;
      buffer[len++] = '[';
    }

  while ((ap = scan->next) != NULL && resp->buflen - len >= AP_LEN)
    {
      len += sprintf(&buffer[len], "{\"ssid\":");
      len += json_string(&buffer[len], ap->has_essid ? ap->essid : "");
      len += sprintf(&buffer[len], ",\"rssi\":%d,\"secure\":%s}%s",
                     ap->has_rssi ? ap->rssi : 0,
                     ap->has_encode &&
                     (ap->encode & IW_ENCODE_DISABLED) == 0 ?
                     "true" : "false", ap->next != NULL ? "," : "");
      scan->next = ap->next;
    }

  resp->more = ap != NULL;
  if (ap == NULL)
    {
      buffer[len++] = ']';
    }

  resp->type = "application/json";
  resp->body = buffer;
  resp->len  = len;
  return 0;
}
#endif
