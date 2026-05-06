/****************************************************************************
 * apps/system/nxflash/nxflash_cmds.c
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

#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <syslog.h>
#include <unistd.h>

#ifdef CONFIG_LIB_LZ4
#  define LZ4_STATIC_LINKING_ONLY
#  include "lz4.h"

/* nxstyle on master does not whitelist the third-party LZ4_ prefix yet */

#  define nxflash_lz4_decompress_safe LZ4_decompress_safe
#endif

#include "nxflash.h"

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: cmd_list
 *
 * Description:
 *   Handle NXFLASH_CMD_LIST.  Walks a target directory (default /dev when
 *   the request carries an empty path) and packs each visible entry into
 *   the response buffer as a struct nxflash_dirent_s.
 *
 *   Type classification trusts fstatat(): NuttX exposes MTD partitions
 *   via S_IFMTD and ordinary block devices via S_IFBLK, with st_size
 *   reflecting the addressable media size for both, so no further
 *   ioctl() probing is needed.  Hidden entries (leading '.') and
 *   entries whose stat() fails are skipped silently; iteration also
 *   stops once the next dirent would overflow buf[].
 *
 * Input Parameters:
 *   mb - mailbox; mb->len carries the request directory length
 *        (0 -> default to /dev), mb->buf holds the path string
 *
 * Returned Value:
 *   0 on success with mb->len set to the packed payload size.
 *   Negative errno on failure (-ENAMETOOLONG, -<opendir errno>);
 *   mb->len is reset to 0 in error paths.
 *
 ****************************************************************************/

static int cmd_list(FAR struct nxflash_s *mb)
{
  FAR struct nxflash_dirent_s *entry;
  FAR struct dirent *e;
  uint32_t off = 0;
  struct stat st;
  FAR DIR *d;
  int dfd;

  if (mb->len == 0)
    {
      d = opendir("/dev");
    }
  else if (mb->len > sizeof(mb->buf))
    {
      mb->len = 0;
      return -ENAMETOOLONG;
    }
  else
    {
      mb->buf[mb->len - 1] = '\0';
      d = opendir((FAR const char *)mb->buf);
    }

  if (d == NULL)
    {
      mb->len = 0;
      return -errno;
    }

  dfd = dirfd(d);

  while ((e = readdir(d)) != NULL)
    {
      if (e->d_name[0] == '.')
        {
          continue;
        }

      if (fstatat(dfd, e->d_name, &st, 0) != 0)
        {
          continue;
        }

      if (off + sizeof(struct nxflash_dirent_s) > sizeof(mb->buf))
        {
          break;
        }

      entry = (FAR struct nxflash_dirent_s *)(mb->buf + off);
      memset(entry, 0, sizeof(*entry));

      if (S_ISREG(st.st_mode))
        {
          entry->type = NXFLASH_DT_REGULAR;
          entry->size = (uint32_t)st.st_size;
        }
      else if (S_ISDIR(st.st_mode))
        {
          entry->type = NXFLASH_DT_DIR;
        }
      else if (S_ISMTD(st.st_mode) || S_ISBLK(st.st_mode))
        {
          entry->type = NXFLASH_DT_BLOCK;
          entry->size = (uint32_t)st.st_size;
        }
      else if (S_ISCHR(st.st_mode))
        {
          entry->type = NXFLASH_DT_CHAR;
        }
      else
        {
          entry->type = NXFLASH_DT_OTHER;
        }

      strlcpy(entry->name, e->d_name, sizeof(entry->name));
      off += sizeof(struct nxflash_dirent_s);
    }

  closedir(d);
  mb->len = off;
  return 0;
}

/****************************************************************************
 * Name: cmd_open
 *
 * Description:
 *   Handle NXFLASH_CMD_OPEN.  Open a target path with the host-supplied
 *   POSIX flags and return the resulting fd.  Mode is hard-coded to 0666
 *   for files created via O_CREAT.
 *
 *   Layout of mb->buf on entry:
 *     [struct nxflash_open_req_s][NUL-terminated path]
 *
 *   On success the response replaces the request header in-place with a
 *   struct nxflash_open_resp_s carrying the fd; the host must remember
 *   the fd and pass it back in subsequent WRITE/READ/CLOSE requests.
 *
 * Input Parameters:
 *   mb - mailbox holding the open request and path
 *
 * Returned Value:
 *   0 on success with mb->len = sizeof(open_resp).  Negative errno on
 *   failure with mb->len reset to 0.
 *
 ****************************************************************************/

static int cmd_open(FAR struct nxflash_s *mb)
{
  FAR const struct nxflash_open_req_s *req =
      (FAR const struct nxflash_open_req_s *)mb->buf;
  FAR const char *path = (FAR const char *)(mb->buf + sizeof(*req));
  FAR struct nxflash_open_resp_s *resp;
  int fd;

  fd = open(path, req->flags, 0666);
  if (fd < 0)
    {
      mb->len = 0;
      return -errno;
    }

  resp = (FAR struct nxflash_open_resp_s *)mb->buf;
  resp->fd = fd;
  mb->len = sizeof(*resp);
  return 0;
}

/****************************************************************************
 * Name: cmd_close
 *
 * Description:
 *   Handle NXFLASH_CMD_CLOSE.  Close the fd carried in the request and
 *   produce no response payload.
 *
 * Input Parameters:
 *   mb - mailbox holding struct nxflash_close_req_s in mb->buf
 *
 * Returned Value:
 *   0 on success or -errno from close().  mb->len is always zeroed.
 *
 ****************************************************************************/

static int cmd_close(FAR struct nxflash_s *mb)
{
  FAR const struct nxflash_close_req_s *req =
      (FAR const struct nxflash_close_req_s *)mb->buf;

  mb->len = 0;
  return close(req->fd) < 0 ? -errno : 0;
}

/****************************************************************************
 * Name: cmd_write
 *
 * Description:
 *   Handle NXFLASH_CMD_WRITE.  Seek the host-supplied fd to req->offset
 *   and write payload_len bytes from the request payload.  When
 *   req->lz4_raw_len is non-zero the payload is LZ4-compressed and is
 *   decompressed in-place before being written:
 *
 *     1. memmove the compressed bytes from [hdr+] to the end of buf so
 *        the decompressor's output (growing from buf[0]) cannot overrun
 *        compressed bytes that have not yet been read
 *     2. LZ4_decompress_safe() expands into buf[0..lz4_raw_len)
 *     3. write() the raw bytes, looping until total == lz4_raw_len
 *
 *   When CONFIG_LIB_LZ4 is not enabled, lz4_raw_len != 0 returns
 *   -ENOSYS.  Short writes are retried until the full length is committed
 *   or the kernel returns 0 (treated as -EIO).
 *
 * Input Parameters:
 *   mb - mailbox carrying struct nxflash_write_req_s + payload
 *
 * Returned Value:
 *   0 on success, -errno (write/lseek failure), -EILSEQ (LZ4 size
 *   mismatch), -EIO (zero-length write), -ENOSYS (LZ4 disabled).
 *   mb->len is always zeroed on return.
 *
 ****************************************************************************/

static int cmd_write(FAR struct nxflash_s *mb)
{
  FAR const struct nxflash_write_req_s *req =
      (FAR const struct nxflash_write_req_s *)mb->buf;
  uint32_t lz4_raw_len = req->lz4_raw_len;
  uint32_t payload_len = req->payload_len;
  uint32_t offset = req->offset;
  int32_t fd = req->fd;
  FAR uint8_t *data;
  size_t total = 0;
  size_t len;
  ssize_t n;

  if (lz4_raw_len != 0)
    {
#ifdef CONFIG_LIB_LZ4
      uint32_t out;

      /* LZ4 in-place decompression requires the compressed input to end
       * at output_end + LZ4_DECOMPRESS_INPLACE_MARGIN(lz4_raw_len), so
       * the read pointer is always strictly ahead of the write pointer.
       * Host packs the compressed bytes immediately after the request
       * header to keep the wire format simple; we relocate them to buf
       * TAIL once before decompressing.  Sliding to the tail gives the
       * required margin without computing the exact MARGIN offset and
       * costs one buffer-sized memmove per chunk (negligible vs SWD).
       */

      memmove(mb->buf + sizeof(mb->buf) - payload_len,
              mb->buf + sizeof(*req),
              payload_len);

      out = nxflash_lz4_decompress_safe(
              (FAR const char *)(mb->buf + sizeof(mb->buf) - payload_len),
              (FAR char *)mb->buf,
              payload_len,
              lz4_raw_len);
      if (out != lz4_raw_len)
        {
          mb->len = 0;
          return -EILSEQ;
        }

      data = mb->buf;
      len = lz4_raw_len;
#else
      mb->len = 0;
      return -ENOSYS;
#endif
    }
  else
    {
      data = mb->buf + sizeof(*req);
      len = payload_len;
    }

  if (lseek(fd, offset, SEEK_SET) < 0)
    {
      mb->len = 0;
      return -errno;
    }

  while (total < len)
    {
      n = write(fd, data + total, len - total);
      if (n <= 0)
        {
          mb->len = 0;
          return n < 0 ? -errno : -EIO;
        }

      total += n;
    }

  mb->len = 0;
  return 0;
}

/****************************************************************************
 * Name: cmd_read
 *
 * Description:
 *   Handle NXFLASH_CMD_READ.  Seek the host-supplied fd to req->offset
 *   and read up to req->payload_len bytes into mb->buf.  The host
 *   discovers EOF via the difference between requested length and the
 *   returned mb->len.
 *
 * Input Parameters:
 *   mb - mailbox carrying struct nxflash_read_req_s on entry; on exit
 *        mb->buf holds the data and mb->len the byte count
 *
 * Returned Value:
 *   0 on success (including short reads at EOF), -errno from lseek/read.
 *
 ****************************************************************************/

static int cmd_read(FAR struct nxflash_s *mb)
{
  FAR const struct nxflash_read_req_s *req =
      (FAR const struct nxflash_read_req_s *)mb->buf;
  uint32_t payload_len = req->payload_len;
  uint32_t offset = req->offset;
  int32_t fd = req->fd;
  uint32_t total = 0;
  ssize_t n;

  if (payload_len == 0)
    {
      mb->len = 0;
      return 0;
    }

  if (lseek(fd, offset, SEEK_SET) < 0)
    {
      mb->len = 0;
      return -errno;
    }

  while (total < payload_len)
    {
      n = read(fd, mb->buf + total, payload_len - total);
      if (n < 0)
        {
          mb->len = 0;
          return -errno;
        }

      if (n == 0)
        {
          break;
        }

      total += n;
    }

  mb->len = total;
  return 0;
}

/****************************************************************************
 * Name: cmd_system
 *
 * Description:
 *   Handle NXFLASH_CMD_SYSTEM.  Run the host-supplied shell command via
 *   dpopen(O_RDONLY) and capture the child's stdout into mb->buf starting
 *   after a struct nxflash_system_resp_s header.  Compiled in only when
 *   CONFIG_SYSTEM_NXFLASH_CMD_SYSTEM is enabled (depends on
 *   SYSTEM_POPEN); the feature is gated because it enlarges the attack
 *   surface.
 *
 *   dpopen() is the descriptor-based counterpart of popen() — it returns
 *   a raw pipe fd plus the child PID, skipping the stdio FILE* layer
 *   that popen() / fileno() / pclose() would otherwise pull in.  The
 *   command string sits in mb->buf[0..mb->len) on entry and is
 *   NUL-terminated in place before being passed to dpopen(); dpopen()'s
 *   posix_spawn has already copied the string into the child's argv, so
 *   overwriting the buffer with response data afterwards is safe.
 *   Capture stops on EOF or an unrecoverable read error; the
 *   resp->exit_code field carries WEXITSTATUS when the child exited
 *   normally and -ECHILD otherwise (signal-killed or unknown wait
 *   status).
 *
 * Input Parameters:
 *   mb - mailbox carrying the command string
 *
 * Returned Value:
 *   0 on success with mb->len set to header + captured stdout length,
 *   -errno on dpopen() / read() failure (mb->len reset to 0).
 *
 ****************************************************************************/

#ifdef CONFIG_SYSTEM_NXFLASH_CMD_SYSTEM
static int cmd_system(FAR struct nxflash_s *mb)
{
  size_t off = sizeof(struct nxflash_system_resp_s);
  FAR struct nxflash_system_resp_s *resp;
  uint32_t cmdlen = mb->len;
  ssize_t n;
  pid_t pid;
  int status;
  int fd;

  mb->buf[cmdlen] = '\0';

  fd = dpopen((FAR const char *)mb->buf, O_RDONLY, &pid);
  if (fd < 0)
    {
      mb->len = 0;
      return -errno;
    }

  /* Capture stdout starting after the resp header.  dpopen's posix_spawn
   * has already copied the cmd into the child's argv, so overwriting buf
   * here is safe.
   */

  while (off + 1 < sizeof(mb->buf))
    {
      n = read(fd, &mb->buf[off], sizeof(mb->buf) - 1 - off);
      if (n <= 0)
        {
          break;
        }

      off += n;
    }

  status = dpclose(fd, pid);

  resp = (FAR struct nxflash_system_resp_s *)mb->buf;
  resp->exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -ECHILD;
  mb->len = off;
  return 0;
}
#endif

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: nxflash_dispatch
 *
 * Description:
 *   Dispatch a freshly received host request to its opcode handler.
 *   Called by the daemon main loop after the request checksum has been
 *   verified; the handler is responsible for updating mb->len to reflect
 *   the response payload size.  Unknown opcodes are rejected with
 *   -EINVAL and a syslog warning.
 *
 *   Whether NXFLASH_CMD_SYSTEM is recognised depends on
 *   CONFIG_SYSTEM_NXFLASH_CMD_SYSTEM; without it the opcode falls
 *   through to the default case and is reported as unknown.
 *
 * Input Parameters:
 *   mb - mailbox; mb->opcode selects the handler, the rest of the
 *        struct is owned by the chosen handler
 *
 * Returned Value:
 *   The handler's return value (0 on success, negative errno on
 *   failure).  -EINVAL when the opcode has no handler.
 *
 ****************************************************************************/

int nxflash_dispatch(FAR struct nxflash_s *mb)
{
  switch (mb->opcode)
    {
      case NXFLASH_CMD_LIST:
        return cmd_list(mb);

      case NXFLASH_CMD_OPEN:
        return cmd_open(mb);

      case NXFLASH_CMD_CLOSE:
        return cmd_close(mb);

      case NXFLASH_CMD_WRITE:
        return cmd_write(mb);

      case NXFLASH_CMD_READ:
        return cmd_read(mb);

#ifdef CONFIG_SYSTEM_NXFLASH_CMD_SYSTEM
      case NXFLASH_CMD_SYSTEM:
        return cmd_system(mb);
#endif

      default:
        syslog(LOG_WARNING, "[nxflash] unknown opcode: %u\n",
             (unsigned)mb->opcode);
        mb->len = 0;
        return -EINVAL;
    }
}
