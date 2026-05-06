/****************************************************************************
 * apps/system/nxflash/nxflash.h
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

#ifndef __APPS_SYSTEM_NXFLASH_NXFLASH_H
#define __APPS_SYSTEM_NXFLASH_NXFLASH_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <stddef.h>
#include <stdint.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define NXFLASH_MBOX_MAGIC      0x4e585354u

/* Two-state mailbox: target acts only on REQUEST, host reads only DONE.
 * DONE == 0 so a freshly zeroed mbox is interpreted as "ready".
 */

#define NXFLASH_STATE_DONE      0u
#define NXFLASH_STATE_REQUEST   1u

/* Opcodes -- POSIX-style file I/O over a shared-memory mbox. */

#define NXFLASH_CMD_LIST        0u
#define NXFLASH_CMD_OPEN        1u
#define NXFLASH_CMD_CLOSE       2u
#define NXFLASH_CMD_WRITE       3u
#define NXFLASH_CMD_READ        4u
#define NXFLASH_CMD_SYSTEM      5u

/* Open-flag bits -- numeric values frozen to match NuttX <fcntl.h>.
 * Host is NOT required to include NuttX headers; it sends these bits
 * verbatim and target passes them to open(2) directly.
 */

#define NXFLASH_O_RDONLY        (1u << 0)
#define NXFLASH_O_WRONLY        (1u << 1)
#define NXFLASH_O_RDWR          (NXFLASH_O_RDONLY | NXFLASH_O_WRONLY)
#define NXFLASH_O_CREAT         (1u << 2)
#define NXFLASH_O_EXCL          (1u << 3)
#define NXFLASH_O_APPEND        (1u << 4)
#define NXFLASH_O_TRUNC         (1u << 5)

#define NXFLASH_DIRENT_NAME_LEN 40

/* Dirent type enumeration -- mirrors POSIX DT_* but frozen here. */

#define NXFLASH_DT_REGULAR      0u
#define NXFLASH_DT_BLOCK        1u
#define NXFLASH_DT_CHAR         2u
#define NXFLASH_DT_DIR          3u
#define NXFLASH_DT_OTHER        4u

/****************************************************************************
 * Public Types
 ****************************************************************************/

/* Mailbox structure -- fixed ABI shared between target (NuttX daemon) and
 * host (OpenOCD driver).  Host discovers the single symbol `g_nxflash` via
 * ELF symbol lookup and derives the bulk-buffer length from the symbol's
 * total ELF size minus offsetof(buf).
 *
 *   DONE --host fills opcode+buf+len+sum, sets state=REQUEST--> REQUEST
 *     ^                                                            |
 *     +---- target dispatches and writes errcode+buf+len+sum ------+
 *
 * `buf[]` carries every command's parameters and bulk payload as a flat
 * byte stream; `len` is the valid byte count and `checksum` is the
 * additive 32-bit sum of buf[0..len).  Host fills checksum before
 * REQUEST; target verifies, dispatches, then re-fills checksum over the
 * response before DONE.
 */

struct nxflash_s
{
  uint32_t magic;
  uint32_t state;
  int32_t  errcode;
  uint32_t opcode;
  uint32_t checksum;
  uint32_t len;
  uint8_t  buf[CONFIG_SYSTEM_NXFLASH_BUFSIZE];
};

/* LIST: enumerate a directory.
 *   req: buf = NUL-terminated path, len = strlen+1.  len == 0 means /dev.
 *   resp: buf = packed array of struct nxflash_dirent_s, len = total bytes.
 */

struct nxflash_dirent_s
{
  uint32_t size;
  uint32_t type;
  char     name[NXFLASH_DIRENT_NAME_LEN];
};

/* OPEN:
 *   req:  buf = [u32 flags][NUL-terminated path], len = 4 + strlen+1.
 *   resp: buf = [i32 fd], len = 4.
 */

struct nxflash_open_req_s
{
  uint32_t flags;
};

struct nxflash_open_resp_s
{
  int32_t fd;
};

/* CLOSE:
 *   req: buf = [i32 fd], len = 4.
 *   resp: len = 0.
 */

struct nxflash_close_req_s
{
  int32_t fd;
};

/* WRITE: pwrite semantics -- target lseek(fd, offset) + write(payload).
 *   req:  buf = [hdr][payload], len = sizeof(hdr) + payload_len.
 *         When lz4_raw_len != 0, payload is LZ4-compressed of that raw size
 *         and target decompresses in-place after relocating to buf tail.
 *   resp: len = 0.
 */

struct nxflash_write_req_s
{
  int32_t  fd;
  uint32_t offset;
  uint32_t payload_len;
  uint32_t lz4_raw_len;
};

/* READ: pread semantics -- target lseek(fd, offset) + read into buf.
 *   req:  buf = [hdr], len = sizeof(hdr).
 *   resp: buf = raw bytes (never compressed), len = bytes actually read.
 */

struct nxflash_read_req_s
{
  int32_t  fd;
  uint32_t offset;
  uint32_t payload_len;
};

/* SYSTEM: dpopen arbitrary shell command.
 *   req:  buf = command string (no NUL needed), len = strlen.
 *   resp: buf = [i32 exit_code][captured stdout], len = 4 + output bytes.
 */

struct nxflash_system_resp_s
{
  int32_t exit_code;
};

#ifdef __cplusplus
extern "C"
{
#endif

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

/* Target-side: dispatch one request on the mailbox. */

int nxflash_dispatch(FAR struct nxflash_s *mb);

#ifdef __cplusplus
}
#endif

#endif /* __APPS_SYSTEM_NXFLASH_NXFLASH_H */
