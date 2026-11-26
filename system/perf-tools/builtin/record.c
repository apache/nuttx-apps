/****************************************************************************
 * apps/system/perf-tools/builtin/record.c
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

#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <poll.h>
#include <spawn.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/param.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <sys/stat.h>

#include <nuttx/circbuf.h>
#include <nuttx/clock.h>
#include <nuttx/perf.h>
#include <nuttx/list.h>
#include <nuttx/nuttx.h>
#include <nuttx/streams.h>

#include "builtin.h"
#include "evlist.h"
#include "evsel.h"
#include "parse-options.h"
#include "perf-args.h"
#include "perf-data.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define PERF_MAGIC 0x32454c4946524550ULL
#define PERF_MMAP_SZIE 4096
#define PERF_EVENT_MAX 10

/* Records drained per bounded mmap_read() call */

#define PERF_RECORD_DRAIN_BUDGET 8192

/* Staging buffer size, and the largest record accepted from it */

#define PERF_RECORD_FLUSH_SIZE 2048
#define PERF_RECORD_MAX_SIZE 512

/* Minimum batch worth a write() while sampling is still running */

#define PERF_RECORD_FLUSH_WATERMARK (PERF_RECORD_FLUSH_SIZE / 8)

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
  uint64_t magic; /* PERFILE2 */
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
  struct perf_event_attr_s  attr;
  struct perf_file_section_s  ids;
};

struct sw_event
{
  uint64_t config;
  FAR char *event_name;
  bool flag;
};

struct cmd_record_s
{
  FAR struct lib_sostream_s *out;     /* active seekable output stream */
  union
    {
      struct lib_rawsostream_s file;  /* file (fd) backend */
      struct lib_memsostream_s mem;   /* fixed memory-region backend */
    } sink;
  bool file_output;                   /* true if sink.file fd must be closed */
  uint32_t attr_offset;
  uint32_t data_offset;
  uint32_t data_size;
  int mmap_fd[CONFIG_SMP_NCPUS];            /* use one ring buffer */
  FAR void *mmap_base[CONFIG_SMP_NCPUS];
  uint32_t nr_fds;
  struct pollfd fds[PERF_EVENT_MAX];
  uint32_t buffer_size;
  bool call_chain;
  bool enable_on_exec;                /* defer enable to the spawned workload */
  uint8_t buff[PERF_RECORD_FLUSH_SIZE];
  size_t batched;                     /* bytes staged in buff */
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

static const char record_usage[] =
  "perf record [<options>] [<command>]";

static const struct option_s record_options[] =
{
  OPT_STRING('a', "all-cpus", "system-wide collection from all CPUs"),
  OPT_STRING('c', "count <n>", "event period to sample (us)"),
  OPT_STRING('C', "cpu <cpu>", "list of cpus to monitor in system-wide"),
  OPT_STRING('e', "event <event>",
             "event selector. use 'perf list' to list available events"),
  OPT_STRING('p', "pid <pid>", "stat events on existing process id"),
  OPT_STRING('m', "--mmap-size <size>", "size of mmap buffer"),
  OPT_STRING('o', "output <file|start:len>",
             "output to a file path or a fixed memory region"),
  OPT_STRING('g', " ", "enables call-graph recording"),
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void record_cmds_help(int sname)
{
  unsigned int i = 0;
  unsigned int longest = 0;

  printf("\n Usage: %s\n\n", record_usage);

  for (i = 0; i < nitems(record_options); i++)
    {
      if (longest < strlen(record_options[i].long_name))
        {
          longest = strlen(record_options[i].long_name);
        }
    }

  for (i = 0; i < nitems(record_options); i++)
    {
      if (!sname || sname == record_options[i].short_name)
        {
          printf("   -%c, --%-*s   %s\n", record_options[i].short_name,
                                  longest, record_options[i].long_name,
                                  record_options[i].help);
        }
    }

  printf("\n");
}

static int do_write(FAR struct lib_sostream_s *out, FAR void *buf,
                    size_t size)
{
  FAR uint8_t *ptr = buf;

  while (size)
    {
      ssize_t ret = lib_stream_puts(out, ptr, size);

      /* A negative result is a hard error; zero means the sink is full
       * (the fixed memory region ran out), which we also treat as failure
       * rather than spinning forever.
       */

      if (ret <= 0)
        {
          fprintf(stderr, "cannot write\n");
          return ret < 0 ? ret : -ENOSPC;
        }

      size -= ret;
      ptr += ret;
    }

  return 0;
}

/****************************************************************************
 * Name: record_flush_batch
 *
 * Description:
 *   Write out the records staged by record_drain_buffers() and reset the
 *   staging offset.  Coalescing means one write() per batch instead of one
 *   per record; see PERF_RECORD_FLUSH_SIZE.
 *
 ****************************************************************************/

static int record_flush_batch(FAR struct cmd_record_s *rec)
{
  int ret;

  if (rec->batched == 0)
    {
      return 0;
    }

  ret = do_write(rec->out, rec->buff, rec->batched);
  rec->batched = 0;

  return ret;
}

/****************************************************************************
 * Name: record_drain_buffers
 *
 * Description:
 *   Drain every CPU ring buffer once, staging whole records into rec->buff.
 *   A budget of 0 drains until the buffers are empty, which only converges
 *   once sampling is disabled.  Any partial batch is left staged for the
 *   caller to flush.
 *
 * Returned Value:
 *   Number of records drained, or a negated errno on failure.
 *
 ****************************************************************************/

static ssize_t record_drain_buffers(FAR struct cmd_record_s *rec,
                                    size_t budget)
{
  FAR uint8_t *batch = rec->buff;
  size_t nrecords = 0;

  for (int i = 0; i < CONFIG_SMP_NCPUS; i++)
    {
      FAR struct circbuf_s *cbuf = rec->mmap_base[i];
      int cret;

      if (!cbuf)
        {
          continue;
        }

      /* Read one bulk span and split it locally, since probing each record
       * header costs as much as reading the record.
       */

      while (true)
        {
          size_t avail = circbuf_used(cbuf);
          size_t want;
          size_t parsed;
          ssize_t got;

          if (avail < sizeof(struct perf_event_header_s))
            {
              break;
            }

          /* Make room if the staging buffer cannot take a useful span. */

          if (PERF_RECORD_FLUSH_SIZE - rec->batched <
              sizeof(struct perf_event_header_s))
            {
              cret = record_flush_batch(rec);
              if (cret < 0)
                {
                  return cret;
                }
            }

          want = PERF_RECORD_FLUSH_SIZE - rec->batched;
          if (want > avail)
            {
              want = avail;
            }

          got = circbuf_read(cbuf, batch + rec->batched, want);
          if (got < 0)
            {
              return got;
            }

          if (got == 0)
            {
              break;
            }

          /* Keep only whole records; a bad header size means corruption. */

          parsed = 0;
          while (parsed + sizeof(struct perf_event_header_s) <= (size_t)got)
            {
              FAR struct perf_event_header_s *hdr =
                (FAR struct perf_event_header_s *)
                (batch + rec->batched + parsed);

              if (hdr->size < sizeof(struct perf_event_header_s) ||
                  hdr->size > PERF_RECORD_MAX_SIZE)
                {
                  fprintf(stderr, "corrupt record size %" PRIu16 "\n",
                          hdr->size);
                  return -EIO;
                }

              if (parsed + hdr->size > (size_t)got)
                {
                  break;
                }

              parsed += hdr->size;
              nrecords++;
            }

          /* Rewind tail by the unparsed remainder so the trailing partial
           * record is re-read once the producer has finished it.
           */

          if (parsed < (size_t)got)
            {
              cbuf->tail -= (size_t)got - parsed;
            }

          if (parsed == 0)
            {
              /* Not even one whole record yet -- wait for the producer. */

              break;
            }

          rec->batched += parsed;
          rec->data_size += parsed;

          /* Yield once the budget is spent; the staged batch carries over. */

          if (budget != 0 && nrecords >= budget)
            {
              goto done;
            }
        }
    }

done:
  return nrecords;
}

/****************************************************************************
 * Name: mmap_read
 *
 * Description:
 *   Bounded drain for the sampling loop, so the caller can re-check its exit
 *   conditions.  Partial batches stay staged across rounds until they are
 *   worth a write().
 *
 ****************************************************************************/

static int mmap_read(FAR struct cmd_record_s *rec)
{
  ssize_t ret = record_drain_buffers(rec, PERF_RECORD_DRAIN_BUDGET);

  if (ret < 0)
    {
      return ret;
    }

  if (rec->batched < PERF_RECORD_FLUSH_WATERMARK)
    {
      return 0;
    }

  return record_flush_batch(rec);
}

/****************************************************************************
 * Name: mmap_read_all
 *
 * Description:
 *   Finish-path drain.  Runs only after every event has been disabled, so
 *   draining to empty converges, and always flushes: nothing is left staged
 *   because there is no further round to carry it into.
 *
 ****************************************************************************/

static int mmap_read_all(FAR struct cmd_record_s *rec)
{
  ssize_t ret = record_drain_buffers(rec, 0);

  if (ret < 0)
    {
      return ret;
    }

  return record_flush_batch(rec);
}

static void perf_data_write_header(FAR struct cmd_record_s *rec,
                                   FAR struct evlist_s *evlist)
{
  struct perf_file_header_s f_header;
  struct perf_file_attr_s   f_attr;
  FAR struct perf_evsel_s *evsel;
  FAR struct lib_sostream_s *out = rec->out;

  lib_stream_seek(out, sizeof(f_header), SEEK_SET);

  list_for_every_entry(&evlist->core.entries, evsel,
                       struct perf_evsel_s, node)
    {
      evsel->id_offset = lib_stream_seek(out, 0, SEEK_CUR);
      do_write(out, evsel->id, evsel->ids * sizeof(uint64_t));
    }

  rec->attr_offset = lib_stream_seek(out, 0, SEEK_CUR);

  list_for_every_entry(&evlist->core.entries, evsel,
                       struct perf_evsel_s, node)
    {
      f_attr = (struct perf_file_attr_s)
        {
          .attr = evsel->attr,
          .ids =
            {
              .offset = evsel->id_offset,
              .size   = evsel->ids * sizeof(uint64_t),
            }
        };
      do_write(out, &f_attr, sizeof(f_attr));
    }

  rec->data_offset = lib_stream_seek(out, 0, SEEK_CUR);

  f_header.magic         = PERF_MAGIC;
  f_header.size          = sizeof(f_header);
  f_header.attr_size     = sizeof(f_attr);
  f_header.attrs.offset  = rec->attr_offset;
  f_header.attrs.size    = evlist->core.nr_entries * sizeof(f_attr);
  f_header.data.offset   = rec->data_offset;
  f_header.data.size     = rec->data_size;

  lib_stream_seek(out, 0, SEEK_SET);
  do_write(out, &f_header, sizeof(f_header));
  lib_stream_seek(out, rec->data_offset + rec->data_size, SEEK_SET);
}

/****************************************************************************
 * Name: record_buf_index
 *
 * Description:
 *   Map an event's CPU to its ring buffer slot in rec->mmap_base[].
 *
 *   A task-bound event carries cpu == -1: that is the kernel's encoding for
 *   "follow the task wherever it is scheduled", not a CPU number.  Such a
 *   capture has a single ring buffer, so it lands in slot 0.  Using the CPU
 *   verbatim would index mmap_base[-1], which aliases the preceding members
 *   of struct cmd_record_s -- mmap_fd[-1] is data_size -- so the mmap()
 *   result and the fd were written over unrelated fields, every mmap_base[]
 *   slot stayed NULL, and mmap_read() found nothing to drain.
 *
 ****************************************************************************/

static int record_buf_index(int cpu)
{
  return cpu == -1 ? 0 : cpu;
}

static void record_evsel_mmap(int cpu, int fd,
                              FAR struct cmd_record_s *rec)
{
  int idx = record_buf_index(cpu);

  ASSERT(idx >= 0 && idx < CONFIG_SMP_NCPUS);

  cpu = idx;

  if (!rec->mmap_base[cpu])
    {
      rec->mmap_base[cpu] = mmap(NULL, rec->buffer_size, PROT_READ,
                                MAP_SHARED, fd, 0);
      ASSERT(rec->mmap_base[cpu] != MAP_FAILED);
      rec->mmap_fd[cpu] = fd;

      /* With enable_on_exec the parent event must stay disabled: it would
       * otherwise count the perf tool itself.  The kernel enables the
       * inherited child events when the workload is spawned.
       */

      if (!rec->enable_on_exec)
        {
          ioctl(fd, PERF_EVENT_IOC_ENABLE, 0);
        }

      rec->fds[rec->nr_fds].fd = fd;
      rec->fds[rec->nr_fds].events = POLLIN;
      rec->nr_fds++;
    }
  else
    {
      ioctl(fd, PERF_EVENT_IOC_SET_OUTPUT, rec->mmap_fd[cpu]);

      if (!rec->enable_on_exec)
        {
          ioctl(fd, PERF_EVENT_IOC_ENABLE, 0);
        }
    }
}

static int record_evsel_open(FAR struct perf_evsel_s *evsel,
                             FAR struct evlist_s *evlist,
                             FAR struct cmd_record_s *rec)
{
  int fd;
  uint64_t id;

  /* One event per evsel: the evlist already fanned out per CPU, so opening
   * every CPU again here would create CONFIG_SMP_NCPUS^2 events.  A
   * task-bound evsel has cpu == -1 and keeps its buffer in slot 0.
   */

  fd = perf_event_open(&evsel->attr, evsel->pid, evsel->cpu, -1, O_CLOEXEC);
  if (fd < 0)
    {
      return fd;
    }

  record_evsel_mmap(evsel->cpu, fd, rec);
  evsel->evfd = fd;
  ioctl(fd, PERF_EVENT_IOC_ID, &id);
  evsel->id[0] = id;
  evsel->ids++;

  return 0;
}

static int evsel_record_start(FAR struct perf_evsel_s *evsel,
                              FAR struct evlist_s *evlist,
                              FAR struct cmd_record_s *rec)
{
  FAR struct perf_event_attr_s *attr = &evsel->attr;
  int ret = 0;

  attr->read_format  = PERF_FORMAT_TOTAL_TIME_ENABLED |
                       PERF_FORMAT_TOTAL_TIME_RUNNING |
                       PERF_FORMAT_ID;
  attr->sample_type = PERF_SAMPLE_ID | PERF_SAMPLE_IP |
                      PERF_SAMPLE_TID | PERF_SAMPLE_PERIOD;

  if (rec->call_chain)
    {
      attr->sample_type |= PERF_SAMPLE_CALLCHAIN;
    }

  attr->sample_period = evlist->sample_period;
  attr->disabled = 1;
  attr->inherit = 1;

  /* When recording a workload (perf record <cmd>) defer counting to the
   * spawned descendants via enable_on_exec, so the perf tool process that
   * opens the event is not profiled into the workload's data.
   */

  attr->enable_on_exec = rec->enable_on_exec;

  evsel->id = zalloc(CONFIG_SMP_NCPUS * sizeof(uint64_t));
  evsel->ids = 0;

  if (!evsel->id)
    {
      fprintf(stderr, "no memory\n");
      return -ENOMEM;
    }

  ret = record_evsel_open(evsel, evlist, rec);
  if (ret < 0)
    {
      fprintf(stderr, "evsel open error\n");
    }

  return ret;
}

static int record_output_open(FAR struct cmd_record_s *rec,
                              FAR const char *spec)
{
  FAR char *endptr;
  unsigned long start;
  unsigned long len;
  int fd;

  /* "start:len" selects a fixed memory region (both are parsed as numbers,
   * start may be hex).  Anything else is treated as a file path.  A NULL
   * spec falls back to the default perf.data file.
   */

  if (spec != NULL)
    {
      start = strtoul(spec, &endptr, 0);
      if (endptr != spec && *endptr == ':')
        {
          len = strtoul(endptr + 1, &endptr, 0);
          if (*endptr == '\0' && len > 0)
            {
              lib_memsostream(&rec->sink.mem, (FAR char *)(uintptr_t)start,
                              len);
              rec->out = &rec->sink.mem.common;
              return 0;
            }
        }
    }

  fd = open(spec != NULL ? spec : PERF_SAVE_FILE_NAME,
            O_RDWR | O_CREAT | O_TRUNC, S_IRUSR | S_IWUSR);
  if (fd < 0)
    {
      fprintf(stderr, "cannot open %s\n",
              spec != NULL ? spec : PERF_SAVE_FILE_NAME);
      return -errno;
    }

  lib_rawsostream(&rec->sink.file, fd);
  rec->out = &rec->sink.file.common;
  rec->file_output = true;
  return 0;
}

static void record_output_close(FAR struct cmd_record_s *rec)
{
  if (rec->file_output)
    {
      close(rec->sink.file.fd);
    }
}

int perf_record_handle(FAR struct evlist_s *evlist,
                       FAR struct stat_args_s *stat_args)
{
  FAR struct perf_evsel_s *evsel;
  struct cmd_record_s record;
  pid_t child_pid = -1;
  int status = 0;
  struct timespec start_ts;
  struct timespec now_ts;

  /* Deadline uses the monotonic clock, not accumulated poll() timeouts: a
   * single loop iteration can far exceed the nominal 100 ms under -a load,
   * so counting iterations would drift and miss the stop time.
   */

  clock_gettime(CLOCK_MONOTONIC, &start_ts);

  memset(&record, 0, sizeof(struct cmd_record_s));

  status = record_output_open(&record, stat_args->out_file);
  if (status < 0)
    {
      goto err;
    }

  if (stat_args->buffer_size > PERF_MMAP_SZIE)
    {
      record.buffer_size = ALIGN_UP(stat_args->buffer_size, 0x0f);
    }
  else
    {
      record.buffer_size = PERF_MMAP_SZIE;
    }

  record.call_chain = stat_args->call_chain;

  /* enable_on_exec excludes the perf tool itself, but only works for a
   * task-bound capture: CPU-bound events are not inherited by the workload,
   * so they would stay disabled.
   */

  record.enable_on_exec = (stat_args->cmd != NULL) &&
                          !(stat_args->type &
                            (STAT_ARGS_ALL | STAT_ARGS_CPU));

  list_for_every_entry(&evlist->core.entries, evsel,
                       struct perf_evsel_s, node)
    {
      status = evsel_record_start(evsel, evlist, &record);

      if (status < 0)
        {
          fprintf(stderr, "parm is invalid\n");
          goto finish;
        }
    }

  perf_data_write_header(&record, evlist);

  if (stat_args->cmd)
    {
      status = posix_spawn(&child_pid, stat_args->cmd,
                            NULL, NULL,
                            stat_args->cmd_args, NULL);
      if (status < 0 || child_pid < 0)
        {
          fprintf(stderr, "cannot create process\n");
          goto finish;
        }
    }

  while (true)
    {
      if (mmap_read(&record) < 0)
        {
          break;
        }

      if (stat_args->sec > 0)
        {
          struct timespec elapsed;

          clock_gettime(CLOCK_MONOTONIC, &now_ts);
          clock_timespec_subtract(&now_ts, &start_ts, &elapsed);
          if (elapsed.tv_sec >= stat_args->sec)
            {
              break;
            }
        }

      if (child_pid > 0 && waitpid(child_pid, &status, WNOHANG) > 0)
        {
          break;
        }

      status = poll(record.fds, record.nr_fds, 100);

      if (status < 0 && errno != EINTR && errno != EAGAIN)
        {
          break;
        }
    }

finish:

  /* Disable every per-CPU fd before the final drain: evsel->evfd holds only
   * one of them, so evsel_disable() alone would leave the other CPUs
   * sampling and the drain below would never converge.
   */

  for (int i = 0; i < CONFIG_SMP_NCPUS; i++)
    {
      if (record.mmap_base[i])
        {
          ioctl(record.mmap_fd[i], PERF_EVENT_IOC_DISABLE, 0);
        }
    }

  list_for_every_entry(&evlist->core.entries, evsel,
                       struct perf_evsel_s, node)
    {
      evsel_disable((FAR struct evsel_s *)evsel, evlist);
    }

  mmap_read_all(&record);
  perf_data_write_header(&record, evlist);

  /* Close only the fds the evsel owns: evsel->evfd may alias a per-CPU fd
   * closed by the loop below, and a double close() panics under FDCHECK.
   */

  list_for_every_entry(&evlist->core.entries, evsel,
                       struct perf_evsel_s, node)
    {
      bool aliased = false;

      for (int i = 0; i < CONFIG_SMP_NCPUS; i++)
        {
          if (record.mmap_base[i] && evsel->evfd == record.mmap_fd[i])
            {
              aliased = true;
              break;
            }
        }

      if (!aliased)
        {
          evsel_close((FAR struct evsel_s *)evsel, evlist);
        }
    }

  /* Both unmap and close are needed: a live mmap keeps a reference to the
   * kernel event, so perf_free_event() would never run and the event would
   * stay ACTIVE with its hrtimer re-arming.
   */

  for (int i = 0; i < CONFIG_SMP_NCPUS; i++)
    {
      if (record.mmap_base[i])
        {
          munmap(record.mmap_base[i], record.buffer_size);
          close(record.mmap_fd[i]);
          record.mmap_base[i] = NULL;
        }
    }

  record_output_close(&record);
err:
  return status;
}

static int parse_events(FAR struct evlist_s *evlist, FAR char *evstr)
{
  int status = -EINVAL;

  if (evstr)
    {
      status = evlist_set_attrs_by_str(evlist, evstr);
      if (status)
        {
          record_cmds_help(0);
          return status;
        }
    }
  else
    {
      status = evlist_set_attrs_by_str(evlist, "cpu-clock");
      if (status)
        {
          record_cmds_help(0);
          return status;
        }
    }

  return status;
}

static int run_perf_record(FAR struct evlist_s *evlist,
                           FAR struct stat_args_s *stat_args)
{
  int status = 0;

  evlist->cpu = stat_args->cpu;
  evlist->pid = stat_args->pid;
  evlist->sec = stat_args->sec;
  evlist->type = stat_args->type;
  evlist->sample_period = stat_args->sample_period;

  if (stat_args->pid == -1 && stat_args->cpu == -1)
    {
      evlist->system_wide = true;
    }
  else
    {
      evlist->system_wide = false;
    }

  status = parse_events(evlist, stat_args->events);
  if (status < 0)
    {
      return status;
    }

  status = perf_record_handle(evlist, stat_args);

  return status;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int cmd_record(int argc, FAR const char **argv)
{
  FAR struct evlist_s *evlist;
  int status = 0;
  struct stat_args_s stat_args;

  printf("perf pid %d\n", getpid());

  memset(&stat_args, 0, sizeof(struct stat_args_s));

  if (perf_parse_option(argc, (char **)argv, &stat_args) < 0)
    {
      record_cmds_help(0);
      return -EINVAL;
    }

  evlist = evlist_new();
  if (evlist == NULL)
    {
      return -ENOMEM;
    }

  status = run_perf_record(evlist, &stat_args);

  evlist_delete(evlist);

  return status;
}
