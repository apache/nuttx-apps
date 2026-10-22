/****************************************************************************
 * apps/system/lsusb/lsusb_desc.c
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

#include <errno.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>

#include <nuttx/usb/cdc.h>
#include <nuttx/usb/hid.h>
#include <nuttx/usb/usb.h>

#include "lsusb.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

/* Column widths of the verbose listing */

#define LSUSB_NAMEWIDTH     19
#define LSUSB_SUBNAMEWIDTH  25

/* wMaxPacketSize: packet size and additional transactions per microframe */

#define LSUSB_MPS_SIZE(m)   ((m) & 0x7ff)
#define LSUSB_MPS_MULT(m)   ((((m) >> 11) & 0x03) + 1)

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct lsusb_name_s
{
  uint8_t         classid;
  uint8_t         subclass;
  uint8_t         protocol;
  FAR const char *name;
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

static const struct lsusb_name_s g_lsusb_classes[] =
{
  { USB_CLASS_AUDIO,                0, 0, "Audio" },
  { USB_CLASS_CDC,                  0, 0, "Communications" },
  { USB_CLASS_HID,                  0, 0, "Human Interface Device" },
  { USB_CLASS_PHYSICAL,             0, 0, "Physical Interface Device" },
  { USB_CLASS_STILL_IMAGE,          0, 0, "Imaging" },
  { USB_CLASS_PRINTER,              0, 0, "Printer" },
  { USB_CLASS_MASS_STORAGE,         0, 0, "Mass Storage" },
  { USB_CLASS_HUB,                  0, 0, "Hub" },
  { USB_CLASS_CDC_DATA,             0, 0, "CDC Data" },
  { USB_CLASS_CSCID,                0, 0, "Chip/SmartCard" },
  { USB_CLASS_CONTENT_SEC,          0, 0, "Content Security" },
  { USB_CLASS_VIDEO,                0, 0, "Video" },
  { 0x0f,                           0, 0, "Personal Healthcare" },
  { 0x10,                           0, 0, "Audio/Video" },
  { 0x11,                           0, 0, "Billboard" },
  { 0x12,                           0, 0, "Type-C Bridge" },
  { 0xdc,                           0, 0, "Diagnostic" },
  { USB_CLASS_WIRELESS_CONTROLLER,  0, 0, "Wireless" },
  { USB_CLASS_MISC,                 0, 0, "Miscellaneous Device" },
  { USB_CLASS_APP_SPEC,             0, 0, "Application Specific Interface" },
  { USB_CLASS_VENDOR_SPEC,          0, 0, "Vendor Specific Class" },
};

static const struct lsusb_name_s g_lsusb_subclasses[] =
{
  { USB_CLASS_AUDIO,        0x01, 0, "Control Device" },
  { USB_CLASS_AUDIO,        0x02, 0, "Streaming" },
  { USB_CLASS_AUDIO,        0x03, 0, "MIDI Streaming" },
  { USB_CLASS_CDC,          0x02, 0, "Abstract (modem)" },
  { USB_CLASS_CDC,          0x06, 0, "Ethernet Networking" },
  { USB_CLASS_CDC,          0x0d, 0, "Network Control Model" },
  { USB_CLASS_CDC,          0x0e, 0, "Mobile Broadband Interface Model" },
  { USB_CLASS_HID,          USBHID_SUBCLASS_BOOTIF, 0,
    "Boot Interface Subclass" },
  { USB_CLASS_MASS_STORAGE, 0x01, 0, "RBC" },
  { USB_CLASS_MASS_STORAGE, 0x02, 0, "MMC-2 (ATAPI)" },
  { USB_CLASS_MASS_STORAGE, 0x04, 0, "Floppy (UFI)" },
  { USB_CLASS_MASS_STORAGE, 0x06, 0, "SCSI" },
  { USB_CLASS_VIDEO,        0x01, 0, "Video Control" },
  { USB_CLASS_VIDEO,        0x02, 0, "Video Streaming" },
};

static const struct lsusb_name_s g_lsusb_protocols[] =
{
  { USB_CLASS_CDC,          0x02, 0x01, "AT-commands (v.25ter)" },
  { USB_CLASS_HID,          USBHID_SUBCLASS_BOOTIF,
    USBHID_PROTOCOL_KEYBOARD, "Keyboard" },
  { USB_CLASS_HID,          USBHID_SUBCLASS_BOOTIF,
    USBHID_PROTOCOL_MOUSE,    "Mouse" },
  { USB_CLASS_MASS_STORAGE, 0x06, 0x50, "Bulk-Only" },
  { USB_CLASS_MASS_STORAGE, 0x06, 0x62, "UAS" },
  { USB_CLASS_HUB,          0x00, 0x00, "Full speed (or root) hub" },
  { USB_CLASS_HUB,          0x00, 0x01, "Single TT" },
  { USB_CLASS_HUB,          0x00, 0x02, "TT per port" },
  { USB_CLASS_MISC,         0x02, 0x01, "Interface Association" },
};

static FAR const char * const g_lsusb_xfertypes[] =
{
  "Control", "Isochronous", "Bulk", "Interrupt"
};

static FAR const char * const g_lsusb_synctypes[] =
{
  "None", "Asynchronous", "Adaptive", "Synchronous"
};

static FAR const char * const g_lsusb_usagetypes[] =
{
  "Data", "Feedback", "Implicit feedback Data", "Reserved"
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: lsusb_name
 *
 * Description:
 *   Look up a class, subclass or protocol name.  A table entry matches on
 *   the fields that are significant for that table: nsig of them, in the
 *   order class, subclass, protocol.
 *
 ****************************************************************************/

static FAR const char *lsusb_name(FAR const struct lsusb_name_s *table,
                                  size_t nentries, int nsig,
                                  uint8_t classid, uint8_t subclass,
                                  uint8_t protocol)
{
  size_t i;

  for (i = 0; i < nentries; i++)
    {
      if (table[i].classid == classid &&
          (nsig < 2 || table[i].subclass == subclass) &&
          (nsig < 3 || table[i].protocol == protocol))
        {
          return table[i].name;
        }
    }

  return NULL;
}

/****************************************************************************
 * Name: lsusb_field
 *
 * Description:
 *   Print one "name value [extra]" line of the verbose listing.
 *
 ****************************************************************************/

static void lsusb_field(int indent, FAR const char *name,
                        FAR const char *value, FAR const char *extra)
{
  printf("%*s%-*s%6s%s%s\n", indent, "", LSUSB_NAMEWIDTH, name, value,
         extra != NULL ? " " : "", extra != NULL ? extra : "");
}

/****************************************************************************
 * Name: lsusb_dec
 ****************************************************************************/

static void lsusb_dec(int indent, FAR const char *name, unsigned int value,
                      FAR const char *extra)
{
  char buf[12];

  snprintf(buf, sizeof(buf), "%u", value);
  lsusb_field(indent, name, buf, extra);
}

/****************************************************************************
 * Name: lsusb_hex8
 ****************************************************************************/

static void lsusb_hex8(int indent, FAR const char *name, uint8_t value)
{
  char buf[8];

  snprintf(buf, sizeof(buf), "0x%02x", value);
  lsusb_field(indent, name, buf, NULL);
}

/****************************************************************************
 * Name: lsusb_hex16
 ****************************************************************************/

static void lsusb_hex16(int indent, FAR const char *name, uint16_t value,
                        FAR const char *extra)
{
  char buf[8];

  snprintf(buf, sizeof(buf), "0x%04x", value);
  lsusb_field(indent, name, buf, extra);
}

/****************************************************************************
 * Name: lsusb_bcd
 ****************************************************************************/

static void lsusb_bcd(int indent, FAR const char *name, uint16_t value)
{
  char buf[8];

  snprintf(buf, sizeof(buf), "%x.%02x", value >> 8, value & 0xff);
  lsusb_field(indent, name, buf, NULL);
}

/****************************************************************************
 * Name: lsusb_strindex
 *
 * Description:
 *   Print a string index.  Only the manufacturer, product and serial
 *   strings are cached by the host stack; other indexes show no text.
 *
 ****************************************************************************/

static void lsusb_strindex(int indent, FAR const char *name, uint8_t index,
                           FAR const char *str)
{
  lsusb_dec(indent, name, index,
            index != 0 && str != NULL && str[0] != '\0' ? str : NULL);
}

/****************************************************************************
 * Name: lsusb_subline
 ****************************************************************************/

static void lsusb_subline(int indent, FAR const char *name,
                          FAR const char *value)
{
  printf("%*s%-*s%s\n", indent, "", LSUSB_SUBNAMEWIDTH, name, value);
}

/****************************************************************************
 * Name: lsusb_hexdump
 ****************************************************************************/

static void lsusb_hexdump(int indent, FAR const uint8_t *p, size_t len)
{
  size_t i;

  printf("%*s** UNRECOGNIZED: ", indent, "");
  for (i = 0; i < len; i++)
    {
      printf(" %02x", p[i]);
    }

  printf("\n");
}

/****************************************************************************
 * Name: lsusb_class_triple
 *
 * Description:
 *   Print a class, subclass and protocol triplet with their names.
 *
 ****************************************************************************/

static void lsusb_class_triple(int indent, FAR const char *classname,
                               FAR const char *subname,
                               FAR const char *protoname, uint8_t classid,
                               uint8_t subclass, uint8_t protocol)
{
  lsusb_dec(indent, classname, classid, lsusb_class_name(classid));
  lsusb_dec(indent, subname, subclass,
            lsusb_name(g_lsusb_subclasses, nitems(g_lsusb_subclasses), 2,
                       classid, subclass, 0));
  lsusb_dec(indent, protoname, protocol,
            lsusb_name(g_lsusb_protocols, nitems(g_lsusb_protocols), 3,
                       classid, subclass, protocol));
}

/****************************************************************************
 * Name: lsusb_print_device
 ****************************************************************************/

static void lsusb_print_device(FAR const struct lsusb_dev_s *dev)
{
  FAR const struct usb_devdesc_s *d = lsusb_devdesc(dev);

  printf("Device Descriptor:\n");
  lsusb_dec(2, "bLength", d->len, NULL);
  lsusb_dec(2, "bDescriptorType", d->type, NULL);
  lsusb_bcd(2, "bcdUSB", lsusb_getle16(d->usb));

  if (d->classid == USB_CLASS_PER_INTERFACE)
    {
      lsusb_dec(2, "bDeviceClass", 0, "(Defined at Interface level)");
      lsusb_dec(2, "bDeviceSubClass", d->subclass, NULL);
      lsusb_dec(2, "bDeviceProtocol", d->protocol, NULL);
    }
  else
    {
      lsusb_class_triple(2, "bDeviceClass", "bDeviceSubClass",
                         "bDeviceProtocol", d->classid, d->subclass,
                         d->protocol);
    }

  lsusb_dec(2, "bMaxPacketSize0", d->mxpacketsize, NULL);
  lsusb_hex16(2, "idVendor", lsusb_getle16(d->vendor), NULL);
  lsusb_hex16(2, "idProduct", lsusb_getle16(d->product), NULL);
  lsusb_bcd(2, "bcdDevice", lsusb_getle16(d->device));
  lsusb_strindex(2, "iManufacturer", d->imfgr, dev->manufacturer);
  lsusb_strindex(2, "iProduct", d->iproduct, dev->product);
  lsusb_strindex(2, "iSerial", d->serno, dev->serial);
  lsusb_dec(2, "bNumConfigurations", d->nconfigs, NULL);
}

/****************************************************************************
 * Name: lsusb_print_config
 ****************************************************************************/

static void lsusb_print_config(FAR const struct usb_cfgdesc_s *c,
                               bool superspeed)
{
  char buf[12];

  printf("  Configuration Descriptor:\n");
  lsusb_dec(4, "bLength", c->len, NULL);
  lsusb_dec(4, "bDescriptorType", c->type, NULL);
  lsusb_hex16(4, "wTotalLength", lsusb_getle16(c->totallen), NULL);
  lsusb_dec(4, "bNumInterfaces", c->ninterfaces, NULL);
  lsusb_dec(4, "bConfigurationValue", c->cfgvalue, NULL);
  lsusb_dec(4, "iConfiguration", c->icfg, NULL);
  lsusb_hex8(4, "bmAttributes", c->attr);

  printf("      %s\n", (c->attr & USB_CONFIG_ATTR_SELFPOWER) != 0 ?
         "Self Powered" : "(Bus Powered)");
  if ((c->attr & USB_CONFIG_ATTR_WAKEUP) != 0)
    {
      printf("      Remote Wakeup\n");
    }

  /* bMaxPower is in 2 mA units, or 8 mA units for SuperSpeed (USB 3.x) */

  snprintf(buf, sizeof(buf), "%umA", c->mxpower * (superspeed ? 8 : 2));
  lsusb_field(4, "MaxPower", buf, NULL);
}

/****************************************************************************
 * Name: lsusb_print_iad
 ****************************************************************************/

static void lsusb_print_iad(FAR const uint8_t *p, size_t len)
{
  FAR const struct usb_iaddesc_s *iad = (FAR const struct usb_iaddesc_s *)p;

  if (len < USB_SIZEOF_IADDESC)
    {
      lsusb_hexdump(4, p, len);
      return;
    }

  printf("    Interface Association:\n");
  lsusb_dec(6, "bLength", iad->len, NULL);
  lsusb_dec(6, "bDescriptorType", iad->type, NULL);
  lsusb_dec(6, "bFirstInterface", iad->firstif, NULL);
  lsusb_dec(6, "bInterfaceCount", iad->nifs, NULL);
  lsusb_class_triple(6, "bFunctionClass", "bFunctionSubClass",
                     "bFunctionProtocol", iad->classid, iad->subclass,
                     iad->protocol);
  lsusb_dec(6, "iFunction", iad->ifunction, NULL);
}

/****************************************************************************
 * Name: lsusb_print_interface
 ****************************************************************************/

static void lsusb_print_interface(FAR const struct usb_ifdesc_s *ifd)
{
  printf("    Interface Descriptor:\n");
  lsusb_dec(6, "bLength", ifd->len, NULL);
  lsusb_dec(6, "bDescriptorType", ifd->type, NULL);
  lsusb_dec(6, "bInterfaceNumber", ifd->ifno, NULL);
  lsusb_dec(6, "bAlternateSetting", ifd->alt, NULL);
  lsusb_dec(6, "bNumEndpoints", ifd->neps, NULL);
  lsusb_class_triple(6, "bInterfaceClass", "bInterfaceSubClass",
                     "bInterfaceProtocol", ifd->classid, ifd->subclass,
                     ifd->protocol);
  lsusb_dec(6, "iInterface", ifd->iif, NULL);
}

/****************************************************************************
 * Name: lsusb_print_endpoint
 ****************************************************************************/

static void lsusb_print_endpoint(FAR const struct usb_epdesc_s *ep)
{
  uint16_t mps = lsusb_getle16(ep->mxpacketsize);
  char xbuf[24];
  char buf[8];

  printf("      Endpoint Descriptor:\n");
  lsusb_dec(8, "bLength", ep->len, NULL);
  lsusb_dec(8, "bDescriptorType", ep->type, NULL);

  snprintf(buf, sizeof(buf), "0x%02x", ep->addr);
  snprintf(xbuf, sizeof(xbuf), " EP %u %s",
           ep->addr & USB_EP_ADDR_NUMBER_MASK,
           (ep->addr & USB_EP_ADDR_DIR_MASK) != 0 ? "IN" : "OUT");
  lsusb_field(8, "bEndpointAddress", buf, xbuf);

  lsusb_dec(8, "bmAttributes", ep->attr, NULL);
  lsusb_subline(10, "Transfer Type",
                g_lsusb_xfertypes[(ep->attr & USB_EP_ATTR_XFERTYPE_MASK) >>
                                  USB_EP_ATTR_XFERTYPE_SHIFT]);
  lsusb_subline(10, "Synch Type",
                g_lsusb_synctypes[(ep->attr & USB_EP_ATTR_SYNC_MASK) >>
                                  USB_EP_ATTR_SYNC_SHIFT]);
  lsusb_subline(10, "Usage Type",
                g_lsusb_usagetypes[(ep->attr & USB_EP_ATTR_USAGE_MASK) >>
                                   USB_EP_ATTR_USAGE_SHIFT]);

  snprintf(xbuf, sizeof(xbuf), " %ux %u bytes", LSUSB_MPS_MULT(mps),
           LSUSB_MPS_SIZE(mps));
  lsusb_hex16(8, "wMaxPacketSize", mps, xbuf);
  lsusb_dec(8, "bInterval", ep->interval, NULL);
}

/****************************************************************************
 * Name: lsusb_print_ss_companion
 ****************************************************************************/

static void lsusb_print_ss_companion(FAR const uint8_t *p, size_t len)
{
  FAR const struct usb_ss_epcompdesc_s *comp =
    (FAR const struct usb_ss_epcompdesc_s *)p;

  if (len < USB_SIZEOF_SS_EPCOMPDESC)
    {
      lsusb_hexdump(8, p, len);
      return;
    }

  printf("        SuperSpeed USB Device Endpoint Companion:\n");
  lsusb_dec(10, "bLength", comp->len, NULL);
  lsusb_dec(10, "bDescriptorType", comp->type, NULL);
  lsusb_dec(10, "bMaxBurst", comp->mxburst, NULL);
  lsusb_hex8(10, "bmAttributes", comp->attr);
  lsusb_dec(10, "wBytesPerInterval", lsusb_getle16(comp->wbytes), NULL);
}

/****************************************************************************
 * Name: lsusb_print_hid
 ****************************************************************************/

static void lsusb_print_hid(FAR const uint8_t *p, size_t len)
{
  FAR const struct usbhid_descriptor_s *hid =
    (FAR const struct usbhid_descriptor_s *)p;
  FAR const uint8_t *d;
  size_t i;

  if (len < sizeof(struct usbhid_descriptor_s))
    {
      lsusb_hexdump(6, p, len);
      return;
    }

  printf("      HID Device Descriptor:\n");
  lsusb_dec(8, "bLength", hid->len, NULL);
  lsusb_dec(8, "bDescriptorType", hid->type, NULL);
  lsusb_bcd(8, "bcdHID", lsusb_getle16(hid->hid));
  lsusb_dec(8, "bCountryCode", hid->country, NULL);
  lsusb_dec(8, "bNumDescriptors", hid->ndesc, NULL);

  /* Each class descriptor is a type byte and a 16-bit length */

  for (i = 0, d = &hid->classdesc;
       i < hid->ndesc && (size_t)(d - p) + 3 <= len;
       i++, d += 3)
    {
      FAR const char *name = NULL;

      if (d[0] == USBHID_DESCTYPE_REPORT)
        {
          name = "Report";
        }
      else if (d[0] == USBHID_DESCTYPE_PHYSICAL)
        {
          name = "Physical";
        }

      lsusb_dec(8, "bDescriptorType", d[0], name);
      lsusb_dec(8, "wDescriptorLength", lsusb_getle16(d + 1), NULL);
    }
}

/****************************************************************************
 * Name: lsusb_print_cdc
 *
 * Description:
 *   Print a CDC class-specific interface descriptor.  Unknown subtypes and
 *   descriptors too short for their subtype are dumped in hex.
 *
 ****************************************************************************/

static void lsusb_print_cdc(FAR const uint8_t *p, size_t len)
{
  char buf[12];
  size_t i;

  if (len < 3)
    {
      lsusb_hexdump(6, p, len);
      return;
    }

  switch (p[2])
    {
      case CDC_DSUBTYPE_HDR:
        {
          FAR const struct cdc_hdr_funcdesc_s *hdr =
            (FAR const struct cdc_hdr_funcdesc_s *)p;

          if (len < SIZEOF_HDR_FUNCDESC)
            {
              break;
            }

          printf("      CDC Header:\n");
          lsusb_bcd(8, "bcdCDC", lsusb_getle16(hdr->cdc));

          return;
        }

      case CDC_DSUBTYPE_CALLMGMT:
        {
          FAR const struct cdc_callmgmt_funcdesc_s *cm =
            (FAR const struct cdc_callmgmt_funcdesc_s *)p;

          if (len < SIZEOF_CALLMGMT_FUNCDESC)
            {
              break;
            }

          printf("      CDC Call Management:\n");
          lsusb_hex8(8, "bmCapabilities", cm->caps);
          lsusb_dec(8, "bDataInterface", cm->ifno, NULL);

          return;
        }

      case CDC_DSUBTYPE_ACM:
        {
          FAR const struct cdc_acm_funcdesc_s *acm =
            (FAR const struct cdc_acm_funcdesc_s *)p;

          if (len < SIZEOF_ACM_FUNCDESC)
            {
              break;
            }

          printf("      CDC ACM:\n");
          lsusb_hex8(8, "bmCapabilities", acm->caps);

          return;
        }

      case CDC_DSUBTYPE_UNION:
        {
          FAR const struct cdc_union_funcdesc_s *un =
            (FAR const struct cdc_union_funcdesc_s *)p;

          if (len < SIZEOF_UNION_FUNCDESC(1))
            {
              break;
            }

          printf("      CDC Union:\n");
          lsusb_dec(8, "bMasterInterface", un->master, NULL);
          for (i = SIZEOF_UNION_FUNCDESC(0); i < len; i++)
            {
              lsusb_dec(8, "bSlaveInterface", p[i], NULL);
            }

          return;
        }

      case CDC_DSUBTYPE_ECM:
        {
          FAR const struct cdc_ecm_funcdesc_s *ecm =
            (FAR const struct cdc_ecm_funcdesc_s *)p;

          if (len < SIZEOF_ECM_FUNCDESC)
            {
              break;
            }

          printf("      CDC Ethernet:\n");
          lsusb_dec(8, "iMacAddress", ecm->mac, NULL);
          snprintf(buf, sizeof(buf), "0x%08" PRIx32,
                   lsusb_getle32(ecm->stats));
          lsusb_field(8, "bmEthernetStatistics", buf, NULL);
          lsusb_dec(8, "wMaxSegmentSize", lsusb_getle16(ecm->maxseg), NULL);
          lsusb_hex16(8, "wNumberMCFilters", lsusb_getle16(ecm->nmcflts),
                      NULL);
          lsusb_dec(8, "bNumberPowerFilters", ecm->npwrflts, NULL);

          return;
        }

      default:
        break;
    }

  lsusb_hexdump(6, p, len);
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: lsusb_class_name
 ****************************************************************************/

FAR const char *lsusb_class_name(uint8_t classid)
{
  return lsusb_name(g_lsusb_classes, nitems(g_lsusb_classes), 1, classid,
                    0, 0);
}

/****************************************************************************
 * Name: lsusb_desc_check
 ****************************************************************************/

int lsusb_desc_check(FAR const uint8_t *desc, size_t len)
{
  FAR const struct usb_devdesc_s *dev =
    (FAR const struct usb_devdesc_s *)desc;
  FAR const struct usb_cfgdesc_s *cfg;
  FAR const uint8_t *p;
  size_t total;
  size_t off;

  if (len < USB_SIZEOF_DEVDESC || dev->len != USB_SIZEOF_DEVDESC ||
      dev->type != USB_DESC_TYPE_DEVICE)
    {
      return -EINVAL;
    }

  if (len == USB_SIZEOF_DEVDESC)
    {
      return OK;
    }

  p   = desc + USB_SIZEOF_DEVDESC;
  cfg = (FAR const struct usb_cfgdesc_s *)p;
  len -= USB_SIZEOF_DEVDESC;

  if (len < USB_SIZEOF_CFGDESC || cfg->len < USB_SIZEOF_CFGDESC ||
      cfg->type != USB_DESC_TYPE_CONFIG)
    {
      return -EINVAL;
    }

  total = lsusb_getle16(cfg->totallen);
  if (total < cfg->len || total > len)
    {
      return -EINVAL;
    }

  for (off = cfg->len; off < total; off += p[off])
    {
      if (total - off < 2 || p[off] < 2 || p[off] > total - off)
        {
          return -EINVAL;
        }
    }

  return OK;
}

/****************************************************************************
 * Name: lsusb_print_verbose
 ****************************************************************************/

void lsusb_print_verbose(FAR const struct lsusb_dev_s *dev)
{
  FAR const struct usb_cfgdesc_s *cfg;
  FAR const uint8_t *base;
  size_t total;
  size_t off;
  int classid = -1;

  lsusb_print_device(dev);
  if (dev->desclen <= USB_SIZEOF_DEVDESC)
    {
      return;
    }

  base  = dev->desc + USB_SIZEOF_DEVDESC;
  cfg   = (FAR const struct usb_cfgdesc_s *)base;
  total = lsusb_getle16(cfg->totallen);

  lsusb_print_config(cfg, lsusb_getle16(lsusb_devdesc(dev)->usb) >= 0x0300);

  for (off = cfg->len; off < total; off += base[off])
    {
      FAR const uint8_t *p = base + off;
      FAR const struct usb_desc_s *d = (FAR const struct usb_desc_s *)p;
      size_t len = d->len;

      switch (d->type)
        {
          case USB_DESC_TYPE_INTERFACEASSOCIATION:
            lsusb_print_iad(p, len);
            break;

          case USB_DESC_TYPE_INTERFACE:
            if (len < USB_SIZEOF_IFDESC)
              {
                lsusb_hexdump(4, p, len);
                break;
              }

            lsusb_print_interface((FAR const struct usb_ifdesc_s *)p);
            classid = ((FAR const struct usb_ifdesc_s *)p)->classid;
            break;

          case USB_DESC_TYPE_ENDPOINT:
            if (len < USB_SIZEOF_EPDESC)
              {
                lsusb_hexdump(6, p, len);
                break;
              }

            lsusb_print_endpoint((FAR const struct usb_epdesc_s *)p);
            break;

          case USB_DESC_TYPE_ENDPOINT_COMPANION:
            lsusb_print_ss_companion(p, len);
            break;

          case USBHID_DESCTYPE_HID:
            if (classid == USB_CLASS_HID)
              {
                lsusb_print_hid(p, len);
              }
            else
              {
                lsusb_hexdump(6, p, len);
              }
            break;

          case USB_DESC_TYPE_CSINTERFACE:
            if (classid == USB_CLASS_CDC)
              {
                lsusb_print_cdc(p, len);
              }
            else
              {
                lsusb_hexdump(6, p, len);
              }
            break;

          default:
            lsusb_hexdump(classid < 0 ? 4 : 6, p, len);
            break;
        }
    }
}
