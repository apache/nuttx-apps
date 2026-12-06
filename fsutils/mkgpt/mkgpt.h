/****************************************************************************
 * apps/fsutils/mkgpt/mkgpt.h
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

#ifndef __APPS_FSUTILS_MKGPT_MKGPT_H
#define __APPS_FSUTILS_MKGPT_MKGPT_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <stddef.h>
#include <stdint.h>

#include "fsutils/mkgpt.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define EFI_VERSION       0x00010000
#define EFI_MAGIC         "EFI PART"
#define EFI_ENTRIES       128
#define EFI_NAMELEN       36

/****************************************************************************
 * Public Types
 ****************************************************************************/

struct efi_header_s
{
  uint8_t  magic[8];
  uint32_t version;
  uint32_t header_sz;
  uint32_t crc32;
  uint32_t reserved;
  uint64_t header_lba;
  uint64_t backup_lba;
  uint64_t first_lba;
  uint64_t last_lba;
  uint8_t  volume_uuid[16];
  uint64_t entries_lba;
  uint32_t entries_count;
  uint32_t entries_size;
  uint32_t entries_crc32;
}
__attribute__ ((packed));

struct efi_entry_s
{
  uint8_t  type_uuid[16];
  uint8_t  uniq_uuid[16];
  uint64_t first_lba;
  uint64_t last_lba;
  uint64_t attr;
  uint16_t name[EFI_NAMELEN];
};

struct efi_ptable_s
{
  uint8_t mbr[512];
  union
  {
    struct efi_header_s header;
    uint8_t block[512];
  };

  struct efi_entry_s entry[EFI_ENTRIES];
};

struct mkgpt_s
{
  int fd;
  uint64_t sz;
  uint64_t lba;
  FAR struct efi_ptable_s *ptbl;
};

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

int mkgpt_init(FAR struct mkgpt_s *ctx, FAR const char *path);
int mkgpt_parse(FAR struct mkgpt_s *ctx, FAR char *line, size_t len);
void mkgpt_abort(FAR struct mkgpt_s *ctx);
int mkgpt_finish(FAR struct mkgpt_s *ctx);

#endif /* __APPS_FSUTILS_MKGPT_MKGPT_H */
