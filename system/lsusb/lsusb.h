/****************************************************************************
 * apps/system/lsusb/lsusb.h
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

#ifndef __APPS_SYSTEM_LSUSB_LSUSB_H
#define __APPS_SYSTEM_LSUSB_LSUSB_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <stddef.h>
#include <stdint.h>

#include <nuttx/usb/usb.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define LSUSB_STRMAX    128
#define LSUSB_PORTMAX   32
#define LSUSB_SPEEDMAX  12

/****************************************************************************
 * Public Types
 ****************************************************************************/

/* One device as described by its /proc/usb entry */

struct lsusb_dev_s
{
  int          bus;                          /* Bus number */
  int          devnum;                       /* Device number */
  char         devpath[LSUSB_PORTMAX];       /* Port path, e.g. "1.4" */
  char         speed[LSUSB_SPEEDMAX];        /* Speed in Mbit/s, e.g. "480" */
  char         manufacturer[LSUSB_STRMAX];
  char         product[LSUSB_STRMAX];
  char         serial[LSUSB_STRMAX];
  FAR uint8_t *desc;                         /* Device + config descriptor */
  size_t       desclen;                      /* Length of desc */
};

/****************************************************************************
 * Inline Functions
 ****************************************************************************/

static inline uint16_t lsusb_getle16(FAR const uint8_t *val)
{
  return (uint16_t)(val[0] | (val[1] << 8));
}

static inline uint32_t lsusb_getle32(FAR const uint8_t *val)
{
  return (uint32_t)lsusb_getle16(val) |
         ((uint32_t)lsusb_getle16(val + 2) << 16);
}

static inline FAR const struct usb_devdesc_s *
lsusb_devdesc(FAR const struct lsusb_dev_s *dev)
{
  return (FAR const struct usb_devdesc_s *)dev->desc;
}

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

/****************************************************************************
 * Name: lsusb_desc_check
 *
 * Description:
 *   Validate that a buffer holds a device descriptor, optionally followed
 *   by one complete configuration descriptor whose sub-descriptors all fit
 *   inside wTotalLength.
 *
 * Input Parameters:
 *   desc - The descriptor buffer.
 *   len  - The length of desc.
 *
 * Returned Value:
 *   OK on success; -EINVAL if the buffer is malformed.
 *
 ****************************************************************************/

int lsusb_desc_check(FAR const uint8_t *desc, size_t len);

/****************************************************************************
 * Name: lsusb_class_name
 *
 * Description:
 *   Return the USB-IF name of a base class code.
 *
 * Input Parameters:
 *   classid - The class code.
 *
 * Returned Value:
 *   The name, or NULL if the class is not known.
 *
 ****************************************************************************/

FAR const char *lsusb_class_name(uint8_t classid);

/****************************************************************************
 * Name: lsusb_print_verbose
 *
 * Description:
 *   Print the full decode of a device validated by lsusb_desc_check().
 *
 * Input Parameters:
 *   dev - The device to print.
 *
 ****************************************************************************/

void lsusb_print_verbose(FAR const struct lsusb_dev_s *dev);

#endif /* __APPS_SYSTEM_LSUSB_LSUSB_H */
