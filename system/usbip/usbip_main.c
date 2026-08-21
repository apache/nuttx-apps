/****************************************************************************
 * apps/system/usbip/usbip_main.c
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
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <limits.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

#include <nuttx/usb/usb.h>
#include <nuttx/usb/usbip.h>

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: usbip_usage
 ****************************************************************************/

static void usbip_usage(void)
{
  fprintf(stderr,
    "Usage: usbip <command> [options]\n"
    "\n"
#ifdef CONFIG_USBIP_VHCI
    "  list   -r <host> [-p <port>]        List devices exported by a"
                                          " remote host\n"
    "  attach -r <host> -b <busid> [-p <port>]\n"
    "                                      Import a remote device\n"
    "  detach -P <port>                    Release an imported device\n"
    "  port                                Show the virtual ports\n"
#endif
#ifdef CONFIG_USBIP_STUB
    "  list   -l                           List local exportable devices\n"
    "  unexport -b <busid>                 Disconnect a device's client\n"
    "  server [-p <port>]                  Start serving local devices\n"
#endif
    "\n"
    "<host> is an IPv4 or IPv6 address.  The default TCP port is %d.\n",
    USBIP_PORT);
}

/****************************************************************************
 * Name: usbip_open
 ****************************************************************************/

static int usbip_open(FAR const char *path)
{
  int fd = open(path, O_RDWR | O_CLOEXEC);

  if (fd < 0)
    {
      fd = -errno;
      fprintf(stderr, "usbip: cannot open %s: %d\n", path, -fd);
    }

  return fd;
}

/****************************************************************************
 * Name: usbip_optarg
 *
 * Description:
 *   Return the argument of option 'opt', or NULL if it is not given.
 *
 ****************************************************************************/

static FAR const char *usbip_optarg(int argc, FAR char **argv,
                                    FAR const char *opt)
{
  int i;

  for (i = 0; i + 1 < argc; i++)
    {
      if (strcmp(argv[i], opt) == 0)
        {
          return argv[i + 1];
        }
    }

  return NULL;
}

/****************************************************************************
 * Name: usbip_optnum
 *
 * Description:
 *   Return the argument of option 'opt' as a number of at most 16 bits,
 *   'def' if the option is not given, or -1 if it is not such a number.
 *
 ****************************************************************************/

static int usbip_optnum(int argc, FAR char **argv, FAR const char *opt,
                        int def)
{
  FAR const char *arg = usbip_optarg(argc, argv, opt);
  FAR char *end;
  long val;

  if (arg == NULL)
    {
      return def;
    }

  val = strtol(arg, &end, 10);
  return end != arg && *end == '\0' && val >= 0 && val <= UINT16_MAX ?
         val : -1;
}

/****************************************************************************
 * Name: usbip_ioctl
 *
 * Description:
 *   Issue one ioctl on a device node.
 *
 * Returned Value:
 *   Zero (OK) on success, or a negated errno value.
 *
 ****************************************************************************/

static int usbip_ioctl(FAR const char *path, int cmd, unsigned long arg)
{
  int fd = usbip_open(path);
  int ret;

  if (fd < 0)
    {
      return fd;
    }

  ret = ioctl(fd, cmd, arg) < 0 ? -errno : OK;
  close(fd);
  return ret;
}

/****************************************************************************
 * Name: usbip_speed_str
 ****************************************************************************/

static FAR const char *usbip_speed_str(uint32_t speed)
{
  switch (speed)
    {
      case USB_SPEED_LOW:
        return "1.5";

      case USB_SPEED_FULL:
        return "12";

      case USB_SPEED_HIGH:
        return "480";

      case USB_SPEED_SUPER:
        return "5000";

      case USB_SPEED_SUPER_PLUS:
        return "10000";

      default:
        return "unknown";
    }
}

/****************************************************************************
 * Name: usbip_print_device
 ****************************************************************************/

static void usbip_print_device(FAR const struct usbip_device_s *dev)
{
  int i;

  printf("  %-12s: usb/ip device %04x:%04x\n",
         dev->busid, dev->idvendor, dev->idproduct);
  printf("  %-12s: %s\n", "", dev->path);
  printf("  %-12s: bus %" PRIu32 " dev %" PRIu32 ", %s Mbps, %u"
         " configuration(s), %u interface(s)\n", "",
         dev->busnum, dev->devnum, usbip_speed_str(dev->speed),
         dev->ncfgs, dev->nifs);

  for (i = 0; i < dev->nifs; i++)
    {
      printf("  %-12s: interface %d: class %02x subclass %02x proto %02x\n",
             "", i, dev->ifs[i].iclass, dev->ifs[i].isubclass,
             dev->ifs[i].iproto);
    }

  printf("\n");
}

#ifdef CONFIG_USBIP_VHCI

/****************************************************************************
 * Name: usbip_parse_server
 *
 * Description:
 *   Build the server address from the -r <host> and -p <port> options.
 *
 ****************************************************************************/

static int usbip_parse_server(int argc, FAR char **argv,
                              FAR struct sockaddr_storage *addr)
{
  FAR struct sockaddr_in6 *addr6 = (FAR struct sockaddr_in6 *)addr;
  FAR struct sockaddr_in *addr4 = (FAR struct sockaddr_in *)addr;
  FAR const char *host = usbip_optarg(argc, argv, "-r");
  int port = usbip_optnum(argc, argv, "-p", USBIP_PORT);

  if (host == NULL || port <= 0)
    {
      return -EINVAL;
    }

  memset(addr, 0, sizeof(*addr));

  if (inet_pton(AF_INET, host, &addr4->sin_addr) == 1)
    {
      addr4->sin_family = AF_INET;
      addr4->sin_port   = htons(port);
      return 0;
    }

  if (inet_pton(AF_INET6, host, &addr6->sin6_addr) == 1)
    {
      addr6->sin6_family = AF_INET6;
      addr6->sin6_port   = htons(port);
      return 0;
    }

  return -EINVAL;
}

/****************************************************************************
 * Name: usbip_cmd_list
 ****************************************************************************/

static int usbip_cmd_list(int argc, FAR char **argv)
{
  struct usbip_devlist_s list;
  int ret;
  int i;

  if (usbip_parse_server(argc, argv, &list.addr) < 0)
    {
      usbip_usage();
      return EXIT_FAILURE;
    }

  list.maxdevs = CONFIG_SYSTEM_USBIP_MAXLIST;
  list.devs    = malloc(list.maxdevs * sizeof(struct usbip_device_s));
  if (list.devs == NULL)
    {
      return EXIT_FAILURE;
    }

  ret = usbip_ioctl(USBIP_VHCI_DEVPATH, USBIPIOC_VHCI_DEVLIST,
                    (unsigned long)&list);
  if (ret < 0)
    {
      fprintf(stderr, "usbip: list failed: %d\n", -ret);
      free(list.devs);
      return EXIT_FAILURE;
    }

  printf("Exportable USB devices:\n\n");

  for (i = 0; i < list.ndevs; i++)
    {
      usbip_print_device(&list.devs[i]);
    }

  if (list.ndevs == 0)
    {
      printf("  (none)\n\n");
    }

  free(list.devs);
  return EXIT_SUCCESS;
}

/****************************************************************************
 * Name: usbip_cmd_attach
 ****************************************************************************/

static int usbip_cmd_attach(int argc, FAR char **argv)
{
  struct usbip_attach_s attach;
  FAR const char *busid = usbip_optarg(argc, argv, "-b");
  int ret;

  if (busid == NULL || usbip_parse_server(argc, argv, &attach.addr) < 0)
    {
      usbip_usage();
      return EXIT_FAILURE;
    }

  strlcpy(attach.busid, busid, sizeof(attach.busid));

  ret = usbip_ioctl(USBIP_VHCI_DEVPATH, USBIPIOC_VHCI_ATTACH,
                    (unsigned long)&attach);
  if (ret < 0)
    {
      fprintf(stderr, "usbip: attach failed: %d\n", -ret);
      return EXIT_FAILURE;
    }

  printf("usbip: %s attached to port %d\n", busid, attach.port);
  return EXIT_SUCCESS;
}

/****************************************************************************
 * Name: usbip_cmd_detach
 ****************************************************************************/

static int usbip_cmd_detach(int argc, FAR char **argv)
{
  struct usbip_detach_s detach;
  int ret;

  detach.port = usbip_optnum(argc, argv, "-P", -1);
  if (detach.port < 0)
    {
      usbip_usage();
      return EXIT_FAILURE;
    }

  ret = usbip_ioctl(USBIP_VHCI_DEVPATH, USBIPIOC_VHCI_DETACH,
                    (unsigned long)&detach);
  if (ret < 0)
    {
      fprintf(stderr, "usbip: detach of port %d failed: %d\n",
              detach.port, -ret);
      return EXIT_FAILURE;
    }

  printf("usbip: port %d detached\n", detach.port);
  return EXIT_SUCCESS;
}

/****************************************************************************
 * Name: usbip_cmd_port
 ****************************************************************************/

static int usbip_cmd_port(void)
{
  struct usbip_portinfo_s info;
  int nports;
  int fd;
  int ret;
  int i;

  fd = usbip_open(USBIP_VHCI_DEVPATH);
  if (fd < 0)
    {
      return EXIT_FAILURE;
    }

  ret = ioctl(fd, USBIPIOC_VHCI_NPORTS, (unsigned long)&nports);
  if (ret < 0)
    {
      fprintf(stderr, "usbip: cannot query the port count: %d\n", errno);
      close(fd);
      return EXIT_FAILURE;
    }

  printf("Imported USB devices:\n");

  for (i = 0; i < nports; i++)
    {
      info.port = i;

      ret = ioctl(fd, USBIPIOC_VHCI_PORTINFO, (unsigned long)&info);
      if (ret < 0)
        {
          continue;
        }

      if (info.status == USBIP_PORT_FREE)
        {
          printf("  Port %02d: <free>\n", i);
        }
      else
        {
          printf("  Port %02d: %s at %s Mbps, %04x:%04x, devid %08" PRIx32
                 "\n", i, info.busid, usbip_speed_str(info.speed),
                 info.vid, info.pid, info.devid);
        }
    }

  close(fd);
  return EXIT_SUCCESS;
}

#endif /* CONFIG_USBIP_VHCI */

#ifdef CONFIG_USBIP_STUB

/****************************************************************************
 * Name: usbip_cmd_list_local
 *
 * Description:
 *   List the exportable devices known to the local stub driver.
 *
 ****************************************************************************/

static int usbip_cmd_list_local(void)
{
  struct usbip_devinfo_s info;
  int nslots;
  int fd;
  int ret;
  int i;

  fd = usbip_open(USBIP_STUB_DEVPATH);
  if (fd < 0)
    {
      return EXIT_FAILURE;
    }

  ret = ioctl(fd, USBIPIOC_STUB_NDEVS, (unsigned long)&nslots);
  if (ret < 0)
    {
      close(fd);
      return EXIT_FAILURE;
    }

  printf("Local exportable devices:\n\n");

  for (i = 0; i < nslots; i++)
    {
      info.index = i;

      if (ioctl(fd, USBIPIOC_STUB_DEVINFO, (unsigned long)&info) == 0)
        {
          usbip_print_device(&info.dev);
        }
    }

  close(fd);
  return EXIT_SUCCESS;
}

/****************************************************************************
 * Name: usbip_cmd_unexport
 *
 * Description:
 *   Disconnect the client that imported a local device.
 *
 ****************************************************************************/

static int usbip_cmd_unexport(int argc, FAR char **argv)
{
  FAR const char *name = usbip_optarg(argc, argv, "-b");
  struct usbip_busid_s busid;
  int ret;

  if (name == NULL)
    {
      usbip_usage();
      return EXIT_FAILURE;
    }

  strlcpy(busid.busid, name, sizeof(busid.busid));

  ret = usbip_ioctl(USBIP_STUB_DEVPATH, USBIPIOC_STUB_UNEXPORT,
                    (unsigned long)&busid);
  if (ret < 0)
    {
      fprintf(stderr, "usbip: unexport of '%s' failed: %d\n", name, -ret);
      return EXIT_FAILURE;
    }

  printf("usbip: %s unexported\n", name);
  return EXIT_SUCCESS;
}

/****************************************************************************
 * Name: usbip_cmd_server
 *
 * Description:
 *   Start the stub driver's server.
 *
 ****************************************************************************/

static int usbip_cmd_server(int argc, FAR char **argv)
{
  int port = usbip_optnum(argc, argv, "-p", USBIP_PORT);
  int ret;

  if (port <= 0)
    {
      usbip_usage();
      return EXIT_FAILURE;
    }

  ret = usbip_ioctl(USBIP_STUB_DEVPATH, USBIPIOC_STUB_START, port);
  if (ret < 0)
    {
      fprintf(stderr, "usbip: cannot start the server: %d\n", -ret);
      return EXIT_FAILURE;
    }

  printf("usbip: serving on port %d\n", port);
  return EXIT_SUCCESS;
}

#endif /* CONFIG_USBIP_STUB */

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: main
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  if (argc < 2)
    {
      usbip_usage();
      return EXIT_FAILURE;
    }

#ifdef CONFIG_USBIP_VHCI
  if (strcmp(argv[1], "list") == 0 &&
      (argc < 3 || strcmp(argv[2], "-l") != 0))
    {
      return usbip_cmd_list(argc - 2, &argv[2]);
    }
  else if (strcmp(argv[1], "attach") == 0)
    {
      return usbip_cmd_attach(argc - 2, &argv[2]);
    }
  else if (strcmp(argv[1], "detach") == 0)
    {
      return usbip_cmd_detach(argc - 2, &argv[2]);
    }
  else if (strcmp(argv[1], "port") == 0)
    {
      return usbip_cmd_port();
    }
#endif

#ifdef CONFIG_USBIP_STUB
  if (strcmp(argv[1], "list") == 0 && argc > 2 &&
      strcmp(argv[2], "-l") == 0)
    {
      return usbip_cmd_list_local();
    }
  else if (strcmp(argv[1], "unexport") == 0)
    {
      return usbip_cmd_unexport(argc - 2, &argv[2]);
    }
  else if (strcmp(argv[1], "server") == 0)
    {
      return usbip_cmd_server(argc - 2, &argv[2]);
    }
#endif

  usbip_usage();
  return EXIT_FAILURE;
}
