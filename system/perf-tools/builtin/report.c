/****************************************************************************
 * apps/system/perf-tools/builtin/report.c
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
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <nuttx/allsyms.h>
#include <nuttx/perf.h>
#include <nuttx/symtab.h>

#include "builtin.h"
#include "perf-data.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define PERF_MAGIC 0x32454c4946524550ULL

/* Upper bound on a single record, matching record.c */

#define PERF_RECORD_MAX_SIZE 512

/* Symbols tracked by "perf report"; the rest go to an overflow bucket */

#define PERF_REPORT_MAX_SYMS 256

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct perf_file_section_s
{
  uint64_t offset;
  uint64_t size;
};

struct perf_file_header_s
{
  uint64_t magic;
  uint64_t size;
  uint64_t attr_size;
  struct perf_file_section_s attrs;
  struct perf_file_section_s data;
  struct perf_file_section_s event_types;
  uint64_t flags;
  uint64_t flags1[3];
};

struct perf_file_attr_s
{
  struct perf_event_attr_s attr;
  struct perf_file_section_s ids;
};

/* Histogram entry for "perf report".  One per distinct symbol (or raw IP
 * when no symbol is found).  Sorted by count descending before printing.
 */

struct hist_entry_s
{
  uintptr_t ip;           /* representative IP (first sample for this sym) */
  FAR const char *sym;    /* symbol name, or NULL if unresolved */
  size_t sym_offset;      /* offset from the symbol start */
  uint64_t count;         /* number of samples */
  uint64_t period_sum;    /* sum of sample periods */
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

/* Usage strings */

static const char report_usage[] =
  "perf report [<options>]";

static const char script_usage[] =
  "perf script [<options>]";

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: resolve_ip
 *
 * Description:
 *   Resolve an IP to the nearest preceding symbol and its offset.
 *
 * Returned Value:
 *   The symbol name (statically allocated), or NULL if unresolved.
 *
 ****************************************************************************/

static FAR const char *resolve_ip(uintptr_t ip, FAR size_t *offset)
{
#ifdef CONFIG_ALLSYMS
  FAR const struct symtab_s *sym;

  sym = allsyms_findbyvalue((FAR void *)(ip & ~(uintptr_t)1), offset);
  if (sym == NULL)
    {
      return NULL;
    }

  return sym->sym_name;
#else
  /* Without CONFIG_ALLSYMS there is no in-kernel symbol table, so the
   * caller falls back to printing the raw address.
   */

  UNUSED(ip);
  *offset = 0;
  return NULL;
#endif
}

/****************************************************************************
 * Name: read_header
 *
 * Description:
 *   Read the perf.data header and locate the data section.
 *
 * Returned Value:
 *   Zero on success with data_off/data_size filled in, or a negated errno.
 *
 ****************************************************************************/

static int read_header(int fd, FAR uint64_t *data_off,
                       FAR uint64_t *data_size)
{
  struct perf_file_header_s hdr;
  ssize_t n;

  n = pread(fd, &hdr, sizeof(hdr), 0);
  if (n < (ssize_t)sizeof(hdr))
    {
      fprintf(stderr, "perf: cannot read header\n");
      return -EIO;
    }

  if (hdr.magic != PERF_MAGIC)
    {
      fprintf(stderr, "perf: bad magic 0x%" PRIx64 "\n", hdr.magic);
      return -EINVAL;
    }

  *data_off = hdr.data.offset;
  *data_size = hdr.data.size;
  return 0;
}

/****************************************************************************
 * Name: read_record
 *
 * Description:
 *   Read one record from the data section at the given offset, filling *hdr
 *   and copying the payload into payload[].
 *
 * Returned Value:
 *   The total record size, 0 at EOF, or a negated errno.
 *
 ****************************************************************************/

static ssize_t read_record(int fd, uint64_t data_off, uint64_t data_size,
                           uint64_t pos, FAR struct perf_event_header_s *hdr,
                           FAR uint8_t *payload, size_t payload_cap)
{
  ssize_t n;
  size_t payload_len;

  if (pos + sizeof(*hdr) > data_size)
    {
      return 0;  /* EOF */
    }

  n = pread(fd, hdr, sizeof(*hdr), data_off + pos);
  if (n < (ssize_t)sizeof(*hdr))
    {
      return -EIO;
    }

  if (hdr->size < sizeof(*hdr) || hdr->size > PERF_RECORD_MAX_SIZE)
    {
      fprintf(stderr, "perf: corrupt record size %" PRIu16
                      " at offset %" PRIu64 "\n", hdr->size, pos);
      return -EIO;
    }

  payload_len = hdr->size - sizeof(*hdr);
  if (payload_len > payload_cap)
    {
      fprintf(stderr, "perf: record payload %zu exceeds cap %zu\n",
              payload_len, payload_cap);
      return -EIO;
    }

  if (payload_len > 0)
    {
      n = pread(fd, payload, payload_len, data_off + pos + sizeof(*hdr));
      if (n < (ssize_t)payload_len)
        {
          return -EIO;
        }
    }

  return hdr->size;
}

/****************************************************************************
 * Name: parse_sample
 *
 * Description:
 *   Parse the body of a PERF_RECORD_SAMPLE record.  "perf record" always
 *   sets sample_type to IP | TID | ID | PERIOD (optionally + CALLCHAIN with
 *   -g), and the field order matches perf_output_sample().
 *
 * Returned Value:
 *   The number of bytes consumed, or -1 if the payload is too short.
 *
 ****************************************************************************/

static ssize_t parse_sample(FAR const uint8_t *buf, size_t len,
                            FAR uint64_t *ip,
                            FAR uint32_t *pid, FAR uint32_t *tid,
                            FAR uint64_t *period,
                            FAR const uint64_t **callchain,
                            FAR uint64_t *nr_callchain)
{
  size_t off = 0;

  /* PERF_SAMPLE_IP */

  if (off + sizeof(uint64_t) > len)
    {
      return -1;
    }

  *ip = *(FAR const uint64_t *)(buf + off);
  off += sizeof(uint64_t);

  /* PERF_SAMPLE_TID: { u32 pid, u32 tid } */

  if (off + 2 * sizeof(uint32_t) > len)
    {
      return -1;
    }

  *pid = *(FAR const uint32_t *)(buf + off);
  *tid = *(FAR const uint32_t *)(buf + off + sizeof(uint32_t));
  off += 2 * sizeof(uint32_t);

  /* PERF_SAMPLE_ID */

  if (off + sizeof(uint64_t) > len)
    {
      return -1;
    }

  off += sizeof(uint64_t);  /* skip id, unused by report/script */

  /* PERF_SAMPLE_PERIOD */

  if (off + sizeof(uint64_t) > len)
    {
      return -1;
    }

  *period = *(FAR const uint64_t *)(buf + off);
  off += sizeof(uint64_t);

  /* PERF_SAMPLE_CALLCHAIN: { u64 nr, u64 ips[nr] } */

  if (off < len)
    {
      if (off + sizeof(uint64_t) > len)
        {
          return -1;
        }

      *nr_callchain = *(FAR const uint64_t *)(buf + off);
      off += sizeof(uint64_t);

      if (*nr_callchain > 0)
        {
          size_t need = *nr_callchain * sizeof(uint64_t);

          if (off + need > len)
            {
              return -1;
            }

          *callchain = (FAR const uint64_t *)(buf + off);
          off += need;
        }
    }
  else
    {
      *nr_callchain = 0;
      *callchain = NULL;
    }

  return off;
}

/****************************************************************************
 * Name: print_sym
 *
 * Description:
 *   Print a symbol with offset, like "worker_thread+0x330", falling back to
 *   the raw IP when no symbol is found.
 *
 ****************************************************************************/

static void print_sym(uintptr_t ip)
{
  size_t offset;
  FAR const char *sym = resolve_ip(ip, &offset);

  if (sym != NULL)
    {
      printf("%s+0x%zx", sym, offset);
    }
  else
    {
      printf("0x%" PRIxPTR, ip);
    }
}

/****************************************************************************
 * "perf report"
 ****************************************************************************/

/****************************************************************************
 * Name: hist_insert
 *
 * Description:
 *   Insert or update a histogram entry for the given IP.  The histogram is a
 *   flat array scanned linearly, which is cheaper than a hash table at the
 *   sample counts these targets produce.
 *
 ****************************************************************************/

static void hist_insert(FAR struct hist_entry_s *hist, FAR int *nr,
                        uintptr_t ip, uint64_t period)
{
  FAR struct hist_entry_s *e;
  size_t offset;
  FAR const char *sym;
  int i;

  sym = resolve_ip(ip, &offset);

  /* Look for an existing entry with the same symbol (or same raw IP
   * when unresolved).  Grouping by symbol rather than by exact IP gives
   * a more useful overview.
   */

  for (i = 0; i < *nr; i++)
    {
      e = &hist[i];
      if (sym != NULL)
        {
          if (e->sym != NULL && strcmp(e->sym, sym) == 0)
            {
              e->count++;
              e->period_sum += period;
              return;
            }
        }
      else
        {
          if (e->sym == NULL && e->ip == ip)
            {
              e->count++;
              e->period_sum += period;
              return;
            }
        }
    }

  if (*nr >= PERF_REPORT_MAX_SYMS)
    {
      /* Overflow bucket: reuse the last slot if it is already the
       * overflow marker (sym == NULL, ip == 0), otherwise claim it.
       */

      e = &hist[PERF_REPORT_MAX_SYMS - 1];
      if (e->sym != NULL || e->ip != 0)
        {
          e->sym = NULL;
          e->ip = 0;
          e->count = 0;
          e->period_sum = 0;
        }

      e->count++;
      e->period_sum += period;
      *nr = PERF_REPORT_MAX_SYMS;
      return;
    }

  e = &hist[*nr];
  e->ip = ip;
  e->sym = sym;
  e->sym_offset = offset;
  e->count = 1;
  e->period_sum = period;
  (*nr)++;
}

/****************************************************************************
 * Name: hist_sort
 *
 * Description:
 *   Sort histogram entries by count, descending.  Insertion sort is enough
 *   since the histogram holds at most PERF_REPORT_MAX_SYMS entries.
 *
 ****************************************************************************/

static void hist_sort(FAR struct hist_entry_s *hist, int nr)
{
  int i;
  int j;
  struct hist_entry_s tmp;

  for (i = 1; i < nr; i++)
    {
      tmp = hist[i];
      j = i - 1;
      while (j >= 0 && hist[j].count < tmp.count)
        {
          hist[j + 1] = hist[j];
          j--;
        }

      hist[j + 1] = tmp;
    }
}

/****************************************************************************
 * Name: cmd_report_impl
 *
 * Description:
 *   Aggregate the samples in perf.data by symbol and print a sorted
 *   histogram.
 *
 * Returned Value:
 *   Zero on success, or a negated errno.
 *
 ****************************************************************************/

static int cmd_report_impl(int argc, FAR const char **argv)
{
  FAR const char *filename = PERF_SAVE_FILE_NAME;
  FAR struct hist_entry_s *hist;
  struct perf_event_header_s hdr;
  FAR uint8_t *payload;
  uint64_t data_off;
  uint64_t data_size;
  uint64_t pos;
  uint64_t total_samples = 0;
  uint64_t total_lost = 0;
  uint64_t total_period = 0;
  int fd;
  int nr;
  int i;
  int ret;

  /* Accept -i <file> to override the input path. */

  for (i = 1; i < argc; i++)
    {
      if (!strcmp(argv[i], "-i") && i + 1 < argc)
        {
          filename = argv[++i];
        }
      else
        {
          printf("\n Usage: %s\n", report_usage);
          printf("   -i, --input <file>   input file (default: %s)\n",
                 PERF_SAVE_FILE_NAME);
          return -EINVAL;
        }
    }

  fd = open(filename, O_RDONLY);
  if (fd < 0)
    {
      fprintf(stderr, "perf: cannot open %s\n", filename);
      return -EINVAL;
    }

  ret = read_header(fd, &data_off, &data_size);
  if (ret < 0)
    {
      close(fd);
      return ret;
    }

  hist = calloc(PERF_REPORT_MAX_SYMS, sizeof(struct hist_entry_s));
  payload = malloc(PERF_RECORD_MAX_SIZE);
  if (hist == NULL || payload == NULL)
    {
      fprintf(stderr, "perf: out of memory\n");
      free(hist);
      free(payload);
      close(fd);
      return -ENOMEM;
    }

  nr = 0;
  pos = 0;

  while (pos < data_size)
    {
      uint64_t ip = 0;
      uint32_t pid = 0;
      uint32_t tid = 0;
      uint64_t period = 0;
      FAR const uint64_t *cc = NULL;
      uint64_t nr_cc = 0;
      ssize_t consumed;

      consumed = read_record(fd, data_off, data_size, pos, &hdr,
                             payload, PERF_RECORD_MAX_SIZE);
      if (consumed <= 0)
        {
          break;
        }

      if (hdr.type == PERF_RECORD_SAMPLE)
        {
          total_samples++;
          if (parse_sample(payload, hdr.size - sizeof(hdr),
                           &ip, &pid, &tid, &period, &cc, &nr_cc) < 0)
            {
              pos += consumed;
              continue;
            }

          /* With -g, aggregate by the deepest callchain frame rather
           * than the leaf IP: the leaf is always the same (the sampling
           * timer entry point), so it is not useful for finding hotspots.
           * The first non-skip frame in the chain is the caller that
           * triggered the overflow.
           */

          if (cc != NULL && nr_cc > 0)
            {
              hist_insert(hist, &nr, (uintptr_t)cc[0], period);
            }
          else
            {
              hist_insert(hist, &nr, (uintptr_t)ip, period);
            }

          total_period += period;
        }
      else if (hdr.type == PERF_RECORD_LOST)
        {
          /* LOST record: { u64 id, u64 lost } */

          if (hdr.size - sizeof(hdr) >= 2 * sizeof(uint64_t))
            {
              total_lost += *(FAR const uint64_t *)(payload +
                                   sizeof(uint64_t));
            }
        }

      pos += consumed;
    }

  close(fd);

  hist_sort(hist, nr);

  /* Print the report. */

  printf("\n");
  printf("# Samples: %" PRIu64, total_samples);
  if (total_lost)
    {
      printf("  (lost: %" PRIu64 ")", total_lost);
    }

  printf("\n# Period:  %" PRIu64 "\n#\n", total_period);
  printf("# %8s  %8s  %s\n", "Overhead", "Samples", "Symbol");
  printf("# %8s  %8s  %s\n", "--------", "-------", "------");

  for (i = 0; i < nr; i++)
    {
      FAR struct hist_entry_s *e = &hist[i];
      float pct = total_period > 0 ?
                  100.0f * e->period_sum / total_period : 0.0f;

      if (e->sym == NULL && e->ip == 0)
        {
          printf("  %7.2f%%  %8" PRIu64 "  [overflow / unresolved]\n",
                 pct, e->count);
        }
      else if (e->sym != NULL)
        {
          printf("  %7.2f%%  %8" PRIu64 "  %s+0x%zx\n",
                 pct, e->count, e->sym, e->sym_offset);
        }
      else
        {
          printf("  %7.2f%%  %8" PRIu64 "  0x%" PRIxPTR "\n",
                 pct, e->count, e->ip);
        }
    }

  printf("\n");
  free(hist);
  free(payload);
  return 0;
}

/****************************************************************************
 * "perf script"
 ****************************************************************************/

/****************************************************************************
 * Name: cmd_script_impl
 *
 * Description:
 *   Dump every sample in perf.data as one line, for offline processing.
 *
 * Returned Value:
 *   Zero on success, or a negated errno.
 *
 ****************************************************************************/

static int cmd_script_impl(int argc, FAR const char **argv)
{
  FAR const char *filename = PERF_SAVE_FILE_NAME;
  struct perf_event_header_s hdr;
  FAR uint8_t *payload;
  uint64_t data_off;
  uint64_t data_size;
  uint64_t pos;
  int fd;
  int i;
  int ret;

  for (i = 1; i < argc; i++)
    {
      if (!strcmp(argv[i], "-i") && i + 1 < argc)
        {
          filename = argv[++i];
        }
      else
        {
          printf("\n Usage: %s\n", script_usage);
          printf("   -i, --input <file>   input file (default: %s)\n",
                 PERF_SAVE_FILE_NAME);
          return -EINVAL;
        }
    }

  fd = open(filename, O_RDONLY);
  if (fd < 0)
    {
      fprintf(stderr, "perf: cannot open %s\n", filename);
      return -EINVAL;
    }

  ret = read_header(fd, &data_off, &data_size);
  if (ret < 0)
    {
      close(fd);
      return ret;
    }

  payload = malloc(PERF_RECORD_MAX_SIZE);
  if (payload == NULL)
    {
      fprintf(stderr, "perf: out of memory\n");
      close(fd);
      return -ENOMEM;
    }

  pos = 0;

  while (pos < data_size)
    {
      uint64_t ip = 0;
      uint32_t pid = 0;
      uint32_t tid = 0;
      uint64_t period = 0;
      FAR const uint64_t *cc = NULL;
      uint64_t nr_cc = 0;
      ssize_t consumed;

      consumed = read_record(fd, data_off, data_size, pos, &hdr,
                             payload, PERF_RECORD_MAX_SIZE);
      if (consumed <= 0)
        {
          break;
        }

      if (hdr.type == PERF_RECORD_SAMPLE)
        {
          if (parse_sample(payload, hdr.size - sizeof(hdr),
                           &ip, &pid, &tid, &period, &cc, &nr_cc) < 0)
            {
              pos += consumed;
              continue;
            }

          /* One line per sample, similar to upstream "perf script":
           *   <pid>/<tid> <period> <ip> [<symbol>+offset]
           * With -g, the callchain follows on indented lines.
           */

          printf("%" PRIu32 "/%" PRIu32 " period=%" PRIu64
                 " ip=0x%" PRIx64 " ", pid, tid, period, ip);

          print_sym((uintptr_t)ip);

          if (cc != NULL && nr_cc > 0)
            {
              uint64_t j;

              printf("\n");
              for (j = 0; j < nr_cc; j++)
                {
                  size_t offset;
                  FAR const char *sym;

                  printf("\t");
                  sym = resolve_ip((uintptr_t)cc[j], &offset);
                  if (sym != NULL)
                    {
                      printf("%s+0x%zx", sym, offset);
                    }
                  else
                    {
                      printf("0x%" PRIx64, cc[j]);
                    }

                  printf("\n");
                }
            }
          else
            {
              printf("\n");
            }
        }
      else if (hdr.type == PERF_RECORD_LOST)
        {
          if (hdr.size - sizeof(hdr) >= 2 * sizeof(uint64_t))
            {
              uint64_t lost = *(FAR const uint64_t *)(payload +
                                 sizeof(uint64_t));

              printf("[LOST] lost=%" PRIu64 "\n", lost);
            }
        }

      pos += consumed;
    }

  close(fd);
  free(payload);
  return 0;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int cmd_report(int argc, FAR const char **argv)
{
  return cmd_report_impl(argc, argv);
}

int cmd_script(int argc, FAR const char **argv)
{
  return cmd_script_impl(argc, argv);
}
