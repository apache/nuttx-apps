/****************************************************************************
 * apps/system/coredump/coredump.c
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

#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <syslog.h>
#include <time.h>
#include <unistd.h>
#include <sys/param.h>
#include <sys/stat.h>

#include <nuttx/streams.h>
#include <nuttx/sched.h>
#include <nuttx/coredump.h>
#include <nuttx/elf.h>

#include <limits.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define COREDUMP_PROCFS_CTL        "/proc/coredump/ctl"
#define COREDUMP_COPY_BUFSIZE       512
#define COREDUMP_SEQNO_BEFORE(a, b) ((int32_t)((a) - (b)) < 0)

/****************************************************************************
 * Private Data
 ****************************************************************************/

static FAR const char * const g_levelname[] =
{
  "full",
  "threads",
  "current"
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: coredump_now
 *
 * Description:
 *   Trigger an immediate coredump of the specified process.
 *
 ****************************************************************************/

static int coredump_now(FAR char *filename, int pid, bool hex,
                        uint32_t level)
{
  FAR struct lib_stdoutstream_s *outstream;
  FAR struct lib_hexdumpstream_s *hstream;
#ifdef CONFIG_BOARD_COREDUMP_COMPRESSION
  FAR struct lib_lzfoutstream_s *lstream;
#endif
  char path[PATH_MAX];
  FAR void *stream;
  FAR FILE *file;
  int logmask;
  int ret;

  if (filename != NULL)
    {
      struct stat sb;

      if (stat(filename, &sb) == 0 && S_ISDIR(sb.st_mode))
        {
          struct timespec ts;

          clock_gettime(CLOCK_REALTIME, &ts);
          snprintf(path, sizeof(path), "%s/%d-%jx.core",
                   filename, pid < 0 ? getpid() : pid,
                   (uintmax_t)ts.tv_sec);
          filename = path;
        }

      file = fopen(filename, "w");
      if (file == NULL)
        {
          return -errno;
        }
    }
  else
    {
      file = stdout;
    }

#ifdef CONFIG_BOARD_COREDUMP_COMPRESSION
  hstream = malloc(sizeof(*hstream) + sizeof(*lstream) +
                   sizeof(*outstream));
#else
  hstream = malloc(sizeof(*hstream) + sizeof(*outstream));
#endif

  if (hstream == NULL)
    {
      ret = -ENOMEM;
      goto err;
    }

#ifdef CONFIG_BOARD_COREDUMP_COMPRESSION
  lstream = (FAR void *)(hstream + 1);
  outstream = (FAR void *)(lstream + 1);
#else
  outstream = (FAR void *)(hstream + 1);
#endif

  printf("Start coredump:\n");
  logmask = setlogmask(LOG_ALERT);

  /* Initialize hex output stream */

  lib_stdoutstream(outstream, file);
  if (file == stdout || hex)
    {
      lib_hexdumpstream(hstream, (FAR void *)outstream);
      stream = hstream;
    }
  else
    {
      stream = outstream;
    }

#ifdef CONFIG_BOARD_COREDUMP_COMPRESSION

  /* Initialize LZF compression stream */

  lib_lzfoutstream(lstream, stream);
  stream = lstream;

#endif

  ret = coredump(NULL, stream, pid, level);

  setlogmask(logmask);
#ifdef CONFIG_BOARD_COREDUMP_COMPRESSION
  printf("Coredump finish (Compression Enabled).\n");
#else
  printf("Coredump finish.\n");
#endif

  free(hstream);

err:
  if (filename != NULL)
    {
      fclose(file);
    }

  return ret;
}

#ifdef CONFIG_BOARD_COREDUMP_DEVPATH
/****************************************************************************
 * Name: coredump_read_seqno
 *
 * Description:
 *   Read a slot's sequence number from its plaintext head.
 *
 ****************************************************************************/

static int coredump_read_seqno(FAR struct lib_sistream_s *stream,
                               off_t pos, FAR uint32_t *seqno)
{
  struct coredump_head_s head;
  int ret;

  *seqno = 0;

  ret = lib_sistream_seek(stream, pos, SEEK_SET);
  if (ret < 0)
    {
      return ret;
    }

  ret = lib_sistream_gets(stream, &head, sizeof(head));
  if (ret < 0)
    {
      return ret;
    }

  if (ret != sizeof(head) || head.magic != COREDUMP_MAGIC)
    {
      return -EINVAL;
    }

  *seqno = head.seqno;
  return OK;
}

/****************************************************************************
 * Name: coredump_find_slot
 *
 * Description:
 *   Pick the slot for the next dump and the sequence number to stamp it.
 *
 ****************************************************************************/

static int coredump_find_slot(int fd, size_t devsize, size_t nslot,
                              FAR off_t *offset, FAR uint32_t *seqno)
{
  struct lib_wrapsistream_s wrapstream;
  struct lib_rawsistream_s rawstream;
  uint32_t oldest_seqno = INT32_MAX;
  uint32_t max_seqno = -1;
  off_t oldest_pos = 0;
  off_t empty_pos = -1;
  size_t slotsize;
  size_t i;

  slotsize = devsize / nslot;
  if (slotsize == 0)
    {
      return -EINVAL;
    }

  lib_rawsistream(&rawstream, fd);
  lib_wrapsistream_init(&wrapstream,
                        (FAR struct lib_sistream_s *)&rawstream);

  for (i = 0; i < nslot; i++)
    {
      off_t pos = i * slotsize;
      uint32_t slot_seqno;

      if (coredump_read_seqno((FAR struct lib_sistream_s *)&wrapstream,
                              pos, &slot_seqno) < 0)
        {
          if (empty_pos < 0)
            {
              empty_pos = pos;
            }

          continue;
        }

      if (COREDUMP_SEQNO_BEFORE(max_seqno, slot_seqno))
        {
          max_seqno = slot_seqno;
        }

      if (COREDUMP_SEQNO_BEFORE(slot_seqno, oldest_seqno))
        {
          oldest_seqno = slot_seqno;
          oldest_pos = pos;
        }
    }

  *offset = empty_pos >= 0 ? empty_pos : oldest_pos;
  *seqno = max_seqno + 1;
  return OK;
}

/****************************************************************************
 * Name: coredump_copy_one
 *
 * Description:
 *   Write a fresh head [magic][seqno] at the slot start, then copy
 *   'copysize' payload bytes from the source, wrapping around the device.
 *
 ****************************************************************************/

static int coredump_copy_one(FAR struct lib_sostream_s *dst,
                             FAR struct lib_sistream_s *src,
                             off_t offset, uint32_t seqno, size_t copysize)
{
  struct coredump_head_s head;
  char buf[COREDUMP_COPY_BUFSIZE];
  size_t remaining = copysize;
  int ret;

  head.magic = COREDUMP_MAGIC;
  head.seqno = seqno;

  ret = lib_stream_seek(dst, offset, SEEK_SET);
  if (ret < 0)
    {
      return ret;
    }

  ret = lib_stream_puts(dst, &head, sizeof(head));
  if (ret != sizeof(head))
    {
      return ret < 0 ? ret : -EIO;
    }

  ret = lib_sistream_seek(src, 0, SEEK_SET);
  if (ret < 0)
    {
      return ret;
    }

  while (remaining > 0)
    {
      size_t chunk = MIN(sizeof(buf), remaining);

      ret = lib_sistream_gets(src, buf, chunk);
      if (ret <= 0)
        {
          return ret < 0 ? ret : -EIO;
        }

      chunk = ret;
      ret = lib_stream_puts(dst, buf, chunk);
      if (ret != chunk)
        {
          return ret < 0 ? ret : -EIO;
        }

      remaining -= chunk;
    }

  lib_stream_flush(dst);
  return OK;
}

/****************************************************************************
 * Name: coredump_trigger_scan
 *
 * Description:
 *   Ask the kernel to scan 'path' and expose its dumps under
 *   /proc/coredump by writing "<path> <nslot>" to /proc/coredump/ctl.
 *
 ****************************************************************************/

static int coredump_trigger_scan(FAR const char *path, size_t nslot)
{
  char cmd[PATH_MAX + 32];
  int ret = OK;
  int fd;

  fd = open(COREDUMP_PROCFS_CTL, O_WRONLY | O_CLOEXEC);
  if (fd < 0)
    {
      return -errno;
    }

  snprintf(cmd, sizeof(cmd), "%s %zu", path, nslot);

  if (write(fd, cmd, strlen(cmd)) < 0)
    {
      ret = -errno;
    }

  close(fd);
  return ret;
}

#endif /* CONFIG_BOARD_COREDUMP_DEVPATH */

/****************************************************************************
 * Name: coredump_copy
 *
 * Description:
 *   Persist the source coredump to the target device, clear the source,
 *   and ask the kernel to expose the dump through /proc/coredump.
 *
 ****************************************************************************/

static int coredump_copy(FAR const char *path, size_t nslot)
{
#ifdef CONFIG_BOARD_COREDUMP_DEVPATH
  struct lib_wrapsostream_s dstwrap;
  struct lib_rawsostream_s dstraw;
  struct lib_rawsistream_s srcraw;
  struct coredump_info_s info;
  struct stat sb;
  uint8_t magic[EI_MAGIC_SIZE];
  uint32_t seqno = 0;
  off_t offset = 0;
  off_t payload_size;
  bool compressed;
  int dstfd = -1;
  int clrfd = -1;
  int srcfd;
  int ret;

  srcfd = open(CONFIG_BOARD_COREDUMP_DEVPATH, O_RDONLY | O_CLOEXEC);
  if (srcfd < 0)
    {
      return -errno;
    }

  /* The memdev source has no head; detect a dump by its magic. */

  ret = read(srcfd, magic, sizeof(magic));
  if (ret != sizeof(magic))
    {
      ret = ret < 0 ? -errno : -EIO;
      goto errout;
    }

#ifdef CONFIG_BOARD_COREDUMP_COMPRESSION
  if (magic[0] != 'Z' || magic[1] != 'V')
#else
  if (memcmp(magic, ELFMAG, EI_MAGIC_SIZE) != 0)
#endif
    {
      ret = OK;
      goto errout;
    }

  dstfd = open(path, O_RDWR | O_CLOEXEC);
  if (dstfd < 0)
    {
      ret = -errno;
      goto errout;
    }

  if (stat(path, &sb) < 0)
    {
      ret = -errno;
      goto errout;
    }

  lib_rawsistream(&srcraw, srcfd);
  ret = coredump_get_info((FAR struct lib_sistream_s *)&srcraw, 0,
                          &info, &compressed);
  if (ret < 0)
    {
      goto errout;
    }

  payload_size = info.size;
  if (compressed)
    {
      payload_size = lib_sistream_seek((FAR struct lib_sistream_s *)&srcraw,
                                       0, SEEK_CUR);
      if (payload_size <= 0)
        {
          ret = payload_size < 0 ? payload_size : -EIO;
          goto errout;
        }
    }

  ret = coredump_find_slot(dstfd, sb.st_size, nslot, &offset, &seqno);
  if (ret < 0)
    {
      goto errout;
    }

  lib_rawsostream(&dstraw, dstfd);
  lib_wrapsostream_init(&dstwrap, (FAR struct lib_sostream_s *)&dstraw);

  ret = coredump_copy_one((FAR struct lib_sostream_s *)&dstwrap,
                          (FAR struct lib_sistream_s *)&srcraw,
                          offset, seqno, payload_size);
  if (ret < 0)
    {
      goto errout;
    }

  /* Clear the source magic so the same dump is not transferred twice. */

  memset(magic, 0, sizeof(magic));
  clrfd = open(CONFIG_BOARD_COREDUMP_DEVPATH, O_WRONLY | O_CLOEXEC);
  if (clrfd < 0 || write(clrfd, magic, sizeof(magic)) < 0)
    {
      fprintf(stderr, "Warning: dump copied but source not cleared: %d\n",
              errno);
    }

  ret = coredump_trigger_scan(path, nslot);
  if (ret >= 0)
    {
      printf("Coredump persisted to %s and registered\n", path);
    }

errout:
  if (clrfd >= 0)
    {
      close(clrfd);
    }

  if (dstfd >= 0)
    {
      close(dstfd);
    }

  close(srcfd);
  return ret;
#else
  return -ENOTSUP;
#endif /* CONFIG_BOARD_COREDUMP_DEVPATH */
}

/****************************************************************************
 * usage
 ****************************************************************************/

static void usage(FAR const char *progname, int exitcode)
{
  fprintf(stderr, "%s [option]:\n", progname);
  fprintf(stderr, "Trigger an immediate coredump or copy saved dumps\n");
  fprintf(stderr, "\t -p, --pid <pid>, Default, all thread\n");
  fprintf(stderr, "\t -s, --savepath <path>, save file/dir path\n");
  fprintf(stderr, "\t -x, hex output\n");
  fprintf(stderr, "\t -c, --copy, save crash dump to device (-s) and"
                  " register it under /proc/coredump\n");
  fprintf(stderr, "\t -n, --nslot <count>, number of slots to divide the"
                  " target device into (optional with -c; defaults to 1)\n");
  fprintf(stderr, "\t -l, --level <current|threads|full>, how much memory to"
                  " dump; current keeps only the regions the current context"
                  " needs, full keeps every region.  Default, full\n");
  exit(exitcode);
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * coredump_main
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  FAR char *savepath = NULL;
  int pid = INVALID_PROCESS_ID;
  uint32_t level = COREDUMP_LEVEL_FULL;
  bool hex = false;
  bool copy = false;
  size_t nslot = 1;
  int ret;

  static const struct option options[] =
    {
      {"pid", 1, NULL, 'p'},
      {"savepath", 1, NULL, 's'},
      {"hex", 0, NULL, 'x'},
      {"copy", 0, NULL, 'c'},
      {"nslot", 1, NULL, 'n'},
      {"level", 1, NULL, 'l'},
      {"help", 0, NULL, 'h'},
      {NULL, 0, NULL, 0}
    };

  while ((ret = getopt_long(argc, argv, "p:s:xcn:l:h", options, NULL))
         != ERROR)
    {
      switch (ret)
        {
          case 'p':
            pid = atoi(optarg);
            break;
          case 's':
            savepath = optarg;
            break;
          case 'x':
            hex = true;
            break;
          case 'c':
            copy = true;
            break;
          case 'n':
            {
              FAR char *endptr;

              nslot = strtoul(optarg, &endptr, 0);
              if (endptr == optarg || *endptr != '\0' || nslot == 0)
                {
                  fprintf(stderr, "Invalid nslot value: %s\n", optarg);
                  return EXIT_FAILURE;
                }
            }

            break;
          case 'l':
            {
              size_t i;

              for (i = 0; i < nitems(g_levelname); i++)
                {
                  if (strcmp(optarg, g_levelname[i]) == 0)
                    {
                      level = i;
                      break;
                    }
                }

              if (i == nitems(g_levelname))
                {
                  fprintf(stderr, "Invalid level: %s\n", optarg);
                  return EXIT_FAILURE;
                }
            }

            break;
          case 'h':
          default:
            usage(argv[0], EXIT_SUCCESS);
            break;
        }
    }

  if (copy)
    {
      if (savepath == NULL)
        {
          fprintf(stderr, "Copy mode requires -s <devpath>\n");
          return EXIT_FAILURE;
        }

      ret = coredump_copy(savepath, nslot);
    }
  else
    {
      ret = coredump_now(savepath, pid, hex, level);
    }

  return ret < 0 ? EXIT_FAILURE : EXIT_SUCCESS;
}
