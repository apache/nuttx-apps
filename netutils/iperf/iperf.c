/****************************************************************************
 * apps/netutils/iperf/iperf.c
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

#include <arpa/inet.h>
#include <assert.h>
#include <errno.h>
#include <net/if.h>
#include <netinet/in.h>
#include <netpacket/rpmsg.h>
#include <pthread.h>
#include <sched.h>
#include <semaphore.h>
#include <signal.h>
#include <stdbool.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/vm_sockets.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

#include "iperf.h"

#ifdef IPERF_HAVE_NETPOLL
#  include <ifaddrs.h>
#  include <netinet/ether.h>
#  include <nuttx/nuttx.h>
#  include <nuttx/net/netdev.h>
#  include <nuttx/net/netdev_lowerhalf.h>
#  include <nuttx/net/netpoll.h>

#  include <netutils/netlib.h>
#endif

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define IPERF_TRAFFIC_TASK_NAME      "iperf_traffic"
#define IPERF_TRAFFIC_TASK_PRIORITY  CONFIG_NETUTILS_IPERF_TRAFFIC_PRIORITY
#define IPERF_TRAFFIC_TASK_STACK     CONFIG_NETUTILS_IPERF_TRAFFIC_STACKSIZE
#define IPERF_REPORT_TASK_NAME       "iperf_report"
#define IPERF_REPORT_TASK_PRIORITY   CONFIG_NETUTILS_IPERF_REPORT_PRIORITY
#define IPERF_REPORT_TASK_STACK      CONFIG_NETUTILS_IPERF_REPORT_STACKSIZE

#define IPERF_UDP_TX_LEN             (1472)
#define IPERF_UDP_RX_LEN             (16 << 10)
#define IPERF_TCP_TX_LEN             (16 << 10)
#define IPERF_TCP_RX_LEN             (16 << 10)

#define IPERF_MAX_DELAY              64
#define IPERF_SOCKET_RX_TIMEOUT      10
#define IPERF_ABORT_TIMEOUT          5
#define IPERF_ABORT_RETRY_MSEC       100
#define IPERF_ABORT_RETRIES          \
  (IPERF_ABORT_TIMEOUT * 1000 / IPERF_ABORT_RETRY_MSEC)

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct iperf_ctrl_t
{
  struct iperf_cfg_t cfg;
  pthread_t report_thread;
  pthread_t traffic_thread;
  sem_t report_wakeup;
  volatile sig_atomic_t finish;
  uintmax_t total_len;
  uint32_t buffer_len;
  FAR uint8_t *buffer;
#ifdef IPERF_HAVE_NETPOLL
  struct netpoll_s netpoll;
#endif
};

struct iperf_udp_pkt_t
{
  int32_t id;
  uint32_t sec;
  uint32_t usec;
};

typedef CODE int (*iperf_client_func_t)(FAR struct iperf_ctrl_t *ctrl,
                                        FAR struct sockaddr *addr,
                                        socklen_t addrlen);
typedef CODE int (*iperf_server_func_t)(FAR struct iperf_ctrl_t *ctrl,
                                        FAR struct sockaddr *addr,
                                        socklen_t addrlen,
                                        FAR struct sockaddr *remote_addr);

/****************************************************************************
 * Private Functions Prototypes
 ****************************************************************************/

inline static bool iperf_is_udp_client(FAR struct iperf_ctrl_t *ctrl);
inline static bool iperf_is_udp_server(FAR struct iperf_ctrl_t *ctrl);
inline static bool iperf_is_tcp_client(FAR struct iperf_ctrl_t *ctrl);
inline static bool iperf_is_tcp_server(FAR struct iperf_ctrl_t *ctrl);
static void iperf_stop_sigset(FAR sigset_t *set);
#ifdef CONFIG_ENABLE_ALL_SIGNALS
static void iperf_stop_handler(int signo, FAR siginfo_t *info,
                               FAR void *context);
#endif
static void iperf_stop_report(FAR struct iperf_ctrl_t *ctrl);
static int iperf_get_socket_error_code(int sockfd);
static int iperf_show_socket_error_reason(FAR const char *str, int sockfd);
static FAR void *iperf_report_task(FAR void *arg);
static int iperf_start_report(FAR struct iperf_ctrl_t *ctrl);
static int iperf_run_tcp_server(FAR struct iperf_ctrl_t *ctrl);
static int iperf_run_udp_server(FAR struct iperf_ctrl_t *ctrl);
static int iperf_run_udp_client(FAR struct iperf_ctrl_t *ctrl);
static int iperf_run_tcp_client(FAR struct iperf_ctrl_t *ctrl);
static FAR void *iperf_task_traffic(FAR void *arg);
static uint32_t iperf_get_buffer_len(FAR struct iperf_ctrl_t *ctrl);

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: iperf_set_sockbuf
 *
 * Description:
 *   Apply the send/receive socket buffer size requested by -w.
 *
 ****************************************************************************/

static void iperf_set_sockbuf(FAR struct iperf_ctrl_t *ctrl, int sockfd)
{
  int buffersize;
  int ret;

  if (ctrl->cfg.wndsize == 0)
    {
      return;
    }

  buffersize = (int)ctrl->cfg.wndsize;

  ret = setsockopt(sockfd, SOL_SOCKET, SO_RCVBUF,
                   &buffersize, sizeof(buffersize));
  if (ret < 0)
    {
      iperf_show_socket_error_reason("set SO_RCVBUF", sockfd);
    }

  ret = setsockopt(sockfd, SOL_SOCKET, SO_SNDBUF,
                   &buffersize, sizeof(buffersize));
  if (ret < 0)
    {
      iperf_show_socket_error_reason("set SO_SNDBUF", sockfd);
    }
}

/****************************************************************************
 * Name: iperf_is_udp_client
 *
 * Description:
 *   Check if it is a udp client
 *
 ****************************************************************************/

inline static bool iperf_is_udp_client(FAR struct iperf_ctrl_t *ctrl)
{
  return ((ctrl->cfg.flag & IPERF_FLAG_CLIENT)
         && (ctrl->cfg.flag & IPERF_FLAG_UDP));
}

/****************************************************************************
 * Name: iperf_is_udp_server
 *
 * Description:
 *   Check if it is a udp server
 *
 ****************************************************************************/

inline static bool iperf_is_udp_server(FAR struct iperf_ctrl_t *ctrl)
{
  return ((ctrl->cfg.flag & IPERF_FLAG_SERVER)
         && (ctrl->cfg.flag & IPERF_FLAG_UDP));
}

/****************************************************************************
 * Name: iperf_is_tcp_client
 *
 * Description:
 *   Check if it is a tcp client
 *
 ****************************************************************************/

inline static bool iperf_is_tcp_client(FAR struct iperf_ctrl_t *ctrl)
{
  return ((ctrl->cfg.flag & IPERF_FLAG_CLIENT)
         && (ctrl->cfg.flag & IPERF_FLAG_TCP));
}

/****************************************************************************
 * Name: iperf_is_tcp_server
 *
 * Description:
 *   Check if it is a tcp server
 *
 ****************************************************************************/

inline static bool iperf_is_tcp_server(FAR struct iperf_ctrl_t *ctrl)
{
  return ((ctrl->cfg.flag & IPERF_FLAG_SERVER)
         && (ctrl->cfg.flag & IPERF_FLAG_TCP));
}

/****************************************************************************
 * Name: iperf_stop_sigset
 *
 * Description:
 *   Build the signal set used to stop a traffic thread.
 *
 ****************************************************************************/

static void iperf_stop_sigset(FAR sigset_t *set)
{
  sigemptyset(set);
  sigaddset(set, SIGINT);
  sigaddset(set, SIGTERM);
  sigaddset(set, SIGPIPE);
  sigaddset(set, SIGUSR1);
}

#ifdef CONFIG_ENABLE_ALL_SIGNALS
/****************************************************************************
 * Name: iperf_stop_handler
 *
 * Description:
 *   Request a graceful stop of this iperf instance.  Only sets the finish
 *   flag; delivery of the signal itself interrupts a blocking socket call
 *   on the traffic thread with EINTR.  The traffic thread's exit path then
 *   wakes the report thread through iperf_stop_report().
 *
 *   Without CONFIG_ENABLE_ALL_SIGNALS there is no sigaction() and no
 *   handler: the signal only interrupts the blocking socket call, and the
 *   traffic loops treat that EINTR as the stop request.
 *
 ****************************************************************************/

static void iperf_stop_handler(int signo, FAR siginfo_t *info,
                               FAR void *context)
{
  FAR struct iperf_ctrl_t *ctrl = info->si_user;

  if (ctrl != NULL)
    {
      ctrl->finish = 1;
    }
}
#endif

/****************************************************************************
 * Name: iperf_stop_report
 *
 * Description:
 *   Request stop, wake the report thread and join it.  The report thread
 *   may never have been started (pthread_create() failed, or a UDP server
 *   stopped before its first packet), in which case there is nothing to
 *   join.  Called from ordinary thread context only.
 *
 ****************************************************************************/

static void iperf_stop_report(FAR struct iperf_ctrl_t *ctrl)
{
  ctrl->finish = 1;
  sem_post(&ctrl->report_wakeup);

  if (ctrl->report_thread != 0)
    {
      pthread_join(ctrl->report_thread, NULL);
      ctrl->report_thread = 0;
    }
}

/****************************************************************************
 * Name: iperf_get_socket_error_code
 *
 * Description:
 *   Get reason of socket error.
 *
 ****************************************************************************/

static int iperf_get_socket_error_code(int sockfd)
{
  return errno;
}

/****************************************************************************
 * Name: iperf_show_socket_error_reason
 *
 * Description:
 *   Show reason of socket error.
 *
 ****************************************************************************/

static int iperf_show_socket_error_reason(FAR const char *str, int sockfd)
{
  int err = errno;

  /* EINTR only comes from our own stop signals; it is not an error. */

  if (err != 0 && err != EINTR)
    {
      printf("%s error, error code: %d, reason: %s\n",
             str, err, strerror(err));
    }

  return err;
}

/****************************************************************************
 * Name: iperf_print_addr
 *
 * Description:
 *   Print addr info
 *
 ****************************************************************************/

static void iperf_print_addr(FAR const char *str, FAR struct sockaddr *addr)
{
  switch (addr->sa_family)
    {
#ifdef CONFIG_NET_IPv4
      case AF_INET:
        {
          FAR struct sockaddr_in *inaddr = (FAR struct sockaddr_in *)addr;

          printf("%s: %s:%d\n", str,
                 inet_ntoa(inaddr->sin_addr), htons(inaddr->sin_port));
          return;
        }
#endif

      case AF_LOCAL:
        {
          FAR struct sockaddr_un *unaddr = (FAR struct sockaddr_un *)addr;

          printf("%s: path=%s\n", str, unaddr->sun_path);
          return;
        }

      case AF_RPMSG:
        {
          FAR struct sockaddr_rpmsg *rpaddr =
                                          (FAR struct sockaddr_rpmsg *)addr;

          printf("%s: cpu=%s,name=%s\n", str,
                 rpaddr->rp_cpu, rpaddr->rp_name);
          return;
        }

      case AF_VSOCK:
        {
          FAR struct sockaddr_vm *vmaddr = (FAR struct sockaddr_vm *)addr;

          printf("%s: cid=%u,port=%u,flags=%x\n", str, vmaddr->svm_cid,
                 vmaddr->svm_port, vmaddr->svm_flags);
          return;
        }

      default:
        assert(false); /* shouldn't happen */
    }
}

/****************************************************************************
 * Name: ts_sec
 *
 * Description:
 *    Convert a timespec to a double.
 *
 ****************************************************************************/

static double ts_sec(const struct timespec *ts)
{
  return (double)ts->tv_sec + (double)ts->tv_nsec / 1e9;
}

/****************************************************************************
 * Name: ts_diff
 *
 * Description:
 *   Return the diff of two timespecs in second.
 *
 ****************************************************************************/

static double ts_diff(const struct timespec *a, const struct timespec *b)
{
  return ts_sec(a) - ts_sec(b);
}

/****************************************************************************
 * Name: iperf_report_task
 *
 * Description:
 *   Start iperf report task
 *
 ****************************************************************************/

static FAR void *iperf_report_task(FAR void *arg)
{
  FAR struct iperf_ctrl_t *ctrl = arg;
  uint32_t interval = ctrl->cfg.interval;
  uint32_t time = ctrl->cfg.time;
  struct timespec deadline;
  struct timespec now;
  struct timespec start;
  uintmax_t now_len;
  int ret;

  prctl(PR_SET_NAME, IPERF_REPORT_TASK_NAME);

  now_len = ctrl->total_len;
  ret = clock_gettime(CLOCK_MONOTONIC, &now);
  if (ret != 0)
    {
      fprintf(stderr, "clock_gettime failed\n");
      exit(EXIT_FAILURE);
    }

  start = now;
  printf("\n%19s %16s %18s\n", "Interval", "Transfer", "Bandwidth\n");
  while (!ctrl->finish)
    {
      uintmax_t last_len;
      struct timespec last;

      /* Wait for the next interval, or for iperf_stop_report() to wake
       * us up early when the test is stopped.
       */

      if (clock_gettime(CLOCK_MONOTONIC, &deadline) != 0)
        {
          break;
        }

      deadline.tv_sec += interval;
      ret = sem_clockwait(&ctrl->report_wakeup, CLOCK_MONOTONIC, &deadline);
      if (ctrl->finish || (ret < 0 && errno != ETIMEDOUT))
        {
          break;
        }

      last_len = now_len;
      last = now;
      now_len = ctrl->total_len;
      ret = clock_gettime(CLOCK_MONOTONIC, &now);
      if (ret != 0)
        {
          fprintf(stderr, "clock_gettime failed\n");
          exit(EXIT_FAILURE);
        }

      printf("%7.2lf-%7.2lf sec %10ju Bytes %7.2f Mbits/sec\n",
             ts_diff(&last, &start),
             ts_diff(&now, &start),
             now_len -last_len,
             (((now_len - last_len) * 8) / 1000000.0) /
             ts_diff(&now, &last)
             );
      if (time != 0 && ts_diff(&now, &start) >= time)
        {
          break;
        }
    }

  if (ts_diff(&now, &start) > 0)
    {
      printf("%7.2lf-%7.2lf sec %10ju Bytes %7.2f Mbits/sec\n",
             ts_diff(&start, &start),
             ts_diff(&now, &start),
             now_len,
             ((now_len * 8) / 1000000.0) /
             ts_diff(&now, &start)
             );
    }

  /* Tell the traffic thread the test is over (e.g. -t elapsed). */

  ctrl->finish = 1;
  return NULL;
}

/****************************************************************************
 * Name: iperf_start_report
 *
 * Description:
 *   Start iperf report
 *
 ****************************************************************************/

static int iperf_start_report(FAR struct iperf_ctrl_t *ctrl)
{
  struct sched_param param;
  pthread_attr_t attr;
  pthread_t thread;
  sigset_t oldset;
  sigset_t set;
  int ret;

  pthread_attr_init(&attr);
  param.sched_priority = IPERF_REPORT_TASK_PRIORITY;
  pthread_attr_setschedparam(&attr, &param);
  pthread_attr_setstacksize(&attr, IPERF_REPORT_TASK_STACK);

  /* Create the report thread with the stop signals blocked so it inherits
   * the mask; process-directed stop signals must reach the traffic thread.
   * pthread_sigmask() only fails for an invalid 'how'.
   */

  iperf_stop_sigset(&set);
  pthread_sigmask(SIG_BLOCK, &set, &oldset);
  ret = -pthread_create(&thread, &attr, iperf_report_task, ctrl);
  pthread_sigmask(SIG_SETMASK, &oldset, NULL);
  pthread_attr_destroy(&attr);
  if (ret < 0)
    {
      printf("iperf_thread: pthread_create failed: %d, %s\n",
             -ret, IPERF_REPORT_TASK_NAME);
      return ret;
    }

  ctrl->report_thread = thread;
  return 0;
}

/****************************************************************************
 * Name: iperf_run_server
 *
 * Description:
 *   Start a server
 *
 ****************************************************************************/

static int iperf_run_server(FAR struct iperf_ctrl_t *ctrl,
                            iperf_server_func_t server_func)
{
  if (ctrl->cfg.flag & IPERF_FLAG_LOCAL)
    {
      struct sockaddr_un addr;
      struct sockaddr_un remote_addr;

      addr.sun_family = AF_LOCAL;
      strlcpy(addr.sun_path, ctrl->cfg.path, sizeof(addr.sun_path));

      return server_func(ctrl, (FAR struct sockaddr *)&addr, sizeof(addr),
                               (FAR struct sockaddr *)&remote_addr);
    }
  else if (ctrl->cfg.flag & IPERF_FLAG_RPMSG)
    {
      struct sockaddr_rpmsg addr;
      struct sockaddr_rpmsg remote_addr;

      addr.rp_family = AF_RPMSG;
      strlcpy(addr.rp_cpu, ctrl->cfg.host, sizeof(addr.rp_cpu));
      strlcpy(addr.rp_name, ctrl->cfg.path, sizeof(addr.rp_name));

      return server_func(ctrl, (FAR struct sockaddr *)&addr, sizeof(addr),
                               (FAR struct sockaddr *)&remote_addr);
    }
  else if (ctrl->cfg.flag & IPERF_FLAG_VSOCK)
    {
      struct sockaddr_vm addr;
      struct sockaddr_vm remote_addr;

      addr.svm_family = AF_VSOCK;
      addr.svm_cid    = ctrl->cfg.cid;
      addr.svm_port   = ctrl->cfg.sport;
      addr.svm_flags  = ctrl->cfg.flag & IPERF_FLAG_VGUEST ?
                        VMADDR_FLAG_TO_HOST : 0;

      return server_func(ctrl, (FAR struct sockaddr *)&addr, sizeof(addr),
                               (FAR struct sockaddr *)&remote_addr);
    }
  else
    {
      struct sockaddr_in addr;
      struct sockaddr_in remote_addr;

      addr.sin_family = AF_INET;
      addr.sin_port = htons(ctrl->cfg.sport);
      addr.sin_addr.s_addr = ctrl->cfg.sip;

      return server_func(ctrl, (FAR struct sockaddr *)&addr, sizeof(addr),
                               (FAR struct sockaddr *)&remote_addr);
    }
}

/****************************************************************************
 * Name: iperf_run_client
 *
 * Description:
 *   Start a client
 *
 ****************************************************************************/

static int iperf_run_client(FAR struct iperf_ctrl_t *ctrl,
                            iperf_client_func_t client_func)
{
  if (ctrl->cfg.flag & IPERF_FLAG_LOCAL)
    {
      struct sockaddr_un addr;

      addr.sun_family = AF_LOCAL;
      strlcpy(addr.sun_path, ctrl->cfg.path, sizeof(addr.sun_path));

      return client_func(ctrl, (FAR struct sockaddr *)&addr, sizeof(addr));
    }
  else if (ctrl->cfg.flag & IPERF_FLAG_RPMSG)
    {
      struct sockaddr_rpmsg addr;

      addr.rp_family = AF_RPMSG;
      strlcpy(addr.rp_cpu, ctrl->cfg.host, sizeof(addr.rp_cpu));
      strlcpy(addr.rp_name, ctrl->cfg.path, sizeof(addr.rp_name));

      return client_func(ctrl, (FAR struct sockaddr *)&addr, sizeof(addr));
    }
  else if (ctrl->cfg.flag & IPERF_FLAG_VSOCK)
    {
      struct sockaddr_vm addr;

      addr.svm_family = AF_VSOCK;
      addr.svm_cid    = ctrl->cfg.cid;
      addr.svm_port   = ctrl->cfg.dport;
      addr.svm_flags  = ctrl->cfg.flag & IPERF_FLAG_VGUEST ?
                        VMADDR_FLAG_TO_HOST : 0;

      return client_func(ctrl, (FAR struct sockaddr *)&addr, sizeof(addr));
    }
  else
    {
      struct sockaddr_in addr;

      addr.sin_family = AF_INET;
      addr.sin_port = htons(ctrl->cfg.dport);
      addr.sin_addr.s_addr = ctrl->cfg.dip;

      return client_func(ctrl, (FAR struct sockaddr *)&addr, sizeof(addr));
    }
}

/****************************************************************************
 * Name: iperf_tcp_server
 *
 * Description:
 *   The main tcp server logic
 *
 ****************************************************************************/

static int iperf_tcp_server(FAR struct iperf_ctrl_t *ctrl,
                            FAR struct sockaddr *addr, socklen_t addrlen,
                            FAR struct sockaddr *remote_addr)
{
  int actual_recv = 0;
  int want_recv = 0;
  FAR uint8_t *buffer;
  int listen_socket;
  struct timeval t;
  int sockfd;
  int opt = 1;

  listen_socket = socket(addr->sa_family, SOCK_STREAM, IPPROTO_TCP);
  if (listen_socket < 0)
    {
      iperf_show_socket_error_reason("tcp server create", listen_socket);
      return -1;
    }

  setsockopt(listen_socket, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
  if (bind(listen_socket, addr, addrlen) != 0)
    {
      iperf_show_socket_error_reason("tcp server bind", listen_socket);
      close(listen_socket);
      return -1;
    }

  if (listen(listen_socket, 5) < 0)
    {
      iperf_show_socket_error_reason("tcp server listen", listen_socket);
      close(listen_socket);
      return -1;
    }

  buffer = ctrl->buffer;
  want_recv = ctrl->buffer_len;
  while (!ctrl->finish)
    {
      /* TODO need to change to non-block mode */

      sockfd = accept4(listen_socket, remote_addr, &addrlen, SOCK_CLOEXEC);
      if (sockfd < 0)
        {
          iperf_show_socket_error_reason("tcp server listen", listen_socket);
          close(listen_socket);
          return -1;
        }
      else
        {
          iperf_print_addr("accept", remote_addr);
          iperf_start_report(ctrl);

          t.tv_sec = IPERF_SOCKET_RX_TIMEOUT;
          t.tv_usec = 0;
          setsockopt(sockfd, SOL_SOCKET, SO_RCVTIMEO, &t, sizeof(t));
          iperf_set_sockbuf(ctrl, sockfd);
        }

      while (!ctrl->finish)
        {
          actual_recv = recv(sockfd, buffer, want_recv, 0);
          if (actual_recv == 0)
            {
              iperf_print_addr("closed by the peer", remote_addr);

              /* Note: unlike the original iperf, this implementation
               * exits after finishing a single connection.
               */

              ctrl->finish = 1;
              break;
            }
          else if (actual_recv < 0)
            {
              iperf_show_socket_error_reason("tcp server recv",
                                             sockfd);
              ctrl->finish = 1;
              break;
            }
          else
            {
              ctrl->total_len += actual_recv;
            }
        }

      close(sockfd);
    }

  iperf_stop_report(ctrl);
  close(listen_socket);

  return 0;
}

/****************************************************************************
 * Name: iperf_run_tcp_server
 *
 * Description:
 *   Start tcp server
 *
 ****************************************************************************/

static int iperf_run_tcp_server(FAR struct iperf_ctrl_t *ctrl)
{
  return iperf_run_server(ctrl, iperf_tcp_server);
}

/****************************************************************************
 * Name: iperf_netpoll_init
 *
 * Description:
 *   Initialize netpoll from the generic UDP source and destination
 *   addresses.  The source address selects the interface and the
 *   destination address selects the ARP entry.
 *
 ****************************************************************************/

#ifdef IPERF_HAVE_NETPOLL
static int iperf_netpoll_init(FAR struct iperf_ctrl_t *ctrl)
{
  FAR struct netdev_lowerhalf_s *lower;
  FAR struct net_driver_s *netdev;
  FAR struct ifaddrs *ifaddr;
  FAR struct ifaddrs *ifa;
  struct sockaddr_in destaddr;
  struct ether_addr macaddr;
  FAR const char *devname = NULL;
  char destmac[18];
  size_t maxlen;
  int ret;

  ret = getifaddrs(&ifaddr);
  if (ret < 0)
    {
      return -errno;
    }

  for (ifa = ifaddr; ifa != NULL; ifa = ifa->ifa_next)
    {
      FAR struct sockaddr_in *addr;

      if (ifa->ifa_addr == NULL || ifa->ifa_addr->sa_family != AF_INET)
        {
          continue;
        }

      addr = (FAR struct sockaddr_in *)ifa->ifa_addr;
      if (addr->sin_addr.s_addr == ctrl->cfg.sip)
        {
          devname = ifa->ifa_name;
          break;
        }
    }

  if (devname == NULL)
    {
      freeifaddrs(ifaddr);
      return -ENODEV;
    }

  netdev = netdev_findbyname(devname);
  if (netdev == NULL || !IFF_IS_RUNNING(netdev->d_flags))
    {
      freeifaddrs(ifaddr);
      return -ENETDOWN;
    }

  lower = container_of(netdev, struct netdev_lowerhalf_s, netdev);

  if ((ctrl->cfg.flag & IPERF_FLAG_CLIENT) != 0)
    {
      memset(&destaddr, 0, sizeof(destaddr));
      destaddr.sin_family = AF_INET;
      destaddr.sin_addr.s_addr = ctrl->cfg.dip;
      ret = netlib_get_arpmapping(&destaddr, macaddr.ether_addr_octet,
                                  devname);
      if (ret < 0)
        {
          freeifaddrs(ifaddr);
          return ret;
        }

      ret = netpoll_udp_init(&ctrl->netpoll, lower, ctrl->cfg.dport,
                             ntohl(ctrl->cfg.dip), ctrl->cfg.dport,
                             ether_ntoa_r(&macaddr, destmac));
    }
  else
    {
      ret = netpoll_udp_init(&ctrl->netpoll, lower, ctrl->cfg.sport,
                             0, 0, NULL);
    }

  freeifaddrs(ifaddr);
  if (ret < 0)
    {
      return ret;
    }

  maxlen = netpoll_get_maxlen(&ctrl->netpoll);
  if (ctrl->buffer_len > maxlen)
    {
      ctrl->buffer_len = maxlen;
    }

  return OK;
}
#endif

/****************************************************************************
 * Name: iperf_udp_server
 *
 * Description:
 *   The main udp server logic
 *
 ****************************************************************************/

static int iperf_udp_server(FAR struct iperf_ctrl_t *ctrl,
                            FAR struct sockaddr *addr, socklen_t addrlen,
                            FAR struct sockaddr *remote_addr)
{
  int actual_recv = 0;
  struct timeval t;
  int want_recv = 0;
  FAR uint8_t *buffer;
  int sockfd = -1;
  int opt = 1;
  bool udp_recv_start = true;

#ifdef IPERF_HAVE_NETPOLL
  if ((ctrl->cfg.flag & IPERF_FLAG_NETPOLL) == 0)
#endif
    {
      sockfd = socket(addr->sa_family, SOCK_DGRAM, IPPROTO_UDP);
      if (sockfd < 0)
        {
          iperf_show_socket_error_reason("udp server create", sockfd);
          return -1;
        }

      setsockopt(sockfd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
      iperf_set_sockbuf(ctrl, sockfd);

      if (bind(sockfd, addr, addrlen) != 0)
        {
          iperf_show_socket_error_reason("udp server bind", sockfd);
          close(sockfd);
          return -1;
        }

      t.tv_sec = IPERF_SOCKET_RX_TIMEOUT;
      t.tv_usec = 0;
      setsockopt(sockfd, SOL_SOCKET, SO_RCVTIMEO, &t, sizeof(t));
    }

  buffer = ctrl->buffer;
  want_recv = ctrl->buffer_len;
  printf("want recv=%d\n", want_recv);

  while (!ctrl->finish)
    {
#ifdef IPERF_HAVE_NETPOLL
      if ((ctrl->cfg.flag & IPERF_FLAG_NETPOLL) != 0)
        {
          /* netpoll receive has no cancellation point.  Avoid entering it
           * after an abort; an in-progress call is reported by iperf_stop()
           * when its bounded wait expires.
           */

          if (ctrl->finish)
            {
              break;
            }

          actual_recv = netpoll_udp_recv(&ctrl->netpoll, buffer, want_recv);

          /* netpoll_udp_recv() does not fill remote_addr the way recvfrom()
           * does; instead it stashes the peer address and port in the
           * netpoll descriptor.  Publish them as remote_addr so the shared
           * accept/report path below works without a netpoll special case.
           * Both fields are already in network byte order, matching
           * sockaddr_in.
           */

          if (actual_recv >= 0)
            {
              FAR struct sockaddr_in *inaddr =
                                     (FAR struct sockaddr_in *)remote_addr;

              inaddr->sin_family      = AF_INET;
              inaddr->sin_addr.s_addr = ctrl->netpoll.destipaddr;
              inaddr->sin_port        = ctrl->netpoll.destport;
            }
        }
      else
#endif
        {
          actual_recv = recvfrom(sockfd, buffer, want_recv, 0,
                                 remote_addr, &addrlen);
        }

      if (actual_recv < 0)
        {
          if (iperf_show_socket_error_reason("udp server recv",
                                             sockfd) == EINTR)
            {
              /* Interrupted by a stop signal */

              break;
            }
        }
      else
        {
          if (udp_recv_start == true)
            {
              iperf_print_addr("accept", remote_addr);
              iperf_start_report(ctrl);
              udp_recv_start = false;
            }

          ctrl->total_len += actual_recv;
        }
    }

  iperf_stop_report(ctrl);

#ifdef IPERF_HAVE_NETPOLL
  if ((ctrl->cfg.flag & IPERF_FLAG_NETPOLL) == 0)
#endif
    {
      close(sockfd);
    }

  return 0;
}

/****************************************************************************
 * Name: iperf_run_udp_server
 *
 * Description:
 *   Start udp server
 *
 ****************************************************************************/

static int iperf_run_udp_server(FAR struct iperf_ctrl_t *ctrl)
{
#ifdef IPERF_HAVE_NETPOLL
  if ((ctrl->cfg.flag & IPERF_FLAG_NETPOLL) != 0)
    {
      int ret = iperf_netpoll_init(ctrl);

      if (ret < 0)
        {
          printf("netpoll init failed: %d\n", ret);
          return ret;
        }
    }
#endif

  return iperf_run_server(ctrl, iperf_udp_server);
}

/****************************************************************************
 * Name: iperf_udp_client
 *
 * Description:
 *   The main udp client logic
 *
 ****************************************************************************/

static int iperf_udp_client(FAR struct iperf_ctrl_t *ctrl,
                            FAR struct sockaddr *addr, socklen_t addrlen)
{
  FAR struct iperf_udp_pkt_t *udp;
  int actual_send = 0;
  bool retry = false;
  uint32_t delay = 1;
  int want_send = 0;
  uint8_t *buffer;
  int sockfd = -1;
  int opt = 1;
  int err;
  int id;

#ifdef IPERF_HAVE_NETPOLL
  if ((ctrl->cfg.flag & IPERF_FLAG_NETPOLL) == 0)
#endif
    {
      sockfd = socket(addr->sa_family, SOCK_DGRAM, IPPROTO_UDP);
      if (sockfd < 0)
        {
          iperf_show_socket_error_reason("udp client create", sockfd);
          return -1;
        }

      setsockopt(sockfd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
      iperf_set_sockbuf(ctrl, sockfd);
    }

  iperf_start_report(ctrl);
  buffer = ctrl->buffer;
  udp = (FAR struct iperf_udp_pkt_t *)buffer;
  want_send = ctrl->buffer_len;
  id = 0;

  while (!ctrl->finish)
    {
      if (false == retry)
        {
          id++;
          udp->id = htonl(id);
          delay = 1;
        }

      retry = false;
#ifdef IPERF_HAVE_NETPOLL
      if ((ctrl->cfg.flag & IPERF_FLAG_NETPOLL) != 0)
        {
          actual_send = netpoll_udp_send(&ctrl->netpoll, buffer, want_send);
        }
      else
#endif
        {
          actual_send = sendto(sockfd, buffer, want_send, 0, addr, addrlen);
        }

      if (actual_send != want_send)
        {
#ifdef IPERF_HAVE_NETPOLL
          if ((ctrl->cfg.flag & IPERF_FLAG_NETPOLL) != 0)
            {
              err = -actual_send;
            }
          else
#endif
            {
              err = iperf_get_socket_error_code(sockfd);
            }

          if (err == ENOMEM)
            {
              usleep(delay * 10000);
              if (delay < IPERF_MAX_DELAY)
                {
                  delay <<= 1;
                }

              retry = true;
              continue;
            }
          else
            {
              if (!ctrl->finish)
                {
                  printf("udp client send abort: err=%d\n", err);
                }

              break;
            }
        }
      else
        {
          ctrl->total_len += actual_send;
        }
    }

  iperf_stop_report(ctrl);
#ifdef IPERF_HAVE_NETPOLL
  if ((ctrl->cfg.flag & IPERF_FLAG_NETPOLL) == 0)
#endif
    {
      close(sockfd);
    }

  return 0;
}

/****************************************************************************
 * Name: iperf_run_udp_client
 *
 * Description:
 *   Start udp client
 *
 ****************************************************************************/

static int iperf_run_udp_client(FAR struct iperf_ctrl_t *ctrl)
{
#ifdef IPERF_HAVE_NETPOLL
  if ((ctrl->cfg.flag & IPERF_FLAG_NETPOLL) != 0)
    {
      int ret = iperf_netpoll_init(ctrl);

      if (ret < 0)
        {
          printf("netpoll init failed: %d\n", ret);
          return ret;
        }
    }
#endif

  return iperf_run_client(ctrl, iperf_udp_client);
}

/****************************************************************************
 * Name: iperf_tcp_client
 *
 * Description:
 *   The main tcp client logic
 *
 ****************************************************************************/

static int iperf_tcp_client(FAR struct iperf_ctrl_t *ctrl,
                            FAR struct sockaddr *addr, socklen_t addrlen)
{
  FAR uint8_t *buffer;
  int actual_send = 0;
  int want_send = 0;
  int sockfd;

  sockfd = socket(addr->sa_family, SOCK_STREAM, IPPROTO_TCP);
  if (sockfd < 0)
    {
      iperf_show_socket_error_reason("tcp client create", sockfd);
      return -1;
    }

  iperf_set_sockbuf(ctrl, sockfd);

  if (connect(sockfd, addr, addrlen) < 0)
    {
      iperf_show_socket_error_reason("tcp client connect", sockfd);
      close(sockfd);
      return -1;
    }

  iperf_start_report(ctrl);
  buffer = ctrl->buffer;
  want_send = ctrl->buffer_len;

  while (!ctrl->finish)
    {
      actual_send = send(sockfd, buffer, want_send, 0);
      if (actual_send <= 0)
        {
          iperf_show_socket_error_reason("tcp client send", sockfd);
          break;
        }
      else
        {
          ctrl->total_len += actual_send;
        }
    }

  iperf_stop_report(ctrl);
  close(sockfd);

  return 0;
}

/****************************************************************************
 * Name: iperf_run_tcp_client
 *
 * Description:
 *   Start tcp client
 *
 ****************************************************************************/

static int iperf_run_tcp_client(FAR struct iperf_ctrl_t *ctrl)
{
  return iperf_run_client(ctrl, iperf_tcp_client);
}

/****************************************************************************
 * Name: iperf_task_traffic
 *
 * Description:
 *   Select to run tcp or udp.
 *
 ****************************************************************************/

static FAR void *iperf_task_traffic(FAR void *arg)
{
  FAR struct iperf_ctrl_t *ctrl = arg;
  sigset_t set;

  prctl(PR_SET_NAME, IPERF_TRAFFIC_TASK_NAME);

  /* The only thread in the group that takes the stop signals.  A signal
   * that arrived while all threads had it blocked is delivered here and
   * sets finish before any socket call.
   */

  iperf_stop_sigset(&set);
  pthread_sigmask(SIG_UNBLOCK, &set, NULL);

  if (ctrl->finish)
    {
      /* Stopped before the test started; skip the socket setup. */

      return NULL;
    }

  if (iperf_is_udp_client(ctrl))
    {
      iperf_run_udp_client(ctrl);
    }
  else if (iperf_is_udp_server(ctrl))
    {
      iperf_run_udp_server(ctrl);
    }
  else if (iperf_is_tcp_client(ctrl))
    {
      iperf_run_tcp_client(ctrl);
    }
  else if (iperf_is_tcp_server(ctrl))
    {
      iperf_run_tcp_server(ctrl);
    }
  else
    {
      /* shouldn't happen */

      assert(false);
    }

  printf("iperf exit\n");
  return NULL;
}

static uint32_t iperf_get_buffer_len(FAR struct iperf_ctrl_t *ctrl)
{
  /* A user-specified length (iperf -l/--len) overrides the built-in
   * defaults, so memory-constrained targets can use a smaller traffic
   * buffer instead of failing to allocate the larger built-in default
   * (default: TCP 8K, UDP TX 1472, UDP RX 16K).
   */

  if (ctrl->cfg.len != 0)
    {
      return ctrl->cfg.len;
    }

  if (iperf_is_udp_client(ctrl))
    {
      return IPERF_UDP_TX_LEN;
    }
  else if (iperf_is_udp_server(ctrl))
    {
      return IPERF_UDP_RX_LEN;
    }
  else if (iperf_is_tcp_client(ctrl))
    {
      return IPERF_TCP_TX_LEN;
    }
  else
    {
      return IPERF_TCP_RX_LEN;
    }

  return 0;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: iperf_start
 *
 * Description:
 *   Start iperf task.
 *
 ****************************************************************************/

int iperf_start(FAR struct iperf_cfg_t *cfg)
{
  struct iperf_ctrl_t ctrl;
  struct sched_param param;
#ifdef CONFIG_ENABLE_ALL_SIGNALS
  struct sigaction act;
  struct sigaction oldint;
  struct sigaction oldterm;
  struct sigaction oldpipe;
  struct sigaction oldusr1;
#endif
  pthread_attr_t attr;
  sigset_t oldset;
  sigset_t set;
  int ret;

  if (!cfg)
    {
      return -1;
    }

  memset(&ctrl, 0, sizeof(ctrl));
  memcpy(&ctrl.cfg, cfg, sizeof(*cfg));
  ctrl.buffer_len = iperf_get_buffer_len(&ctrl);
  ctrl.buffer = (FAR uint8_t *)malloc(ctrl.buffer_len);
  if (ctrl.buffer == NULL)
    {
      printf("create buffer: not enough memory\n");
      return -1;
    }

  sem_init(&ctrl.report_wakeup, 0, 0);

  memset(ctrl.buffer, 0, ctrl.buffer_len);
  pthread_attr_init(&attr);
  param.sched_priority = IPERF_TRAFFIC_TASK_PRIORITY;
  pthread_attr_setschedparam(&attr, &param);
  pthread_attr_setstacksize(&attr, IPERF_TRAFFIC_TASK_STACK);

  /* Claim the signals that end a test, for as long as it runs.
   *
   * SIGINT is control-C and SIGTERM is an explicit kill.  SIGPIPE belongs
   * here too: it is raised when writing to a socket whose peer has gone
   * away, which is an ordinary way for a test to end.  SIGUSR1 is the
   * private wake-up used by iperf_stop(); it needs a disposition that does
   * not terminate the task.
   *
   * Dispositions belong to the task group, which is shared with whatever
   * else is running on this console, so the previous ones are put back
   * before returning: "cu", for one, installs its own SIGINT handler to
   * learn when to quit, and losing it leaves the terminal unable to exit.
   */

  /* Block the stop signals here so that only the traffic thread, which
   * unblocks them, can take a process-directed kill().
   */

  iperf_stop_sigset(&set);
  pthread_sigmask(SIG_BLOCK, &set, &oldset);

#ifdef CONFIG_ENABLE_ALL_SIGNALS
  memset(&act, 0, sizeof(act));
  act.sa_sigaction = iperf_stop_handler;
  act.sa_flags = SA_SIGINFO;
  act.sa_user = &ctrl;
  sigemptyset(&act.sa_mask);
  sigaction(SIGINT, &act, &oldint);
  sigaction(SIGTERM, &act, &oldterm);
  sigaction(SIGPIPE, &act, &oldpipe);
  sigaction(SIGUSR1, &act, &oldusr1);
#endif

  ret = -pthread_create(&ctrl.traffic_thread, &attr,
                        iperf_task_traffic, &ctrl);
  pthread_attr_destroy(&attr);

  if (ret == 0)
    {
      pthread_join(ctrl.traffic_thread, NULL);
    }
  else
    {
      printf("iperf_task_traffic: create task failed: %d\n", -ret);
    }

  /* Restore the mask before the dispositions, so a pending stop signal is
   * still handled by iperf_stop_handler while ctrl is valid.
   */

  pthread_sigmask(SIG_SETMASK, &oldset, NULL);
#ifdef CONFIG_ENABLE_ALL_SIGNALS
  sigaction(SIGINT, &oldint, NULL);
  sigaction(SIGTERM, &oldterm, NULL);
  sigaction(SIGPIPE, &oldpipe, NULL);
  sigaction(SIGUSR1, &oldusr1, NULL);
#endif

  free(ctrl.buffer);
  sem_destroy(&ctrl.report_wakeup);
  return ret;
}

/****************************************************************************
 * Name: iperf_stop
 *
 * Description:
 *   Stop iperf task.
 *
 ****************************************************************************/

int iperf_stop(pid_t pid)
{
  int retry;

  if (pid <= 0)
    {
      return -EINVAL;
    }

  /* A signal that lands after the traffic thread checked finish but before
   * it blocked may not wake the following blocking call.  Keep re-sending
   * until the task exits or the retry budget runs out.
   */

  for (retry = 0; retry < IPERF_ABORT_RETRIES; retry++)
    {
      if (kill(pid, SIGUSR1) < 0)
        {
          if (errno == ESRCH)
            {
              return 0;
            }

          return -errno;
        }

      usleep(IPERF_ABORT_RETRY_MSEC * 1000);
    }

  printf("iperf: process %d did not stop\n", pid);
  return -ETIMEDOUT;
}
