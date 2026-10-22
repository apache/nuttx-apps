/****************************************************************************
 * apps/system/lsusb/lsusb_main.c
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

#include <sys/param.h>

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "lsusb.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define LSUSB_PROCDIR      CONFIG_SYSTEM_LSUSB_MOUNTPOINT "/usb"
#define LSUSB_DESCMAX      (USB_SIZEOF_DEVDESC + 65535)
#define LSUSB_TREEDEPTH    8
#define LSUSB_ANY          (-1)

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct lsusb_filter_s
{
  int bus;                             /* LSUSB_ANY or the bus number */
  int devnum;                          /* LSUSB_ANY or the device number */
  int vid;                             /* LSUSB_ANY or the vendor ID */
  int pid;                             /* LSUSB_ANY or the product ID */
};

struct lsusb_list_s
{
  FAR struct lsusb_dev_s *devs;        /* Devices found, sorted */
  size_t                  ndevs;       /* Number of valid entries */
  size_t                  nalloc;      /* Number of allocated entries */
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: lsusb_usage
 ****************************************************************************/

static void lsusb_usage(FAR const char *progname)
{
  fprintf(stderr,
          "Usage: %s [options]...\n"
          "List USB devices\n"
          "  -v          Increase verbosity (show descriptors)\n"
          "  -s [[bus]:][devnum]\n"
          "              Show only devices with specified device and/or\n"
          "              bus numbers (in decimal)\n"
          "  -d vendor:[product]\n"
          "              Show only devices with the specified vendor and\n"
          "              product ID numbers (in hexadecimal)\n"
          "  -D file     Selects which descriptors file lsusb will\n"
          "              examine (implies -v)\n"
          "  -t          Dump the physical USB device hierarchy as a tree\n"
          "  -V          Show version of program\n"
          "  -h          Show usage and help\n",
          progname);
}

/****************************************************************************
 * Name: lsusb_parse_num
 *
 * Description:
 *   Parse an optional unsigned number.  An empty string means "any".
 *
 ****************************************************************************/

static int lsusb_parse_num(FAR const char *str, size_t len, int base,
                           unsigned long max, FAR int *out)
{
  char buf[12];
  FAR char *end;
  unsigned long val;

  if (len == 0)
    {
      *out = LSUSB_ANY;
      return OK;
    }

  if (len >= sizeof(buf))
    {
      return -EINVAL;
    }

  memcpy(buf, str, len);
  buf[len] = '\0';

  errno = 0;
  val = strtoul(buf, &end, base);
  if (errno != 0 || *end != '\0' || val > max || buf[0] == '-' ||
      buf[0] == '+')
    {
      return -EINVAL;
    }

  *out = (int)val;
  return OK;
}

/****************************************************************************
 * Name: lsusb_parse_slot
 ****************************************************************************/

static int lsusb_parse_slot(FAR const char *arg,
                            FAR struct lsusb_filter_s *filter)
{
  FAR const char *colon = strchr(arg, ':');

  if (colon == NULL)
    {
      return lsusb_parse_num(arg, strlen(arg), 10, 127, &filter->devnum);
    }

  if (lsusb_parse_num(arg, colon - arg, 10, 255, &filter->bus) < 0)
    {
      return -EINVAL;
    }

  return lsusb_parse_num(colon + 1, strlen(colon + 1), 10, 127,
                         &filter->devnum);
}

/****************************************************************************
 * Name: lsusb_parse_id
 ****************************************************************************/

static int lsusb_parse_id(FAR const char *arg,
                          FAR struct lsusb_filter_s *filter)
{
  FAR const char *colon = strchr(arg, ':');

  if (colon == NULL)
    {
      return -EINVAL;
    }

  if (lsusb_parse_num(arg, colon - arg, 16, 0xffff, &filter->vid) < 0)
    {
      return -EINVAL;
    }

  return lsusb_parse_num(colon + 1, strlen(colon + 1), 16, 0xffff,
                         &filter->pid);
}

/****************************************************************************
 * Name: lsusb_read_attr
 *
 * Description:
 *   Read one attribute file of a /proc/usb device directory into buf,
 *   without its newline.
 *
 ****************************************************************************/

static int lsusb_read_attr(FAR const char *dir, FAR const char *attr,
                           FAR char *buf, size_t size)
{
  char path[PATH_MAX];
  ssize_t nread;
  int fd;

  snprintf(path, sizeof(path), "%s/%s", dir, attr);
  fd = open(path, O_RDONLY);
  if (fd < 0)
    {
      buf[0] = '\0';
      return -errno;
    }

  nread = read(fd, buf, size - 1);
  close(fd);

  if (nread < 0)
    {
      buf[0] = '\0';
      return -errno;
    }

  buf[nread] = '\0';
  buf[strcspn(buf, "\r\n")] = '\0';
  return OK;
}

/****************************************************************************
 * Name: lsusb_read_info
 *
 * Description:
 *   Read the attributes of one /proc/usb device directory into dev.
 *   The strings are optional; the other attributes are always present.
 *
 ****************************************************************************/

static int lsusb_read_info(FAR const char *dir, FAR struct lsusb_dev_s *dev)
{
  char num[12];
  int ret;

  ret = lsusb_read_attr(dir, "busnum", num, sizeof(num));
  if (ret < 0)
    {
      return ret;
    }

  dev->bus = atoi(num);

  ret = lsusb_read_attr(dir, "devnum", num, sizeof(num));
  if (ret < 0)
    {
      return ret;
    }

  dev->devnum = atoi(num);

  ret = lsusb_read_attr(dir, "devpath", dev->devpath, sizeof(dev->devpath));
  if (ret < 0)
    {
      return ret;
    }

  lsusb_read_attr(dir, "speed", dev->speed, sizeof(dev->speed));
  lsusb_read_attr(dir, "manufacturer", dev->manufacturer,
                  sizeof(dev->manufacturer));
  lsusb_read_attr(dir, "product", dev->product, sizeof(dev->product));
  lsusb_read_attr(dir, "serial", dev->serial, sizeof(dev->serial));
  return OK;
}

/****************************************************************************
 * Name: lsusb_read_desc
 *
 * Description:
 *   Read and validate a descriptors file.  On success dev->desc is a
 *   malloc()ed copy that the caller frees.
 *
 ****************************************************************************/

static int lsusb_read_desc(FAR const char *path,
                           FAR struct lsusb_dev_s *dev)
{
  FAR uint8_t *buf = NULL;
  size_t size = 0;
  size_t len = 0;
  ssize_t nread;
  int ret = OK;
  int fd;

  fd = open(path, O_RDONLY);
  if (fd < 0)
    {
      return -errno;
    }

  for (; ; )
    {
      if (len == size)
        {
          FAR uint8_t *tmp;

          if (size >= LSUSB_DESCMAX)
            {
              ret = -EFBIG;
              break;
            }

          size = size == 0 ? 256 : size * 2;
          tmp = realloc(buf, size);
          if (tmp == NULL)
            {
              ret = -ENOMEM;
              break;
            }

          buf = tmp;
        }

      nread = read(fd, buf + len, size - len);
      if (nread < 0)
        {
          ret = -errno;
          break;
        }
      else if (nread == 0)
        {
          break;
        }

      len += nread;
    }

  close(fd);

  if (ret == OK)
    {
      ret = lsusb_desc_check(buf, len);
    }

  if (ret < 0)
    {
      free(buf);
      return ret;
    }

  dev->desc    = buf;
  dev->desclen = len;
  return OK;
}

/****************************************************************************
 * Name: lsusb_compare
 ****************************************************************************/

static int lsusb_compare(FAR const void *a, FAR const void *b)
{
  FAR const struct lsusb_dev_s *da = a;
  FAR const struct lsusb_dev_s *db = b;

  if (da->bus != db->bus)
    {
      return da->bus - db->bus;
    }

  return da->devnum - db->devnum;
}

/****************************************************************************
 * Name: lsusb_free
 ****************************************************************************/

static void lsusb_free(FAR struct lsusb_list_s *list)
{
  size_t i;

  for (i = 0; i < list->ndevs; i++)
    {
      free(list->devs[i].desc);
    }

  free(list->devs);
  list->devs   = NULL;
  list->ndevs  = 0;
  list->nalloc = 0;
}

/****************************************************************************
 * Name: lsusb_scan
 *
 * Description:
 *   Collect every device listed under /proc/usb, sorted by bus and device
 *   number.
 *
 ****************************************************************************/

static int lsusb_scan(FAR struct lsusb_list_s *list)
{
  FAR struct dirent *entry;
  FAR DIR *dir;
  char path[PATH_MAX];
  int ret = OK;

  /* The directory only exists while a device is attached */

  dir = opendir(LSUSB_PROCDIR);
  if (dir == NULL)
    {
      ret = -errno;
      if (ret == -ENOENT)
        {
          return OK;
        }

      fprintf(stderr, "lsusb: cannot open %s: %s\n", LSUSB_PROCDIR,
              strerror(-ret));
      return ret;
    }

  while ((entry = readdir(dir)) != NULL)
    {
      FAR struct lsusb_dev_s *tmp;
      FAR struct lsusb_dev_s *dev;

      if (entry->d_name[0] == '.')
        {
          continue;
        }

      if (list->ndevs == list->nalloc)
        {
          size_t nalloc = list->nalloc == 0 ? 8 : list->nalloc * 2;

          tmp = realloc(list->devs, nalloc * sizeof(*tmp));
          if (tmp == NULL)
            {
              ret = -ENOMEM;
              break;
            }

          list->devs   = tmp;
          list->nalloc = nalloc;
        }

      dev = &list->devs[list->ndevs];
      memset(dev, 0, sizeof(*dev));

      /* A device unplugged during the scan simply drops out */

      snprintf(path, sizeof(path), "%s/%s", LSUSB_PROCDIR, entry->d_name);
      if (lsusb_read_info(path, dev) < 0)
        {
          continue;
        }

      snprintf(path, sizeof(path), "%s/%s/descriptors", LSUSB_PROCDIR,
               entry->d_name);
      if (lsusb_read_desc(path, dev) < 0)
        {
          continue;
        }

      list->ndevs++;
    }

  closedir(dir);

  if (ret < 0)
    {
      lsusb_free(list);
      return ret;
    }

  if (list->ndevs > 1)
    {
      qsort(list->devs, list->ndevs, sizeof(*list->devs), lsusb_compare);
    }

  return OK;
}

/****************************************************************************
 * Name: lsusb_match
 ****************************************************************************/

static bool lsusb_match(FAR const struct lsusb_dev_s *dev,
                        FAR const struct lsusb_filter_s *filter)
{
  return (filter->bus == LSUSB_ANY || filter->bus == dev->bus) &&
         (filter->devnum == LSUSB_ANY || filter->devnum == dev->devnum) &&
         (filter->vid == LSUSB_ANY ||
          filter->vid == lsusb_getle16(lsusb_devdesc(dev)->vendor)) &&
         (filter->pid == LSUSB_ANY ||
          filter->pid == lsusb_getle16(lsusb_devdesc(dev)->product));
}

/****************************************************************************
 * Name: lsusb_print_line
 ****************************************************************************/

static void lsusb_print_line(FAR const struct lsusb_dev_s *dev)
{
  printf("Bus %03d Device %03d: ID %04x:%04x", dev->bus, dev->devnum,
         lsusb_getle16(lsusb_devdesc(dev)->vendor),
         lsusb_getle16(lsusb_devdesc(dev)->product));

  if (dev->manufacturer[0] != '\0')
    {
      printf(" %s", dev->manufacturer);
    }

  if (dev->product[0] != '\0')
    {
      printf(" %s", dev->product);
    }

  printf("\n");
}

/****************************************************************************
 * Name: lsusb_last_port
 ****************************************************************************/

static FAR const char *lsusb_last_port(FAR const char *devpath)
{
  FAR const char *dot = strrchr(devpath, '.');

  return dot != NULL ? dot + 1 : devpath;
}

/****************************************************************************
 * Name: lsusb_is_child
 *
 * Description:
 *   Test whether child is attached to a port of the hub dev: its port path
 *   is the hub's with one more port number.
 *
 ****************************************************************************/

static bool lsusb_is_child(FAR const struct lsusb_dev_s *dev,
                           FAR const struct lsusb_dev_s *child)
{
  size_t len = strlen(dev->devpath);

  return child->bus == dev->bus &&
         strncmp(child->devpath, dev->devpath, len) == 0 &&
         child->devpath[len] == '.' &&
         strchr(child->devpath + len + 1, '.') == NULL;
}

/****************************************************************************
 * Name: lsusb_tree_device
 *
 * Description:
 *   Print one device of the tree, one line per interface, then the devices
 *   attached to it if it is a hub.
 *
 ****************************************************************************/

static void lsusb_tree_device(FAR const struct lsusb_list_s *list,
                              FAR const struct lsusb_dev_s *dev, int depth)
{
  FAR const struct usb_cfgdesc_s *cfg;
  FAR const uint8_t *base;
  FAR const char *name;
  size_t total;
  size_t off;
  bool printed = false;
  size_t i;
  int indent = 4 + 4 * depth;

  if (dev->desclen > USB_SIZEOF_DEVDESC)
    {
      base  = dev->desc + USB_SIZEOF_DEVDESC;
      cfg   = (FAR const struct usb_cfgdesc_s *)base;
      total = lsusb_getle16(cfg->totallen);

      for (off = cfg->len; off < total; off += base[off])
        {
          FAR const struct usb_ifdesc_s *ifd =
            (FAR const struct usb_ifdesc_s *)(base + off);

          /* One line per interface, ignoring alternate settings */

          if (ifd->type != USB_DESC_TYPE_INTERFACE ||
              ifd->len < USB_SIZEOF_IFDESC || ifd->alt != 0)
            {
              continue;
            }

          name = lsusb_class_name(ifd->classid);
          printf("%*s|__ Port %s: Dev %d, If %u, Class=%s, %sM\n",
                 indent, "", lsusb_last_port(dev->devpath), dev->devnum,
                 ifd->ifno, name != NULL ? name : "[unknown]", dev->speed);
          printed = true;
        }
    }

  if (!printed)
    {
      name = lsusb_class_name(lsusb_devdesc(dev)->classid);
      printf("%*s|__ Port %s: Dev %d, Class=%s, %sM\n", indent, "",
             lsusb_last_port(dev->devpath), dev->devnum,
             name != NULL ? name : "[unknown]", dev->speed);
    }

  if (depth + 1 >= LSUSB_TREEDEPTH)
    {
      return;
    }

  for (i = 0; i < list->ndevs; i++)
    {
      FAR const struct lsusb_dev_s *child = &list->devs[i];

      if (lsusb_is_child(dev, child))
        {
          lsusb_tree_device(list, child, depth + 1);
        }
    }
}

/****************************************************************************
 * Name: lsusb_tree
 ****************************************************************************/

static void lsusb_tree(FAR const struct lsusb_list_s *list)
{
  int lastbus = LSUSB_ANY;
  size_t i;
  size_t j;

  for (i = 0; i < list->ndevs; i++)
    {
      int bus = list->devs[i].bus;

      if (bus == lastbus)
        {
          continue;
        }

      lastbus = bus;
      printf("/:  Bus %03d\n", bus);

      for (j = i; j < list->ndevs && list->devs[j].bus == bus; j++)
        {
          if (strchr(list->devs[j].devpath, '.') == NULL)
            {
              lsusb_tree_device(list, &list->devs[j], 0);
            }
        }
    }
}

/****************************************************************************
 * Name: lsusb_dump_file
 *
 * Description:
 *   Decode a descriptors file given with -D.
 *
 ****************************************************************************/

static int lsusb_dump_file(FAR const char *path)
{
  struct lsusb_dev_s dev;
  FAR const char *slash;
  char dir[PATH_MAX];
  int ret;

  memset(&dev, 0, sizeof(dev));

  ret = lsusb_read_desc(path, &dev);
  if (ret < 0)
    {
      fprintf(stderr, "lsusb: cannot decode %s: %s\n", path,
              strerror(-ret));
      return EXIT_FAILURE;
    }

  /* The strings live next to a /proc/usb descriptors file; a copy
   * elsewhere decodes without them.
   */

  slash = strrchr(path, '/');
  if (slash != NULL && strcmp(slash + 1, "descriptors") == 0)
    {
      snprintf(dir, sizeof(dir), "%.*s", (int)(slash - path), path);
      lsusb_read_info(dir, &dev);
    }

  printf("Device: ID %04x:%04x", lsusb_getle16(lsusb_devdesc(&dev)->vendor),
         lsusb_getle16(lsusb_devdesc(&dev)->product));
  if (dev.manufacturer[0] != '\0')
    {
      printf(" %s", dev.manufacturer);
    }

  if (dev.product[0] != '\0')
    {
      printf(" %s", dev.product);
    }

  printf("\n");
  lsusb_print_verbose(&dev);
  free(dev.desc);
  return EXIT_SUCCESS;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  struct lsusb_filter_s filter =
  {
    LSUSB_ANY, LSUSB_ANY, LSUSB_ANY, LSUSB_ANY
  };

  struct lsusb_list_s list =
  {
    NULL, 0, 0
  };

  FAR const char *file = NULL;
  bool verbose = false;
  bool tree = false;
  bool found = false;
  size_t i;
  int option;

  while ((option = getopt(argc, argv, "vs:d:D:tVh")) != ERROR)
    {
      switch (option)
        {
          case 'v':
            verbose = true;
            break;

          case 's':
            if (lsusb_parse_slot(optarg, &filter) < 0)
              {
                fprintf(stderr, "lsusb: invalid -s argument: %s\n", optarg);
                lsusb_usage(argv[0]);
                return EXIT_FAILURE;
              }
            break;

          case 'd':
            if (lsusb_parse_id(optarg, &filter) < 0)
              {
                fprintf(stderr, "lsusb: invalid -d argument: %s\n", optarg);
                lsusb_usage(argv[0]);
                return EXIT_FAILURE;
              }
            break;

          case 'D':
            file = optarg;
            break;

          case 't':
            tree = true;
            break;

          case 'V':
            printf("lsusb (NuttX)\n");
            return EXIT_SUCCESS;

          case 'h':
            lsusb_usage(argv[0]);
            return EXIT_SUCCESS;

          default:
            lsusb_usage(argv[0]);
            return EXIT_FAILURE;
        }
    }

  if (optind < argc)
    {
      lsusb_usage(argv[0]);
      return EXIT_FAILURE;
    }

  if (file != NULL)
    {
      return lsusb_dump_file(file);
    }

  if (lsusb_scan(&list) < 0)
    {
      return EXIT_FAILURE;
    }

  if (tree)
    {
      lsusb_tree(&list);
      lsusb_free(&list);
      return EXIT_SUCCESS;
    }

  for (i = 0; i < list.ndevs; i++)
    {
      FAR const struct lsusb_dev_s *dev = &list.devs[i];

      if (!lsusb_match(dev, &filter))
        {
          continue;
        }

      found = true;
      if (verbose)
        {
          printf("\n");
        }

      lsusb_print_line(dev);
      if (verbose)
        {
          lsusb_print_verbose(dev);
        }
    }

  lsusb_free(&list);

  /* As on Linux, a filter that selects nothing is a failure */

  if (!found && (filter.bus != LSUSB_ANY || filter.devnum != LSUSB_ANY ||
                 filter.vid != LSUSB_ANY || filter.pid != LSUSB_ANY))
    {
      return EXIT_FAILURE;
    }

  return EXIT_SUCCESS;
}
