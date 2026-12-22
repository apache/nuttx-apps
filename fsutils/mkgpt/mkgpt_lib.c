/****************************************************************************
 * apps/fsutils/mkgpt/mkgpt_lib.c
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

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <unistd.h>
#include <string.h>
#include <nuttx/debug.h>

#include <sys/stat.h>

#include <nuttx/crc32.h>

#include "mkgpt.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#if CONFIG_FSUTILS_MKGPT_START_LBA >= 0 && \
    CONFIG_FSUTILS_MKGPT_START_LBA < 34
#  error "FSUTILS_MKGPT_START_LBA must not overlap the GPT entries"
#endif

/****************************************************************************
 * Private Data
 ****************************************************************************/

static const uint8_t g_partition_type_uuid[16] =
{
  0xa2, 0xa0, 0xd0, 0xeb, 0xe5, 0xb9, 0x33, 0x44,
  0x87, 0xc0, 0x68, 0xb6, 0xb7, 0x26, 0x99, 0xc7,
};

static const uint8_t g_partition_type_efi[16] =
{
  0x28, 0x73, 0x2a, 0xc1, 0x1f, 0xf8, 0xd2, 0x11,
  0xba, 0x4b, 0x00, 0xa0, 0xc9, 0x3e, 0xc9, 0x3b,
};

static const uint8_t g_partition_type_linux[16] =
{
  0xaf, 0x3d, 0xc6, 0x0f, 0x83, 0x84, 0x72, 0x47,
  0x8e, 0x79, 0x3d, 0x69, 0xd8, 0x47, 0x7d, 0xe4,
};

static const uint8_t g_partition_type_swap[16] =
{
  0x6d, 0xfd, 0x57, 0x06, 0xab, 0xa4, 0xc4, 0x43,
  0x84, 0xe5, 0x09, 0x33, 0xc8, 0x4b, 0x4f, 0x4f,
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void get_uuid(FAR uint8_t *uuid)
{
  arc4random_buf(uuid, 16);
}

static void init_mbr(FAR uint8_t *mbr, uint32_t blocks)
{
  /* nonbootable */

  mbr[0x1be] = 0x00;

  /* bogus CHS */

  mbr[0x1bf] = 0x00;
  mbr[0x1c0] = 0x01;
  mbr[0x1c1] = 0x00;

  /* GPT partition */

  mbr[0x1c2] = 0xee;

  /* bogus CHS */

  mbr[0x1c3] = 0xfe;
  mbr[0x1c4] = 0xff;
  mbr[0x1c5] = 0xff;

  /* start */

  mbr[0x1c6] = 0x01;
  mbr[0x1c7] = 0x00;
  mbr[0x1c8] = 0x00;
  mbr[0x1c9] = 0x00;

  memcpy(mbr + 0x1ca, &blocks, sizeof(uint32_t));

  /* signature */

  mbr[0x1fe] = 0x55;
  mbr[0x1ff] = 0xaa;
}

static int add_ptn(FAR struct efi_ptable_s *ptbl, uint64_t first,
                   uint64_t last, FAR const char *name,
                   FAR const uint8_t *type)
{
  FAR struct efi_header_s *hdr = &ptbl->header;
  FAR struct efi_entry_s *entry = ptbl->entry;
  int n;

  if (first < 34)
    {
      fprintf(stderr, "partition '%s' overlaps partition table\n", name);
      return -EINVAL;
    }

  if (last > hdr->last_lba)
    {
      fprintf(stderr, "partition '%s' does not fit on disk\n", name);
      return -ENOSPC;
    }

  if (hdr->entries_count >= EFI_ENTRIES)
    {
      fprintf(stderr, "out of partition table entries\n");
      return -EINVAL;
    }

  if (strlen(name) > EFI_NAMELEN)
    {
      fprintf(stderr, "partition name too long: %s\n", name);
      return -EINVAL;
    }

  for (n = 0; n < EFI_NAMELEN && name[n]; n++)
    {
      entry[hdr->entries_count].name[n] = name[n];
    }

  for (n = 0; n < hdr->entries_count; n++)
    {
      if (memcmp(entry[n].name, entry[hdr->entries_count].name,
                 sizeof(entry[0].name)) == 0)
        {
          memset(entry[hdr->entries_count].name, 0,
                 sizeof(entry[0].name));
          fprintf(stderr, "duplicate partition name: %s\n", name);
          return -EINVAL;
        }
    }

  memcpy(entry[hdr->entries_count].type_uuid, type, 16);
  get_uuid(entry[hdr->entries_count].uniq_uuid);
  entry[hdr->entries_count].first_lba = first;
  entry[hdr->entries_count].last_lba = last;
  entry[hdr->entries_count].attr = 1ull << 63;

  hdr->entries_count++;
  return 0;
}

static void show(FAR struct efi_ptable_s *ptbl)
{
  FAR struct efi_entry_s *entry = ptbl->entry;
  char name[EFI_NAMELEN + 1];
  unsigned n;
  unsigned m;

  fprintf(stderr, "ptn  start block   end block     name\n");
  fprintf(stderr, "---- ------------- ------------- --------------------\n");

  for (n = 0; n < ptbl->header.entries_count; n++)
    {
      for (m = 0; m < EFI_NAMELEN; m++)
        {
          name[m] = entry[n].name[m] & 127;
        }

      name[m] = 0;
      fprintf(stderr, "#%03d %13" PRIu64 " %13" PRIu64" %s\n",
              n + 1, entry[n].first_lba, entry[n].last_lba, name);
    }
}

static uint64_t parse_size(FAR const char *sz)
{
  FAR char *end;
  size_t l = strlen(sz);
  uint64_t mul = 1024 * 1024;
  uint64_t n;

  if (l && strchr("kKmMgG", sz[l - 1]))
    {
      switch (sz[l - 1])
        {
          case 'k':
          case 'K':
            mul = 1024;
            break;
          case 'm':
          case 'M':
            mul = 1024 * 1024;
            break;
          case 'g':
          case 'G':
            mul = 1024ULL * 1024 * 1024;
            break;
        }

      l--;
    }

  if (sz[0] == '+' || sz[0] == '-')
    {
      return 0;
    }

  errno = 0;
  n = strtoull(sz, &end, 0);
  if (end == sz || (size_t)(end - sz) != l || errno == ERANGE ||
      n > UINT64_MAX / mul)
    {
      return 0;
    }

  return n * mul;
}

static void update_crc32(FAR struct efi_ptable_s *ptbl)
{
  uint32_t n;

  n = crc32part((FAR const uint8_t *)ptbl->entry,
                sizeof(ptbl->entry[0]) *
                ptbl->header.entries_count, ~0u) ^ ~0u;
  ptbl->header.entries_crc32 = n;

  ptbl->header.crc32 = 0;
  n = crc32part((FAR const uint8_t *)&ptbl->header,
                sizeof(ptbl->header), ~0u) ^ ~0u;
  ptbl->header.crc32 = n;
}

static int verify_gpt(FAR struct efi_ptable_s *ptbl)
{
  FAR struct efi_header_s *hdr = &ptbl->header;
  uint32_t orgcrc;

  if ((ptbl->mbr[0x1c2] != 0xee && ptbl->mbr[0x1c2] != 0x00) ||
      ptbl->mbr[0x1fe] != 0x55 || ptbl->mbr[0x1ff] != 0xaa)
    {
      fprintf(stderr, "Invalid Protective or Hybrid MBR(%x)\n",
              ptbl->mbr[0x1c2]);
      return -EINVAL;
    }

  if (memcmp(hdr->magic, EFI_MAGIC, sizeof(hdr->magic)))
    {
      fprintf(stderr, "GPT: Header signature is wrong\n");
      return -EINVAL;
    }

  orgcrc = hdr->crc32;
  hdr->crc32 = 0;
  if (orgcrc != (crc32part((FAR const uint8_t *)hdr,
      sizeof(*hdr), ~0u) ^ ~0u))
    {
      fprintf(stderr, "GPT: Header CRC is wrong\n");
      return -EINVAL;
    }

  hdr->crc32 = orgcrc;
  if (hdr->entries_count > EFI_ENTRIES)
    {
      fprintf(stderr, "GPT: entries count %" PRIu32 " invalid\n",
              hdr->entries_count);
      return -EINVAL;
    }

  if (hdr->header_lba != 1)
    {
      fprintf(stderr, "GPT: Header starting lba incorrect\n");
      return -EINVAL;
    }

  if (hdr->entries_crc32 != (crc32part((FAR const uint8_t *)ptbl->entry,
      sizeof(ptbl->entry[0]) * ptbl->header.entries_count, ~0u) ^ ~0u))
    {
      fprintf(stderr, "GPT: Header entry signature is wrong\n");
      return -EINVAL;
    }

  show(ptbl);
  return 0;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int mkgpt_init(FAR struct mkgpt_s *ctx, FAR const char *path)
{
  FAR struct efi_header_s *hdr;
  struct stat s;
  int ret;

  ctx->ptbl = NULL;
  ctx->fd = open(path, O_RDWR);
  if (ctx->fd < 0)
    {
      return -errno;
    }

  if (fstat(ctx->fd, &s) < 0)
    {
      ret = -errno;
      goto err;
    }

  if ((s.st_size & 511) != 0)
    {
      fprintf(stderr, "error: file size not multiple of 512\n");
      ret = -EINVAL;
      goto err;
    }

  ctx->sz = s.st_size / 512;
  if (ctx->sz < 68)
    {
      fprintf(stderr, "error: disk too small for the GPT\n");
      ret = -ENOSPC;
      goto err;
    }

  ctx->ptbl = calloc(1, sizeof(*ctx->ptbl));
  if (ctx->ptbl == NULL)
    {
      ret = -ENOMEM;
      goto err;
    }

  init_mbr(ctx->ptbl->mbr, ctx->sz - 1);
  hdr = &ctx->ptbl->header;
  memcpy(hdr->magic, EFI_MAGIC, sizeof(hdr->magic));
  hdr->version = EFI_VERSION;
  hdr->header_sz = sizeof(struct efi_header_s);
  hdr->header_lba = 1;
  hdr->backup_lba = ctx->sz - 1;
  hdr->first_lba = 34;
  hdr->last_lba = ctx->sz - 34;
  get_uuid(hdr->volume_uuid);
  hdr->entries_lba = 2;
  hdr->entries_count = 0;
  hdr->entries_size = sizeof(struct efi_entry_s);
  ctx->lba = CONFIG_FSUTILS_MKGPT_START_LBA < 0 ?
             hdr->first_lba : CONFIG_FSUTILS_MKGPT_START_LBA;

  if (ctx->lba > hdr->last_lba)
    {
      fprintf(stderr, "error: start LBA past end of disk\n");
      ret = -ENOSPC;
      goto err;
    }

  return 0;

err:
  mkgpt_abort(ctx);
  return ret;
}

int mkgpt_parse(FAR struct mkgpt_s *ctx, FAR char *line, size_t len)
{
  FAR struct efi_ptable_s *ptbl = ctx->ptbl;
  FAR const uint8_t *type = g_partition_type_linux;
  FAR char *x = line;
  FAR char *y;
  FAR char *z;
  uint64_t sz;
  int ret;

  line[len] = '\0';

  y = x + strlen(x);
  while (y > x)
    {
      if (*--y > ' ')
        {
          break;
        }

      *y = 0;
    }

  while (*x != '\0' && *x <= ' ')
    {
      x++;
    }

  if (*x == '\0' || *x == '#')
    {
      return 0;
    }

  /* boot_a:64M=linux or boot_a 64 */

  y = strpbrk(x, ": \t");
  if (!y)
    {
      fprintf(stderr, "invalid partition entry: %s\n", x);
      return -EINVAL;
    }

  *y++ = 0;
  y += strspn(y, " \t");
  z = strchr(y, '=');
  if (z)
    {
      *z++ = 0;
      if (!strcmp(z, "efi"))
        {
          type = g_partition_type_efi;
        }
      else if (!strcmp(z, "linux"))
        {
          type = g_partition_type_linux;
        }
      else if (!strcmp(z, "swap"))
        {
          type = g_partition_type_swap;
        }
      else if (!strcmp(z, "data"))
        {
          type = g_partition_type_uuid;
        }
    }

  if (!strcmp(y, "0") || !strcmp(y, "-1"))
    {
      sz = ptbl->header.last_lba - ctx->lba + 1;
    }
  else
    {
      sz = parse_size(y);
      if (sz & 511)
        {
          fprintf(stderr, "partition size must be multiple of 512\n");
          return -EINVAL;
        }

      sz /= 512;
    }

  if (sz == 0)
    {
      fprintf(stderr, "zero size partitions not allowed\n");
      return -EINVAL;
    }

  if (x[0])
    {
      ret = add_ptn(ptbl, ctx->lba, ctx->lba + sz - 1, x, type);
      if (ret < 0)
        {
          return ret;
        }
    }

  ctx->lba += sz;
  return 0;
}

void mkgpt_abort(FAR struct mkgpt_s *ctx)
{
  free(ctx->ptbl);
  ctx->ptbl = NULL;
  close(ctx->fd);
  ctx->fd = -1;
}

int mkgpt_verify(FAR const char *path)
{
  FAR struct efi_ptable_s *ptbl;
  ssize_t n;
  int ret;
  int fd;

  fd = open(path, O_RDONLY);
  if (fd < 0)
    {
      ret = -errno;
      fprintf(stderr, "error: cannot open '%s'\n", path);
      return ret;
    }

  ptbl = malloc(sizeof(*ptbl));
  if (ptbl == NULL)
    {
      close(fd);
      return -ENOMEM;
    }

  n = read(fd, ptbl, sizeof(*ptbl));
  if (n < 0)
    {
      ret = -errno;
      fprintf(stderr, "error read primary partition table\n");
    }
  else if (n != sizeof(*ptbl))
    {
      fprintf(stderr, "error read primary partition table\n");
      ret = -EIO;
    }
  else
    {
      ret = verify_gpt(ptbl);
      if (ret < 0)
        {
          lib_dumpbuffer("Dump GPT partition:", (FAR uint8_t *)ptbl,
                         sizeof(*ptbl));
        }
    }

  free(ptbl);
  close(fd);
  return ret;
}

int mkgpt_finish(FAR struct mkgpt_s *ctx)
{
  FAR struct efi_header_s *hdr = &ctx->ptbl->header;
  uint64_t off;
  ssize_t n;
  int ret = -EINVAL;

  if (hdr->entries_count == 0)
    {
      fprintf(stderr, "error: partition table is empty\n");
      goto out;
    }

  update_crc32(ctx->ptbl);
  show(ctx->ptbl);
  off = (ctx->sz - 33) * 512;
  n = write(ctx->fd, ctx->ptbl, sizeof(*ctx->ptbl));
  if (n != sizeof(*ctx->ptbl))
    {
      ret = n < 0 ? -errno : -EIO;
      fprintf(stderr, "error writing primary partition table\n");
      goto out;
    }

  if (lseek(ctx->fd, off, SEEK_SET) != off)
    {
      ret = -errno;
      fprintf(stderr, "error seeking to secondary partition table\n");
      goto out;
    }

  /* reverse these for the secondary copy */

  hdr->header_lba = ctx->sz - 1;
  hdr->backup_lba = 1;
  hdr->entries_lba = ctx->sz - 33;
  update_crc32(ctx->ptbl);

  n = write(ctx->fd, &ctx->ptbl->entry, sizeof(ctx->ptbl->entry));
  if (n != sizeof(ctx->ptbl->entry))
    {
      ret = n < 0 ? -errno : -EIO;
      fprintf(stderr, "error writing secondary partition table\n");
      goto out;
    }

  n = write(ctx->fd, ctx->ptbl->block, sizeof(ctx->ptbl->block));
  if (n != sizeof(ctx->ptbl->block))
    {
      ret = n < 0 ? -errno : -EIO;
      fprintf(stderr, "error writing secondary partition header\n");
      goto out;
    }

  if (fsync(ctx->fd) < 0)
    {
      ret = -errno;
      fprintf(stderr, "error syncing partition tables\n");
      goto out;
    }

  ret = 0;

out:
  mkgpt_abort(ctx);
  return ret;
}

int mkgpt_format(FAR const char *path, FAR char *buf)
{
  struct mkgpt_s ctx;
  int ret;

  ret = mkgpt_init(&ctx, path);
  if (ret < 0)
    {
      return ret;
    }

  while (*buf != '\0')
    {
      FAR char *line = buf;
      size_t linelen;

      while (*buf != '\0' && *buf != '\n')
        {
          buf++;
        }

      linelen = buf - line;
      if (*buf == '\n')
        {
          *buf++ = '\0';
        }

      ret = mkgpt_parse(&ctx, line, linelen);
      if (ret < 0)
        {
          mkgpt_abort(&ctx);
          return ret;
        }
    }

  return mkgpt_finish(&ctx);
}
