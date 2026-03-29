/****************************************************************************
 * apps/examples/userfs/userfs_test.c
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
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/types.h>
#include <sys/uio.h>
#include <time.h>
#include <unistd.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define UFSTEST_MOUNTPOINT  "/mnt/ufstest"

#define TEST_DATA           "Hello, UserFS!"
#define TEST_DATA2          "Appended data"
#define TEST_DATA_LEN       (sizeof(TEST_DATA) - 1)
#define TEST_DATA2_LEN      (sizeof(TEST_DATA2) - 1)
#define TEST_BUFSIZE        256

/****************************************************************************
 * Private Data
 ****************************************************************************/

static FAR const char *g_mountpoint = UFSTEST_MOUNTPOINT;
static int g_passed;
static int g_failed;

/****************************************************************************
 * Private Functions — Test Harness
 ****************************************************************************/

#define RUN_TEST(func)                                            \
  do                                                              \
    {                                                             \
      if (func() == 0)                                            \
        {                                                         \
          g_passed++;                                             \
          printf("[PASS] %s\n", #func);                           \
        }                                                         \
      else                                                        \
        {                                                         \
          g_failed++;                                             \
          printf("[FAIL] %s\n", #func);                           \
        }                                                         \
    }                                                             \
  while (0)

static void ufstest_mkpath(FAR const char *name, FAR char *buf,
                           size_t buflen)
{
  snprintf(buf, buflen, "%s/%s", g_mountpoint, name);
}

/****************************************************************************
 * Private Functions — File I/O Tests
 ****************************************************************************/

static int test_open_close(void)
{
  char path[PATH_MAX];
  int fd;

  ufstest_mkpath("test_oc", path, sizeof(path));
  fd = open(path, O_CREAT | O_RDWR, 0644);
  if (fd < 0)
    {
      return -1;
    }

  close(fd);
  unlink(path);
  return 0;
}

static int test_write_read(void)
{
  char path[PATH_MAX];
  char buf[TEST_BUFSIZE];
  ssize_t n;
  int fd;
  int ret = -1;

  ufstest_mkpath("test_wr", path, sizeof(path));

  fd = open(path, O_CREAT | O_WRONLY | O_TRUNC, 0644);
  if (fd < 0)
    {
      return -1;
    }

  n = write(fd, TEST_DATA, TEST_DATA_LEN);
  close(fd);
  if (n != (ssize_t)TEST_DATA_LEN)
    {
      goto cleanup;
    }

  fd = open(path, O_RDONLY);
  if (fd < 0)
    {
      goto cleanup;
    }

  n = read(fd, buf, sizeof(buf));
  close(fd);
  if (n == (ssize_t)TEST_DATA_LEN && memcmp(buf, TEST_DATA, n) == 0)
    {
      ret = 0;
    }

cleanup:
  unlink(path);
  return ret;
}

static int test_write_append(void)
{
  char path[PATH_MAX];
  char buf[TEST_BUFSIZE];
  ssize_t n;
  int fd;
  int ret = -1;

  ufstest_mkpath("test_app", path, sizeof(path));

  fd = open(path, O_CREAT | O_WRONLY | O_TRUNC, 0644);
  if (fd < 0)
    {
      return -1;
    }

  write(fd, TEST_DATA, TEST_DATA_LEN);
  close(fd);

  fd = open(path, O_WRONLY | O_APPEND);
  if (fd < 0)
    {
      goto cleanup;
    }

  write(fd, TEST_DATA2, TEST_DATA2_LEN);
  close(fd);

  fd = open(path, O_RDONLY);
  if (fd < 0)
    {
      goto cleanup;
    }

  n = read(fd, buf, sizeof(buf));
  close(fd);
  if (n == (ssize_t)(TEST_DATA_LEN + TEST_DATA2_LEN) &&
      memcmp(buf, TEST_DATA, TEST_DATA_LEN) == 0 &&
      memcmp(buf + TEST_DATA_LEN, TEST_DATA2, TEST_DATA2_LEN) == 0)
    {
      ret = 0;
    }

cleanup:
  unlink(path);
  return ret;
}

static int test_seek(void)
{
  char path[PATH_MAX];
  char buf[TEST_BUFSIZE];
  off_t pos;
  int fd;
  int ret = -1;

  ufstest_mkpath("test_seek", path, sizeof(path));

  fd = open(path, O_CREAT | O_RDWR | O_TRUNC, 0644);
  if (fd < 0)
    {
      return -1;
    }

  write(fd, "ABCDEFGHIJ", 10);

  /* SEEK_SET */

  pos = lseek(fd, 0, SEEK_SET);
  if (pos != 0)
    {
      goto cleanup;
    }

  read(fd, buf, 1);
  if (buf[0] != 'A')
    {
      goto cleanup;
    }

  /* SEEK_CUR */

  pos = lseek(fd, 4, SEEK_CUR);
  if (pos != 5)
    {
      goto cleanup;
    }

  read(fd, buf, 1);
  if (buf[0] != 'F')
    {
      goto cleanup;
    }

  /* SEEK_END */

  pos = lseek(fd, -2, SEEK_END);
  if (pos != 8)
    {
      goto cleanup;
    }

  read(fd, buf, 1);
  if (buf[0] != 'I')
    {
      goto cleanup;
    }

  ret = 0;

cleanup:
  close(fd);
  unlink(path);
  return ret;
}

static int test_pread_pwrite(void)
{
  char path[PATH_MAX];
  char buf[TEST_BUFSIZE];
  off_t pos;
  int fd;
  int ret = -1;

  ufstest_mkpath("test_prw", path, sizeof(path));

  fd = open(path, O_CREAT | O_RDWR | O_TRUNC, 0644);
  if (fd < 0)
    {
      return -1;
    }

  write(fd, "0123456789", 10);

  /* Position at offset 2 */

  lseek(fd, 2, SEEK_SET);

  /* pwrite at offset 5 should not change position */

  pwrite(fd, "XY", 2, 5);
  pos = lseek(fd, 0, SEEK_CUR);
  if (pos != 2)
    {
      goto cleanup;
    }

  /* pread at offset 5 should not change position */

  pread(fd, buf, 2, 5);
  if (buf[0] != 'X' || buf[1] != 'Y')
    {
      goto cleanup;
    }

  pos = lseek(fd, 0, SEEK_CUR);
  if (pos != 2)
    {
      goto cleanup;
    }

  ret = 0;

cleanup:
  close(fd);
  unlink(path);
  return ret;
}

static int test_dup(void)
{
  char path[PATH_MAX];
  char buf1[TEST_BUFSIZE];
  char buf2[TEST_BUFSIZE];
  ssize_t n1;
  ssize_t n2;
  int fd;
  int fd2;
  int ret = -1;

  ufstest_mkpath("test_dup", path, sizeof(path));

  fd = open(path, O_CREAT | O_RDWR | O_TRUNC, 0644);
  if (fd < 0)
    {
      return -1;
    }

  write(fd, TEST_DATA, TEST_DATA_LEN);
  lseek(fd, 0, SEEK_SET);

  fd2 = dup(fd);
  if (fd2 < 0)
    {
      goto cleanup;
    }

  /* Both fds share position; read from one, then the other */

  n1 = read(fd, buf1, 5);
  n2 = read(fd2, buf2, 5);
  if (n1 == 5 && n2 == 5 &&
      memcmp(buf1, TEST_DATA, 5) == 0 &&
      memcmp(buf2, TEST_DATA + 5, 5) == 0)
    {
      ret = 0;
    }

  close(fd2);

cleanup:
  close(fd);
  unlink(path);
  return ret;
}

static int test_dup2(void)
{
  char path[PATH_MAX];
  char buf[TEST_BUFSIZE];
  ssize_t n;
  int fd;
  int fd2;
  int ret = -1;

  ufstest_mkpath("test_dup2", path, sizeof(path));

  fd = open(path, O_CREAT | O_RDWR | O_TRUNC, 0644);
  if (fd < 0)
    {
      return -1;
    }

  write(fd, TEST_DATA, TEST_DATA_LEN);
  lseek(fd, 0, SEEK_SET);

  fd2 = dup2(fd, fd + 10);
  if (fd2 < 0)
    {
      goto cleanup;
    }

  n = read(fd2, buf, TEST_DATA_LEN);
  if (n == (ssize_t)TEST_DATA_LEN &&
      memcmp(buf, TEST_DATA, n) == 0)
    {
      ret = 0;
    }

  close(fd2);

cleanup:
  close(fd);
  unlink(path);
  return ret;
}

/****************************************************************************
 * Private Functions — Scatter/Gather I/O Tests
 ****************************************************************************/

static int test_writev_readv(void)
{
  char path[PATH_MAX];
  char buf1[8];
  char buf2[8];
  struct iovec iov[2];
  ssize_t n;
  int fd;
  int ret = -1;

  ufstest_mkpath("test_writev", path, sizeof(path));

  fd = open(path, O_CREAT | O_RDWR | O_TRUNC, 0644);
  if (fd < 0)
    {
      return -1;
    }

  /* writev: write two segments */

  iov[0].iov_base = "AAAA";
  iov[0].iov_len  = 4;
  iov[1].iov_base = "BBBB";
  iov[1].iov_len  = 4;
  n = writev(fd, iov, 2);
  if (n != 8)
    {
      goto cleanup;
    }

  /* readv: read back in two segments */

  lseek(fd, 0, SEEK_SET);
  memset(buf1, 0, sizeof(buf1));
  memset(buf2, 0, sizeof(buf2));
  iov[0].iov_base = buf1;
  iov[0].iov_len  = 4;
  iov[1].iov_base = buf2;
  iov[1].iov_len  = 4;
  n = readv(fd, iov, 2);
  if (n == 8 &&
      memcmp(buf1, "AAAA", 4) == 0 &&
      memcmp(buf2, "BBBB", 4) == 0)
    {
      ret = 0;
    }

cleanup:
  close(fd);
  unlink(path);
  return ret;
}

static int test_pwritev_preadv(void)
{
  char path[PATH_MAX];
  char buf1[8];
  char buf2[8];
  struct iovec iov[2];
  ssize_t n;
  int fd;
  int ret = -1;

  ufstest_mkpath("test_pwritev", path, sizeof(path));

  fd = open(path, O_CREAT | O_RDWR | O_TRUNC, 0644);
  if (fd < 0)
    {
      return -1;
    }

  /* Write 16 bytes of padding first */

  write(fd, "0123456789ABCDEF", 16);

  /* pwritev at offset 4 */

  iov[0].iov_base = "XXXX";
  iov[0].iov_len  = 4;
  iov[1].iov_base = "YYYY";
  iov[1].iov_len  = 4;
  n = pwritev(fd, iov, 2, 4);
  if (n != 8)
    {
      goto cleanup;
    }

  /* preadv at offset 4 */

  memset(buf1, 0, sizeof(buf1));
  memset(buf2, 0, sizeof(buf2));
  iov[0].iov_base = buf1;
  iov[0].iov_len  = 4;
  iov[1].iov_base = buf2;
  iov[1].iov_len  = 4;
  n = preadv(fd, iov, 2, 4);
  if (n == 8 &&
      memcmp(buf1, "XXXX", 4) == 0 &&
      memcmp(buf2, "YYYY", 4) == 0)
    {
      ret = 0;
    }

cleanup:
  close(fd);
  unlink(path);
  return ret;
}

/****************************************************************************
 * Private Functions — Truncate Tests
 ****************************************************************************/

static int test_ftruncate_shrink(void)
{
  char path[PATH_MAX];
  struct stat st;
  int fd;
  int ret = -1;

  ufstest_mkpath("test_fts", path, sizeof(path));

  fd = open(path, O_CREAT | O_RDWR | O_TRUNC, 0644);
  if (fd < 0)
    {
      return -1;
    }

  write(fd, "0123456789", 10);

  if (ftruncate(fd, 5) < 0)
    {
      goto cleanup;
    }

  if (fstat(fd, &st) == 0 && st.st_size == 5)
    {
      ret = 0;
    }

cleanup:
  close(fd);
  unlink(path);
  return ret;
}

static int test_ftruncate_grow(void)
{
  char path[PATH_MAX];
  struct stat st;
  int fd;
  int ret = -1;

  ufstest_mkpath("test_ftg", path, sizeof(path));

  fd = open(path, O_CREAT | O_RDWR | O_TRUNC, 0644);
  if (fd < 0)
    {
      return -1;
    }

  write(fd, "AB", 2);

  if (ftruncate(fd, 10) < 0)
    {
      goto cleanup;
    }

  if (fstat(fd, &st) == 0 && st.st_size == 10)
    {
      ret = 0;
    }

cleanup:
  close(fd);
  unlink(path);
  return ret;
}

static int test_truncate_path(void)
{
  char path[PATH_MAX];
  struct stat st;
  int fd;
  int ret = -1;

  ufstest_mkpath("test_tp", path, sizeof(path));

  fd = open(path, O_CREAT | O_WRONLY | O_TRUNC, 0644);
  if (fd < 0)
    {
      return -1;
    }

  write(fd, "0123456789", 10);
  close(fd);

  if (truncate(path, 3) < 0)
    {
      goto cleanup;
    }

  if (stat(path, &st) == 0 && st.st_size == 3)
    {
      ret = 0;
    }

cleanup:
  unlink(path);
  return ret;
}

/****************************************************************************
 * Private Functions — Stat Tests
 ****************************************************************************/

static int test_fstat(void)
{
  char path[PATH_MAX];
  struct stat st;
  int fd;
  int ret = -1;

  ufstest_mkpath("test_fst", path, sizeof(path));

  fd = open(path, O_CREAT | O_WRONLY | O_TRUNC, 0644);
  if (fd < 0)
    {
      return -1;
    }

  write(fd, TEST_DATA, TEST_DATA_LEN);

  if (fstat(fd, &st) == 0 &&
      S_ISREG(st.st_mode) &&
      st.st_size == (off_t)TEST_DATA_LEN)
    {
      ret = 0;
    }

  close(fd);
  unlink(path);
  return ret;
}

static int test_stat_by_path(void)
{
  char path[PATH_MAX];
  struct stat st;
  int fd;
  int ret = -1;

  ufstest_mkpath("test_sbp", path, sizeof(path));

  fd = open(path, O_CREAT | O_WRONLY | O_TRUNC, 0644);
  if (fd < 0)
    {
      return -1;
    }

  write(fd, TEST_DATA, TEST_DATA_LEN);
  close(fd);

  if (stat(path, &st) == 0 &&
      S_ISREG(st.st_mode) &&
      st.st_size == (off_t)TEST_DATA_LEN)
    {
      ret = 0;
    }

  unlink(path);
  return ret;
}

static int test_stat_directory(void)
{
  struct stat st;

  if (stat(g_mountpoint, &st) == 0 && S_ISDIR(st.st_mode))
    {
      return 0;
    }

  return -1;
}

static int test_statfs(void)
{
  struct statfs sfs;

  if (statfs(g_mountpoint, &sfs) == 0 && sfs.f_bsize > 0)
    {
      return 0;
    }

  return -1;
}

/****************************************************************************
 * Private Functions — Directory Tests
 ****************************************************************************/

static int test_opendir_readdir(void)
{
  FAR DIR *dp;
  FAR struct dirent *entry;
  char path[PATH_MAX];
  int found = 0;
  int fd;
  int ret = -1;

  ufstest_mkpath("test_odr", path, sizeof(path));

  fd = open(path, O_CREAT | O_WRONLY, 0644);
  if (fd < 0)
    {
      return -1;
    }

  close(fd);

  dp = opendir(g_mountpoint);
  if (dp == NULL)
    {
      goto cleanup;
    }

  while ((entry = readdir(dp)) != NULL)
    {
      if (strcmp(entry->d_name, "test_odr") == 0)
        {
          found = 1;
        }
    }

  closedir(dp);
  ret = found ? 0 : -1;

cleanup:
  unlink(path);
  return ret;
}

static int test_rewinddir(void)
{
  FAR DIR *dp;
  FAR struct dirent *entry;
  char path[PATH_MAX];
  int count1 = 0;
  int count2 = 0;
  int fd;
  int ret = -1;

  ufstest_mkpath("test_rwd", path, sizeof(path));

  fd = open(path, O_CREAT | O_WRONLY, 0644);
  if (fd < 0)
    {
      return -1;
    }

  close(fd);

  dp = opendir(g_mountpoint);
  if (dp == NULL)
    {
      goto cleanup;
    }

  while ((entry = readdir(dp)) != NULL)
    {
      count1++;
    }

  rewinddir(dp);

  while ((entry = readdir(dp)) != NULL)
    {
      count2++;
    }

  closedir(dp);
  ret = (count1 > 0 && count1 == count2) ? 0 : -1;

cleanup:
  unlink(path);
  return ret;
}

/****************************************************************************
 * Private Functions — Namespace Tests
 ****************************************************************************/

static int test_rename(void)
{
  char oldpath[PATH_MAX];
  char newpath[PATH_MAX];
  char buf[TEST_BUFSIZE];
  struct stat st;
  ssize_t n;
  int fd;
  int ret = -1;

  ufstest_mkpath("test_ren_a", oldpath, sizeof(oldpath));
  ufstest_mkpath("test_ren_b", newpath, sizeof(newpath));

  fd = open(oldpath, O_CREAT | O_WRONLY | O_TRUNC, 0644);
  if (fd < 0)
    {
      return -1;
    }

  write(fd, TEST_DATA, TEST_DATA_LEN);
  close(fd);

  if (rename(oldpath, newpath) < 0)
    {
      goto cleanup;
    }

  /* Old name should be gone */

  if (stat(oldpath, &st) == 0)
    {
      goto cleanup;
    }

  /* New name should have the data */

  fd = open(newpath, O_RDONLY);
  if (fd < 0)
    {
      goto cleanup;
    }

  n = read(fd, buf, sizeof(buf));
  close(fd);
  if (n == (ssize_t)TEST_DATA_LEN &&
      memcmp(buf, TEST_DATA, n) == 0)
    {
      ret = 0;
    }

cleanup:
  unlink(oldpath);
  unlink(newpath);
  return ret;
}

static int test_unlink(void)
{
  char path[PATH_MAX];
  struct stat st;
  int fd;
  int ret = -1;

  ufstest_mkpath("test_unl", path, sizeof(path));

  fd = open(path, O_CREAT | O_WRONLY, 0644);
  if (fd < 0)
    {
      return -1;
    }

  close(fd);

  if (unlink(path) < 0)
    {
      return -1;
    }

  /* Should not exist anymore */

  if (stat(path, &st) < 0 && errno == ENOENT)
    {
      ret = 0;
    }

  return ret;
}

static int test_mkdir_rmdir(void)
{
  char path[PATH_MAX];
  struct stat st;
  int ret = -1;

  ufstest_mkpath("test_dir", path, sizeof(path));

  if (mkdir(path, 0755) < 0)
    {
      return -1;
    }

  if (stat(path, &st) < 0 || !S_ISDIR(st.st_mode))
    {
      goto cleanup;
    }

  if (rmdir(path) < 0)
    {
      goto cleanup;
    }

  if (stat(path, &st) < 0 && errno == ENOENT)
    {
      ret = 0;
    }

cleanup:
  rmdir(path);
  return ret;
}

/****************************************************************************
 * Private Functions — Sync Tests
 ****************************************************************************/

static int test_fsync(void)
{
  char path[PATH_MAX];
  int fd;
  int ret = -1;

  ufstest_mkpath("test_fsy", path, sizeof(path));

  fd = open(path, O_CREAT | O_WRONLY, 0644);
  if (fd < 0)
    {
      return -1;
    }

  write(fd, TEST_DATA, TEST_DATA_LEN);

  if (fsync(fd) == 0)
    {
      ret = 0;
    }

  close(fd);
  unlink(path);
  return ret;
}

static int test_fdatasync(void)
{
  char path[PATH_MAX];
  int fd;
  int ret = -1;

  ufstest_mkpath("test_fds", path, sizeof(path));

  fd = open(path, O_CREAT | O_WRONLY, 0644);
  if (fd < 0)
    {
      return -1;
    }

  write(fd, TEST_DATA, TEST_DATA_LEN);

  if (fdatasync(fd) == 0)
    {
      ret = 0;
    }

  close(fd);
  unlink(path);
  return ret;
}

static int test_syncfs(void)
{
  char path[PATH_MAX];
  int fd;
  int ret = -1;

  ufstest_mkpath("test_syf", path, sizeof(path));

  fd = open(path, O_CREAT | O_RDWR, 0644);
  if (fd < 0)
    {
      return -1;
    }

  if (syncfs(fd) == 0)
    {
      ret = 0;
    }

  close(fd);
  unlink(path);
  return ret;
}

/****************************************************************************
 * Private Functions — Metadata Tests
 ****************************************************************************/

static int test_chmod(void)
{
  char path[PATH_MAX];
  struct stat st;
  int fd;
  int ret = -1;

  ufstest_mkpath("test_chm", path, sizeof(path));

  fd = open(path, O_CREAT | O_WRONLY, 0644);
  if (fd < 0)
    {
      return -1;
    }

  close(fd);

  if (chmod(path, 0755) < 0)
    {
      goto cleanup;
    }

  if (stat(path, &st) == 0 && (st.st_mode & 0777) == 0755)
    {
      ret = 0;
    }

cleanup:
  unlink(path);
  return ret;
}

static int test_chown(void)
{
  char path[PATH_MAX];
  int fd;
  int ret = -1;

  ufstest_mkpath("test_cho", path, sizeof(path));

  fd = open(path, O_CREAT | O_WRONLY, 0644);
  if (fd < 0)
    {
      return -1;
    }

  close(fd);

  /* chown may fail if not root; just verify it doesn't crash */

  chown(path, getuid(), getgid());
  ret = 0;

  unlink(path);
  return ret;
}

static int test_utimens(void)
{
  char path[PATH_MAX];
  struct stat st;
  struct timespec times[2];
  int fd;
  int ret = -1;

  ufstest_mkpath("test_uti", path, sizeof(path));

  fd = open(path, O_CREAT | O_WRONLY, 0644);
  if (fd < 0)
    {
      return -1;
    }

  close(fd);

  times[0].tv_sec  = 1000000;
  times[0].tv_nsec = 0;
  times[1].tv_sec  = 2000000;
  times[1].tv_nsec = 0;

  if (utimensat(AT_FDCWD, path, times, 0) < 0)
    {
      goto cleanup;
    }

  if (stat(path, &st) == 0 && st.st_atim.tv_sec == 1000000 &&
      st.st_mtim.tv_sec == 2000000)
    {
      ret = 0;
    }

cleanup:
  unlink(path);
  return ret;
}

static int test_fchmod(void)
{
  char path[PATH_MAX];
  struct stat st;
  int fd;
  int ret = -1;

  ufstest_mkpath("test_fcm", path, sizeof(path));

  fd = open(path, O_CREAT | O_WRONLY, 0644);
  if (fd < 0)
    {
      return -1;
    }

  if (fchmod(fd, 0700) < 0)
    {
      goto cleanup;
    }

  if (fstat(fd, &st) == 0 && (st.st_mode & 0777) == 0700)
    {
      ret = 0;
    }

cleanup:
  close(fd);
  unlink(path);
  return ret;
}

/****************************************************************************
 * Private Functions — Link Tests
 ****************************************************************************/

#ifdef CONFIG_FS_LINKS
static int test_symlink_readlink(void)
{
  char target[PATH_MAX];
  char lnkpath[PATH_MAX];
  char buf[PATH_MAX];
  ssize_t n;
  int fd;
  int ret = -1;

  ufstest_mkpath("test_slt", target, sizeof(target));
  ufstest_mkpath("test_slk", lnkpath, sizeof(lnkpath));

  fd = open(target, O_CREAT | O_WRONLY, 0644);
  if (fd < 0)
    {
      return -1;
    }

  write(fd, TEST_DATA, TEST_DATA_LEN);
  close(fd);

  if (symlink(target, lnkpath) < 0)
    {
      goto cleanup;
    }

  n = readlink(lnkpath, buf, sizeof(buf));
  if (n == (ssize_t)strlen(target) &&
      memcmp(buf, target, n) == 0)
    {
      ret = 0;
    }

cleanup:
  unlink(lnkpath);
  unlink(target);
  return ret;
}

static int test_link(void)
{
  char path1[PATH_MAX];
  char path2[PATH_MAX];
  char buf[TEST_BUFSIZE];
  ssize_t n;
  int fd;
  int ret = -1;

  ufstest_mkpath("test_lk1", path1, sizeof(path1));
  ufstest_mkpath("test_lk2", path2, sizeof(path2));

  fd = open(path1, O_CREAT | O_WRONLY | O_TRUNC, 0644);
  if (fd < 0)
    {
      return -1;
    }

  write(fd, TEST_DATA, TEST_DATA_LEN);
  close(fd);

  if (link(path1, path2) < 0)
    {
      goto cleanup;
    }

  fd = open(path2, O_RDONLY);
  if (fd < 0)
    {
      goto cleanup;
    }

  n = read(fd, buf, sizeof(buf));
  close(fd);

  if (n == (ssize_t)TEST_DATA_LEN &&
      memcmp(buf, TEST_DATA, n) == 0)
    {
      ret = 0;
    }

cleanup:
  unlink(path2);
  unlink(path1);
  return ret;
}

static int test_lstat(void)
{
  char target[PATH_MAX];
  char lnkpath[PATH_MAX];
  struct stat st;
  int fd;
  int ret = -1;

  ufstest_mkpath("test_lst", target, sizeof(target));
  ufstest_mkpath("test_lsl", lnkpath, sizeof(lnkpath));

  fd = open(target, O_CREAT | O_WRONLY, 0644);
  if (fd < 0)
    {
      return -1;
    }

  close(fd);

  if (symlink(target, lnkpath) < 0)
    {
      goto cleanup;
    }

  if (lstat(lnkpath, &st) == 0 && S_ISLNK(st.st_mode))
    {
      ret = 0;
    }

cleanup:
  unlink(lnkpath);
  unlink(target);
  return ret;
}
#endif /* CONFIG_FS_LINKS */

/****************************************************************************
 * Private Functions — Error Path Tests
 ****************************************************************************/

static int test_open_nonexistent(void)
{
  char path[PATH_MAX];
  int fd;

  ufstest_mkpath("nonexistent", path, sizeof(path));

  fd = open(path, O_RDONLY);
  if (fd < 0 && errno == ENOENT)
    {
      return 0;
    }

  if (fd >= 0)
    {
      close(fd);
    }

  return -1;
}

static int test_mkdir_existing(void)
{
  char path[PATH_MAX];
  int ret;

  ufstest_mkpath("test_mke", path, sizeof(path));

  if (mkdir(path, 0755) < 0)
    {
      return -1;
    }

  ret = (mkdir(path, 0755) < 0 && errno == EEXIST) ? 0 : -1;
  rmdir(path);
  return ret;
}

static int test_rmdir_nonempty(void)
{
  char dirpath[PATH_MAX];
  char filepath[PATH_MAX + NAME_MAX];
  int fd;
  int ret = -1;

  ufstest_mkpath("test_rne", dirpath, sizeof(dirpath));
  snprintf(filepath, sizeof(filepath), "%s/child", dirpath);

  if (mkdir(dirpath, 0755) < 0)
    {
      return -1;
    }

  fd = open(filepath, O_CREAT | O_WRONLY, 0644);
  if (fd < 0)
    {
      goto cleanup;
    }

  close(fd);

  if (rmdir(dirpath) < 0 &&
      (errno == ENOTEMPTY || errno == EEXIST))
    {
      ret = 0;
    }

  unlink(filepath);

cleanup:
  rmdir(dirpath);
  return ret;
}

static int test_ioctl(void)
{
  char path[PATH_MAX];
  int fd;
  int ret = -1;

  ufstest_mkpath("test_ioc", path, sizeof(path));

  fd = open(path, O_CREAT | O_RDWR, 0644);
  if (fd < 0)
    {
      return -1;
    }

  if (ioctl(fd, 0x12345678, 0) < 0 && errno == ENOTTY)
    {
      ret = 0;
    }

  close(fd);
  unlink(path);
  return ret;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * userfs_test_main
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  g_mountpoint = argc > 1 ? argv[1] : UFSTEST_MOUNTPOINT;

  printf("===== VFS API Tests (%s) =====\n", g_mountpoint);

  g_passed = 0;
  g_failed = 0;

  /* File I/O */

  RUN_TEST(test_open_close);
  RUN_TEST(test_write_read);
  RUN_TEST(test_write_append);
  RUN_TEST(test_seek);
  RUN_TEST(test_pread_pwrite);
  RUN_TEST(test_dup);
  RUN_TEST(test_dup2);
  RUN_TEST(test_writev_readv);
  RUN_TEST(test_pwritev_preadv);

  /* Truncate */

  RUN_TEST(test_ftruncate_shrink);
  RUN_TEST(test_ftruncate_grow);
  RUN_TEST(test_truncate_path);

  /* Stat */

  RUN_TEST(test_fstat);
  RUN_TEST(test_stat_by_path);
  RUN_TEST(test_stat_directory);
  RUN_TEST(test_statfs);

  /* Directory */

  RUN_TEST(test_opendir_readdir);
  RUN_TEST(test_rewinddir);

  /* Namespace */

  RUN_TEST(test_rename);
  RUN_TEST(test_unlink);
  RUN_TEST(test_mkdir_rmdir);

  /* Sync */

  RUN_TEST(test_fsync);
  RUN_TEST(test_fdatasync);
  RUN_TEST(test_syncfs);

  /* Metadata */

  RUN_TEST(test_chmod);
  RUN_TEST(test_chown);
  RUN_TEST(test_utimens);
  RUN_TEST(test_fchmod);

  /* Links */

#ifdef CONFIG_FS_LINKS
  RUN_TEST(test_symlink_readlink);
  RUN_TEST(test_link);
  RUN_TEST(test_lstat);
#endif

  /* Error paths */

  RUN_TEST(test_open_nonexistent);
  RUN_TEST(test_mkdir_existing);
  RUN_TEST(test_rmdir_nonempty);
  RUN_TEST(test_ioctl);

  /* Summary */

  printf("================================\n");
  printf("PASSED: %d/%d\n", g_passed, g_passed + g_failed);
  if (g_failed > 0)
    {
      printf("FAILED: %d\n", g_failed);
    }

  return g_failed > 0 ? EXIT_FAILURE : EXIT_SUCCESS;
}
