/****************************************************************************
 * apps/examples/userfs/userfs_main.c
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
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <nuttx/fs/userfs.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define UFSTEST_MOUNTPOINT  "/mnt/ufstest"
#define UFSTEST_BASEPATH    "/tmp"
#define UFSTEST_MXWRITE     4096

/****************************************************************************
 * Private Function Prototypes
 ****************************************************************************/

static int     ufstest_open(FAR void *volinfo, FAR const char *relpath,
                 int oflags, mode_t mode, FAR void **openinfo);
static int     ufstest_close(FAR void *volinfo, FAR void *openinfo);
static ssize_t ufstest_read(FAR void *volinfo, FAR void *openinfo,
                 FAR char *buffer, size_t buflen);
static ssize_t ufstest_write(FAR void *volinfo, FAR void *openinfo,
                 FAR const char *buffer, size_t buflen);
static off_t   ufstest_seek(FAR void *volinfo, FAR void *openinfo,
                 off_t offset, int whence);
static int     ufstest_ioctl(FAR void *volinfo, FAR void *openinfo, int cmd,
                 unsigned long arg);
static int     ufstest_sync(FAR void *volinfo, FAR void *openinfo);
static int     ufstest_dup(FAR void *volinfo, FAR void *oldinfo,
                 FAR void **newinfo);
static int     ufstest_fstat(FAR void *volinfo, FAR void *openinfo,
                 FAR struct stat *buf);
static int     ufstest_truncate(FAR void *volinfo, FAR void *openinfo,
                 off_t length);
static int     ufstest_opendir(FAR void *volinfo, FAR const char *relpath,
                 FAR void **dir);
static int     ufstest_closedir(FAR void *volinfo, FAR void *dir);
static int     ufstest_readdir(FAR void *volinfo, FAR void *dir,
                 FAR struct dirent *entry);
static int     ufstest_rewinddir(FAR void *volinfo, FAR void *dir);
static int     ufstest_statfs(FAR void *volinfo, FAR struct statfs *buf);
static int     ufstest_unlink(FAR void *volinfo, FAR const char *relpath);
static int     ufstest_mkdir(FAR void *volinfo, FAR const char *relpath,
                 mode_t mode);
static int     ufstest_rmdir(FAR void *volinfo, FAR const char *relpath);
static int     ufstest_rename(FAR void *volinfo, FAR const char *oldrelpath,
                 FAR const char *newrelpath);
static int     ufstest_stat(FAR void *volinfo, FAR const char *relpath,
                 FAR struct stat *buf);
static int     ufstest_destroy(FAR void *volinfo);
static int     ufstest_fchstat(FAR void *volinfo, FAR void *openinfo,
                 FAR const struct stat *buf, int flags);
static int     ufstest_chstat(FAR void *volinfo, FAR const char *relpath,
                 FAR const struct stat *buf, int flags);
static int     ufstest_syncfs(FAR void *volinfo);
#ifdef CONFIG_FS_LINKS
static int     ufstest_link(FAR void *volinfo, FAR const char *relpath1,
                 FAR const char *relpath2);
static int     ufstest_symlink(FAR void *volinfo, FAR const char *path1,
                 FAR const char *relpath2);
static ssize_t ufstest_readlink(FAR void *volinfo, FAR const char *relpath,
                 FAR char *buf, size_t bufsize);
static int     ufstest_lstat(FAR void *volinfo, FAR const char *relpath,
                 FAR struct stat *buf);
#endif

/****************************************************************************
 * Private Data
 ****************************************************************************/

static const struct userfs_operations_s g_ufstest_ops =
{
  .open      = ufstest_open,
  .close     = ufstest_close,
  .read      = ufstest_read,
  .write     = ufstest_write,
  .seek      = ufstest_seek,
  .ioctl     = ufstest_ioctl,
  .sync      = ufstest_sync,
  .dup       = ufstest_dup,
  .fstat     = ufstest_fstat,
  .truncate  = ufstest_truncate,
  .opendir   = ufstest_opendir,
  .closedir  = ufstest_closedir,
  .readdir   = ufstest_readdir,
  .rewinddir = ufstest_rewinddir,
  .statfs    = ufstest_statfs,
  .unlink    = ufstest_unlink,
  .mkdir     = ufstest_mkdir,
  .rmdir     = ufstest_rmdir,
  .rename    = ufstest_rename,
  .stat      = ufstest_stat,
  .destroy   = ufstest_destroy,
  .fchstat   = ufstest_fchstat,
  .chstat    = ufstest_chstat,
  .syncfs    = ufstest_syncfs,
#ifdef CONFIG_FS_LINKS
  .link      = ufstest_link,
  .symlink   = ufstest_symlink,
  .readlink  = ufstest_readlink,
  .lstat     = ufstest_lstat,
#endif
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: ufstest_mkpath
 *
 * Description:
 *   Construct a full path from basepath and relpath.
 *
 ****************************************************************************/

static void ufstest_mkpath(FAR const char *basepath,
                           FAR const char *relpath,
                           FAR char *buf, size_t buflen)
{
  if (relpath != NULL && relpath[0] != '\0')
    {
      snprintf(buf, buflen, "%s/%s", basepath, relpath);
    }
  else
    {
      strlcpy(buf, basepath, buflen);
    }
}

/****************************************************************************
 * UserFS File Operations
 ****************************************************************************/

static int ufstest_open(FAR void *volinfo, FAR const char *relpath,
                        int oflags, mode_t mode, FAR void **openinfo)
{
  char fullpath[PATH_MAX];
  int fd;

  ufstest_mkpath(volinfo, relpath, fullpath, sizeof(fullpath));

  fd = open(fullpath, oflags, mode);
  if (fd < 0)
    {
      return -errno;
    }

  *openinfo = (FAR void *)(intptr_t)fd;
  return OK;
}

static int ufstest_close(FAR void *volinfo, FAR void *openinfo)
{
  int fd = (int)(intptr_t)openinfo;

  return close(fd) < 0 ? -errno : OK;
}

static ssize_t ufstest_read(FAR void *volinfo, FAR void *openinfo,
                            FAR char *buffer, size_t buflen)
{
  int fd = (int)(intptr_t)openinfo;
  ssize_t ret;

  ret = read(fd, buffer, buflen);
  return ret < 0 ? -errno : ret;
}

static ssize_t ufstest_write(FAR void *volinfo, FAR void *openinfo,
                             FAR const char *buffer, size_t buflen)
{
  int fd = (int)(intptr_t)openinfo;
  ssize_t ret;

  ret = write(fd, buffer, buflen);
  return ret < 0 ? -errno : ret;
}

static off_t ufstest_seek(FAR void *volinfo, FAR void *openinfo,
                          off_t offset, int whence)
{
  int fd = (int)(intptr_t)openinfo;
  off_t ret;

  ret = lseek(fd, offset, whence);
  return ret < 0 ? -errno : ret;
}

static int ufstest_ioctl(FAR void *volinfo, FAR void *openinfo, int cmd,
                         unsigned long arg)
{
  int fd = (int)(intptr_t)openinfo;

  return ioctl(fd, cmd, arg) < 0 ? -errno : OK;
}

static int ufstest_sync(FAR void *volinfo, FAR void *openinfo)
{
  int fd = (int)(intptr_t)openinfo;

  return fsync(fd) < 0 ? -errno : OK;
}

static int ufstest_dup(FAR void *volinfo, FAR void *oldinfo,
                       FAR void **newinfo)
{
  int fd = (int)(intptr_t)oldinfo;
  int newfd;

  newfd = dup(fd);
  if (newfd < 0)
    {
      return -errno;
    }

  *newinfo = (FAR void *)(intptr_t)newfd;
  return OK;
}

static int ufstest_fstat(FAR void *volinfo, FAR void *openinfo,
                         FAR struct stat *buf)
{
  int fd = (int)(intptr_t)openinfo;

  return fstat(fd, buf) < 0 ? -errno : OK;
}

static int ufstest_truncate(FAR void *volinfo, FAR void *openinfo,
                            off_t length)
{
  int fd = (int)(intptr_t)openinfo;

  return ftruncate(fd, length) < 0 ? -errno : OK;
}

/****************************************************************************
 * UserFS Directory Operations
 ****************************************************************************/

static int ufstest_opendir(FAR void *volinfo, FAR const char *relpath,
                           FAR void **dir)
{
  char fullpath[PATH_MAX];
  FAR DIR *dp;

  ufstest_mkpath(volinfo, relpath, fullpath, sizeof(fullpath));

  dp = opendir(fullpath);
  if (dp == NULL)
    {
      return -errno;
    }

  *dir = dp;
  return OK;
}

static int ufstest_closedir(FAR void *volinfo, FAR void *dir)
{
  return closedir(dir) < 0 ? -errno : OK;
}

static int ufstest_readdir(FAR void *volinfo, FAR void *dir,
                           FAR struct dirent *entry)
{
  FAR struct dirent *result;

  errno = 0;
  result = readdir(dir);
  if (result == NULL)
    {
      return errno == 0 ? -ENOENT : -errno;
    }

  memcpy(entry, result, sizeof(struct dirent));
  return OK;
}

static int ufstest_rewinddir(FAR void *volinfo, FAR void *dir)
{
  rewinddir(dir);
  return OK;
}

/****************************************************************************
 * UserFS Path Operations
 ****************************************************************************/

static int ufstest_statfs(FAR void *volinfo, FAR struct statfs *buf)
{
  return statfs(volinfo, buf) < 0 ? -errno : OK;
}

static int ufstest_unlink(FAR void *volinfo, FAR const char *relpath)
{
  char fullpath[PATH_MAX];

  ufstest_mkpath(volinfo, relpath, fullpath, sizeof(fullpath));
  return unlink(fullpath) < 0 ? -errno : OK;
}

static int ufstest_mkdir(FAR void *volinfo, FAR const char *relpath,
                         mode_t mode)
{
  char fullpath[PATH_MAX];

  ufstest_mkpath(volinfo, relpath, fullpath, sizeof(fullpath));
  return mkdir(fullpath, mode) < 0 ? -errno : OK;
}

static int ufstest_rmdir(FAR void *volinfo, FAR const char *relpath)
{
  char fullpath[PATH_MAX];

  ufstest_mkpath(volinfo, relpath, fullpath, sizeof(fullpath));
  return rmdir(fullpath) < 0 ? -errno : OK;
}

static int ufstest_rename(FAR void *volinfo, FAR const char *oldrelpath,
                          FAR const char *newrelpath)
{
  char oldfull[PATH_MAX];
  char newfull[PATH_MAX];

  ufstest_mkpath(volinfo, oldrelpath, oldfull, sizeof(oldfull));
  ufstest_mkpath(volinfo, newrelpath, newfull, sizeof(newfull));
  return rename(oldfull, newfull) < 0 ? -errno : OK;
}

static int ufstest_stat(FAR void *volinfo, FAR const char *relpath,
                        FAR struct stat *buf)
{
  char fullpath[PATH_MAX];

  ufstest_mkpath(volinfo, relpath, fullpath, sizeof(fullpath));
  return stat(fullpath, buf) < 0 ? -errno : OK;
}

static int ufstest_destroy(FAR void *volinfo)
{
  return OK;
}

static int ufstest_fchstat(FAR void *volinfo, FAR void *openinfo,
                           FAR const struct stat *buf, int flags)
{
  int fd = (int)(intptr_t)openinfo;
  struct timespec times[2];

  if (flags & CH_STAT_MODE)
    {
      if (fchmod(fd, buf->st_mode) < 0)
        {
          return -errno;
        }
    }

  if (flags & (CH_STAT_UID | CH_STAT_GID))
    {
      if (fchown(fd,
                 flags & CH_STAT_UID ? buf->st_uid : (uid_t)-1,
                 flags & CH_STAT_GID ? buf->st_gid : (gid_t)-1) < 0)
        {
          return -errno;
        }
    }

  if (flags & (CH_STAT_ATIME | CH_STAT_MTIME))
    {
      times[0].tv_sec  = 0;
      times[0].tv_nsec = UTIME_OMIT;
      times[1].tv_sec  = 0;
      times[1].tv_nsec = UTIME_OMIT;

      if (flags & CH_STAT_ATIME)
        {
          times[0] = buf->st_atim;
        }

      if (flags & CH_STAT_MTIME)
        {
          times[1] = buf->st_mtim;
        }

      if (futimens(fd, times) < 0)
        {
          return -errno;
        }
    }

  if (flags & CH_STAT_SIZE)
    {
      if (ftruncate(fd, buf->st_size) < 0)
        {
          return -errno;
        }
    }

  return OK;
}

static int ufstest_chstat(FAR void *volinfo, FAR const char *relpath,
                          FAR const struct stat *buf, int flags)
{
  char fullpath[PATH_MAX];
  struct timespec times[2];

  ufstest_mkpath(volinfo, relpath, fullpath, sizeof(fullpath));

  if (flags & CH_STAT_MODE)
    {
      if (chmod(fullpath, buf->st_mode) < 0)
        {
          return -errno;
        }
    }

  if (flags & (CH_STAT_UID | CH_STAT_GID))
    {
      if (chown(fullpath,
                flags & CH_STAT_UID ? buf->st_uid : (uid_t)-1,
                flags & CH_STAT_GID ? buf->st_gid : (gid_t)-1) < 0)
        {
          return -errno;
        }
    }

  if (flags & (CH_STAT_ATIME | CH_STAT_MTIME))
    {
      times[0].tv_sec  = 0;
      times[0].tv_nsec = UTIME_OMIT;
      times[1].tv_sec  = 0;
      times[1].tv_nsec = UTIME_OMIT;

      if (flags & CH_STAT_ATIME)
        {
          times[0] = buf->st_atim;
        }

      if (flags & CH_STAT_MTIME)
        {
          times[1] = buf->st_mtim;
        }

      if (utimensat(AT_FDCWD, fullpath, times, 0) < 0)
        {
          return -errno;
        }
    }

  if (flags & CH_STAT_SIZE)
    {
      if (truncate(fullpath, buf->st_size) < 0)
        {
          return -errno;
        }
    }

  return OK;
}

static int ufstest_syncfs(FAR void *volinfo)
{
  int ret;
  int fd;

  fd = open(volinfo, O_RDONLY | O_DIRECTORY);
  if (fd < 0)
    {
      return -errno;
    }

  ret = syncfs(fd);
  if (ret < 0)
    {
      ret = -errno;
    }

  close(fd);
  return ret;
}

#ifdef CONFIG_FS_LINKS

/****************************************************************************
 * UserFS Link Operations
 ****************************************************************************/

static int ufstest_link(FAR void *volinfo, FAR const char *relpath1,
                        FAR const char *relpath2)
{
  char fullpath1[PATH_MAX];
  char fullpath2[PATH_MAX];

  ufstest_mkpath(volinfo, relpath1, fullpath1, sizeof(fullpath1));
  ufstest_mkpath(volinfo, relpath2, fullpath2, sizeof(fullpath2));
  return link(fullpath1, fullpath2) < 0 ? -errno : OK;
}

static int ufstest_symlink(FAR void *volinfo, FAR const char *path1,
                           FAR const char *relpath2)
{
  char fullpath2[PATH_MAX];

  ufstest_mkpath(volinfo, relpath2, fullpath2, sizeof(fullpath2));
  return symlink(path1, fullpath2) < 0 ? -errno : OK;
}

static ssize_t ufstest_readlink(FAR void *volinfo, FAR const char *relpath,
                                FAR char *buf, size_t bufsize)
{
  char fullpath[PATH_MAX];
  ssize_t ret;

  ufstest_mkpath(volinfo, relpath, fullpath, sizeof(fullpath));
  ret = readlink(fullpath, buf, bufsize);
  return ret < 0 ? -errno : ret;
}

static int ufstest_lstat(FAR void *volinfo, FAR const char *relpath,
                         FAR struct stat *buf)
{
  char fullpath[PATH_MAX];

  ufstest_mkpath(volinfo, relpath, fullpath, sizeof(fullpath));
  return lstat(fullpath, buf) < 0 ? -errno : OK;
}

#endif

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * userfs_main
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  FAR const char *mountpt;
  FAR const char *basepath;
  size_t mxwrite;
  int ret;

  mountpt  = argc > 1 ? argv[1] : UFSTEST_MOUNTPOINT;
  basepath = argc > 2 ? argv[2] : UFSTEST_BASEPATH;
  mxwrite  = argc > 3 ? strtoul(argv[3], NULL, 0) : UFSTEST_MXWRITE;

  ret = userfs_run(mountpt, &g_ufstest_ops,
                   (FAR void *)basepath, mxwrite);

  fprintf(stderr, "ERROR: userfs_run() returned: %d\n", ret);
  return EXIT_FAILURE;
}
