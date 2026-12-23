/****************************************************************************
 * apps/boot/mcuboot/mcuboot_smp.c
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

/* "mcuboot smp": an SMP (MCUmgr) server on the console, for the image
 * management of MCUmgr clients (mcumgr, smpmgr, smpclient).
 *
 * The command takes the console, as rz and sz do: the client types
 * "mcuboot smp" at the NSH prompt and then sends its requests.  The console
 * is in raw mode while the command runs, and NSH gets it back on Ctrl-C,
 * when no input arrives for CONFIG_MCUBOOT_COMMAND_SMP_IDLE seconds, or
 * when the console closes.
 *
 * Transport: the SMP serial (console) framing of MCUmgr.  A packet is
 * [length BE16][SMP header + CBOR][CRC16-XMODEM BE16], base64 encoded in
 * lines that start with 0x06 0x09 (first line) or 0x04 0x14 (next lines)
 * and end with a newline.
 *
 * Groups:
 *   OS     echo (0), reset (5), MCUmgr parameters (6)
 *   image  state (0): list, test, confirm; upload (1); erase (5)
 *
 * An upload goes to the secondary slot of the image that the request names
 * (image 0 when it names none).  At its end the SHA-256 of the whole file is
 * compared with the one the client sent and the image must have its TLV
 * area; MCUboot checks the signature at the next boot.
 *
 * The slots of the image erase request are numbered as in Zephyr: slot
 * 2n is the primary and slot 2n + 1 the secondary slot of image n.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <errno.h>
#include <inttypes.h>
#include <poll.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

#include <sys/boardctl.h>

#include <nuttx/crc16.h>

#include <netutils/base64.h>

#include <bootutil/bootutil_public.h>
#include <bootutil/crypto/sha.h>
#include <bootutil/image.h>
#include <flash_map_backend/flash_map_backend.h>
#include <sysflash/sysflash.h>

#include "mcuboot_smp.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

/* Decoded request, length and CRC included: the advertised buf_size */

#define SMP_BUF_SIZE          CONFIG_MCUBOOT_COMMAND_SMP_BUFSIZE
#define SMP_TX_SIZE           512   /* Largest response */
#define SMP_HDR_SIZE          8
#define SMP_LINE_DATA         124   /* base64 characters per output line */
#define SMP_LINE_BYTES        (SMP_LINE_DATA / 4 * 3)
#define SMP_LINE_MAX          512   /* Longest console line taken */
#define SMP_READ_SIZE         128   /* Console bytes read at a time */
#define SMP_SHA_SIZE          32
#define SMP_CTRL_C            0x03

#define SMP_OP_READ           0
#define SMP_OP_WRITE          2

#define SMP_GRP_OS            0
#define SMP_GRP_IMG           1

#define SMP_OS_ECHO           0
#define SMP_OS_RESET          5
#define SMP_OS_PARAMS         6

#define SMP_IMG_STATE         0
#define SMP_IMG_UPLOAD        1
#define SMP_IMG_ERASE         5

/* The largest write unit of a slot (flash_area_align()): the 32-byte ECC
 * words of the internal flash of the STM32H7 and GD32H7
 */

#define SMP_WRITE_ALIGN_MAX   32

#define MGMT_EOK              0
#define MGMT_EUNKNOWN         1
#define MGMT_EINVAL           3
#define MGMT_ENOENT           5
#define MGMT_EBADSTATE        6
#define MGMT_EMSGSIZE         7
#define MGMT_ENOTSUP          8

/* Image group errors.  A handler returns IMG_ERR(x): an SMP version 2
 * client gets {"err": {"group": 1, "rc": x}}, a version 1 client the
 * generic MGMT_EINVAL.
 */

#define IMG_ERR(x)              (0x100 | (x))
#define IMG_ERR_NO_IMAGE        3
#define IMG_ERR_NO_TLVS         4
#define IMG_ERR_FLASH_OPEN      10
#define IMG_ERR_FLASH_ERASE     11
#define IMG_ERR_FLASH_WRITE     12
#define IMG_ERR_INVALID_SLOT    14
#define IMG_ERR_INVALID_LENGTH  21
#define IMG_ERR_INVALID_HEADER  23
#define IMG_ERR_INVALID_HASH    24
#define IMG_ERR_TOO_LARGE       30
#define IMG_ERR_DATA_OVERRUN    31

#define CBOR_MAX_DEPTH        4
#define CBOR_NULL             0xf6  /* Simple value 22 */

/* The slots of all the images: slot 2n and 2n + 1 belong to image n */

#define SMP_SLOTS             (2 * MCUBOOT_IMAGE_NUMBER)
#define SMP_SLOT_ID(s)        ((s) % 2 == 0 ?                          \
                               FLASH_AREA_IMAGE_PRIMARY((s) / 2) :     \
                               FLASH_AREA_IMAGE_SECONDARY((s) / 2))

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct cbor_rd_s
{
  FAR const uint8_t *p;
  FAR const uint8_t *end;
};

struct cbor_wr_s
{
  FAR uint8_t *p;
  FAR uint8_t *end;
  bool overflow;
};

/* A CBOR string of a request (it points into the request) */

struct cbor_str_s
{
  FAR const uint8_t *ptr;
  size_t len;
  bool present;
};

struct smp_slot_s
{
  bool valid;
  bool has_hash;
  char version[32];
  uint8_t hash[SMP_SHA_SIZE];
};

struct mcuboot_smp_s
{
  /* The console input and the line being read */

  char input[SMP_READ_SIZE];
  char line[SMP_LINE_MAX];
  size_t linelen;
  bool overflow;

  /* The request being reassembled: [length BE16][packet][CRC BE16] */

  uint8_t rx[SMP_BUF_SIZE];
  size_t rxlen;
  bool rxactive;

  /* The response */

  uint8_t tx[SMP_TX_SIZE];
  uint8_t frame[2 + SMP_TX_SIZE + 2];
  char out[SMP_LINE_DATA + 4];

  /* The upload in progress */

  FAR const struct flash_area *fa;
  uint32_t uplen;
  uint32_t upoff;
  uint8_t upsha[SMP_SHA_SIZE];
  bool uphassha;
  uint8_t upbuf[SMP_WRITE_ALIGN_MAX]; /* Start of a write unit, not written */
  uint32_t upbuflen;

  bool reset;                       /* Reset after the response */
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/* CBOR reader */

static size_t cbor_left(FAR const struct cbor_rd_s *c)
{
  return c->end - c->p;
}

/* One head (major type and argument) */

static int cbor_head(FAR struct cbor_rd_s *c, FAR uint8_t *major,
                     FAR uint64_t *val, FAR bool *indef)
{
  uint8_t ib;
  uint8_t ai;
  int n;
  int i;

  if (c->p >= c->end)
    {
      return -1;
    }

  ib     = *c->p++;
  *major = ib >> 5;
  ai     = ib & 0x1f;
  *indef = false;

  if (ai < 24)
    {
      *val = ai;
      return 0;
    }

  if (ai == 31)
    {
      *indef = true;
      *val   = 0;
      return 0;
    }

  if (ai > 27)
    {
      return -1;
    }

  n = 1 << (ai - 24);
  if (cbor_left(c) < n)
    {
      return -1;
    }

  *val = 0;
  for (i = 0; i < n; i++)
    {
      *val = (*val << 8) | *c->p++;
    }

  return 0;
}

static int cbor_skip(FAR struct cbor_rd_s *c, int depth)
{
  uint64_t val;
  uint64_t i;
  uint8_t major;
  bool indef;

  if (depth > CBOR_MAX_DEPTH || cbor_head(c, &major, &val, &indef) < 0)
    {
      return -1;
    }

  switch (major)
    {
      case 0:
      case 1:
        return 0;

      case 2:
      case 3:
        if (indef || val > cbor_left(c))
          {
            return -1;
          }

        c->p += val;
        return 0;

      case 4:
      case 5:
        if (indef)
          {
            while (c->p < c->end && *c->p != 0xff)
              {
                if (cbor_skip(c, depth + 1) < 0 ||
                    (major == 5 && cbor_skip(c, depth + 1) < 0))
                  {
                    return -1;
                  }
              }

            if (c->p >= c->end)
              {
                return -1;
              }

            c->p++;
            return 0;
          }

        if (val > cbor_left(c))
          {
            return -1;              /* Each item takes one byte or more */
          }

        if (major == 5)
          {
            val *= 2;
          }

        for (i = 0; i < val; i++)
          {
            if (cbor_skip(c, depth + 1) < 0)
              {
                return -1;
              }
          }

        return 0;

      case 6:
        return cbor_skip(c, depth + 1);

      default:                      /* 7: simple values and floats */
        return indef ? -1 : 0;
    }
}

/* The next key of a map: a text string.  Returns 1 with a key, 0 at the
 * end of the map, -1 on an error.  'left' counts the pairs of a map of
 * definite length (-1: indefinite length).
 */

static int cbor_key(FAR struct cbor_rd_s *c, FAR int64_t *left,
                    FAR struct cbor_str_s *key)
{
  uint64_t val;
  uint8_t major;
  bool indef;

  if (*left == 0)
    {
      return 0;
    }

  if (*left < 0 && c->p < c->end && *c->p == 0xff)
    {
      c->p++;
      return 0;
    }

  if (cbor_head(c, &major, &val, &indef) < 0 || major != 3 || indef ||
      val > cbor_left(c))
    {
      return -1;
    }

  key->ptr     = c->p;
  key->len     = val;
  key->present = true;
  c->p += val;
  if (*left > 0)
    {
      (*left)--;
    }

  return 1;
}

static bool cbor_key_is(FAR const struct cbor_str_s *key,
                        FAR const char *name)
{
  return key->len == strlen(name) && memcmp(key->ptr, name, key->len) == 0;
}

static int cbor_uint(FAR struct cbor_rd_s *c, FAR uint64_t *val)
{
  uint8_t major;
  bool indef;

  if (cbor_head(c, &major, val, &indef) < 0 || major != 0)
    {
      return -1;
    }

  return 0;
}

static int cbor_str(FAR struct cbor_rd_s *c, uint8_t want,
                    FAR struct cbor_str_s *str)
{
  uint64_t val;
  uint8_t major;
  bool indef;

  if (cbor_head(c, &major, &val, &indef) < 0 || major != want || indef ||
      val > cbor_left(c))
    {
      return -1;
    }

  str->ptr     = c->p;
  str->len     = val;
  str->present = true;
  c->p += val;
  return 0;
}

static int cbor_bool(FAR struct cbor_rd_s *c, FAR bool *val)
{
  if (c->p >= c->end || (*c->p != 0xf4 && *c->p != 0xf5))
    {
      return -1;
    }

  *val = *c->p++ == 0xf5;
  return 0;
}

/* Open the request map: 'left' gets its number of pairs (-1: indefinite) */

static int cbor_map(FAR struct cbor_rd_s *c, FAR int64_t *left)
{
  uint64_t val;
  uint8_t major;
  bool indef;

  if (c->p == c->end)
    {
      *left = 0;                    /* An empty payload: an empty map */
      return 0;
    }

  if (cbor_head(c, &major, &val, &indef) < 0 || major != 5 ||
      (!indef && val > cbor_left(c)))
    {
      return -1;
    }

  *left = indef ? -1 : val;
  return 0;
}

/* CBOR writer */

static void cbw_head(FAR struct cbor_wr_s *w, uint8_t major, uint64_t val)
{
  uint8_t buf[5];
  size_t n;
  size_t i;

  if (val < 24)
    {
      buf[0] = (major << 5) | val;
      n = 1;
    }
  else if (val <= 0xff)
    {
      buf[0] = (major << 5) | 24;
      buf[1] = val;
      n = 2;
    }
  else if (val <= 0xffff)
    {
      buf[0] = (major << 5) | 25;
      buf[1] = val >> 8;
      buf[2] = val;
      n = 3;
    }
  else
    {
      buf[0] = (major << 5) | 26;
      for (i = 0; i < 4; i++)
        {
          buf[1 + i] = val >> (24 - 8 * i);
        }

      n = 5;
    }

  if (w->overflow || w->end - w->p < n)
    {
      w->overflow = true;
      return;
    }

  memcpy(w->p, buf, n);
  w->p += n;
}

static void cbw_bytes(FAR struct cbor_wr_s *w, uint8_t major,
                      FAR const void *data, size_t len)
{
  cbw_head(w, major, len);
  if (w->overflow || w->end - w->p < len)
    {
      w->overflow = true;
      return;
    }

  memcpy(w->p, data, len);
  w->p += len;
}

static void cbw_text(FAR struct cbor_wr_s *w, FAR const char *text)
{
  cbw_bytes(w, 3, text, strlen(text));
}

static void cbw_bool(FAR struct cbor_wr_s *w, bool val)
{
  if (w->overflow || w->p >= w->end)
    {
      w->overflow = true;
      return;
    }

  *w->p++ = val ? 0xf5 : 0xf4;
}

static void cbw_rc(FAR struct cbor_wr_s *w, int rc)
{
  cbw_head(w, 5, 1);
  cbw_text(w, "rc");
  cbw_head(w, 0, rc);
}

/****************************************************************************
 * Name: smp_slot_info
 *
 * Description:
 *   Read the version and the SHA-256 TLV of the image in a slot.
 *
 ****************************************************************************/

static void smp_slot_info(int id, FAR struct smp_slot_s *info)
{
  FAR const struct flash_area *fa;
  struct image_header hdr;
  struct image_tlv_info tlvinfo;
  struct image_tlv tlv;
  uint32_t off;
  uint32_t end;

  memset(info, 0, sizeof(*info));
  if (flash_area_open(id, &fa) < 0)
    {
      return;
    }

  if (flash_area_read(fa, 0, &hdr, sizeof(hdr)) < 0 ||
      hdr.ih_magic != IMAGE_MAGIC)
    {
      flash_area_close(fa);
      return;
    }

  info->valid = true;
  if (hdr.ih_ver.iv_build_num != 0)
    {
      snprintf(info->version, sizeof(info->version),
               "%u.%u.%u.%" PRIu32, hdr.ih_ver.iv_major,
               hdr.ih_ver.iv_minor, hdr.ih_ver.iv_revision,
               hdr.ih_ver.iv_build_num);
    }
  else
    {
      snprintf(info->version, sizeof(info->version), "%u.%u.%u",
               hdr.ih_ver.iv_major, hdr.ih_ver.iv_minor,
               hdr.ih_ver.iv_revision);
    }

  /* The SHA-256 TLV, in the area after the protected TLVs */

  off = hdr.ih_hdr_size + hdr.ih_img_size + hdr.ih_protect_tlv_size;
  if (flash_area_read(fa, off, &tlvinfo, sizeof(tlvinfo)) < 0 ||
      tlvinfo.it_magic != IMAGE_TLV_INFO_MAGIC)
    {
      flash_area_close(fa);
      return;
    }

  end  = off + tlvinfo.it_tlv_tot;
  off += sizeof(tlvinfo);
  while (off + sizeof(tlv) <= end &&
         flash_area_read(fa, off, &tlv, sizeof(tlv)) == 0)
    {
      off += sizeof(tlv);
      if (tlv.it_type == IMAGE_TLV_SHA256 && tlv.it_len == SMP_SHA_SIZE)
        {
          info->has_hash = flash_area_read(fa, off, info->hash,
                                           SMP_SHA_SIZE) == 0;
          break;
        }

      off += tlv.it_len;
    }

  flash_area_close(fa);
}

/****************************************************************************
 * Name: smp_state_list
 *
 * Description:
 *   Write the image state answer: for every image, the images in its
 *   primary (slot 0) and secondary (slot 1) slots.  Image 0 is the one
 *   that runs: only its primary slot is active.
 *
 ****************************************************************************/

static void smp_state_list(FAR struct cbor_wr_s *w)
{
  struct boot_swap_state state;
  struct smp_slot_s info[SMP_SLOTS];
  bool confirmed[MCUBOOT_IMAGE_NUMBER];
  int type[MCUBOOT_IMAGE_NUMBER];
  bool pending;
  int fields;
  int count = 0;
  int image;
  int slot;
  int i;

  for (image = 0; image < MCUBOOT_IMAGE_NUMBER; image++)
    {
      smp_slot_info(FLASH_AREA_IMAGE_PRIMARY(image), &info[2 * image]);
      smp_slot_info(FLASH_AREA_IMAGE_SECONDARY(image),
                    &info[2 * image + 1]);
      count += info[2 * image].valid + info[2 * image + 1].valid;

      /* A primary slot without a trailer (written by a debugger or by the
       * serial recovery) runs as confirmed: MCUboot does not revert it.
       */

      confirmed[image] = false;
      if (boot_read_swap_state_by_id(FLASH_AREA_IMAGE_PRIMARY(image),
                                     &state) == 0)
        {
          confirmed[image] = state.magic != BOOT_MAGIC_GOOD ||
                             state.image_ok == BOOT_FLAG_SET;
        }

      type[image] = boot_swap_type_multi(image);
    }

  cbw_head(w, 5, 1);
  cbw_text(w, "images");
  cbw_head(w, 4, count);

  for (i = 0; i < SMP_SLOTS; i++)
    {
      if (!info[i].valid)
        {
          continue;
        }

      image   = i / 2;
      slot    = i % 2;
      pending = slot == 1 && (type[image] == BOOT_SWAP_TYPE_TEST ||
                              type[image] == BOOT_SWAP_TYPE_PERM);
      fields  = 4 + info[i].has_hash +
                (slot == 0 ? (image == 0 ? 2 : 1) : 0) +
                (pending ? 1 : 0) +
                (pending && type[image] == BOOT_SWAP_TYPE_PERM ? 1 : 0);

      cbw_head(w, 5, fields);
      cbw_text(w, "image");
      cbw_head(w, 0, image);
      cbw_text(w, "slot");
      cbw_head(w, 0, slot);
      cbw_text(w, "version");
      cbw_text(w, info[i].version);
      if (info[i].has_hash)
        {
          cbw_text(w, "hash");
          cbw_bytes(w, 2, info[i].hash, SMP_SHA_SIZE);
        }

      cbw_text(w, "bootable");
      cbw_bool(w, true);
      if (slot == 0)
        {
          if (image == 0)
            {
              cbw_text(w, "active");
              cbw_bool(w, true);
            }

          cbw_text(w, "confirmed");
          cbw_bool(w, confirmed[image]);
        }

      if (pending)
        {
          cbw_text(w, "pending");
          cbw_bool(w, true);
          if (type[image] == BOOT_SWAP_TYPE_PERM)
            {
              cbw_text(w, "permanent");
              cbw_bool(w, true);
            }
        }
    }
}

/****************************************************************************
 * Name: smp_hash_slot
 *
 * Description:
 *   The slot (2n: primary, 2n + 1: secondary slot of image n) that holds
 *   the image of a SHA-256, or -1.
 *
 ****************************************************************************/

static int smp_hash_slot(FAR const struct cbor_str_s *hash)
{
  struct smp_slot_s info;
  int i;

  if (!hash->present || hash->len != SMP_SHA_SIZE)
    {
      return -1;
    }

  for (i = 0; i < SMP_SLOTS; i++)
    {
      smp_slot_info(SMP_SLOT_ID(i), &info);
      if (info.has_hash && memcmp(hash->ptr, info.hash, SMP_SHA_SIZE) == 0)
        {
          return i;
        }
    }

  return -1;
}

/****************************************************************************
 * Name: smp_state_write
 *
 * Description:
 *   Image state write.  With the hash of a secondary slot: boot it next,
 *   as a test (confirm false) or for good (confirm true).  With confirm
 *   true and the hash of a primary slot: confirm that image; with no hash:
 *   confirm the running image (image 0).
 *
 ****************************************************************************/

static int smp_state_write(FAR struct cbor_rd_s *c, int64_t left,
                           FAR struct cbor_wr_s *w)
{
  struct cbor_str_s hash;
  struct cbor_str_s key;
  bool confirm = false;
  int slot;
  int ret;

  memset(&hash, 0, sizeof(hash));
  while ((ret = cbor_key(c, &left, &key)) > 0)
    {
      if (cbor_key_is(&key, "hash"))
        {
          /* The Go mcumgr sends a null hash to confirm the running image */

          if (c->p < c->end && *c->p == CBOR_NULL)
            {
              c->p++;
              ret = 0;
            }
          else
            {
              ret = cbor_str(c, 2, &hash);
            }
        }
      else if (cbor_key_is(&key, "confirm"))
        {
          ret = cbor_bool(c, &confirm);
        }
      else
        {
          ret = cbor_skip(c, 0);
        }

      if (ret < 0)
        {
          return MGMT_EINVAL;
        }
    }

  if (ret < 0)
    {
      return MGMT_EINVAL;
    }

  slot = hash.present ? smp_hash_slot(&hash) : 0;
  if (slot < 0)
    {
      return IMG_ERR(IMG_ERR_NO_IMAGE);
    }

  if (slot % 2 == 0)
    {
      if (!confirm)
        {
          return MGMT_EBADSTATE;    /* The running image is not tested */
        }

      ret = boot_set_confirmed_multi(slot / 2);
    }
  else
    {
      ret = boot_set_pending_multi(slot / 2, confirm);
    }

  if (ret != 0)
    {
      return MGMT_EUNKNOWN;
    }

  smp_state_list(w);
  return MGMT_EOK;
}

/****************************************************************************
 * Name: smp_upload_close
 ****************************************************************************/

static void smp_upload_close(FAR struct mcuboot_smp_s *smp)
{
  if (smp->fa != NULL)
    {
      flash_area_close(smp->fa);
      smp->fa = NULL;
    }
}

/****************************************************************************
 * Name: smp_upload_erase
 *
 * Description:
 *   Erase the sectors of the secondary slot that an upload of 'len' bytes
 *   takes, and the last one, which holds the trailer.
 *
 ****************************************************************************/

static int smp_upload_erase(FAR const struct flash_area *fa, uint32_t len)
{
  struct flash_sector sector;
  uint32_t size = flash_area_get_size(fa);
  uint32_t end;

  if (flash_area_get_sector(fa, 0, &sector) < 0 || sector.fs_size == 0)
    {
      return -EINVAL;
    }

  end = (len + sector.fs_size - 1) / sector.fs_size * sector.fs_size;
  if (end > size)
    {
      end = size;
    }

  if (flash_area_erase(fa, 0, end) < 0)
    {
      return -EIO;
    }

  if (end < size &&
      flash_area_erase(fa, size - sector.fs_size, sector.fs_size) < 0)
    {
      return -EIO;
    }

  return 0;
}

/****************************************************************************
 * Name: smp_upload_write
 *
 * Description:
 *   Write a chunk of the upload in whole write units of the slot.  A unit
 *   of a flash with ECC (the 32-byte words of the internal flash of the
 *   STM32H7 or GD32H7) can be programmed only once per erase, and the
 *   chunks of an upload do not end on a unit: the start of the last,
 *   partial unit waits in upbuf for the next chunk.  The last chunk writes
 *   it padded with the erased value of the flash.
 *
 ****************************************************************************/

static int smp_upload_write(FAR struct mcuboot_smp_s *smp,
                            FAR const uint8_t *data, size_t len, bool last)
{
  uint32_t align = flash_area_align(smp->fa);
  uint32_t woff = smp->upoff - smp->upbuflen;
  size_t n;

  if (align == 0 || align > SMP_WRITE_ALIGN_MAX)
    {
      return -EINVAL;
    }

  /* Complete the unit that waits from the previous chunk */

  if (smp->upbuflen > 0)
    {
      n = len < align - smp->upbuflen ? len : align - smp->upbuflen;
      memcpy(smp->upbuf + smp->upbuflen, data, n);
      smp->upbuflen += n;
      data          += n;
      len           -= n;

      if (smp->upbuflen == align)
        {
          if (flash_area_write(smp->fa, woff, smp->upbuf, align) < 0)
            {
              return -EIO;
            }

          woff         += align;
          smp->upbuflen = 0;
        }
    }

  /* The whole units of the chunk */

  n = len / align * align;
  if (n > 0)
    {
      if (flash_area_write(smp->fa, woff, data, n) < 0)
        {
          return -EIO;
        }

      woff += n;
      data += n;
      len  -= n;
    }

  /* The rest waits for the next chunk (upbuf is empty when len > 0) */

  if (len > 0)
    {
      memcpy(smp->upbuf, data, len);
      smp->upbuflen = len;
    }

  if (last && smp->upbuflen > 0)
    {
      memset(smp->upbuf + smp->upbuflen, flash_area_erased_val(smp->fa),
             align - smp->upbuflen);
      if (flash_area_write(smp->fa, woff, smp->upbuf, align) < 0)
        {
          return -EIO;
        }

      smp->upbuflen = 0;
    }

  return 0;
}

/****************************************************************************
 * Name: smp_upload_verify
 *
 * Description:
 *   Check a finished upload: the SHA-256 of the whole file against the one
 *   the client sent, and the TLV area that MCUboot needs.
 *
 ****************************************************************************/

static int smp_upload_verify(FAR struct mcuboot_smp_s *smp)
{
  struct image_tlv_info tlvinfo;
  struct image_header hdr;
  uint32_t off;
  int ret = 0;

  if (smp->uphassha)
    {
      bootutil_sha_context ctx;
      uint8_t digest[SMP_SHA_SIZE];
      uint32_t done;

      /* The response buffer is free until the answer is written */

      bootutil_sha_init(&ctx);
      for (done = 0; done < smp->uplen && ret == 0; )
        {
          uint32_t n = smp->uplen - done;

          if (n > sizeof(smp->tx))
            {
              n = sizeof(smp->tx);
            }

          if (flash_area_read(smp->fa, done, smp->tx, n) < 0)
            {
              ret = IMG_ERR(IMG_ERR_FLASH_WRITE);
              break;
            }

          bootutil_sha_update(&ctx, smp->tx, n);
          done += n;
        }

      bootutil_sha_finish(&ctx, digest);
      bootutil_sha_drop(&ctx);
      if (ret == 0 && memcmp(digest, smp->upsha, SMP_SHA_SIZE) != 0)
        {
          ret = IMG_ERR(IMG_ERR_INVALID_HASH);
        }
    }

  if (ret == 0)
    {
      off = 0;
      if (flash_area_read(smp->fa, 0, &hdr, sizeof(hdr)) < 0 ||
          hdr.ih_magic != IMAGE_MAGIC)
        {
          ret = IMG_ERR(IMG_ERR_INVALID_HEADER);
        }
      else
        {
          off = hdr.ih_hdr_size + hdr.ih_img_size + hdr.ih_protect_tlv_size;
        }

      if (ret == 0 &&
          (off + sizeof(tlvinfo) > smp->uplen ||
           flash_area_read(smp->fa, off, &tlvinfo, sizeof(tlvinfo)) < 0 ||
           tlvinfo.it_magic != IMAGE_TLV_INFO_MAGIC ||
           off + tlvinfo.it_tlv_tot > smp->uplen))
        {
          ret = IMG_ERR(IMG_ERR_NO_TLVS);
        }
    }

  return ret;
}

/****************************************************************************
 * Name: smp_upload
 *
 * Description:
 *   Image upload: one chunk.  The first one (off 0) has the length, and
 *   may have the image number and the SHA-256 of the file.
 *
 ****************************************************************************/

static int smp_upload(FAR struct mcuboot_smp_s *smp,
                      FAR struct cbor_rd_s *c, int64_t left,
                      FAR struct cbor_wr_s *w)
{
  struct image_header hdr;
  struct cbor_str_s data;
  struct cbor_str_s key;
  struct cbor_str_s sha;
  uint64_t off = UINT64_MAX;
  uint64_t image = 0;
  uint64_t len = 0;
  bool haslen = false;
  bool done;
  bool last;
  int ret;

  memset(&data, 0, sizeof(data));
  memset(&sha, 0, sizeof(sha));
  while ((ret = cbor_key(c, &left, &key)) > 0)
    {
      if (cbor_key_is(&key, "off"))
        {
          ret = cbor_uint(c, &off);
        }
      else if (cbor_key_is(&key, "len"))
        {
          ret = cbor_uint(c, &len);
          haslen = true;
        }
      else if (cbor_key_is(&key, "image"))
        {
          ret = cbor_uint(c, &image);
        }
      else if (cbor_key_is(&key, "data"))
        {
          ret = cbor_str(c, 2, &data);
        }
      else if (cbor_key_is(&key, "sha"))
        {
          ret = cbor_str(c, 2, &sha);
        }
      else
        {
          ret = cbor_skip(c, 0);
        }

      if (ret < 0)
        {
          return MGMT_EINVAL;
        }
    }

  if (ret < 0 || off == UINT64_MAX || !data.present)
    {
      return MGMT_EINVAL;
    }

  if (off == 0)
    {
      /* A new upload: to the secondary slot of the image, after a check
       * of its MCUboot header, so that a wrong file does not erase the
       * slot.
       */

      smp_upload_close(smp);
      smp->uplen = 0;
      smp->upoff = 0;

      if (image >= MCUBOOT_IMAGE_NUMBER)
        {
          return IMG_ERR(IMG_ERR_INVALID_SLOT);
        }

      if (!haslen || len < sizeof(hdr) || len > UINT32_MAX)
        {
          return IMG_ERR(IMG_ERR_INVALID_LENGTH);
        }

      if (sha.present && sha.len != SMP_SHA_SIZE)
        {
          return IMG_ERR(IMG_ERR_INVALID_HASH);
        }

      if (data.len < sizeof(hdr))
        {
          return IMG_ERR(IMG_ERR_INVALID_HEADER);
        }

      memcpy(&hdr, data.ptr, sizeof(hdr));
      if (hdr.ih_magic != IMAGE_MAGIC)
        {
          return IMG_ERR(IMG_ERR_INVALID_HEADER);
        }

      if (flash_area_open(FLASH_AREA_IMAGE_SECONDARY(image), &smp->fa) < 0)
        {
          smp->fa = NULL;
          return IMG_ERR(IMG_ERR_FLASH_OPEN);
        }

      if (len > flash_area_get_size(smp->fa))
        {
          smp_upload_close(smp);
          return IMG_ERR(IMG_ERR_TOO_LARGE);
        }

      if (smp_upload_erase(smp->fa, len) < 0)
        {
          smp_upload_close(smp);
          return IMG_ERR(IMG_ERR_FLASH_ERASE);
        }

      smp->uplen    = len;
      smp->upbuflen = 0;
      smp->uphassha = sha.present;
      if (sha.present)
        {
          memcpy(smp->upsha, sha.ptr, SMP_SHA_SIZE);
        }
    }
  else if (smp->fa == NULL && (smp->uplen == 0 || smp->upoff != smp->uplen))
    {
      return MGMT_EBADSTATE;        /* No upload, or one that failed */
    }

  /* A chunk that is not the next one (a retry after a lost response) only
   * gets the offset of the upload.
   */

  done = false;
  if (off == smp->upoff && smp->fa != NULL)
    {
      if (data.len > smp->uplen - smp->upoff)
        {
          smp_upload_close(smp);
          return IMG_ERR(IMG_ERR_DATA_OVERRUN);
        }

      last = smp->upoff + data.len == smp->uplen;
      if ((data.len > 0 || last) &&
          smp_upload_write(smp, data.ptr, data.len, last) < 0)
        {
          smp_upload_close(smp);
          return IMG_ERR(IMG_ERR_FLASH_WRITE);
        }

      smp->upoff += data.len;
      if (smp->upoff == smp->uplen)
        {
          ret = smp_upload_verify(smp);
          smp_upload_close(smp);
          if (ret != 0)
            {
              smp->uplen = 0;
              smp->upoff = 0;
              return ret;
            }

          done = true;
        }
    }

  cbw_head(w, 5, done && smp->uphassha ? 2 : 1);
  cbw_text(w, "off");
  cbw_head(w, 0, smp->upoff);
  if (done && smp->uphassha)
    {
      cbw_text(w, "match");
      cbw_bool(w, true);
    }

  return MGMT_EOK;
}

/****************************************************************************
 * Name: smp_image_erase
 *
 * Description:
 *   Image erase: a secondary slot (slot 2n + 1 for image n, slot 1 when
 *   the request names none).  The primary slots are not erased: MCUboot
 *   boots only when every image has a valid one.
 *
 ****************************************************************************/

static int smp_image_erase(FAR struct mcuboot_smp_s *smp,
                           FAR struct cbor_rd_s *c, int64_t left,
                           FAR struct cbor_wr_s *w)
{
  FAR const struct flash_area *fa;
  struct cbor_str_s key;
  uint64_t slot = 1;
  int ret;

  while ((ret = cbor_key(c, &left, &key)) > 0)
    {
      ret = cbor_key_is(&key, "slot") ? cbor_uint(c, &slot) :
                                         cbor_skip(c, 0);
      if (ret < 0)
        {
          return MGMT_EINVAL;
        }
    }

  if (ret < 0)
    {
      return MGMT_EINVAL;
    }

  if (slot >= SMP_SLOTS || slot % 2 == 0)
    {
      return IMG_ERR(IMG_ERR_INVALID_SLOT);
    }

  smp_upload_close(smp);
  smp->uplen = 0;
  smp->upoff = 0;

  if (flash_area_open(SMP_SLOT_ID(slot), &fa) < 0)
    {
      return IMG_ERR(IMG_ERR_FLASH_OPEN);
    }

  ret = flash_area_erase(fa, 0, flash_area_get_size(fa));
  flash_area_close(fa);
  if (ret < 0)
    {
      return IMG_ERR(IMG_ERR_FLASH_ERASE);
    }

  cbw_head(w, 5, 0);
  return MGMT_EOK;
}

/****************************************************************************
 * Name: smp_os_echo
 ****************************************************************************/

static int smp_os_echo(FAR struct cbor_rd_s *c, int64_t left,
                       FAR struct cbor_wr_s *w)
{
  struct cbor_str_s key;
  struct cbor_str_s d;
  int ret;

  memset(&d, 0, sizeof(d));
  while ((ret = cbor_key(c, &left, &key)) > 0)
    {
      ret = cbor_key_is(&key, "d") ? cbor_str(c, 3, &d) : cbor_skip(c, 0);
      if (ret < 0)
        {
          return MGMT_EINVAL;
        }
    }

  if (ret < 0 || !d.present)
    {
      return MGMT_EINVAL;
    }

  cbw_head(w, 5, 1);
  cbw_text(w, "r");
  cbw_bytes(w, 3, d.ptr, d.len);
  return MGMT_EOK;
}

/****************************************************************************
 * Name: smp_request
 *
 * Description:
 *   Handle one request (SMP header and CBOR payload) and write the
 *   response to smp->tx.  Returns the length of the response, or 0 when
 *   the request gets none.
 *
 ****************************************************************************/

static size_t smp_request(FAR struct mcuboot_smp_s *smp,
                          FAR const uint8_t *req, size_t len)
{
  struct cbor_rd_s c;
  struct cbor_wr_s w;
  uint16_t group;
  uint16_t plen;
  int64_t left;
  uint8_t op;
  uint8_t id;
  int rc;

  if (len < SMP_HDR_SIZE)
    {
      return 0;
    }

  op    = req[0] & 0x07;
  plen  = (req[2] << 8) | req[3];
  group = (req[4] << 8) | req[5];
  id    = req[7];
  if (plen != len - SMP_HDR_SIZE ||
      (op != SMP_OP_READ && op != SMP_OP_WRITE))
    {
      return 0;
    }

  c.p        = req + SMP_HDR_SIZE;
  c.end      = req + len;
  w.p        = smp->tx + SMP_HDR_SIZE;
  w.end      = smp->tx + sizeof(smp->tx);
  w.overflow = false;

  if (cbor_map(&c, &left) < 0)
    {
      rc = MGMT_EINVAL;
    }
  else if (group == SMP_GRP_OS && id == SMP_OS_ECHO && op == SMP_OP_WRITE)
    {
      rc = smp_os_echo(&c, left, &w);
    }
  else if (group == SMP_GRP_OS && id == SMP_OS_RESET && op == SMP_OP_WRITE)
    {
#ifdef CONFIG_BOARDCTL_RESET
      cbw_head(&w, 5, 0);
      smp->reset = true;
      rc = MGMT_EOK;
#else
      rc = MGMT_ENOTSUP;
#endif
    }
  else if (group == SMP_GRP_OS && id == SMP_OS_PARAMS && op == SMP_OP_READ)
    {
      cbw_head(&w, 5, 2);
      cbw_text(&w, "buf_size");
      cbw_head(&w, 0, SMP_BUF_SIZE);
      cbw_text(&w, "buf_count");
      cbw_head(&w, 0, 1);
      rc = MGMT_EOK;
    }
  else if (group == SMP_GRP_IMG && id == SMP_IMG_STATE)
    {
      if (op == SMP_OP_READ)
        {
          smp_state_list(&w);
          rc = MGMT_EOK;
        }
      else
        {
          rc = smp_state_write(&c, left, &w);
        }
    }
  else if (group == SMP_GRP_IMG && id == SMP_IMG_UPLOAD &&
           op == SMP_OP_WRITE)
    {
      rc = smp_upload(smp, &c, left, &w);
    }
  else if (group == SMP_GRP_IMG && id == SMP_IMG_ERASE &&
           op == SMP_OP_WRITE)
    {
      rc = smp_image_erase(smp, &c, left, &w);
    }
  else
    {
      rc = MGMT_ENOTSUP;
    }

  if (rc == MGMT_EOK && w.overflow)
    {
      rc = MGMT_EMSGSIZE;
    }

  if (rc != MGMT_EOK)
    {
      w.p        = smp->tx + SMP_HDR_SIZE;
      w.overflow = false;
      if ((rc & 0x100) != 0 && ((req[0] >> 3) & 0x03) == 1)
        {
          cbw_head(&w, 5, 1);       /* SMP version 2: {"err": {...}} */
          cbw_text(&w, "err");
          cbw_head(&w, 5, 2);
          cbw_text(&w, "group");
          cbw_head(&w, 0, group);
          cbw_text(&w, "rc");
          cbw_head(&w, 0, rc & 0xff);
        }
      else
        {
          cbw_rc(&w, (rc & 0x100) != 0 ? MGMT_EINVAL : rc);
        }
    }

  plen = w.p - (smp->tx + SMP_HDR_SIZE);
  memcpy(smp->tx, req, SMP_HDR_SIZE);
  smp->tx[0] = (req[0] & ~0x07) | (op + 1);
  smp->tx[1] = 0;
  smp->tx[2] = plen >> 8;
  smp->tx[3] = plen;
  return SMP_HDR_SIZE + plen;
}

/****************************************************************************
 * Name: smp_write
 ****************************************************************************/

static void smp_write(FAR const char *buf, size_t len)
{
  while (len > 0)
    {
      ssize_t n = write(STDOUT_FILENO, buf, len);

      if (n <= 0)
        {
          return;
        }

      buf += n;
      len -= n;
    }
}

/****************************************************************************
 * Name: smp_send
 *
 * Description:
 *   Send the response in smp->tx as console frame lines.
 *
 ****************************************************************************/

static void smp_send(FAR struct mcuboot_smp_s *smp, size_t len)
{
  uint16_t crc;
  size_t total;
  size_t olen;
  size_t n;
  size_t i;

  crc = crc16xmodem(smp->tx, len);
  smp->frame[0] = (len + 2) >> 8;
  smp->frame[1] = len + 2;
  memcpy(smp->frame + 2, smp->tx, len);
  smp->frame[2 + len] = crc >> 8;
  smp->frame[3 + len] = crc;
  total = len + 4;

  for (i = 0; i < total; i += n)
    {
      n = total - i;
      if (n > SMP_LINE_BYTES)
        {
          n = SMP_LINE_BYTES;
        }

      smp->out[0] = i == 0 ? 0x06 : 0x04;
      smp->out[1] = i == 0 ? 0x09 : 0x14;
      base64_encode(smp->frame + i, n, smp->out + 2, &olen);
      smp->out[2 + olen] = '\n';
      smp_write(smp->out, 3 + olen);
    }
}

/****************************************************************************
 * Name: smp_frame_line
 *
 * Description:
 *   One console line of a packet: the delimiter and the base64 text.
 *
 ****************************************************************************/

static void smp_frame_line(FAR struct mcuboot_smp_s *smp,
                           FAR const char *line, size_t len)
{
  size_t flen;
  size_t rlen;
  size_t n;

  if (line[0] == 0x06)
    {
      smp->rxlen    = 0;            /* A new packet */
      smp->rxactive = true;
    }
  else if (!smp->rxactive)
    {
      return;                       /* A continuation without its start */
    }

  line += 2;
  len  -= 2;
  if (len % 4 != 0 ||
      base64_decode_length(len) > sizeof(smp->rx) - smp->rxlen)
    {
      smp->rxactive = false;        /* A bad or too long line: drop it */
      return;
    }

  base64_decode(line, len, smp->rx + smp->rxlen, &n);
  smp->rxlen += n;
  if (smp->rxlen < 2)
    {
      return;
    }

  flen = (smp->rx[0] << 8) | smp->rx[1];      /* Request and CRC */
  if (flen < SMP_HDR_SIZE + 2 || flen > sizeof(smp->rx) - 2)
    {
      smp->rxactive = false;
      return;
    }

  if (smp->rxlen < flen + 2)
    {
      return;                       /* More lines to come */
    }

  smp->rxactive = false;
  if (smp->rxlen != flen + 2 ||
      crc16xmodem(smp->rx + 2, flen - 2) !=
      ((smp->rx[flen] << 8) | smp->rx[flen + 1]))
    {
      return;                       /* The client times out and retries */
    }

  rlen = smp_request(smp, smp->rx + 2, flen - 2);
  if (rlen > 0)
    {
      smp_send(smp, rlen);
    }

#ifdef CONFIG_BOARDCTL_RESET
  if (smp->reset)
    {
      usleep(250000);               /* Let the response leave first */
      boardctl(BOARDIOC_RESET, 0);
    }
#endif
}

/****************************************************************************
 * Name: smp_console_line
 *
 * Description:
 *   A complete console line: a line of a packet goes to the server, any
 *   other line (an ENTER, a prompt the client echoed) is dropped.
 *
 ****************************************************************************/

static void smp_console_line(FAR struct mcuboot_smp_s *smp)
{
  FAR const char *line = smp->line;
  size_t len = smp->linelen;

  if (len > 0 && line[len - 1] == '\r')
    {
      len--;
    }

  if (len >= 2 &&
      ((line[0] == 0x06 && line[1] == 0x09) ||
       (line[0] == 0x04 && line[1] == 0x14)))
    {
      smp_frame_line(smp, line, len);
    }
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: mcuboot_smp
 ****************************************************************************/

int mcuboot_smp(void)
{
  FAR struct mcuboot_smp_s *smp;
  struct termios saved;
  struct termios raw;
  struct pollfd pfd;
  bool restore;
  bool done = false;

  smp = zalloc(sizeof(*smp));
  if (smp == NULL)
    {
      return -ENOMEM;
    }

  fflush(stdout);

  /* Raw console: the base64 lines must not be echoed back, and 0x04 at the
   * start of a continuation line is VEOF in canonical mode.
   */

  restore = tcgetattr(STDIN_FILENO, &saved) == 0;
  if (restore)
    {
      raw = saved;
      cfmakeraw(&raw);
      tcsetattr(STDIN_FILENO, TCSANOW, &raw);
    }

  pfd.fd     = STDIN_FILENO;
  pfd.events = POLLIN;

  while (!done)
    {
      ssize_t n;
      ssize_t i;

      if (poll(&pfd, 1, CONFIG_MCUBOOT_COMMAND_SMP_IDLE * 1000) <= 0)
        {
          break;                    /* Idle, or the poll failed */
        }

      n = read(STDIN_FILENO, smp->input, sizeof(smp->input));
      if (n <= 0)
        {
          break;                    /* The console closed */
        }

      for (i = 0; i < n && !done; i++)
        {
          if (smp->input[i] == SMP_CTRL_C)
            {
              done = true;
            }
          else if (smp->input[i] == '\n')
            {
              if (!smp->overflow)
                {
                  smp_console_line(smp);
                }

              smp->linelen  = 0;
              smp->overflow = false;
            }
          else if (smp->linelen < sizeof(smp->line))
            {
              smp->line[smp->linelen++] = smp->input[i];
            }
          else
            {
              smp->overflow = true; /* Dropped at its newline */
            }
        }
    }

  smp_upload_close(smp);

  if (restore)
    {
      tcsetattr(STDIN_FILENO, TCSANOW, &saved);
    }

  free(smp);
  return 0;
}
