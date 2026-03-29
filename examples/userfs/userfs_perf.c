/****************************************************************************
 * apps/examples/userfs/userfs_perf.c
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

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/types.h>
#include <sys/uio.h>
#include <time.h>
#include <unistd.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define UFSPERF_MOUNTPOINT  "/mnt/ufstest"
#define UFSPERF_BASEPATH    "/tmp"

#ifndef CONFIG_EXAMPLES_USERFS_PERF_ITERATIONS
#  define CONFIG_EXAMPLES_USERFS_PERF_ITERATIONS 1000
#endif

#define WARMUP_ITERATIONS   10

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct perf_result_s
{
  uint64_t total_ns;
  uint64_t min_ns;
  uint64_t max_ns;
  int count;
};

/****************************************************************************
 * Private Functions — Timing
 ****************************************************************************/

static uint64_t gettime_ns(void)
{
  struct timespec ts;

  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000000000ull + ts.tv_nsec;
}

static void perf_init(FAR struct perf_result_s *r)
{
  r->total_ns = 0;
  r->min_ns   = UINT64_MAX;
  r->max_ns   = 0;
  r->count    = 0;
}

static void perf_record(FAR struct perf_result_s *r, uint64_t ns)
{
  r->total_ns += ns;
  r->count++;
  if (ns < r->min_ns)
    {
      r->min_ns = ns;
    }

  if (ns > r->max_ns)
    {
      r->max_ns = ns;
    }
}

static void perf_report(FAR const char *name,
                        FAR const struct perf_result_s *ufs,
                        FAR const struct perf_result_s *direct)
{
  uint64_t ufs_avg;
  uint64_t dir_avg;
  int64_t overhead;

  if (ufs->count == 0 || direct->count == 0)
    {
      printf("  %-20s  SKIPPED\n", name);
      return;
    }

  ufs_avg  = ufs->total_ns / ufs->count;
  dir_avg  = direct->total_ns / direct->count;
  overhead = (int64_t)ufs_avg - (int64_t)dir_avg;

  printf("  %-20s  %8" PRIu64 "  %8" PRIu64 "  %8" PRId64 "\n",
         name, ufs_avg, dir_avg, overhead);
}

/****************************************************************************
 * Private Functions — Helpers
 ****************************************************************************/

static void mkpath(FAR const char *base, FAR const char *name,
                   FAR char *buf, size_t len)
{
  snprintf(buf, len, "%s/%s", base, name);
}

/****************************************************************************
 * Private Functions — Benchmark Runners
 *
 * Each benchmark function runs the operation N times on both paths:
 *   ufs_path  = /mnt/ufstest/<file>  (through userfs IPC)
 *   dir_path  = /tmp/<file>          (direct)
 *
 * The time difference = pure userfs overhead.
 ****************************************************************************/

static void bench_open(int n, FAR const char *ufspath,
                       FAR const char *dirpath)
{
  struct perf_result_s ufs;
  struct perf_result_s direct;
  uint64_t t0;
  uint64_t t1;
  int fd;
  int i;

  /* Prepare: create the files first */

  fd = open(dirpath, O_CREAT | O_WRONLY | O_TRUNC, 0644);
  if (fd >= 0)
    {
      close(fd);
    }

  fd = open(ufspath, O_CREAT | O_WRONLY | O_TRUNC, 0644);
  if (fd >= 0)
    {
      close(fd);
    }

  perf_init(&ufs);
  perf_init(&direct);

  /* Warmup */

  for (i = 0; i < WARMUP_ITERATIONS; i++)
    {
      fd = open(ufspath, O_RDONLY);
      if (fd >= 0)
        {
          close(fd);
        }

      fd = open(dirpath, O_RDONLY);
      if (fd >= 0)
        {
          close(fd);
        }
    }

  /* Benchmark: userfs open */

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      fd = open(ufspath, O_RDONLY);
      t1 = gettime_ns();
      if (fd >= 0)
        {
          perf_record(&ufs, t1 - t0);
          close(fd);
        }
    }

  /* Benchmark: direct open */

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      fd = open(dirpath, O_RDONLY);
      t1 = gettime_ns();
      if (fd >= 0)
        {
          perf_record(&direct, t1 - t0);
          close(fd);
        }
    }

  perf_report("open", &ufs, &direct);
}

static void bench_close(int n, FAR const char *ufspath,
                        FAR const char *dirpath)
{
  struct perf_result_s ufs;
  struct perf_result_s direct;
  uint64_t t0;
  uint64_t t1;
  int fd;
  int i;

  perf_init(&ufs);
  perf_init(&direct);

  /* Warmup */

  for (i = 0; i < WARMUP_ITERATIONS; i++)
    {
      fd = open(ufspath, O_RDONLY);
      if (fd >= 0)
        {
          close(fd);
        }
    }

  /* Benchmark: userfs close */

  for (i = 0; i < n; i++)
    {
      fd = open(ufspath, O_RDONLY);
      if (fd >= 0)
        {
          t0 = gettime_ns();
          close(fd);
          t1 = gettime_ns();
          perf_record(&ufs, t1 - t0);
        }
    }

  /* Benchmark: direct close */

  for (i = 0; i < n; i++)
    {
      fd = open(dirpath, O_RDONLY);
      if (fd >= 0)
        {
          t0 = gettime_ns();
          close(fd);
          t1 = gettime_ns();
          perf_record(&direct, t1 - t0);
        }
    }

  perf_report("close", &ufs, &direct);
}

static void bench_read(int n, FAR const char *ufspath,
                       FAR const char *dirpath, size_t readsize,
                       FAR const char *label)
{
  struct perf_result_s ufs;
  struct perf_result_s direct;
  uint64_t t0;
  uint64_t t1;
  FAR char *buf;
  int fd_u;
  int fd_d;
  int i;

  buf = malloc(readsize);
  if (buf == NULL)
    {
      return;
    }

  fd_u = open(ufspath, O_RDONLY);
  fd_d = open(dirpath, O_RDONLY);
  if (fd_u < 0 || fd_d < 0)
    {
      goto cleanup;
    }

  perf_init(&ufs);
  perf_init(&direct);

  /* Warmup */

  for (i = 0; i < WARMUP_ITERATIONS; i++)
    {
      lseek(fd_u, 0, SEEK_SET);
      read(fd_u, buf, readsize);
    }

  /* Benchmark: userfs read */

  for (i = 0; i < n; i++)
    {
      lseek(fd_u, 0, SEEK_SET);
      t0 = gettime_ns();
      read(fd_u, buf, readsize);
      t1 = gettime_ns();
      perf_record(&ufs, t1 - t0);
    }

  /* Benchmark: direct read */

  for (i = 0; i < n; i++)
    {
      lseek(fd_d, 0, SEEK_SET);
      t0 = gettime_ns();
      read(fd_d, buf, readsize);
      t1 = gettime_ns();
      perf_record(&direct, t1 - t0);
    }

  perf_report(label, &ufs, &direct);

cleanup:
  if (fd_u >= 0)
    {
      close(fd_u);
    }

  if (fd_d >= 0)
    {
      close(fd_d);
    }

  free(buf);
}

static void bench_write(int n, FAR const char *ufspath,
                        FAR const char *dirpath, size_t writesize,
                        FAR const char *label)
{
  struct perf_result_s ufs;
  struct perf_result_s direct;
  uint64_t t0;
  uint64_t t1;
  FAR char *buf;
  int fd_u;
  int fd_d;
  int i;

  buf = malloc(writesize);
  if (buf == NULL)
    {
      return;
    }

  memset(buf, 'A', writesize);

  fd_u = open(ufspath, O_WRONLY);
  fd_d = open(dirpath, O_WRONLY);
  if (fd_u < 0 || fd_d < 0)
    {
      goto cleanup;
    }

  perf_init(&ufs);
  perf_init(&direct);

  /* Warmup */

  for (i = 0; i < WARMUP_ITERATIONS; i++)
    {
      lseek(fd_u, 0, SEEK_SET);
      write(fd_u, buf, writesize);
    }

  /* Benchmark: userfs write */

  for (i = 0; i < n; i++)
    {
      lseek(fd_u, 0, SEEK_SET);
      t0 = gettime_ns();
      write(fd_u, buf, writesize);
      t1 = gettime_ns();
      perf_record(&ufs, t1 - t0);
    }

  /* Benchmark: direct write */

  for (i = 0; i < n; i++)
    {
      lseek(fd_d, 0, SEEK_SET);
      t0 = gettime_ns();
      write(fd_d, buf, writesize);
      t1 = gettime_ns();
      perf_record(&direct, t1 - t0);
    }

  perf_report(label, &ufs, &direct);

cleanup:
  if (fd_u >= 0)
    {
      close(fd_u);
    }

  if (fd_d >= 0)
    {
      close(fd_d);
    }

  free(buf);
}

static void bench_lseek(int n, FAR const char *ufspath,
                        FAR const char *dirpath)
{
  struct perf_result_s ufs;
  struct perf_result_s direct;
  uint64_t t0;
  uint64_t t1;
  int fd_u;
  int fd_d;
  int i;

  fd_u = open(ufspath, O_RDONLY);
  fd_d = open(dirpath, O_RDONLY);
  if (fd_u < 0 || fd_d < 0)
    {
      goto cleanup;
    }

  perf_init(&ufs);
  perf_init(&direct);

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      lseek(fd_u, 0, SEEK_SET);
      t1 = gettime_ns();
      perf_record(&ufs, t1 - t0);
    }

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      lseek(fd_d, 0, SEEK_SET);
      t1 = gettime_ns();
      perf_record(&direct, t1 - t0);
    }

  perf_report("lseek", &ufs, &direct);

cleanup:
  if (fd_u >= 0)
    {
      close(fd_u);
    }

  if (fd_d >= 0)
    {
      close(fd_d);
    }
}

static void bench_ioctl(int n, FAR const char *ufspath,
                        FAR const char *dirpath)
{
  struct perf_result_s ufs;
  struct perf_result_s direct;
  uint64_t t0;
  uint64_t t1;
  int fd_u;
  int fd_d;
  int i;

  fd_u = open(ufspath, O_RDONLY);
  fd_d = open(dirpath, O_RDONLY);
  if (fd_u < 0 || fd_d < 0)
    {
      goto cleanup;
    }

  perf_init(&ufs);
  perf_init(&direct);

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      ioctl(fd_u, 0x12345678, 0);
      t1 = gettime_ns();
      perf_record(&ufs, t1 - t0);
    }

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      ioctl(fd_d, 0x12345678, 0);
      t1 = gettime_ns();
      perf_record(&direct, t1 - t0);
    }

  perf_report("ioctl", &ufs, &direct);

cleanup:
  if (fd_u >= 0)
    {
      close(fd_u);
    }

  if (fd_d >= 0)
    {
      close(fd_d);
    }
}

static void bench_fsync(int n, FAR const char *ufspath,
                        FAR const char *dirpath)
{
  struct perf_result_s ufs;
  struct perf_result_s direct;
  uint64_t t0;
  uint64_t t1;
  int fd_u;
  int fd_d;
  int i;

  fd_u = open(ufspath, O_WRONLY);
  fd_d = open(dirpath, O_WRONLY);
  if (fd_u < 0 || fd_d < 0)
    {
      goto cleanup;
    }

  perf_init(&ufs);
  perf_init(&direct);

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      fsync(fd_u);
      t1 = gettime_ns();
      perf_record(&ufs, t1 - t0);
    }

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      fsync(fd_d);
      t1 = gettime_ns();
      perf_record(&direct, t1 - t0);
    }

  perf_report("fsync", &ufs, &direct);

cleanup:
  if (fd_u >= 0)
    {
      close(fd_u);
    }

  if (fd_d >= 0)
    {
      close(fd_d);
    }
}

static void bench_dup(int n, FAR const char *ufspath,
                      FAR const char *dirpath)
{
  struct perf_result_s ufs;
  struct perf_result_s direct;
  uint64_t t0;
  uint64_t t1;
  int fd_u;
  int fd_d;
  int fd2;
  int i;

  fd_u = open(ufspath, O_RDONLY);
  fd_d = open(dirpath, O_RDONLY);
  if (fd_u < 0 || fd_d < 0)
    {
      goto cleanup;
    }

  perf_init(&ufs);
  perf_init(&direct);

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      fd2 = dup(fd_u);
      t1 = gettime_ns();
      if (fd2 >= 0)
        {
          perf_record(&ufs, t1 - t0);
          close(fd2);
        }
    }

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      fd2 = dup(fd_d);
      t1 = gettime_ns();
      if (fd2 >= 0)
        {
          perf_record(&direct, t1 - t0);
          close(fd2);
        }
    }

  perf_report("dup", &ufs, &direct);

cleanup:
  if (fd_u >= 0)
    {
      close(fd_u);
    }

  if (fd_d >= 0)
    {
      close(fd_d);
    }
}

static void bench_readv(int n, FAR const char *ufspath,
                        FAR const char *dirpath, size_t readsize,
                        FAR const char *label)
{
  struct perf_result_s ufs;
  struct perf_result_s direct;
  struct iovec iov;
  uint64_t t0;
  uint64_t t1;
  FAR char *buf;
  int fd_u;
  int fd_d;
  int i;

  buf = malloc(readsize);
  if (buf == NULL)
    {
      return;
    }

  fd_u = open(ufspath, O_RDONLY);
  fd_d = open(dirpath, O_RDONLY);
  if (fd_u < 0 || fd_d < 0)
    {
      goto cleanup;
    }

  iov.iov_base = buf;
  iov.iov_len  = readsize;

  perf_init(&ufs);
  perf_init(&direct);

  for (i = 0; i < n; i++)
    {
      lseek(fd_u, 0, SEEK_SET);
      t0 = gettime_ns();
      readv(fd_u, &iov, 1);
      t1 = gettime_ns();
      perf_record(&ufs, t1 - t0);
    }

  for (i = 0; i < n; i++)
    {
      lseek(fd_d, 0, SEEK_SET);
      t0 = gettime_ns();
      readv(fd_d, &iov, 1);
      t1 = gettime_ns();
      perf_record(&direct, t1 - t0);
    }

  perf_report(label, &ufs, &direct);

cleanup:
  if (fd_u >= 0)
    {
      close(fd_u);
    }

  if (fd_d >= 0)
    {
      close(fd_d);
    }

  free(buf);
}

static void bench_writev(int n, FAR const char *ufspath,
                         FAR const char *dirpath, size_t writesize,
                         FAR const char *label)
{
  struct perf_result_s ufs;
  struct perf_result_s direct;
  struct iovec iov;
  uint64_t t0;
  uint64_t t1;
  FAR char *buf;
  int fd_u;
  int fd_d;
  int i;

  buf = malloc(writesize);
  if (buf == NULL)
    {
      return;
    }

  memset(buf, 'A', writesize);

  fd_u = open(ufspath, O_WRONLY);
  fd_d = open(dirpath, O_WRONLY);
  if (fd_u < 0 || fd_d < 0)
    {
      goto cleanup;
    }

  iov.iov_base = buf;
  iov.iov_len  = writesize;

  perf_init(&ufs);
  perf_init(&direct);

  for (i = 0; i < n; i++)
    {
      lseek(fd_u, 0, SEEK_SET);
      t0 = gettime_ns();
      writev(fd_u, &iov, 1);
      t1 = gettime_ns();
      perf_record(&ufs, t1 - t0);
    }

  for (i = 0; i < n; i++)
    {
      lseek(fd_d, 0, SEEK_SET);
      t0 = gettime_ns();
      writev(fd_d, &iov, 1);
      t1 = gettime_ns();
      perf_record(&direct, t1 - t0);
    }

  perf_report(label, &ufs, &direct);

cleanup:
  if (fd_u >= 0)
    {
      close(fd_u);
    }

  if (fd_d >= 0)
    {
      close(fd_d);
    }

  free(buf);
}

static void bench_preadv(int n, FAR const char *ufspath,
                         FAR const char *dirpath, size_t readsize,
                         FAR const char *label)
{
  struct perf_result_s ufs;
  struct perf_result_s direct;
  struct iovec iov;
  uint64_t t0;
  uint64_t t1;
  FAR char *buf;
  int fd_u;
  int fd_d;
  int i;

  buf = malloc(readsize);
  if (buf == NULL)
    {
      return;
    }

  fd_u = open(ufspath, O_RDONLY);
  fd_d = open(dirpath, O_RDONLY);
  if (fd_u < 0 || fd_d < 0)
    {
      goto cleanup;
    }

  iov.iov_base = buf;
  iov.iov_len  = readsize;

  perf_init(&ufs);
  perf_init(&direct);

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      preadv(fd_u, &iov, 1, 0);
      t1 = gettime_ns();
      perf_record(&ufs, t1 - t0);
    }

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      preadv(fd_d, &iov, 1, 0);
      t1 = gettime_ns();
      perf_record(&direct, t1 - t0);
    }

  perf_report(label, &ufs, &direct);

cleanup:
  if (fd_u >= 0)
    {
      close(fd_u);
    }

  if (fd_d >= 0)
    {
      close(fd_d);
    }

  free(buf);
}

static void bench_pwritev(int n, FAR const char *ufspath,
                          FAR const char *dirpath, size_t writesize,
                          FAR const char *label)
{
  struct perf_result_s ufs;
  struct perf_result_s direct;
  struct iovec iov;
  uint64_t t0;
  uint64_t t1;
  FAR char *buf;
  int fd_u;
  int fd_d;
  int i;

  buf = malloc(writesize);
  if (buf == NULL)
    {
      return;
    }

  memset(buf, 'A', writesize);

  fd_u = open(ufspath, O_WRONLY);
  fd_d = open(dirpath, O_WRONLY);
  if (fd_u < 0 || fd_d < 0)
    {
      goto cleanup;
    }

  iov.iov_base = buf;
  iov.iov_len  = writesize;

  perf_init(&ufs);
  perf_init(&direct);

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      pwritev(fd_u, &iov, 1, 0);
      t1 = gettime_ns();
      perf_record(&ufs, t1 - t0);
    }

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      pwritev(fd_d, &iov, 1, 0);
      t1 = gettime_ns();
      perf_record(&direct, t1 - t0);
    }

  perf_report(label, &ufs, &direct);

cleanup:
  if (fd_u >= 0)
    {
      close(fd_u);
    }

  if (fd_d >= 0)
    {
      close(fd_d);
    }

  free(buf);
}

static void bench_fstat(int n, FAR const char *ufspath,
                        FAR const char *dirpath)
{
  struct perf_result_s ufs;
  struct perf_result_s direct;
  struct stat st;
  uint64_t t0;
  uint64_t t1;
  int fd_u;
  int fd_d;
  int i;

  fd_u = open(ufspath, O_RDONLY);
  fd_d = open(dirpath, O_RDONLY);
  if (fd_u < 0 || fd_d < 0)
    {
      goto cleanup;
    }

  perf_init(&ufs);
  perf_init(&direct);

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      fstat(fd_u, &st);
      t1 = gettime_ns();
      perf_record(&ufs, t1 - t0);
    }

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      fstat(fd_d, &st);
      t1 = gettime_ns();
      perf_record(&direct, t1 - t0);
    }

  perf_report("fstat", &ufs, &direct);

cleanup:
  if (fd_u >= 0)
    {
      close(fd_u);
    }

  if (fd_d >= 0)
    {
      close(fd_d);
    }
}

static void bench_ftruncate(int n, FAR const char *ufspath,
                            FAR const char *dirpath)
{
  struct perf_result_s ufs;
  struct perf_result_s direct;
  uint64_t t0;
  uint64_t t1;
  int fd_u;
  int fd_d;
  int i;

  fd_u = open(ufspath, O_WRONLY);
  fd_d = open(dirpath, O_WRONLY);
  if (fd_u < 0 || fd_d < 0)
    {
      goto cleanup;
    }

  perf_init(&ufs);
  perf_init(&direct);

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      ftruncate(fd_u, 100);
      t1 = gettime_ns();
      perf_record(&ufs, t1 - t0);
    }

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      ftruncate(fd_d, 100);
      t1 = gettime_ns();
      perf_record(&direct, t1 - t0);
    }

  perf_report("ftruncate", &ufs, &direct);

cleanup:
  if (fd_u >= 0)
    {
      close(fd_u);
    }

  if (fd_d >= 0)
    {
      close(fd_d);
    }
}

static void bench_opendir(int n, FAR const char *ufsdir,
                          FAR const char *dirdir)
{
  struct perf_result_s ufs;
  struct perf_result_s direct;
  uint64_t t0;
  uint64_t t1;
  FAR DIR *dp;
  int i;

  perf_init(&ufs);
  perf_init(&direct);

  /* Warmup */

  for (i = 0; i < WARMUP_ITERATIONS; i++)
    {
      dp = opendir(ufsdir);
      if (dp != NULL)
        {
          closedir(dp);
        }
    }

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      dp = opendir(ufsdir);
      t1 = gettime_ns();
      if (dp != NULL)
        {
          perf_record(&ufs, t1 - t0);
          closedir(dp);
        }
    }

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      dp = opendir(dirdir);
      t1 = gettime_ns();
      if (dp != NULL)
        {
          perf_record(&direct, t1 - t0);
          closedir(dp);
        }
    }

  perf_report("opendir", &ufs, &direct);
}

static void bench_closedir(int n, FAR const char *ufsdir,
                           FAR const char *dirdir)
{
  struct perf_result_s ufs;
  struct perf_result_s direct;
  uint64_t t0;
  uint64_t t1;
  FAR DIR *dp;
  int i;

  perf_init(&ufs);
  perf_init(&direct);

  for (i = 0; i < n; i++)
    {
      dp = opendir(ufsdir);
      if (dp != NULL)
        {
          t0 = gettime_ns();
          closedir(dp);
          t1 = gettime_ns();
          perf_record(&ufs, t1 - t0);
        }
    }

  for (i = 0; i < n; i++)
    {
      dp = opendir(dirdir);
      if (dp != NULL)
        {
          t0 = gettime_ns();
          closedir(dp);
          t1 = gettime_ns();
          perf_record(&direct, t1 - t0);
        }
    }

  perf_report("closedir", &ufs, &direct);
}

static void bench_readdir(int n, FAR const char *ufsdir,
                          FAR const char *dirdir)
{
  struct perf_result_s ufs;
  struct perf_result_s direct;
  uint64_t t0;
  uint64_t t1;
  FAR DIR *dp_u;
  FAR DIR *dp_d;
  int i;

  dp_u = opendir(ufsdir);
  dp_d = opendir(dirdir);
  if (dp_u == NULL || dp_d == NULL)
    {
      goto cleanup;
    }

  perf_init(&ufs);
  perf_init(&direct);

  for (i = 0; i < n; i++)
    {
      rewinddir(dp_u);
      t0 = gettime_ns();
      readdir(dp_u);
      t1 = gettime_ns();
      perf_record(&ufs, t1 - t0);
    }

  for (i = 0; i < n; i++)
    {
      rewinddir(dp_d);
      t0 = gettime_ns();
      readdir(dp_d);
      t1 = gettime_ns();
      perf_record(&direct, t1 - t0);
    }

  perf_report("readdir", &ufs, &direct);

cleanup:
  if (dp_u != NULL)
    {
      closedir(dp_u);
    }

  if (dp_d != NULL)
    {
      closedir(dp_d);
    }
}

static void bench_rewinddir(int n, FAR const char *ufsdir,
                            FAR const char *dirdir)
{
  struct perf_result_s ufs;
  struct perf_result_s direct;
  uint64_t t0;
  uint64_t t1;
  FAR DIR *dp_u;
  FAR DIR *dp_d;
  int i;

  dp_u = opendir(ufsdir);
  dp_d = opendir(dirdir);
  if (dp_u == NULL || dp_d == NULL)
    {
      goto cleanup;
    }

  perf_init(&ufs);
  perf_init(&direct);

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      rewinddir(dp_u);
      t1 = gettime_ns();
      perf_record(&ufs, t1 - t0);
    }

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      rewinddir(dp_d);
      t1 = gettime_ns();
      perf_record(&direct, t1 - t0);
    }

  perf_report("rewinddir", &ufs, &direct);

cleanup:
  if (dp_u != NULL)
    {
      closedir(dp_u);
    }

  if (dp_d != NULL)
    {
      closedir(dp_d);
    }
}

static void bench_stat(int n, FAR const char *ufspath,
                       FAR const char *dirpath)
{
  struct perf_result_s ufs;
  struct perf_result_s direct;
  struct stat st;
  uint64_t t0;
  uint64_t t1;
  int i;

  perf_init(&ufs);
  perf_init(&direct);

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      stat(ufspath, &st);
      t1 = gettime_ns();
      perf_record(&ufs, t1 - t0);
    }

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      stat(dirpath, &st);
      t1 = gettime_ns();
      perf_record(&direct, t1 - t0);
    }

  perf_report("stat", &ufs, &direct);
}

static void bench_statfs(int n)
{
  struct perf_result_s ufs;
  struct perf_result_s direct;
  struct statfs sfs;
  uint64_t t0;
  uint64_t t1;
  int i;

  perf_init(&ufs);
  perf_init(&direct);

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      statfs(UFSPERF_MOUNTPOINT, &sfs);
      t1 = gettime_ns();
      perf_record(&ufs, t1 - t0);
    }

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      statfs(UFSPERF_BASEPATH, &sfs);
      t1 = gettime_ns();
      perf_record(&direct, t1 - t0);
    }

  perf_report("statfs", &ufs, &direct);
}

static void bench_unlink(int n, FAR const char *ufspath,
                         FAR const char *dirpath)
{
  struct perf_result_s ufs;
  struct perf_result_s direct;
  uint64_t t0;
  uint64_t t1;
  int fd;
  int i;

  perf_init(&ufs);
  perf_init(&direct);

  for (i = 0; i < n; i++)
    {
      fd = open(ufspath, O_CREAT | O_WRONLY | O_TRUNC, 0644);
      if (fd >= 0)
        {
          close(fd);
        }

      t0 = gettime_ns();
      unlink(ufspath);
      t1 = gettime_ns();
      perf_record(&ufs, t1 - t0);
    }

  for (i = 0; i < n; i++)
    {
      fd = open(dirpath, O_CREAT | O_WRONLY | O_TRUNC, 0644);
      if (fd >= 0)
        {
          close(fd);
        }

      t0 = gettime_ns();
      unlink(dirpath);
      t1 = gettime_ns();
      perf_record(&direct, t1 - t0);
    }

  perf_report("unlink", &ufs, &direct);
}

static void bench_mkdir(int n, FAR const char *ufspath,
                        FAR const char *dirpath)
{
  struct perf_result_s ufs;
  struct perf_result_s direct;
  uint64_t t0;
  uint64_t t1;
  int i;

  perf_init(&ufs);
  perf_init(&direct);

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      mkdir(ufspath, 0755);
      t1 = gettime_ns();
      perf_record(&ufs, t1 - t0);
      rmdir(ufspath);
    }

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      mkdir(dirpath, 0755);
      t1 = gettime_ns();
      perf_record(&direct, t1 - t0);
      rmdir(dirpath);
    }

  perf_report("mkdir", &ufs, &direct);
}

static void bench_rmdir(int n, FAR const char *ufspath,
                        FAR const char *dirpath)
{
  struct perf_result_s ufs;
  struct perf_result_s direct;
  uint64_t t0;
  uint64_t t1;
  int i;

  perf_init(&ufs);
  perf_init(&direct);

  for (i = 0; i < n; i++)
    {
      mkdir(ufspath, 0755);
      t0 = gettime_ns();
      rmdir(ufspath);
      t1 = gettime_ns();
      perf_record(&ufs, t1 - t0);
    }

  for (i = 0; i < n; i++)
    {
      mkdir(dirpath, 0755);
      t0 = gettime_ns();
      rmdir(dirpath);
      t1 = gettime_ns();
      perf_record(&direct, t1 - t0);
    }

  perf_report("rmdir", &ufs, &direct);
}

static void bench_rename(int n, FAR const char *ufspath,
                         FAR const char *dirpath)
{
  struct perf_result_s ufs;
  struct perf_result_s direct;
  char ufspath2[PATH_MAX];
  char dirpath2[PATH_MAX];
  uint64_t t0;
  uint64_t t1;
  int fd;
  int i;

  snprintf(ufspath2, sizeof(ufspath2), "%s_r", ufspath);
  snprintf(dirpath2, sizeof(dirpath2), "%s_r", dirpath);

  perf_init(&ufs);
  perf_init(&direct);

  /* Create initial files */

  fd = open(ufspath, O_CREAT | O_WRONLY | O_TRUNC, 0644);
  if (fd >= 0)
    {
      close(fd);
    }

  fd = open(dirpath, O_CREAT | O_WRONLY | O_TRUNC, 0644);
  if (fd >= 0)
    {
      close(fd);
    }

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      rename(ufspath, ufspath2);
      t1 = gettime_ns();
      perf_record(&ufs, t1 - t0);
      rename(ufspath2, ufspath);
    }

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      rename(dirpath, dirpath2);
      t1 = gettime_ns();
      perf_record(&direct, t1 - t0);
      rename(dirpath2, dirpath);
    }

  perf_report("rename", &ufs, &direct);

  unlink(ufspath);
  unlink(dirpath);
}

static void bench_chmod(int n, FAR const char *ufspath,
                        FAR const char *dirpath)
{
  struct perf_result_s ufs;
  struct perf_result_s direct;
  uint64_t t0;
  uint64_t t1;
  int i;

  perf_init(&ufs);
  perf_init(&direct);

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      chmod(ufspath, 0644);
      t1 = gettime_ns();
      perf_record(&ufs, t1 - t0);
    }

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      chmod(dirpath, 0644);
      t1 = gettime_ns();
      perf_record(&direct, t1 - t0);
    }

  perf_report("chmod", &ufs, &direct);
}

static void bench_chown(int n, FAR const char *ufspath,
                        FAR const char *dirpath)
{
  struct perf_result_s ufs;
  struct perf_result_s direct;
  uint64_t t0;
  uint64_t t1;
  int i;

  perf_init(&ufs);
  perf_init(&direct);

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      chown(ufspath, getuid(), getgid());
      t1 = gettime_ns();
      perf_record(&ufs, t1 - t0);
    }

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      chown(dirpath, getuid(), getgid());
      t1 = gettime_ns();
      perf_record(&direct, t1 - t0);
    }

  perf_report("chown", &ufs, &direct);
}

static void bench_utimens(int n, FAR const char *ufspath,
                          FAR const char *dirpath)
{
  struct perf_result_s ufs;
  struct perf_result_s direct;
  struct timespec times[2];
  uint64_t t0;
  uint64_t t1;
  int i;

  times[0].tv_sec  = 1000000;
  times[0].tv_nsec = 0;
  times[1].tv_sec  = 2000000;
  times[1].tv_nsec = 0;

  perf_init(&ufs);
  perf_init(&direct);

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      utimensat(AT_FDCWD, ufspath, times, 0);
      t1 = gettime_ns();
      perf_record(&ufs, t1 - t0);
    }

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      utimensat(AT_FDCWD, dirpath, times, 0);
      t1 = gettime_ns();
      perf_record(&direct, t1 - t0);
    }

  perf_report("utimens", &ufs, &direct);
}

static void bench_fchmod(int n, FAR const char *ufspath,
                         FAR const char *dirpath)
{
  struct perf_result_s ufs;
  struct perf_result_s direct;
  uint64_t t0;
  uint64_t t1;
  int fd_u;
  int fd_d;
  int i;

  fd_u = open(ufspath, O_WRONLY);
  fd_d = open(dirpath, O_WRONLY);
  if (fd_u < 0 || fd_d < 0)
    {
      goto cleanup;
    }

  perf_init(&ufs);
  perf_init(&direct);

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      fchmod(fd_u, 0644);
      t1 = gettime_ns();
      perf_record(&ufs, t1 - t0);
    }

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      fchmod(fd_d, 0644);
      t1 = gettime_ns();
      perf_record(&direct, t1 - t0);
    }

  perf_report("fchmod", &ufs, &direct);

cleanup:
  if (fd_u >= 0)
    {
      close(fd_u);
    }

  if (fd_d >= 0)
    {
      close(fd_d);
    }
}

static void bench_syncfs(int n, FAR const char *ufspath,
                         FAR const char *dirpath)
{
  struct perf_result_s ufs;
  struct perf_result_s direct;
  uint64_t t0;
  uint64_t t1;
  int fd_u;
  int fd_d;
  int i;

  fd_u = open(ufspath, O_RDONLY);
  fd_d = open(dirpath, O_RDONLY);
  if (fd_u < 0 || fd_d < 0)
    {
      goto cleanup;
    }

  perf_init(&ufs);
  perf_init(&direct);

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      syncfs(fd_u);
      t1 = gettime_ns();
      perf_record(&ufs, t1 - t0);
    }

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      syncfs(fd_d);
      t1 = gettime_ns();
      perf_record(&direct, t1 - t0);
    }

  perf_report("syncfs", &ufs, &direct);

cleanup:
  if (fd_u >= 0)
    {
      close(fd_u);
    }

  if (fd_d >= 0)
    {
      close(fd_d);
    }
}

static void bench_truncate(int n, FAR const char *ufspath,
                           FAR const char *dirpath)
{
  struct perf_result_s ufs;
  struct perf_result_s direct;
  uint64_t t0;
  uint64_t t1;
  int i;

  perf_init(&ufs);
  perf_init(&direct);

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      truncate(ufspath, 100);
      t1 = gettime_ns();
      perf_record(&ufs, t1 - t0);
    }

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      truncate(dirpath, 100);
      t1 = gettime_ns();
      perf_record(&direct, t1 - t0);
    }

  perf_report("truncate", &ufs, &direct);
}

#ifdef CONFIG_FS_LINKS
static void bench_link(int n, FAR const char *ufspath,
                       FAR const char *dirpath)
{
  struct perf_result_s ufs;
  struct perf_result_s direct;
  char ufslnk[PATH_MAX];
  char dirlnk[PATH_MAX];
  uint64_t t0;
  uint64_t t1;
  int i;

  snprintf(ufslnk, sizeof(ufslnk), "%s_hl", ufspath);
  snprintf(dirlnk, sizeof(dirlnk), "%s_hl", dirpath);

  perf_init(&ufs);
  perf_init(&direct);

  for (i = 0; i < n; i++)
    {
      unlink(ufslnk);
      t0 = gettime_ns();
      link(ufspath, ufslnk);
      t1 = gettime_ns();
      perf_record(&ufs, t1 - t0);
    }

  for (i = 0; i < n; i++)
    {
      unlink(dirlnk);
      t0 = gettime_ns();
      link(dirpath, dirlnk);
      t1 = gettime_ns();
      perf_record(&direct, t1 - t0);
    }

  perf_report("link", &ufs, &direct);

  unlink(ufslnk);
  unlink(dirlnk);
}

static void bench_symlink(int n, FAR const char *ufspath,
                          FAR const char *dirpath)
{
  struct perf_result_s ufs;
  struct perf_result_s direct;
  char ufslnk[PATH_MAX];
  char dirlnk[PATH_MAX];
  uint64_t t0;
  uint64_t t1;
  int i;

  snprintf(ufslnk, sizeof(ufslnk), "%s_sl", ufspath);
  snprintf(dirlnk, sizeof(dirlnk), "%s_sl", dirpath);

  perf_init(&ufs);
  perf_init(&direct);

  for (i = 0; i < n; i++)
    {
      unlink(ufslnk);
      t0 = gettime_ns();
      symlink(ufspath, ufslnk);
      t1 = gettime_ns();
      perf_record(&ufs, t1 - t0);
    }

  for (i = 0; i < n; i++)
    {
      unlink(dirlnk);
      t0 = gettime_ns();
      symlink(dirpath, dirlnk);
      t1 = gettime_ns();
      perf_record(&direct, t1 - t0);
    }

  perf_report("symlink", &ufs, &direct);

  unlink(ufslnk);
  unlink(dirlnk);
}

static void bench_readlink(int n, FAR const char *ufspath,
                           FAR const char *dirpath)
{
  struct perf_result_s ufs;
  struct perf_result_s direct;
  char ufslnk[PATH_MAX];
  char dirlnk[PATH_MAX];
  char buf[PATH_MAX];
  uint64_t t0;
  uint64_t t1;
  int i;

  snprintf(ufslnk, sizeof(ufslnk), "%s_rl", ufspath);
  snprintf(dirlnk, sizeof(dirlnk), "%s_rl", dirpath);

  symlink(ufspath, ufslnk);
  symlink(dirpath, dirlnk);

  perf_init(&ufs);
  perf_init(&direct);

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      readlink(ufslnk, buf, sizeof(buf));
      t1 = gettime_ns();
      perf_record(&ufs, t1 - t0);
    }

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      readlink(dirlnk, buf, sizeof(buf));
      t1 = gettime_ns();
      perf_record(&direct, t1 - t0);
    }

  perf_report("readlink", &ufs, &direct);

  unlink(ufslnk);
  unlink(dirlnk);
}

static void bench_lstat(int n, FAR const char *ufspath,
                        FAR const char *dirpath)
{
  struct perf_result_s ufs;
  struct perf_result_s direct;
  char ufslnk[PATH_MAX];
  char dirlnk[PATH_MAX];
  struct stat st;
  uint64_t t0;
  uint64_t t1;
  int i;

  snprintf(ufslnk, sizeof(ufslnk), "%s_ls", ufspath);
  snprintf(dirlnk, sizeof(dirlnk), "%s_ls", dirpath);

  symlink(ufspath, ufslnk);
  symlink(dirpath, dirlnk);

  perf_init(&ufs);
  perf_init(&direct);

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      lstat(ufslnk, &st);
      t1 = gettime_ns();
      perf_record(&ufs, t1 - t0);
    }

  for (i = 0; i < n; i++)
    {
      t0 = gettime_ns();
      lstat(dirlnk, &st);
      t1 = gettime_ns();
      perf_record(&direct, t1 - t0);
    }

  perf_report("lstat", &ufs, &direct);

  unlink(ufslnk);
  unlink(dirlnk);
}
#endif /* CONFIG_FS_LINKS */

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * userfs_perf_main
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  char ufspath[PATH_MAX];
  char dirpath[PATH_MAX];
  char ufsdir[PATH_MAX];
  char dirdir[PATH_MAX];
  FAR char *buf;
  int iterations;
  int fd;

  iterations = argc > 1 ? atoi(argv[1])
                        : CONFIG_EXAMPLES_USERFS_PERF_ITERATIONS;
  if (iterations <= 0)
    {
      iterations = CONFIG_EXAMPLES_USERFS_PERF_ITERATIONS;
    }

  printf("===== UserFS IPC Overhead Benchmark (N=%d) =====\n", iterations);
  printf("  %-20s  %8s  %8s  %8s\n",
         "OPERATION", "USERFS", "DIRECT", "OVERHEAD");
  printf("  %-20s  %8s  %8s  %8s\n",
         "", "(ns)", "(ns)", "(ns)");
  printf("  ---------------------------------------------------\n");

  /* Set up test file paths */

  mkpath(UFSPERF_MOUNTPOINT, "perf_f", ufspath, sizeof(ufspath));
  mkpath(UFSPERF_BASEPATH, "perf_f", dirpath, sizeof(dirpath));
  strlcpy(ufsdir, UFSPERF_MOUNTPOINT, sizeof(ufsdir));
  strlcpy(dirdir, UFSPERF_BASEPATH, sizeof(dirdir));

  /* Create test files with 4K of data */

  buf = malloc(4096);
  if (buf == NULL)
    {
      fprintf(stderr, "ERROR: malloc failed\n");
      return EXIT_FAILURE;
    }

  memset(buf, 'X', 4096);

  fd = open(dirpath, O_CREAT | O_WRONLY | O_TRUNC, 0644);
  if (fd >= 0)
    {
      write(fd, buf, 4096);
      close(fd);
    }

  fd = open(ufspath, O_CREAT | O_WRONLY | O_TRUNC, 0644);
  if (fd >= 0)
    {
      write(fd, buf, 4096);
      close(fd);
    }

  free(buf);

  /* File I/O benchmarks */

  bench_open(iterations, ufspath, dirpath);
  bench_close(iterations, ufspath, dirpath);
  bench_read(iterations, ufspath, dirpath, 1, "read_1B");
  bench_read(iterations, ufspath, dirpath, 4096, "read_4K");
  bench_write(iterations, ufspath, dirpath, 1, "write_1B");
  bench_write(iterations, ufspath, dirpath, 4096, "write_4K");
  bench_lseek(iterations, ufspath, dirpath);
  bench_ioctl(iterations, ufspath, dirpath);
  bench_fsync(iterations, ufspath, dirpath);
  bench_dup(iterations, ufspath, dirpath);
  bench_readv(iterations, ufspath, dirpath, 4096, "readv_4K");
  bench_writev(iterations, ufspath, dirpath, 4096, "writev_4K");
  bench_preadv(iterations, ufspath, dirpath, 4096, "preadv_4K");
  bench_pwritev(iterations, ufspath, dirpath, 4096, "pwritev_4K");
  bench_fstat(iterations, ufspath, dirpath);
  bench_ftruncate(iterations, ufspath, dirpath);

  /* Directory benchmarks */

  bench_opendir(iterations, ufsdir, dirdir);
  bench_closedir(iterations, ufsdir, dirdir);
  bench_readdir(iterations, ufsdir, dirdir);
  bench_rewinddir(iterations, ufsdir, dirdir);

  /* Path/metadata benchmarks */

  bench_stat(iterations, ufspath, dirpath);
  bench_statfs(iterations);
  bench_unlink(iterations, ufspath, dirpath);

  /* Recreate files after unlink bench */

  fd = open(dirpath, O_CREAT | O_WRONLY | O_TRUNC, 0644);
  if (fd >= 0)
    {
      close(fd);
    }

  fd = open(ufspath, O_CREAT | O_WRONLY | O_TRUNC, 0644);
  if (fd >= 0)
    {
      close(fd);
    }

  mkpath(UFSPERF_MOUNTPOINT, "perf_d", ufspath, sizeof(ufspath));
  mkpath(UFSPERF_BASEPATH, "perf_d", dirpath, sizeof(dirpath));

  bench_mkdir(iterations, ufspath, dirpath);
  bench_rmdir(iterations, ufspath, dirpath);

  mkpath(UFSPERF_MOUNTPOINT, "perf_f", ufspath, sizeof(ufspath));
  mkpath(UFSPERF_BASEPATH, "perf_f", dirpath, sizeof(dirpath));

  /* Recreate files for rename and remaining tests */

  fd = open(dirpath, O_CREAT | O_WRONLY | O_TRUNC, 0644);
  if (fd >= 0)
    {
      close(fd);
    }

  fd = open(ufspath, O_CREAT | O_WRONLY | O_TRUNC, 0644);
  if (fd >= 0)
    {
      close(fd);
    }

  bench_rename(iterations, ufspath, dirpath);

  /* Recreate after rename cleanup */

  fd = open(dirpath, O_CREAT | O_WRONLY | O_TRUNC, 0644);
  if (fd >= 0)
    {
      close(fd);
    }

  fd = open(ufspath, O_CREAT | O_WRONLY | O_TRUNC, 0644);
  if (fd >= 0)
    {
      close(fd);
    }

  bench_chmod(iterations, ufspath, dirpath);
  bench_chown(iterations, ufspath, dirpath);
  bench_utimens(iterations, ufspath, dirpath);
  bench_fchmod(iterations, ufspath, dirpath);
  bench_syncfs(iterations, ufspath, dirpath);
  bench_truncate(iterations, ufspath, dirpath);

  /* Link benchmarks */

#ifdef CONFIG_FS_LINKS
  bench_link(iterations, ufspath, dirpath);
  bench_symlink(iterations, ufspath, dirpath);
  bench_readlink(iterations, ufspath, dirpath);
  bench_lstat(iterations, ufspath, dirpath);
#endif

  /* Cleanup */

  unlink(ufspath);
  unlink(dirpath);

  printf("  ===================================================\n");
  return EXIT_SUCCESS;
}
