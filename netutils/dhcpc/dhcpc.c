/****************************************************************************
 * apps/netutils/dhcpc/dhcpc.c
 *
 * SPDX-License-Identifier: BSD-3-Clause
 * SPDX-FileCopyrightText: 2007, 2009, 2011-2012 Gregory Nutt.
 * SPDX-FileCopyrightText: 2005, Swedish Institute of Computer Science
 * SPDX-FileContributor: Gregory Nutt <gnutt@nuttx.org>
 * SPDX-FileContributor: Adam Dunkels <adam@dunkels.com>
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 * 3. Neither the name of the Institute nor the names of its contributors
 *    may be used to endorse or promote products derived from this software
 *    without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE INSTITUTE AND CONTRIBUTORS ``AS IS'' AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE INSTITUTE OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
 * OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
 * OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
 * SUCH DAMAGE.
 *
 ****************************************************************************/

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <sys/types.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>

#include <inttypes.h>
#include <stdlib.h>
#include <stdint.h>
#include <signal.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <nuttx/debug.h>
#include <pthread.h>

#include <arpa/inet.h>
#include <netinet/udp.h>
#include <nuttx/net/ip.h>
#include <nuttx/trace.h>

#ifdef CONFIG_NETUTILS_WAPI
#include "wireless/wapi.h"
#endif

#include "netutils/dhcpc.h"
#include "netutils/netlib.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

/* Configuration */

/* DHCP Definitions */

#define STATE_INITIAL           0
#define STATE_HAVE_OFFER        1
#define STATE_HAVE_LEASE        2

#define DHCP_REQUEST            1
#define DHCP_REPLY              2
#define DHCP_HTYPE_ETHERNET     1
#define DHCP_HLEN_ETHERNET      6
#define DHCP_MSG_LEN            236

#define DHCPC_SERVER_PORT       67
#define DHCPC_CLIENT_PORT       68

#define DHCPDISCOVER            1
#define DHCPOFFER               2
#define DHCPREQUEST             3
#define DHCPDECLINE             4
#define DHCPACK                 5
#define DHCPNAK                 6
#define DHCPRELEASE             7

#define DHCP_OPTION_SUBNET_MASK 1
#define DHCP_OPTION_ROUTER      3
#define DHCP_OPTION_DNS_SERVER  6
#define DHCP_OPTION_HOST_NAME   12
#define DHCP_OPTION_NTP_SERVER  42
#define DHCP_OPTION_REQ_IPADDR  50
#define DHCP_OPTION_LEASE_TIME  51
#define DHCP_OPTION_MSG_TYPE    53
#define DHCP_OPTION_SERVER_ID   54
#define DHCP_OPTION_REQ_LIST    55
#define DHCP_OPTION_T1_TIME     58
#define DHCP_OPTION_T2_TIME     59
#define DHCP_OPTION_CLIENT_ID   61
#define DHCP_OPTION_END         255

#define BUFFER_SIZE             256

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct dhcp_msg
{
  uint8_t  op;
  uint8_t  htype;
  uint8_t  hlen;
  uint8_t  hops;
  uint8_t  xid[4];
  uint16_t secs;
  uint16_t flags;
  uint8_t  ciaddr[4];
  uint8_t  yiaddr[4];
  uint8_t  siaddr[4];
  uint8_t  giaddr[4];
  uint8_t  chaddr[16];
#ifndef CONFIG_NET_DHCP_LIGHT
  uint8_t  sname[64];
  uint8_t  file[128];
#endif
  uint8_t  options[312];
};

struct dhcpc_state_s
{
  FAR const char    *interface;
  int                sockfd;
  uint8_t            xid[4];
  struct in_addr     ipaddr;
  struct in_addr     serverid;
  struct dhcp_msg    packet;
  bool               cancel;
  pthread_t          thread;              /* Thread ID of the DHCPC thread */
  dhcpc_callback_t   callback;            /* Thread callback of the DHCPC thread */
  int                maclen;
  uint8_t            macaddr[1];
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

static const uint8_t magic_cookie[4] =
{
  99, 130, 83, 99
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
<<<<<<< HEAD
 * Name: dhcpc_since
 *
 * Description:
 *   The monotonic time in milliseconds since t0.  clock() is the processor
 *   time of the process, which does not advance while the client waits for
 *   the server.
 *
 ****************************************************************************/

static long dhcpc_since(FAR const struct timespec *t0)
{
  struct timespec now;

  clock_gettime(CLOCK_MONOTONIC, &now);
  return (now.tv_sec - t0->tv_sec) * MSEC_PER_SEC +
         (now.tv_nsec - t0->tv_nsec) / NSEC_PER_MSEC;
}

#ifdef CONFIG_ENABLE_ALL_SIGNALS
/****************************************************************************
 * Name: dhcpc_wakeup
 *
 * Description:
 *   An empty handler for SIGQUIT.  dhcpc_cancel() sends SIGQUIT to break
 *   dhcpc_run() out of recv(); an ignored signal need not interrupt recv().
 *
 ****************************************************************************/

static void dhcpc_wakeup(int signo)
{
}
=======
 * Name: dhcpc_report_fail
 *
 * Description:
 *   Report DHCP failure via net_trace_diag with interface info.
 *
 ****************************************************************************/

#ifdef CONFIG_TRACE_NET
static void dhcpc_report_fail(FAR const char *ifname, int errcode)
{
  int rssi = 0;
  int channel = 0;
  uint8_t ifflags = 0;
  FAR const char *type = "other";
  char mac[18] = "00:00:00:00:00:00";
  uint8_t macaddr[6];
#ifdef CONFIG_NETUTILS_WAPI
  double freq;
  enum wapi_freq_flag_e freq_flag;
  int sock;
#endif

  /* Get interface flags */

  netlib_getifstatus(ifname, &ifflags);

  /* Get MAC address */

  if (netlib_getmacaddr(ifname, macaddr) >= 0)
    {
      snprintf(mac, sizeof(mac), "%02x:%02x:%02x:%02x:%02x:%02x",
               macaddr[0], macaddr[1], macaddr[2],
               macaddr[3], macaddr[4], macaddr[5]);
      type = "eth";
    }

#ifdef CONFIG_NETUTILS_WAPI
  sock = wapi_make_socket();
  if (sock >= 0)
    {
      /* Get RSSI */

      if (wapi_get_sensitivity(sock, ifname, &rssi) >= 0)
        {
          type = "wifi";
        }

      /* Get Channel */

      if (wapi_get_freq(sock, ifname, &freq, &freq_flag) >= 0)
        {
          wapi_freq2chan(sock, ifname, freq, &channel);
        }

      close(sock);
    }
#endif

  net_trace_diag(LOG_ERR, DIAG_NET_DHCP_FAIL,
                 "ErrorCode:%d,InterfaceInfo:%s/%s/%s/%02x/%d/%d",
                 errcode, ifname, type, mac, ifflags, rssi, channel);
}
#else
#  define dhcpc_report_fail(ifname, errcode)
>>>>>>> 13defbc3e3 (netutils/dhcpc: add DFX instrumentation for DHCP failures)
#endif

/****************************************************************************
 * Name: dhcpc_add<option>
 ****************************************************************************/

static FAR uint8_t *dhcpc_addhostname(FAR const char *hostname,
                                      FAR uint8_t *optptr)
{
  int len = strlen(hostname);

  *optptr++ = DHCP_OPTION_HOST_NAME;
  *optptr++ = len;
  memcpy(optptr, hostname, len);
  return optptr + len;
}

static FAR uint8_t *dhcpc_addmsgtype(FAR uint8_t *optptr, uint8_t type)
{
  *optptr++ = DHCP_OPTION_MSG_TYPE;
  *optptr++ = 1;
  *optptr++ = type;
  return optptr;
}

static FAR uint8_t *dhcpc_addserverid(FAR struct in_addr *serverid,
                                      FAR uint8_t *optptr)
{
  *optptr++ = DHCP_OPTION_SERVER_ID;
  *optptr++ = 4;
  memcpy(optptr, &serverid->s_addr, 4);
  return optptr + 4;
}

static FAR uint8_t *dhcpc_addreqipaddr(FAR struct in_addr *ipaddr,
                                       FAR uint8_t *optptr)
{
  *optptr++ = DHCP_OPTION_REQ_IPADDR;
  *optptr++ = 4;
  memcpy(optptr, &ipaddr->s_addr, 4);
  return optptr + 4;
}

static FAR uint8_t *dhcpc_addclientid(FAR uint8_t *clientid,
                                      FAR uint8_t len,
                                      FAR uint8_t *optptr)
{
  *optptr++ = DHCP_OPTION_CLIENT_ID;
  *optptr++ = 1 + len;
  *optptr++ = 0x1;
  memcpy(optptr, clientid, len);
  return optptr + len;
}

static FAR uint8_t *dhcpc_addreqoptions(FAR uint8_t *optptr)
{
  *optptr++ = DHCP_OPTION_REQ_LIST;
  *optptr++ = 4;
  *optptr++ = DHCP_OPTION_SUBNET_MASK;
  *optptr++ = DHCP_OPTION_ROUTER;
  *optptr++ = DHCP_OPTION_DNS_SERVER;
  *optptr++ = DHCP_OPTION_NTP_SERVER;
  return optptr;
}

static FAR uint8_t *dhcpc_addend(FAR uint8_t *optptr)
{
  *optptr++ = DHCP_OPTION_END;
  return optptr;
}

/****************************************************************************
 * Name: dhcpc_sendmsg
 ****************************************************************************/

static int dhcpc_sendmsg(FAR struct dhcpc_state_s *pdhcpc,
                         FAR struct dhcpc_state *presult, int msgtype)
{
  char hostname[HOST_NAME_MAX + 1];
  struct sockaddr_in addr;
  FAR uint8_t *pend;
  in_addr_t serverid = INADDR_BROADCAST;
  int len;

  /* Create the common message header settings */

  memset(&pdhcpc->packet, 0, sizeof(struct dhcp_msg));
  pdhcpc->packet.op    = DHCP_REQUEST;
  pdhcpc->packet.htype = DHCP_HTYPE_ETHERNET;
  pdhcpc->packet.hlen  = pdhcpc->maclen;
  memcpy(pdhcpc->packet.xid, pdhcpc->xid, 4);
  memcpy(pdhcpc->packet.chaddr, pdhcpc->macaddr, pdhcpc->maclen);
  memset(&pdhcpc->packet.chaddr[pdhcpc->maclen], 0, 16 - pdhcpc->maclen);
  memcpy(pdhcpc->packet.options, magic_cookie, sizeof(magic_cookie));

  /* Add the common header options */

  pend = &pdhcpc->packet.options[4];
  pend = dhcpc_addmsgtype(pend, msgtype);

  /* Get the current host name */

  if (gethostname(hostname, sizeof(hostname)) || (0 == strlen(hostname)))
    {
      strlcpy(hostname, CONFIG_NETUTILS_DHCPC_HOST_NAME, sizeof(hostname));
    }

  /* Handle the message specific settings */

  switch (msgtype)
    {
      /* Broadcast DISCOVER message to all servers */

      case DHCPDISCOVER:
        /* Socket binded to INADDR_ANY is not intended to receive unicast
         * traffic before being fully configured, at least dhclient
         * configured with socket-only won't do so on Linux and BSDs.
         * We can sometimes receive unicast traffic before being fully
         * configured, it's good, but not always, so we need to set the
         * broadcast flag under some situations.
         */

        /* Broadcast bit. */

        pdhcpc->packet.flags = HTONS(CONFIG_NETUTILS_DHCPC_BOOTP_FLAGS);

        pend     = dhcpc_addhostname(hostname, pend);
        pend     = dhcpc_addreqoptions(pend);
        pend     = dhcpc_addclientid(pdhcpc->macaddr, pdhcpc->maclen, pend);
        break;

      /* Send REQUEST message to the server that sent the *first* OFFER */

      case DHCPREQUEST:

        /* Broadcast bit. */

        pdhcpc->packet.flags = HTONS(CONFIG_NETUTILS_DHCPC_BOOTP_FLAGS);

        pend     = dhcpc_addhostname(hostname, pend);
        pend     = dhcpc_addserverid(&pdhcpc->serverid, pend);
        pend     = dhcpc_addreqipaddr(&pdhcpc->ipaddr, pend);

        /* RFC 2131, section 3.5: the parameter request list sent in the
         * DISCOVER must also be in the REQUEST.
         */

        pend     = dhcpc_addreqoptions(pend);
        pend     = dhcpc_addclientid(pdhcpc->macaddr, pdhcpc->maclen, pend);
        break;

      /* Send DECLINE message to the server that sent the *last* OFFER */

      case DHCPDECLINE:
        memcpy(pdhcpc->packet.ciaddr, &presult->ipaddr.s_addr, 4);
        pend     = dhcpc_addserverid(&presult->serverid, pend);
        serverid = presult->serverid.s_addr;
        break;

      /* Send RELEASE message to the server to relinquish the lease */

      case DHCPRELEASE:

        memcpy(pdhcpc->packet.ciaddr, &presult->ipaddr.s_addr, 4);
        pend     = dhcpc_addserverid(&presult->serverid, pend);
        pend     = dhcpc_addclientid(pdhcpc->macaddr, pdhcpc->maclen, pend);
        serverid = presult->serverid.s_addr;
        break;

      default:
        errno = EINVAL;
        return ERROR;
    }

  pend = dhcpc_addend(pend);
  len  = pend - (uint8_t *)&pdhcpc->packet;

  /* Send the request */

  addr.sin_family      = AF_INET;
  addr.sin_port        = HTONS(DHCPC_SERVER_PORT);
  addr.sin_addr.s_addr = serverid;

  return sendto(pdhcpc->sockfd, &pdhcpc->packet, len, 0,
                (struct sockaddr *)&addr, sizeof(struct sockaddr_in));
}

/****************************************************************************
 * Name: dhcpc_parseoptions
 ****************************************************************************/

static uint8_t dhcpc_parseoptions(FAR struct dhcpc_state *presult,
                                  FAR uint8_t *optptr, int len)
{
  FAR uint8_t *end = optptr + len;
  uint8_t type = 0;
  uint16_t tmp[2];

  while (optptr < end)
    {
      switch (*optptr)
        {
          case DHCP_OPTION_SUBNET_MASK:

            /* Get subnet mask in network order */

            if (optptr + 6 <= end)
              {
                memcpy(&presult->netmask.s_addr, optptr + 2, 4);
              }
            else
              {
                nerr("Packet too short (netmask missing)\n");
              }
            break;

          case DHCP_OPTION_ROUTER:

            /* Get the default router address in network order */

            if (optptr + 6 <= end)
              {
                memcpy(&presult->default_router.s_addr, optptr + 2, 4);
              }
            else
              {
                nerr("Packet too short (router address missing)\n");
              }
            break;

          case DHCP_OPTION_DNS_SERVER:

            /* Get the DNS server addresses in network order.
             * DHCP option 6 can contain multiple DNS server addresses,
             * each 4 bytes long.
             */

            if (optptr + 2 <= end)
              {
                uint8_t optlen = *(optptr + 1);
                uint8_t num_dns = optlen / 4;
                uint8_t i;

                /* Limit to configured maximum */

                if (num_dns > CONFIG_NETDB_DNSSERVER_NAMESERVERS)
                  {
                    num_dns = CONFIG_NETDB_DNSSERVER_NAMESERVERS;
                  }

                presult->num_dnsaddr = 0;
                for (i = 0; i < num_dns && (optptr + 2 + i * 4 + 4) <= end;
                     i++)
                  {
                    memcpy(&presult->dnsaddr[i].s_addr, optptr + 2 + i * 4,
                           4);
                    presult->num_dnsaddr++;
                  }
              }
            else
              {
                nerr("Packet too short (DNS address missing)\n");
              }
            break;

          case DHCP_OPTION_NTP_SERVER:

            /* Get the NTP server addresses in network order.
             * DHCP option 42 can contain multiple IPv4 addresses,
             * each 4 bytes long.
             */

            if (optptr + 2 <= end)
              {
                uint8_t optlen = *(optptr + 1);
                uint8_t num_ntp = optlen / 4;
                uint8_t i;

                if (num_ntp > CONFIG_NETUTILS_DHCPC_NTP_SERVERS)
                  {
                    num_ntp = CONFIG_NETUTILS_DHCPC_NTP_SERVERS;
                  }

                presult->num_ntpaddr = 0;
                for (i = 0; i < num_ntp && (optptr + 2 + i * 4 + 4) <= end;
                     i++)
                  {
                    memcpy(&presult->ntpaddr[i].s_addr, optptr + 2 + i * 4,
                           4);
                    presult->num_ntpaddr++;
                  }
              }
            else
              {
                nerr("Packet too short (NTP address missing)\n");
              }
            break;

          case DHCP_OPTION_MSG_TYPE:

            /* Get message type */

            if (optptr + 3 <= end)
              {
                type = *(optptr + 2);
              }
            else
              {
                nerr("Packet too short (type missing)\n");
              }
            break;

          case DHCP_OPTION_SERVER_ID:

            /* Get server address in network order */

            if (optptr + 6 <= end)
              {
                memcpy(&presult->serverid.s_addr, optptr + 2, 4);
              }
            else
              {
                nerr("Packet too short (server address missing)\n");
              }
            break;

          case DHCP_OPTION_LEASE_TIME:

            /* Get lease time (in seconds) in host order */

            if (optptr + 6 <= end)
              {
                memcpy(tmp, optptr + 2, 4);
                presult->lease_time = ((uint32_t)ntohs(tmp[0])) << 16 |
                                       (uint32_t)ntohs(tmp[1]);
              }
            else
              {
                nerr("Packet too short (lease time missing)\n");
              }
            break;

          case DHCP_OPTION_T1_TIME:

            /* Get renewal (T1) time (in seconds) in host order */

            if (optptr + 6 <= end)
              {
                memcpy(tmp, optptr + 2, 4);
                presult->renewal_time = ((uint32_t)ntohs(tmp[0])) << 16 |
                                         (uint32_t)ntohs(tmp[1]);
              }
            else
              {
                nerr("Packet too short (renewal time missing)\n");
              }
            break;

          case DHCP_OPTION_T2_TIME:

            /* Get rebinding (T2) time (in seconds) in host order */

            if (optptr + 6 <= end)
              {
                memcpy(tmp, optptr + 2, 4);
                presult->rebinding_time = ((uint32_t)ntohs(tmp[0])) << 16 |
                                           (uint32_t)ntohs(tmp[1]);
              }
            else
              {
                nerr("Packet too short (rebinding time missing)\n");
              }
            break;

          case DHCP_OPTION_END:
            return type;
        }

      if (optptr + 1 >= end)
        {
          break;
        }

      optptr += optptr[1] + 2;
    }

  return type;
}

/****************************************************************************
 * Name: dhcpc_parsemsg
 ****************************************************************************/

static uint8_t dhcpc_parsemsg(FAR struct dhcpc_state_s *pdhcpc, int buflen,
                              FAR struct dhcpc_state *presult)
{
  if (buflen >= 44 && pdhcpc->packet.op == DHCP_REPLY &&
      memcmp(pdhcpc->packet.xid, pdhcpc->xid, 4) == 0 &&
      memcmp(pdhcpc->packet.chaddr,
             pdhcpc->macaddr, pdhcpc->maclen) == 0)
    {
      memcpy(&presult->ipaddr.s_addr, pdhcpc->packet.yiaddr, 4);
      return dhcpc_parseoptions(presult, &pdhcpc->packet.options[4],
                                buflen -
                                (offsetof(struct dhcp_msg, options) + 4));
    }

  return 0;
}

/****************************************************************************
 * Name: dhcpc_run
 ****************************************************************************/

static void *dhcpc_run(void *args)
{
  FAR struct dhcpc_state_s *pdhcpc = args;
  struct dhcpc_state result;
  int ret;

#ifndef CONFIG_ENABLE_ALL_SIGNALS
  pthread_setcancelstate(PTHREAD_CANCEL_ENABLE, NULL);
  pthread_setcanceltype(PTHREAD_CANCEL_DEFERRED, NULL);
#endif

  while (1)
    {
#ifndef CONFIG_ENABLE_ALL_SIGNALS
      pthread_testcancel();
#endif
      ret = dhcpc_request(pdhcpc, &result);
      if (ret == OK)
        {
          pdhcpc->callback(&result);
        }
      else
        {
          pdhcpc->callback(NULL);
          memset(&result, 0, sizeof(result));
          nerr("dhcpc_request error\n");
        }

      if (pdhcpc->cancel)
        {
          return NULL;
        }

      result.lease_time /= 2;
      while (result.lease_time)
        {
          result.lease_time = sleep(result.lease_time);
          if (pdhcpc->cancel)
            {
              return NULL;
            }
        }
    }

  return NULL;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: dhcpc_open
 ****************************************************************************/

FAR void *dhcpc_open(FAR const char *interface, FAR const void *macaddr,
                     int maclen)
{
  FAR struct dhcpc_state_s *pdhcpc;
  struct sockaddr_in addr;
  struct timeval tv;
  int ret;

  ninfo("MAC: %02x:%02x:%02x:%02x:%02x:%02x\n",
        ((uint8_t *)macaddr)[0], ((uint8_t *)macaddr)[1],
        ((uint8_t *)macaddr)[2], ((uint8_t *)macaddr)[3],
        ((uint8_t *)macaddr)[4], ((uint8_t *)macaddr)[5]);

  /* Allocate an internal DHCP structure */

  pdhcpc = malloc(sizeof(struct dhcpc_state_s) + maclen - 1);
  if (pdhcpc)
    {
      /* Initialize the allocated structure */

      memset(pdhcpc, 0, sizeof(struct dhcpc_state_s));

      /* RFC2131: A DHCP client MUST choose 'xid's in such a
       * way as to minimize the chance of using an 'xid' identical to one
       * used by another client.
       */

      arc4random_buf(pdhcpc->xid, 4);

      pdhcpc->interface = interface;
      pdhcpc->maclen    = maclen;
      memcpy(pdhcpc->macaddr, macaddr, pdhcpc->maclen);

      /* Create a UDP socket */

      pdhcpc->sockfd = socket(PF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
      if (pdhcpc->sockfd < 0)
        {
          ninfo("socket handle %d\n", pdhcpc->sockfd);
          free(pdhcpc);
          return NULL;
        }

      /* Bind the socket */

      addr.sin_family      = AF_INET;
      addr.sin_port        = HTONS(DHCPC_CLIENT_PORT);
      addr.sin_addr.s_addr = INADDR_ANY;

      ret = bind(pdhcpc->sockfd, (struct sockaddr *)&addr,
                 sizeof(struct sockaddr_in));
      if (ret < 0)
        {
          ninfo("bind status %d\n", ret);
          close(pdhcpc->sockfd);
          free(pdhcpc);
          return NULL;
        }

      /* Configure for read timeouts */

      tv.tv_sec  = CONFIG_NETUTILS_DHCPC_RECV_TIMEOUT_MS / 1000;
      tv.tv_usec = (CONFIG_NETUTILS_DHCPC_RECV_TIMEOUT_MS % 1000) * 1000;

      ret = setsockopt(pdhcpc->sockfd, SOL_SOCKET, SO_RCVTIMEO, &tv,
                       sizeof(struct timeval));
      if (ret < 0)
        {
          ninfo("setsockopt(RCVTIMEO) status %d\n", ret);
          close(pdhcpc->sockfd);
          free(pdhcpc);
          return NULL;
        }

#ifdef CONFIG_NET_BINDTODEVICE
      /* Bind socket to interface, because UDP packets have to be sent to the
       * broadcast address at a moment when it is not possible to decide the
       * target network device using the local or remote address (which is,
       * by definition and purpose of DHCP, undefined yet).
       */

      ret = setsockopt(pdhcpc->sockfd, SOL_SOCKET, SO_BINDTODEVICE,
                       pdhcpc->interface, strlen(pdhcpc->interface));
      if (ret < 0)
        {
          ninfo("setsockopt(BINDTODEVICE) status %d\n", ret);
          close(pdhcpc->sockfd);
          free(pdhcpc);
          return NULL;
        }
#endif
    }

  return (FAR void *)pdhcpc;
}

/****************************************************************************
 * Name: dhcpc_close
 ****************************************************************************/

void dhcpc_close(FAR void *handle)
{
  struct dhcpc_state_s *pdhcpc = handle;

  if (pdhcpc)
    {
      if (pdhcpc->thread)
        {
          dhcpc_cancel(pdhcpc);
        }

      if (pdhcpc->sockfd)
        {
          close(pdhcpc->sockfd);
        }

      free(pdhcpc);
    }
}

/****************************************************************************
 * Name: dhcpc_cancel
 ****************************************************************************/

void dhcpc_cancel(FAR void *handle)
{
  struct dhcpc_state_s *pdhcpc = handle;
#ifdef CONFIG_ENABLE_ALL_SIGNALS
  sighandler_t old;
#endif
  int ret;

  if (pdhcpc)
    {
      pdhcpc->cancel = true;

      if (pdhcpc->thread)
        {
#ifdef CONFIG_ENABLE_ALL_SIGNALS
          old = signal(SIGQUIT, dhcpc_wakeup);

          /* Signal the dhcpc_run */

          ret = pthread_kill(pdhcpc->thread, SIGQUIT);
          if (ret != 0)
            {
              nerr("ERROR: pthread_kill DHCPC thread\n");
            }
#else
          pthread_cancel(pdhcpc->thread);
#endif

          /* Wait for the end of dhcpc_run */

          ret = pthread_join(pdhcpc->thread, NULL);
          if (ret != 0)
            {
              nerr("ERROR: pthread_join DHCPC thread\n");
            }

          pdhcpc->thread = 0;
#ifdef CONFIG_ENABLE_ALL_SIGNALS
          signal(SIGQUIT, old);
#endif
        }
    }
}

/****************************************************************************
 * Name: dhcpc_request
 ****************************************************************************/

int dhcpc_request(FAR void *handle, FAR struct dhcpc_state *presult)
{
  FAR struct dhcpc_state_s *pdhcpc = handle;
  struct in_addr oldaddr;
  ssize_t result;
  uint8_t msgtype;
  int     retries;
  int     state;
  struct timespec start;

  memset(presult, 0, sizeof(*presult));

  /* RFC2131: For example, a client may choose a different,
   * random initial 'xid' each time the client is rebooted, and
   * subsequently use sequential 'xid's until the next reboot.
   */

  pdhcpc->xid[3]++;

  /* Save the currently assigned IP address. It should be INADDR_ANY
   * if this is the initial request, or a valid IP if this is a renewal.
   */

  oldaddr.s_addr = 0;
  netlib_get_ipv4addr(pdhcpc->interface, &oldaddr);

  /* Loop sending the DISCOVER up to CONFIG_NETUTILS_DHCPC_RETRIES
   * times
   */

  retries = 0;

  /* Loop sending DISCOVER until we receive an OFFER from a DHCP
   * server.  We will lock on to the first OFFER and decline any
   * subsequent offers (which will happen if there are more than one
   * DHCP servers on the network.
   */

  state = STATE_INITIAL;
  do
    {
      if (pdhcpc->cancel)
        {
          errno = EINTR;
          return ERROR;
        }

      /* Send the DISCOVER command */

      ninfo("Broadcast DISCOVER\n");
      if (dhcpc_sendmsg(pdhcpc, presult, DHCPDISCOVER) < 0)
        {
          dhcpc_report_fail(pdhcpc->interface,
                            DIAG_NET_DHCP_ERR_DISCOVER_SEND);
          return ERROR;
        }

      retries++;

      /* Get the DHCPOFFER response */

      clock_gettime(CLOCK_MONOTONIC, &start);
      do
        {
          result = recv(pdhcpc->sockfd, &pdhcpc->packet,
                        sizeof(struct dhcp_msg), 0);
          if (result >= 0)
            {
              msgtype = dhcpc_parsemsg(pdhcpc, result, presult);
              if (msgtype == DHCPOFFER)
                {
                  /* Save the servid from the presult so that it is not
                   * clobbered by a new OFFER.
                   */

                  ninfo("Received OFFER from %08" PRIx32 "\n",
                        (uint32_t)ntohl(presult->serverid.s_addr));
                  pdhcpc->ipaddr.s_addr   = presult->ipaddr.s_addr;
                  pdhcpc->serverid.s_addr = presult->serverid.s_addr;
                  state = STATE_HAVE_OFFER;
                }
            }

          /* An error has occurred.  If this was a timeout error (meaning
           * that nothing was received on this socket for a long period
           * of time). Then loop and send the DISCOVER command again.
           */

          else if (errno != EAGAIN && errno != EINTR)
            {
              /* An error other than a timeout was received -- error out */

              dhcpc_report_fail(pdhcpc->interface,
                                DIAG_NET_DHCP_ERR_DISCOVER_RECV);
              return ERROR;
            }
        }
      while (state == STATE_INITIAL && dhcpc_since(&start) <
             CONFIG_NETUTILS_DHCPC_RECV_TIMEOUT_MS);
    }
  while (state == STATE_INITIAL &&
         retries < CONFIG_NETUTILS_DHCPC_RETRIES);

  /* If no DHCPOFFER received here, error out */

  if (state == STATE_INITIAL)
    {
      dhcpc_report_fail(pdhcpc->interface, DIAG_NET_DHCP_ERR_NO_OFFER);
      return ERROR;
    }

  /* Loop sending the REQUEST up to CONFIG_NETUTILS_DHCPC_RETRIES times
   * (if there is no response)
   */

  retries = 0;
  do
    {
      if (pdhcpc->cancel)
        {
          errno = EINTR;
          return ERROR;
        }

      /* Send the REQUEST message to obtain the lease that was offered to
       * us.  The offered address must not be used before the server has
       * acknowledged it, so the REQUEST is sent from the address we had
       * before (0.0.0.0 when unconfigured), as RFC 2131 requires.
       */

      netlib_set_ipv4addr(pdhcpc->interface, &oldaddr);

      ninfo("Send REQUEST\n");
      if (dhcpc_sendmsg(pdhcpc, presult, DHCPREQUEST) < 0)
        {
          dhcpc_report_fail(pdhcpc->interface,
                            DIAG_NET_DHCP_ERR_REQUEST_SEND);
          return ERROR;
        }

      /* Temporarily use the offered address so that a unicast ACK can be
       * received.  Without UDP write buffers sendto() has returned only
       * after the REQUEST was sent with the old source address.
       */

      netlib_set_ipv4addr(pdhcpc->interface, &pdhcpc->ipaddr);
      retries++;

      /* Get the ACK/NAK response to the REQUEST (or timeout) */

      clock_gettime(CLOCK_MONOTONIC, &start);
      do
        {
          result = recv(pdhcpc->sockfd, &pdhcpc->packet,
                        sizeof(struct dhcp_msg), 0);
          if (result >= 0)
            {
              /* Parse the response */

              msgtype = dhcpc_parsemsg(pdhcpc, result, presult);

              /* The ACK response means that the server has accepted
               * our request and we have the lease.
               */

              if (msgtype == DHCPACK)
                {
                  ninfo("Received ACK\n");
                  state = STATE_HAVE_LEASE;
                }

              /* NAK means the server has refused our request */

              else if (msgtype == DHCPNAK)
                {
                  ninfo("Received NAK\n");
                  oldaddr.s_addr = INADDR_ANY;
                  netlib_set_ipv4addr(pdhcpc->interface, &oldaddr);
                  errno = ECONNREFUSED;
                  dhcpc_report_fail(pdhcpc->interface,
                                    DIAG_NET_DHCP_ERR_NAK);
                  return ERROR;
                }

              /* If we get any OFFERs from other servers, then decline
               * them now and continue waiting for the ACK from the server
               * that we requested from.
               */

              else if (msgtype == DHCPOFFER &&
                       pdhcpc->serverid.s_addr != presult->serverid.s_addr)
                {
                  ninfo("Received another OFFER, send DECLINE\n");
                  dhcpc_sendmsg(pdhcpc, presult, DHCPDECLINE);
                }

              /* Otherwise, it is something that we do not recognize */

              else
                {
                  ninfo("Ignoring msgtype=%d\n", msgtype);
                }
            }

          /* An error has occurred.  If this was a timeout error (meaning
           * that nothing was received on this socket for a long period of
           * time). Then break out and send the DISCOVER command again
           * (at most 3 times).
           */

          else if (errno != EAGAIN && errno != EINTR)
            {
              /* An error other than a timeout was received */

              netlib_set_ipv4addr(pdhcpc->interface, &oldaddr);
              dhcpc_report_fail(pdhcpc->interface,
                                DIAG_NET_DHCP_ERR_REQUEST_RECV);
              return ERROR;
            }
        }
      while (state == STATE_HAVE_OFFER && dhcpc_since(&start) <
             CONFIG_NETUTILS_DHCPC_RECV_TIMEOUT_MS);
    }
  while (state == STATE_HAVE_OFFER &&
         retries < CONFIG_NETUTILS_DHCPC_RETRIES);

  /* If no DHCPLEASE received here, drop the offered address and error
   * out.
   */

  if (state != STATE_HAVE_LEASE)
    {
<<<<<<< HEAD
      netlib_set_ipv4addr(pdhcpc->interface, &oldaddr);
=======
      dhcpc_report_fail(pdhcpc->interface, DIAG_NET_DHCP_ERR_NO_ACK);
>>>>>>> 13defbc3e3 (netutils/dhcpc: add DFX instrumentation for DHCP failures)
      return ERROR;
    }

  ninfo("Got IP address %u.%u.%u.%u\n",
        ip4_addr1(presult->ipaddr.s_addr),
        ip4_addr2(presult->ipaddr.s_addr),
        ip4_addr3(presult->ipaddr.s_addr),
        ip4_addr4(presult->ipaddr.s_addr));
  ninfo("Got netmask %u.%u.%u.%u\n",
        ip4_addr1(presult->netmask.s_addr),
        ip4_addr2(presult->netmask.s_addr),
        ip4_addr3(presult->netmask.s_addr),
        ip4_addr4(presult->netmask.s_addr));

  /* Print all DNS servers received */

  if (presult->num_dnsaddr > 0)
    {
      uint8_t i;

      for (i = 0; i < presult->num_dnsaddr; i++)
        {
          ninfo("Got DNS server %d: %u.%u.%u.%u\n", i,
                ip4_addr1(presult->dnsaddr[i].s_addr),
                ip4_addr2(presult->dnsaddr[i].s_addr),
                ip4_addr3(presult->dnsaddr[i].s_addr),
                ip4_addr4(presult->dnsaddr[i].s_addr));
        }
    }

  /* Print all NTP servers received */

  if (presult->num_ntpaddr > 0)
    {
      uint8_t i;

      for (i = 0; i < presult->num_ntpaddr; i++)
        {
          ninfo("Got NTP server %d: %u.%u.%u.%u\n", i,
                ip4_addr1(presult->ntpaddr[i].s_addr),
                ip4_addr2(presult->ntpaddr[i].s_addr),
                ip4_addr3(presult->ntpaddr[i].s_addr),
                ip4_addr4(presult->ntpaddr[i].s_addr));
        }
    }

  ninfo("Got default router %u.%u.%u.%u\n",
        ip4_addr1(presult->default_router.s_addr),
        ip4_addr2(presult->default_router.s_addr),
        ip4_addr3(presult->default_router.s_addr),
        ip4_addr4(presult->default_router.s_addr));
  ninfo("Lease expires in %" PRId32 " seconds\n", presult->lease_time);
  return OK;
}

/****************************************************************************
 * Name: dhcpc_request_async
 ****************************************************************************/

int dhcpc_request_async(FAR void *handle, dhcpc_callback_t callback)
{
  FAR struct dhcpc_state_s *pdhcpc = handle;
  int ret;

  if (!handle || !callback)
    {
      errno = EINVAL;
      return ERROR;
    }

  if (pdhcpc->thread)
    {
      nerr("ERROR: DHCPC thread already running\n");
      errno = EALREADY;
      return ERROR;
    }

  pdhcpc->callback = callback;
  pdhcpc->cancel   = 0;
  ret = pthread_create(&pdhcpc->thread, NULL, dhcpc_run, pdhcpc);
  if (ret != 0)
    {
      nerr("ERROR: Failed to start the DHCPC thread\n");
      errno = ret;
      return ERROR;
    }

  return OK;
}

/****************************************************************************
 * Name: dhcpc_release
 ****************************************************************************/

int dhcpc_release(FAR void *handle, FAR struct dhcpc_state *presult)
{
  FAR struct dhcpc_state_s *pdhcpc = handle;
  int ret;
  int retries = 0;
#ifdef CONFIG_NETUTILS_DHCPC_RELEASE_CLEAR_IP
  struct in_addr zero_addr;
#endif

  if (!handle || !presult)
    {
      errno = EINVAL;
      return ERROR;
    }

  /* Check that we have valid IP address and server ID to release */

  if (presult->ipaddr.s_addr == 0 || presult->serverid.s_addr == 0)
    {
      errno = EINVAL;
      return ERROR;
    }

  /* Increment transaction ID for the release message */

  pdhcpc->xid[3]++;

  /* Send DHCPRELEASE message to the server with retry mechanism.
   * According to RFC 2131, no response is expected from the server.
   */

  for (; ; )
    {
      ret = dhcpc_sendmsg(pdhcpc, presult, DHCPRELEASE);
      if (ret > 0)
        {
          ninfo("DHCPRELEASE message sent successfully (%d bytes)\n", ret);
          break;
        }
      else
        {
          retries++;
          nerr("Failed send DHCPRELEASE (attempt %d/%d), ret=%d, errno=%d\n",
               retries, CONFIG_NETUTILS_DHCPC_RELEASE_RETRIES, ret, errno);

          if (retries >= CONFIG_NETUTILS_DHCPC_RELEASE_RETRIES)
            {
              nerr("ERROR: Failed to send DHCPRELEASE after %d attempts\n",
                    CONFIG_NETUTILS_DHCPC_RELEASE_RETRIES);
              return ERROR;
            }

          usleep(1000 * CONFIG_NETUTILS_DHCPC_RELEASE_TRANSMISSION_DELAY_MS);
        }
    }

#ifdef CONFIG_NETUTILS_DHCPC_RELEASE_ENSURE_TRANSMISSION
  /* Ensure the DHCPRELEASE packet has time to be transmitted.
   * Since DHCP RELEASE has no ACK response and UDP is connectionless,
   * we use a delay to give the network stack time to actually send
   * the packet before the function returns.
   */

  usleep(1000 * CONFIG_NETUTILS_DHCPC_RELEASE_TRANSMISSION_DELAY_MS);
#endif

#ifdef CONFIG_NETUTILS_DHCPC_RELEASE_CLEAR_IP
  /* Clear all network configuration that was obtained via DHCP */

  zero_addr.s_addr = INADDR_ANY;

  ret = netlib_set_ipv4addr(pdhcpc->interface, &zero_addr);
  if (ret < 0)
    {
      nwarn("Warning: Failed clear IP address from interface (errno=%d)\n",
             errno);
    }

  ret = netlib_set_ipv4netmask(pdhcpc->interface, &zero_addr);
  if (ret < 0)
    {
      nwarn("Warning: Failed clear netmask from interface (errno=%d)\n",
             errno);
    }

  ret = netlib_set_dripv4addr(pdhcpc->interface, &zero_addr);
  if (ret < 0)
    {
      nwarn("Warning: Failed clear gateway from interface (errno=%d)\n",
             errno);
    }
#endif

  ninfo("DHCP released successfully\n");
  return OK;
}
