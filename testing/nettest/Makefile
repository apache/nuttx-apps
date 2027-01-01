############################################################################
# apps/testing/nettest/Makefile
#
# SPDX-License-Identifier: Apache-2.0
#
# Licensed to the Apache Software Foundation (ASF) under one or more
# contributor license agreements.  See the NOTICE file distributed with
# this work for additional information regarding copyright ownership.  The
# ASF licenses this file to you under the Apache License, Version 2.0 (the
# "License"); you may not use this file except in compliance with the
# License.  You may obtain a copy of the License at
#
#   http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS, WITHOUT
# WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.  See the
# License for the specific language governing permissions and limitations
# under the License.
#
############################################################################

include $(APPDIR)/Make.defs

NETTEST_UTILS_DIR := $(APPDIR)/testing/nettest/utils

PRIORITY  = $(CONFIG_TESTING_NET_TEST_PRIORITY)
MODULE    = $(CONFIG_TESTING_NET_TEST)

ifeq ($(CONFIG_TESTING_NET_TEST),y)

CFLAGS += -I$(NETTEST_UTILS_DIR)

ifeq ($(CONFIG_TESTING_NET_TCP),y)
MAINSRC  += tcp/test_tcp.c
PROGNAME += cmocka_net_tcp
CSRCS    += tcp/test_tcp_common.c utils/nettest_tcpserver.c

ifeq ($(CONFIG_NET_IPv4), y)
CSRCS    += tcp/test_tcp_sndlimit.c tcp/test_tcp_closewait.c
CSRCS    += tcp/test_tcp_connect_ipv4.c tcp/test_tcp_bind_listen.c
CSRCS    += tcp/test_tcp_close.c
CSRCS    += tcp/test_tcp_bulk.c
ifeq ($(CONFIG_ARCH_HAVE_FORK),y)
CSRCS    += tcp/test_tcp_process.c
endif
endif

ifeq ($(CONFIG_NET_IPv6), y)
CSRCS    += tcp/test_tcp_connect_ipv6.c tcp/test_tcp_peername.c
endif

ifeq ($(CONFIG_NET_IPv4), y)
CSRCS    += tcp/test_tcp_reset.c tcp/test_tcp_iov.c
CSRCS    += tcp/test_tcp_halfclose.c tcp/test_tcp_backlog.c
CSRCS    += tcp/test_tcp_procfs.c tcp/test_tcp_epoll.c
endif

ifeq ($(CONFIG_NET_IPv4)$(CONFIG_NET_TCP_WRITE_BUFFERS),yy)
CSRCS    += tcp/test_tcp_sndtimeo.c
ifeq ($(CONFIG_NET_UDP),y)
CSRCS    += tcp/test_tcp_pollout.c
endif
endif

endif

ifeq ($(CONFIG_TESTING_NET_UDP),y)
MAINSRC  += udp/test_udp.c
PROGNAME += cmocka_net_udp
CSRCS    += udp/test_udp_common.c udp/test_udp_v6only.c
CSRCS    += udp/test_udp_family.c udp/test_udp_bind.c
CSRCS    += udp/test_udp_epoll.c udp/test_udp_name.c
CSRCS    += udp/test_udp_procfs.c udp/test_udp_rebind.c
endif

ifeq ($(CONFIG_TESTING_NET_LOCAL),y)
MAINSRC  += local/test_local.c
PROGNAME += cmocka_net_local
CSRCS    += local/test_local_common.c local/test_local_scm_rights.c
ifeq ($(CONFIG_NET_LOCAL_STREAM),y)
CSRCS    += local/test_local_scm_close.c
CSRCS    += local/test_local_listen.c local/test_local_pollhup.c
CSRCS    += local/test_local_recv.c
endif
ifeq ($(CONFIG_NET_LOCAL_STREAM)$(CONFIG_NET_SOCKOPTS),yy)
CSRCS    += local/test_local_accept.c
endif
ifeq ($(CONFIG_TESTING_NET_LOCAL_PEERCRED),y)
CSRCS    += local/test_local_peercred.c
endif
endif

ifeq ($(CONFIG_TESTING_NET_LOCAL_DGRAM),y)
MAINSRC  += local/test_local_dgram.c
PROGNAME += cmocka_net_local_dgram
CSRCS    += local/test_local_dgram_common.c local/test_local_dgram_connect.c \
            local/test_local_dgram_poll.c local/test_local_dgram_pollext.c \
            local/test_local_dgram_regress.c local/test_local_dgram_pair.c \
            local/test_local_dgram_wait.c local/test_local_dgram_follow.c
endif

ifeq ($(CONFIG_TESTING_NET_OTHERS),y)
MAINSRC  += others/test_others.c
PROGNAME += cmocka_net_others
CSRCS    += others/test_others_common.c others/test_others_chksum.c
CFLAGS   += -I$(TOPDIR)/net
endif

ifeq ($(CONFIG_TESTING_NET_MCAST),y)
MAINSRC  += mcast/test_mcast.c
PROGNAME += cmocka_net_mcast
CSRCS    += mcast/test_mcast_common.c

ifeq ($(CONFIG_NET_IGMP),y)
CSRCS    += mcast/test_mcast_ipv4.c
endif

ifeq ($(CONFIG_NET_MLD),y)
CSRCS    += mcast/test_mcast_ipv6.c
ifeq ($(CONFIG_NET_TUN),y)
CSRCS    += mcast/test_mcast_mld.c
endif
endif

endif

ifeq ($(CONFIG_TESTING_NET_ICMP),y)
MAINSRC  += icmp/test_icmp.c
PROGNAME += cmocka_net_icmp
ifeq ($(CONFIG_NET_ICMPv6_SOCKET)$(CONFIG_NET_TUN)$(CONFIG_NET_SOCKOPTS),yyy)
CSRCS    += icmp/test_icmp_exthdr.c
endif
endif

ifeq ($(CONFIG_TESTING_NET_HTTP),y)
MAINSRC  += http/test_http.c
PROGNAME += cmocka_net_http
ifneq ($(CONFIG_NETUTILS_WEBCLIENT),)
CSRCS    += http/test_webclient.c
endif
ifneq ($(CONFIG_NETUTILS_HTTPSERVER),)
CSRCS    += http/test_server.c
endif
ifeq ($(CONFIG_NETUTILS_HTTPSERVER_TLS),y)
CSRCS    += http/test_server_tls.c
endif
ifeq ($(CONFIG_NETUTILS_HTTPSERVER_MULTIPART),y)
CSRCS    += http/test_multipart.c
endif
endif

ifeq ($(CONFIG_TESTING_NET_RADIO),y)
MAINSRC  += radio/test_radio.c
PROGNAME += cmocka_net_radio
CSRCS    += radio/test_radio_common.c

ifeq ($(CONFIG_NET_BLUETOOTH),y)
CSRCS    += radio/test_radio_bluetooth.c
endif

ifeq ($(CONFIG_NET_IEEE802154),y)
CSRCS    += radio/test_radio_ieee802154.c
endif

endif

ifeq ($(CONFIG_TESTING_NET_TIMESTAMP),y)
MAINSRC  += timestamp/test_timestamp.c
PROGNAME += cmocka_net_timestamp
CSRCS    += timestamp/test_timestamp_common.c
endif

ifeq ($(CONFIG_TESTING_NET_CAN),y)
MAINSRC  += can/test_can.c
PROGNAME += cmocka_net_can
CSRCS    += can/test_can_bind.c
endif

ifeq ($(CONFIG_TESTING_NET_PKT),y)
MAINSRC  += pkt/test_pkt.c
PROGNAME += cmocka_net_pkt
CSRCS    += pkt/test_pkt_lo.c
endif

ifeq ($(CONFIG_TESTING_NET_TUN),y)
MAINSRC  += tun/test_tun.c
PROGNAME += cmocka_net_tun
CSRCS    += tun/test_tun_tcp.c tun/test_tun_signal.c tun/test_tun_fin.c
CSRCS    += tun/test_tun_neigh.c tun/test_tun_unread.c
endif

ifeq ($(CONFIG_TESTING_NET_BINDTODEV),y)
MAINSRC  += bindtodev/test_bindtodev.c
PROGNAME += cmocka_net_bindtodev
CSRCS    += bindtodev/test_bindtodev_common.c
CSRCS    += bindtodev/test_bindtodev_connect.c
CSRCS    += bindtodev/test_bindtodev_tcp.c bindtodev/test_bindtodev_udp.c
endif

ifeq ($(CONFIG_TESTING_NET_USRSOCK),y)
MAINSRC  += usrsock/test_usrsock.c
PROGNAME += cmocka_net_usrsock
CSRCS    += usrsock/test_usrsock_common.c usrsock/test_usrsock_poll.c
endif

ifeq ($(CONFIG_TESTING_NET_IGMPRAW),y)
MAINSRC  += igmpraw/test_igmpraw.c
PROGNAME += cmocka_net_igmpraw
CSRCS    += igmpraw/test_igmpraw_common.c igmpraw/test_igmpraw_recv.c
CSRCS    += igmpraw/test_igmpraw_multi.c igmpraw/test_igmpraw_close.c
CSRCS    += igmpraw/test_igmpraw_poll.c
CSRCS    += igmpraw/test_igmpraw_send.c
ifeq ($(CONFIG_NET_IPFORWARD_MULTICAST),y)
CSRCS    += igmpraw/test_igmpraw_mroute.c
endif
endif

ifeq ($(CONFIG_TESTING_NET_IGMPPROXY),y)
MAINSRC  += igmpproxy/test_igmpproxy.c
PROGNAME += cmocka_net_igmpproxy
CSRCS    += igmpproxy/test_igmpproxy_common.c
CSRCS    += igmpproxy/test_igmpproxy_member.c
CSRCS    += igmpproxy/test_igmpproxy_querier.c
endif

# One stack size per program: cmocka_net_local_dgram has its own

STACKSIZE = $(foreach p,$(PROGNAME), \
              $(if $(filter cmocka_net_local_dgram,$(p)), \
                $(CONFIG_TESTING_NET_LOCAL_DGRAM_STACKSIZE), \
                $(CONFIG_TESTING_NET_TEST_STACKSIZE)))

endif
include $(APPDIR)/Application.mk
