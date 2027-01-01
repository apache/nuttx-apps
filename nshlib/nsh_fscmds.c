/****************************************************************************
 * apps/nshlib/nsh_fscmds.c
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
#include <nuttx/nuttx.h>

#include <sys/types.h>
#include <sys/ioctl.h>
#include <ctype.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdbool.h>

#include <sys/stat.h>
#include <sys/statfs.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <time.h>
#include <string.h>
#include <fcntl.h>
#include <dirent.h>
#include <limits.h>
#include <libgen.h>
#include <errno.h>
#include <nuttx/debug.h>
#include <nuttx/lib/lib.h>
#include <nuttx/syslog/syslog.h>

#ifdef CONFIG_LIBC_PASSWD_FILE
#  include <pwd.h>
#endif
#ifdef CONFIG_LIBC_GROUP_FILE
#  include <grp.h>
#endif

#include "nsh.h"

#if !defined(CONFIG_DISABLE_MOUNTPOINT)
#  include <sys/mount.h>
#  include <sys/boardctl.h>
#  include <nuttx/drivers/ramdisk.h>
#  ifdef CONFIG_DEV_LOOP
#    include <nuttx/fs/loop.h>
#  endif
#  ifdef CONFIG_FS_SMARTFS
#    include "fsutils/mksmartfs.h"
#  endif
#  ifdef CONFIG_SMART_DEV_LOOP
#    include <nuttx/fs/smart.h>
#  endif
#  ifdef CONFIG_MTD_LOOP
#    include <nuttx/fs/loopmtd.h>
#  endif
#  ifdef CONFIG_NFS
#    include <sys/socket.h>
#    include <netinet/in.h>
#    include <nuttx/fs/nfs.h>
#  endif
#  ifdef CONFIG_RAMLOG_SYSLOG
#    include <nuttx/syslog/ramlog.h>
#  endif
#endif

#ifdef CONFIG_FSUTILS_MKFATFS
#  include "fsutils/mkfatfs.h"
#endif

#include "nsh.h"
#include "nsh_console.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define LSFLAGS_SIZE          1
#define LSFLAGS_LONG          2
#define LSFLAGS_RECURSIVE     4
#define LSFLAGS_UID_GID       8
#define LSFLAGS_HUMANREADBLE  16
#define LSFLAGS_NLINKS        32

#define KB                   (1UL << 10)
#define MB                   (1UL << 20)
#define GB                   (1UL << 30)

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: cp_handler
 ****************************************************************************/

#ifndef CONFIG_NSH_DISABLE_CP
static int cp_handler(FAR struct nsh_vtbl_s *vtbl, FAR const char *srcpath,
                      FAR const char *destpath)
{
  struct stat buf;
  FAR char *allocpath = NULL;
  int oflags = O_WRONLY | O_CREAT | O_TRUNC;
  mode_t mode = 0666;
  int rdfd;
  int wrfd;
  int ret = ERROR;

  rdfd = open(srcpath, O_RDONLY);
  if (rdfd < 0)
    {
      nsh_error(vtbl, g_fmtcmdfailed, "cp", "open_rdfd", NSH_ERRNO);
      return ret;
    }

  /* A new file gets the execute permission of the source file */

  if (fstat(rdfd, &buf) == 0)
    {
      mode |= buf.st_mode & (S_IXUSR | S_IXGRP | S_IXOTH);
    }

  /* Check if the destination is a directory */

  if (stat(destpath, &buf) == 0)
    {
      /* Something exists here... is it a directory? */

      if (S_ISDIR(buf.st_mode))
        {
          /* Yes, it is a directory.
           * Remove any trailing '/' characters from the path
           */

          nsh_trimdir((FAR char *)destpath);

          /* Construct the full path to the new file */

          allocpath = nsh_getdirpath(vtbl, destpath,
                      basename((FAR char *)srcpath));
          if (!allocpath)
            {
              nsh_error(vtbl, g_fmtcmdoutofmemory, "cp");
              goto errout_with_rdfd;
            }

          /* Open then dest for writing */

          destpath = allocpath;
        }
      else if (!S_ISREG(buf.st_mode))
        {
          /* Maybe it is a driver? */

          oflags = O_WRONLY;
        }
    }

  wrfd = open(destpath, oflags, mode);
  if (wrfd < 0)
    {
      nsh_error(vtbl, g_fmtcmdfailed, "cp", "open_wrfd", NSH_ERRNO);
      goto errout_with_allocpath;
    }

  for (; ; )
    {
      ssize_t nbyteswritten;
      ssize_t nbytesread;
      FAR char *iobuffer = vtbl->iobuffer;

      nbytesread = read(rdfd, iobuffer, IOBUFFERSIZE);
      if (nbytesread == 0)
        {
          /* End of file */

          ret = OK;
          goto errout_with_wrfd;
        }
      else if (nbytesread < 0)
        {
          /* EINTR is not an error (but will still stop the copy) */

          if (errno == EINTR)
            {
              nsh_error(vtbl, g_fmtsignalrecvd, "cp");
            }
          else
            {
              /* Read error */

              nsh_error(vtbl, g_fmtcmdfailed, "cp", "read",
                        NSH_ERRNO);
            }

          goto errout_with_wrfd;
        }

      do
        {
          nbyteswritten = write(wrfd, iobuffer, nbytesread);
          if (nbyteswritten >= 0)
            {
              nbytesread -= nbyteswritten;
              iobuffer += nbyteswritten;
            }
          else
            {
              /* EINTR is not an error (but will still stop the copy) */

              if (errno == EINTR)
                {
                  nsh_error(vtbl, g_fmtsignalrecvd, "cp");
                }
              else
                {
                  /* Read error */

                  nsh_error(vtbl, g_fmtcmdfailed, "cp", "write",
                            NSH_ERRNO);
                }

              goto errout_with_wrfd;
            }
        }
      while (nbytesread > 0);
    }

errout_with_wrfd:
  close(wrfd);

errout_with_allocpath:
  free(allocpath);

errout_with_rdfd:
  close(rdfd);

  return ret;
}
#endif

/****************************************************************************
 * Name: cp_recursive
 ****************************************************************************/

#ifndef CONFIG_NSH_DISABLE_CP
static int cp_recursive(FAR struct nsh_vtbl_s *vtbl, FAR const char *srcpath,
                        FAR const char *destpath)
{
  FAR struct dirent *entry;
  FAR char *allocdestpath;
  FAR char *allocsrcpath;
  struct stat buf;
  int ret = OK;
  DIR *dp;

  dp = opendir(srcpath);
  if (dp == NULL)
    {
      nsh_error(vtbl, g_fmtcmdfailed, "cp", "opendir", NSH_ERRNO);
      return ERROR;
    }

  while ((entry = readdir(dp)) != NULL && ret == OK)
    {
      if (strcmp(entry->d_name, ".") == 0 ||
          strcmp(entry->d_name, "..") == 0)
        {
          continue;
        }

      allocsrcpath = nsh_getdirpath(vtbl, srcpath, entry->d_name);
      if (allocsrcpath == NULL)
        {
          ret = ERROR;
          continue;
        }

      ret = stat(allocsrcpath, &buf);
      if (ret != OK)
        {
          nsh_error(vtbl, g_fmtcmdfailed, "cp", "stat", NSH_ERRNO);
          goto errout_with_allocsrcpath;
        }

      allocdestpath = nsh_getdirpath(vtbl, destpath, entry->d_name);
      if (allocdestpath == NULL)
        {
          ret = ERROR;
          goto errout_with_allocsrcpath;
        }

      if (S_ISDIR(buf.st_mode))
        {
#if !defined(CONFIG_DISABLE_MOUNTPOINT) || !defined(CONFIG_DISABLE_PSEUDOFS_OPERATIONS)
          ret = mkdir(allocdestpath, S_IRWXU | S_IRWXG | S_IROTH |
                      S_IXOTH);
          if (ret != OK)
            {
              nsh_error(vtbl, g_fmtcmdfailed, "cp", "mkdir", NSH_ERRNO);
              goto errout_with_allocdestpath;
            }
#endif

          ret = cp_recursive(vtbl, allocsrcpath, allocdestpath);
          if (ret != OK)
            {
              goto errout_with_allocdestpath;
            }
        }
      else
        {
          ret = cp_handler(vtbl, allocsrcpath, allocdestpath);
          if (ret != OK)
            {
              goto errout_with_allocdestpath;
            }
        }

errout_with_allocdestpath:
      free(allocdestpath);

errout_with_allocsrcpath:
      free(allocsrcpath);
    }

  closedir(dp);
  return ret;
}
#endif

/****************************************************************************
 * Name: ls_specialdir
 ****************************************************************************/

#if !defined(CONFIG_NSH_DISABLE_LS)
static inline int ls_specialdir(FAR const char *dir)
{
  /* '.' and '..' directories are not listed like normal directories */

  return (strcmp(dir, ".")  == 0 || strcmp(dir, "..") == 0);
}

#ifdef CONFIG_SCHED_USER_IDENTITY
/****************************************************************************
 * Name: nsh_ls_printowner
 ****************************************************************************/

static void nsh_ls_printowner(FAR struct nsh_vtbl_s *vtbl, uid_t uid,
                              gid_t gid)
{
#ifdef CONFIG_LIBC_PASSWD_FILE
  FAR struct passwd *pwd;

  pwd = getpwuid(uid);
  if (pwd != NULL && pwd->pw_name != NULL)
    {
      nsh_output(vtbl, "%8s", pwd->pw_name);
    }
  else
#endif
    {
      nsh_output(vtbl, "%8d", (int)uid);
    }

#ifdef CONFIG_LIBC_GROUP_FILE
  FAR struct group *grp;

  grp = getgrgid(gid);
  if (grp != NULL && grp->gr_name != NULL)
    {
      nsh_output(vtbl, "%8s", grp->gr_name);
    }
  else
#endif
    {
      nsh_output(vtbl, "%8d", (int)gid);
    }
}
#endif /* CONFIG_SCHED_USER_IDENTITY */
#endif

/****************************************************************************
 * Name: ls_handler
 ****************************************************************************/

#if !defined(CONFIG_NSH_DISABLE_LS)
static int ls_handler(FAR struct nsh_vtbl_s *vtbl, FAR const char *dirpath,
                      FAR struct dirent *entryp, FAR void *pvarg)
{
  unsigned int lsflags = (unsigned int)((uintptr_t)pvarg);
#ifdef CONFIG_FS_LINKS
  bool isdir = false;
#endif
  int ret;

  /* Check if any options will require that we stat the file */

  if ((lsflags & (LSFLAGS_SIZE | LSFLAGS_LONG | LSFLAGS_UID_GID |
                  LSFLAGS_NLINKS)) != 0)
    {
      struct stat buf;

      memset(&buf, 0, sizeof(struct stat));

      /* stat the file */

      if (entryp != NULL)
        {
          FAR char *fullpath = nsh_getdirpath(vtbl, dirpath, entryp->d_name);

          ret = lstat(fullpath, &buf);
          free(fullpath);
        }
      else
        {
          /* NULL entry signifies that we are running ls on a single file */

          ret = lstat(dirpath, &buf);
        }

      if (ret != 0)
        {
          nsh_error(vtbl, g_fmtcmdfailed, "ls", "stat", NSH_ERRNO);
          return ERROR;
        }

      if ((lsflags & LSFLAGS_LONG) != 0)
        {
          char details[] = "----------";

#ifdef CONFIG_FS_LINKS
          if (S_ISLNK(buf.st_mode))
            {
              struct stat target_buf;

              /* Symbolic link is always "lrwxrwxrwx" */

              strcpy(details, "lrwxrwxrwx");

              /* Then stat the target */

              if (entryp != NULL)
                {
                  FAR char *fullpath = nsh_getdirpath(vtbl, dirpath,
                                                      entryp->d_name);

                  ret = stat(fullpath, &target_buf);
                  free(fullpath);
                }
              else
                {
                  ret = stat(dirpath, &target_buf);
                }

              if (ret == 0)
                {
                  isdir = S_ISDIR(target_buf.st_mode);
                }
            }
          else
#endif
          if (S_ISBLK(buf.st_mode))
            {
              details[0] = 'b';
            }
          else if (S_ISCHR(buf.st_mode))
            {
              details[0] = 'c';
            }
          else if (S_ISDIR(buf.st_mode))
            {
              details[0] = 'd';
            }
#ifdef CONFIG_MTD
          else if (S_ISMTD(buf.st_mode))
            {
              details[0] = 'f';
            }
#endif
#ifdef CONFIG_FS_SHMFS
          else if (S_ISSHM(buf.st_mode))
            {
              details[0] = 'h';
            }
#endif
#ifndef CONFIG_DISABLE_MQUEUE
          else if (S_ISMQ(buf.st_mode))
            {
              details[0] = 'm';
            }
#endif
#ifdef CONFIG_NET
          else if (S_ISSOCK(buf.st_mode))
            {
              details[0] = 'n';
            }
#endif
#ifdef CONFIG_FS_NAMED_SEMAPHORES
          else if (S_ISSEM(buf.st_mode))
            {
              details[0] = 's';
            }
#endif
          else if (!S_ISREG(buf.st_mode))
            {
              details[0] = '?';
            }

          if ((buf.st_mode & S_IRUSR) != 0)
            {
              details[1] = 'r';
            }

          if ((buf.st_mode & S_IWUSR) != 0)
            {
              details[2] = 'w';
            }

          if ((buf.st_mode & S_IXUSR) != 0 && (buf.st_mode & S_ISUID) != 0)
            {
              details[3] = 's';
            }
          else if ((buf.st_mode & S_ISUID) != 0)
            {
              details[3] = 'S';
            }
          else if ((buf.st_mode & S_IXUSR) != 0)
            {
              details[3] = 'x';
            }

          if ((buf.st_mode & S_IRGRP) != 0)
            {
              details[4] = 'r';
            }

          if ((buf.st_mode & S_IWGRP) != 0)
            {
              details[5] = 'w';
            }

          if ((buf.st_mode & S_IXGRP) != 0 && (buf.st_mode & S_ISGID) != 0)
            {
              details[6] = 's';
            }
          else if ((buf.st_mode & S_ISGID) != 0)
            {
              details[6] = 'S';
            }
          else if ((buf.st_mode & S_IXGRP) != 0)
            {
              details[6] = 'x';
            }

          if ((buf.st_mode & S_IROTH) != 0)
            {
              details[7] = 'r';
            }

          if ((buf.st_mode & S_IWOTH) != 0)
            {
              details[8] = 'w';
            }

          if ((buf.st_mode & S_IXOTH) != 0)
            {
              details[9] = 'x';
            }

          nsh_output(vtbl, " %s", details);
        }

#ifdef CONFIG_FS_LINKS
      if ((lsflags & LSFLAGS_NLINKS) != 0)
        {
          nsh_output(vtbl, "%4u", (unsigned int)buf.st_nlink);
        }
#endif

#ifdef CONFIG_SCHED_USER_IDENTITY
      if ((lsflags & LSFLAGS_UID_GID) != 0)
        {
          nsh_ls_printowner(vtbl, buf.st_uid, buf.st_gid);
        }
#endif

      if ((lsflags & LSFLAGS_SIZE) != 0)
        {
          if (lsflags & LSFLAGS_HUMANREADBLE && buf.st_size >= KB)
            {
              uint32_t integer_part;
              uint32_t decimal_part;
              uint32_t unit;
              char suffix;

              /* Determine the appropriate unit and suffix */

              if (buf.st_size >= GB)
                {
                  unit = GB;
                  suffix = 'G';
                }
              else if (buf.st_size >= MB)
                {
                  unit = MB;
                  suffix = 'M';
                }
              else
                {
                  unit = KB;
                  suffix = 'K';
                }

              /* Use integer arithmetic to avoid floating point */

              integer_part = buf.st_size / unit;
              decimal_part = ((buf.st_size % unit) * 10) / unit;
              nsh_output(vtbl, "%10" PRIu32 ".%" PRIu32 "%c",
                         integer_part, decimal_part, suffix);
            }
          else
            {
              nsh_output(vtbl, "%12" PRIdOFF, buf.st_size);
            }
        }

      /* Display modification time in long format */

      if ((lsflags & LSFLAGS_LONG) != 0 && buf.st_mtime != 0)
        {
          struct tm tm;
          char timebuf[20];
          time_t mtime = (time_t)buf.st_mtime;

          gmtime_r(&mtime, &tm);
          strftime(timebuf, sizeof(timebuf), "%Y-%m-%d %H:%M", &tm);
          nsh_output(vtbl, " %s", timebuf);
        }
    }

  /* Then provide the filename that is common to normal and verbose output */

  if (entryp != NULL)
    {
      nsh_output(vtbl, " %s", entryp->d_name);

#ifdef CONFIG_FS_LINKS
      if (DIRENT_ISLINK(entryp->d_type))
        {
          FAR char *fullpath;
          ssize_t len;

          /* Get the target of the symbolic link */

          fullpath = nsh_getdirpath(vtbl, dirpath, entryp->d_name);
          len = readlink(fullpath, vtbl->iobuffer, IOBUFFERSIZE - 1);
          free(fullpath);

          if (len < 0)
            {
              nsh_error(vtbl, g_fmtcmdfailed, "ls", "readlink", NSH_ERRNO);
              return ERROR;
            }

          /* readlink() does not null-terminate the string, add it here */

          vtbl->iobuffer[len] = '\0';

          if (isdir)
            {
              nsh_output(vtbl, "/ ->%s\n", vtbl->iobuffer);
            }
          else
            {
              nsh_output(vtbl, " ->%s\n", vtbl->iobuffer);
            }
        }
      else
#endif
      if (DIRENT_ISDIRECTORY(entryp->d_type) &&
          !ls_specialdir(entryp->d_name))
        {
          nsh_output(vtbl, "/\n");
        }
      else
        {
          nsh_output(vtbl, "\n");
        }
    }
  else
    {
      /* A single file */

      nsh_output(vtbl, " %s\n", dirpath);
    }

  return OK;
}
#endif

/****************************************************************************
 * Name: ls_recursive
 ****************************************************************************/

#if !defined(CONFIG_NSH_DISABLE_LS)
static int ls_recursive(FAR struct nsh_vtbl_s *vtbl, FAR const char *dirpath,
                        FAR struct dirent *entryp, FAR void *pvarg)
{
  int ret = OK;

  /* Is this entry a directory (not a special directories, e.g. . and ..)? */

  if (DIRENT_ISDIRECTORY(entryp->d_type) && !ls_specialdir(entryp->d_name))
    {
      /* Yes.. */

      FAR char *newpath;

      newpath = nsh_getdirpath(vtbl, dirpath, entryp->d_name);

      /* List the directory contents */

      nsh_output(vtbl, "%s:\n", newpath);

      /* Traverse the directory  */

      ret = nsh_foreach_direntry(vtbl, "ls", newpath, ls_handler, pvarg);
      if (ret == 0)
        {
          /* Then recurse to list each directory within the directory */

          ret = nsh_foreach_direntry(vtbl, "ls", newpath, ls_recursive,
                                     pvarg);
        }

      free(newpath);
    }

  return ret;
}

#endif /* !CONFIG_NSH_DISABLE_LS */

/****************************************************************************
 * Name: fdinfo_callback
 ****************************************************************************/

#if defined(CONFIG_FS_PROCFS) && !defined(CONFIG_NSH_DISABLE_FDINFO)
static int fdinfo_callback(FAR struct nsh_vtbl_s *vtbl,
                           FAR const char *dirpath,
                           FAR struct dirent *entryp, FAR void *pvarg)
{
  FAR char *filepath;
  int ret;
  int i;

  UNUSED(pvarg);

  if (!DIRENT_ISDIRECTORY(entryp->d_type))
    {
      /* Not a directory, let's skip it */

      return OK;
    }

  /* Check name */

  for (i = 0; entryp->d_name[i] != '\0'; i++)
    {
      if (!isdigit(entryp->d_name[i]))
        {
          /* Name contains something other than a numeric character */

          return OK;
        }
    }

  /* Let's initialize all the information */

  ret = asprintf(&filepath, "%s/%s/group/fd", dirpath, entryp->d_name);
  if (ret < 0)
    {
      nsh_error(vtbl, g_fmtcmdfailed, "fdinfo", "asprintf", NSH_ERRNO);
      return ret;
    }

  nsh_output(vtbl, "\npid:%s", entryp->d_name);
  ret = nsh_catfile(vtbl, "fdinfo", filepath);
  if (ret < 0)
    {
      nsh_error(vtbl, g_fmtcmdfailed, "fdinfo", "nsh_catfile", NSH_ERRNO);
    }

  free(filepath);
  return ret;
}
#endif

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: cmd_basename
 ****************************************************************************/

#ifndef CONFIG_NSH_DISABLE_BASENAME
int cmd_basename(FAR struct nsh_vtbl_s *vtbl, int argc, FAR char **argv)
{
  FAR char *filename;

  /* Usage: basename <path> [<suffix>]
   *
   * NOTE:  basename() may modify path.
   */

  filename = basename(argv[1]);
  if (argc > 2)
    {
      FAR char *suffix = argv[2];
      int nndx;
      int sndx;

      /* Check for any trailing sub-string */

      nndx  = strlen(filename);
      sndx  = strlen(suffix);
      nndx -= sndx;

      if (nndx > 0 && strcmp(&filename[nndx], suffix) == 0)
        {
          filename[nndx] = '\0';
        }
    }

  /* And output the resulting basename */

  nsh_output(vtbl, "%s\n", filename);
  return OK;
}
#endif

/****************************************************************************
 * Name: cmd_dirname
 ****************************************************************************/

#ifndef CONFIG_NSH_DISABLE_DIRNAME
int cmd_dirname(FAR struct nsh_vtbl_s *vtbl, int argc, FAR char **argv)
{
  UNUSED(argc);

  FAR char *filename;

  /* Usage: dirname <path>
   *
   * NOTE:  basename() may modify path.
   */

  filename = dirname(argv[1]);
  nsh_output(vtbl, "%s\n", filename);
  return OK;
}
#endif

/****************************************************************************
 * Name: cmd_cat
 ****************************************************************************/

#ifndef CONFIG_NSH_DISABLE_CAT
int cmd_cat(FAR struct nsh_vtbl_s *vtbl, int argc, FAR char **argv)
{
  FAR char *fullpath;
  int i;
  int ret = OK;

  /* Loop for each file name on the command line */

  for (i = 1; i < argc && ret == OK; i++)
    {
      /* Get the fullpath to the file */

      fullpath = nsh_getfullpath(vtbl, argv[i]);
      if (fullpath == NULL)
        {
          nsh_error(vtbl, g_fmtcmdoutofmemory, argv[0]);
          ret = ERROR;
        }
      else
        {
          /* Dump the file to the console */

          ret = nsh_catfile(vtbl, argv[0], fullpath);

          /* Free the allocated full path */

          nsh_freefullpath(fullpath);
        }
    }

  if (argc == 1)
    {
      char *buf = malloc(BUFSIZ);

      if (buf == NULL)
        {
          return -ENOMEM;
        }

      /* Dump from input */

      while (true)
        {
          ret = nsh_read(vtbl, buf, BUFSIZ);
          if (ret == 0)
            {
              break;
            }
          else if (ret < 0)
            {
              if (errno == EINTR)
                {
                  continue;
                }

              break;
            }

          nsh_write(vtbl, buf, ret);
        }

      free(buf);
    }

  return ret;
}
#endif

/****************************************************************************
 * Name: cmd_umask
 *
 * Description:
 *   umask [-S] [<octal-mask>]
 *
 ****************************************************************************/

#if defined(CONFIG_FS_PERMISSION) && !defined(CONFIG_NSH_DISABLE_UMASK)
int cmd_umask(FAR struct nsh_vtbl_s *vtbl, int argc, FAR char **argv)
{
  char perms[3][4];
  FAR const char *arg;
  unsigned int mask;
  unsigned int bits;
  bool symbolic = false;
  int index = 1;
  int i;
  int n;

  if (index < argc && strcmp(argv[index], "-S") == 0)
    {
      symbolic = true;
      index++;
    }

  if (index == argc)
    {
      mask = getumask() & 0777;
      if (symbolic)
        {
          for (i = 0; i < 3; i++)
            {
              bits = (~mask >> (6 - 3 * i)) & 7;
              n = 0;
              if ((bits & 4) != 0)
                {
                  perms[i][n++] = 'r';
                }

              if ((bits & 2) != 0)
                {
                  perms[i][n++] = 'w';
                }

              if ((bits & 1) != 0)
                {
                  perms[i][n++] = 'x';
                }

              perms[i][n] = '\0';
            }

          nsh_output(vtbl, "u=%s,g=%s,o=%s\n",
                     perms[0], perms[1], perms[2]);
        }
      else
        {
          nsh_output(vtbl, "%04o\n", mask);
        }

      return OK;
    }

  arg = argv[index];
  if (index + 1 != argc || *arg == '\0')
    {
      nsh_error(vtbl, g_fmtarginvalid, argv[0]);
      return ERROR;
    }

  mask = 0;
  for (; *arg != '\0'; arg++)
    {
      if (*arg < '0' || *arg > '7')
        {
          nsh_error(vtbl, g_fmtarginvalid, argv[0]);
          return ERROR;
        }

      mask = (mask << 3) | (unsigned int)(*arg - '0');
      if (mask > 0777)
        {
          nsh_error(vtbl, g_fmtarginvalid, argv[0]);
          return ERROR;
        }
    }

  umask((mode_t)mask);
  return OK;
}
#endif

/****************************************************************************
 * Name: cmd_chmod
 *
 * Description:
 *   chmod <octal-mode> <path>
 *
 *   Only numeric (octal) modes are supported.
 *
 ****************************************************************************/

#if defined(CONFIG_FS_PERMISSION) && !defined(CONFIG_NSH_DISABLE_CHMOD)
int cmd_chmod(FAR struct nsh_vtbl_s *vtbl, int argc, FAR char **argv)
{
  FAR char *fullpath;
  FAR char *endptr;
  long      mode;
  int       ret = ERROR;

  UNUSED(argc);

  mode = strtol(argv[1], &endptr, 8);
  if (endptr == argv[1] || *endptr != '\0' || mode < 0 || mode > 0777)
    {
      nsh_error(vtbl, g_fmtarginvalid, argv[0]);
      return ERROR;
    }

  fullpath = nsh_getfullpath(vtbl, argv[2]);
  if (fullpath != NULL)
    {
      ret = chmod(fullpath, (mode_t)mode);
      if (ret < 0)
        {
          nsh_error(vtbl, g_fmtcmdfailed, argv[0], "chmod", NSH_ERRNO);
        }

      nsh_freefullpath(fullpath);
    }

  return ret;
}
#endif

/****************************************************************************
 * Name: cmd_chown
 *
 * Description:
 *   chown <uid>[:<gid>] <path>
 *   chown [<uid>]:<gid> <path>
 *
 *   Only numeric uid/gid forms are supported.  Empty uid or gid fields
 *   leave that side unchanged.
 *
 ****************************************************************************/

#if defined(CONFIG_FS_PERMISSION) && !defined(CONFIG_NSH_DISABLE_CHOWN)
int cmd_chown(FAR struct nsh_vtbl_s *vtbl, int argc, FAR char **argv)
{
  FAR const char *spec = argv[1];
  FAR char       *endptr;
  FAR char       *fullpath;
  long            value;
  uid_t           uid = (uid_t)-1;
  gid_t           gid = (gid_t)-1;
  int             ret = ERROR;

  UNUSED(argc);

  value = strtol(spec, &endptr, 10);
  if (endptr != spec)
    {
      if (value < 0)
        {
          nsh_error(vtbl, g_fmtarginvalid, argv[0]);
          return ERROR;
        }

      uid = (uid_t)value;
    }

  if (*endptr == ':')
    {
      FAR const char *gidstr = endptr + 1;

      if (*gidstr != '\0')
        {
          value = strtol(gidstr, &endptr, 10);
          if (*endptr != '\0' || value < 0)
            {
              nsh_error(vtbl, g_fmtarginvalid, argv[0]);
              return ERROR;
            }

          gid = (gid_t)value;
        }
    }
  else if (*endptr != '\0')
    {
      nsh_error(vtbl, g_fmtarginvalid, argv[0]);
      return ERROR;
    }

  if (uid == (uid_t)-1 && gid == (gid_t)-1)
    {
      nsh_error(vtbl, g_fmtarginvalid, argv[0]);
      return ERROR;
    }

  fullpath = nsh_getfullpath(vtbl, argv[2]);
  if (fullpath != NULL)
    {
      ret = lchown(fullpath, uid, gid);
      if (ret < 0)
        {
          nsh_error(vtbl, g_fmtcmdfailed, argv[0], "chown", NSH_ERRNO);
        }

      nsh_freefullpath(fullpath);
    }

  return ret;
}
#endif

/****************************************************************************
 * Name: cmd_dmesg
 ****************************************************************************/

#if defined(CONFIG_RAMLOG_DEVPATH) && !defined(CONFIG_NSH_DISABLE_DMESG)
int cmd_dmesg(FAR struct nsh_vtbl_s *vtbl, int argc, FAR char **argv)
{
  int ret = ERROR;
  int fd;
  int option;

  if (argc > 1 && (option = getopt(argc, argv, "cC:")) != ERROR)
    {
      switch (option)
        {
          case 'c':
            ret = nsh_catfile_oflags(vtbl, argv[0], CONFIG_RAMLOG_DEVPATH,
                                     O_RDONLY | O_CLOEXEC | O_NONBLOCK);

            /* Go through */

          case 'C':
            fd = open(CONFIG_RAMLOG_DEVPATH, O_RDONLY);
            if (fd < 0)
              {
                nsh_error(vtbl, g_fmtcmdfailed, argv[0], "open", NSH_ERRNO);
                return fd;
              }

            ret = ioctl(fd, SYSLOGIOC_CLEAR, 0);
            if (ret < 0)
              {
                nsh_error(vtbl, g_fmtcmdfailed, argv[0], "ioctl", NSH_ERRNO);
              }

            close(fd);
            break;
        }
    }
  else
    {
      ret = nsh_catfile_oflags(vtbl, argv[0], CONFIG_RAMLOG_DEVPATH,
                               O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    }

  return ret;
}
#endif

/****************************************************************************
 * Name: cmd_cp
 ****************************************************************************/

#ifndef CONFIG_NSH_DISABLE_CP
int cmd_cp(FAR struct nsh_vtbl_s *vtbl, int argc, FAR char **argv)
{
  FAR char *srcpath  = NULL;
  FAR char *destpath = NULL;
  bool recursive = false;
  int ret = ERROR;
  int option;

  /* Get the cp flags */

  while ((option = getopt(argc, argv, "r")) != ERROR)
    {
      switch (option)
        {
          case 'r':
            recursive = true;
            break;
        }
    }

  /* Get the full path to the source file */

  srcpath = nsh_getfullpath(vtbl, argv[optind]);
  if (srcpath == NULL)
    {
      nsh_error(vtbl, g_fmtcmdoutofmemory, argv[0]);
      goto errout;
    }

  destpath = nsh_getfullpath(vtbl, argv[optind + 1]);
  if (destpath == NULL)
    {
      nsh_error(vtbl, g_fmtcmdoutofmemory, argv[0]);
      goto errout_with_srcpath;
    }

  /* Check if the destination does not match the source */

  if (strcmp(destpath, srcpath) == 0)
    {
      nsh_error(vtbl, g_fmtsyntax, argv[0]);
      goto errout_with_destpath;
    }

  /* Now open the destination */

  if (recursive)
    {
      ret = cp_recursive(vtbl, srcpath, destpath);
    }
  else
    {
      ret = cp_handler(vtbl, srcpath, destpath);
    }

errout_with_destpath:
  nsh_freefullpath(destpath);

errout_with_srcpath:
  nsh_freefullpath(srcpath);

errout:
  return ret;
}
#endif

/****************************************************************************
 * Name: cmd_losetup
 ****************************************************************************/

#if !defined(CONFIG_DISABLE_MOUNTPOINT) && defined(CONFIG_DEV_LOOP) && \
    !defined(CONFIG_NSH_DISABLE_LOSETUP)
int cmd_losetup(FAR struct nsh_vtbl_s *vtbl, int argc, FAR char **argv)
{
  FAR char *loopdev = NULL;
  FAR char *filepath = NULL;
  struct losetup_s setup;
  bool teardown = false;
  bool readonly = false;
  off_t offset = 0;
  int sectsize = 512;
  bool badarg = false;
  int ret = ERROR;
  int option;
  int fd;

  /* Get the losetup options:  Two forms are supported:
   *
   *   losetup -d <loop-device>
   *   losetup [-o <offset>] [-r] [-b <sectsize> ] <loop-device> <filename>
   *
   * NOTE that the -o and -r options are accepted with the -d option, but
   * will be ignored.
   */

  while ((option = getopt(argc, argv, "d:o:rb:")) != ERROR)
    {
      switch (option)
        {
          case 'd':
            loopdev  = nsh_getfullpath(vtbl, optarg);
            teardown = true;
            break;

          case 'o':
            offset = atoi(optarg);
            break;

          case 'r':
            readonly = true;
            break;

          case 'b':
            sectsize = atoi(optarg);
            break;

          case '?':
          default:
            nsh_error(vtbl, g_fmtarginvalid, argv[0]);
            badarg = true;
            break;
        }
    }

  /* If a bad argument was encountered,
   * then return without processing the command
   */

  if (badarg)
    {
      goto errout_with_paths;
    }

  /* If this is not a tear down operation, then additional command line
   * parameters are required.
   */

  if (!teardown)
    {
      /* There must be two arguments on the command line after the options */

      if (optind + 1 < argc)
        {
          loopdev = nsh_getfullpath(vtbl, argv[optind]);
          optind++;

          filepath = nsh_getfullpath(vtbl, argv[optind]);
          optind++;
        }
      else
        {
          nsh_error(vtbl, g_fmtargrequired, argv[0]);
          goto errout_with_paths;
        }
    }

  /* There should be nothing else on the command line */

  if (optind < argc)
    {
      nsh_error(vtbl, g_fmttoomanyargs, argv[0]);
      goto errout_with_paths;
    }

  /* Open the loop device */

  fd = open("/dev/loop", O_RDONLY);
  if (fd < 0)
    {
      nsh_error(vtbl, g_fmtcmdfailed, argv[0], "open", NSH_ERRNO);
      goto errout_with_paths;
    }

  /* Perform the teardown operation */

  if (teardown)
    {
      /* Tear down the loop device. */

      ret = ioctl(fd, LOOPIOC_TEARDOWN, (unsigned long)((uintptr_t)loopdev));
      if (ret < 0)
        {
          nsh_error(vtbl, g_fmtcmdfailed, argv[0], "ioctl", NSH_ERRNO);
          goto errout_with_fd;
        }
    }
  else
    {
      /* Set up the loop device */

      setup.devname  = loopdev;   /* The loop block device to be created */
      setup.filename = filepath;  /* The file or character device to use */
      setup.sectsize = sectsize;  /* The sector size to use with the block device */
      setup.offset   = offset;    /* An offset that may be applied to the device */
      setup.readonly = readonly;  /* True: Read access will be supported only */

      ret = ioctl(fd, LOOPIOC_SETUP, (unsigned long)((uintptr_t)&setup));
      if (ret < 0)
        {
          nsh_error(vtbl, g_fmtcmdfailed, argv[0], "ioctl", NSH_ERRNO);
          goto errout_with_fd;
        }
    }

  ret = OK;

  /* Free resources */

errout_with_fd:
  close(fd);

errout_with_paths:
  if (loopdev)
    {
      free(loopdev);
    }

  if (filepath)
    {
      free(filepath);
    }

  return ret;
}
#endif

/****************************************************************************
 * Name: cmd_losmart
 ****************************************************************************/

#if !defined(CONFIG_DISABLE_MOUNTPOINT) && defined(CONFIG_SMART_DEV_LOOP) && \
    !defined(CONFIG_NSH_DISABLE_LOSMART)
int cmd_losmart(FAR struct nsh_vtbl_s *vtbl, int argc, FAR char **argv)
{
  FAR char *loopdev = NULL;
  FAR char *filepath = NULL;
  struct smart_losetup_s setup;
  bool teardown = false;
  bool readonly = false;
  int minor = -1;
  int erasesize = -1;
  int sectsize = -1;
  off_t offset = 0;
  bool badarg = false;
  int ret = ERROR;
  int option;
  int fd;

  /* Get the losetup options:  Two forms are supported:
   *
   *   losmart -d <loop-device>
   *   losmart [-m minor-number] [-o <offset>] [-e erasesize] [-s sectsize]
   *           [-r] <filename>
   *
   * NOTE that the -o and -r options are accepted with the -d option, but
   * will be ignored.
   */

  while ((option = getopt(argc, argv, "d:e:m:o:rs:")) != ERROR)
    {
      switch (option)
        {
          case 'd':
            loopdev  = nsh_getfullpath(vtbl, optarg);
            teardown = true;
            break;

          case 'e':
            erasesize = atoi(optarg);
            break;

          case 'm':
            minor = atoi(optarg);
            break;

          case 'o':
            offset = atoi(optarg);
            break;

          case 'r':
            readonly = true;
            break;

          case 's':
            sectsize = atoi(optarg);
            break;

          case '?':
          default:
            nsh_error(vtbl, g_fmtarginvalid, argv[0]);
            badarg = true;
            break;
        }
    }

  /* If a bad argument was encountered,
   * then return without processing the command
   */

  if (badarg)
    {
      goto errout_with_paths;
    }

  /* If this is not a tear down operation, then additional command line
   * parameters are required.
   */

  if (!teardown)
    {
      /* There must be two arguments on the command line after the options */

      if (optind < argc)
        {
          filepath = nsh_getfullpath(vtbl, argv[optind]);
          optind++;
        }
      else
        {
          nsh_error(vtbl, g_fmtargrequired, argv[0]);
          goto errout_with_paths;
        }
    }

  /* There should be nothing else on the command line */

  if (optind < argc)
    {
      nsh_error(vtbl, g_fmttoomanyargs, argv[0]);
      goto errout_with_paths;
    }

  /* Open the loop device */

  fd = open("/dev/smart", O_RDONLY);
  if (fd < 0)
    {
      nsh_error(vtbl, g_fmtcmdfailed, argv[0], "open", NSH_ERRNO);
      goto errout_with_paths;
    }

  /* Perform the teardown operation */

  if (teardown)
    {
      /* Tear down the loop device. */

      ret = ioctl(fd, SMART_LOOPIOC_TEARDOWN,
                 (unsigned long)((uintptr_t) loopdev));
      if (ret < 0)
        {
          nsh_error(vtbl, g_fmtcmdfailed, argv[0], "ioctl", NSH_ERRNO);
          goto errout_with_fd;
        }
    }
  else
    {
      /* Set up the loop device */

      setup.minor     = minor;      /* The loop block device to be created */
      setup.filename  = filepath;   /* The file or character device to use */
      setup.sectsize  = sectsize;   /* The sector size to use with the block device */
      setup.erasesize = erasesize;  /* The sector size to use with the block device */
      setup.offset    = offset;     /* An offset that may be applied to the device */
      setup.readonly  = readonly;   /* True: Read access will be supported only */

      ret = ioctl(fd, SMART_LOOPIOC_SETUP,
                  (unsigned long)((uintptr_t)&setup));
      if (ret < 0)
        {
          nsh_error(vtbl, g_fmtcmdfailed, argv[0], "ioctl", NSH_ERRNO);
          goto errout_with_fd;
        }
    }

  ret = OK;

  /* Free resources */

errout_with_fd:
  close(fd);

errout_with_paths:
  if (loopdev)
    {
      free(loopdev);
    }

  if (filepath)
    {
      free(filepath);
    }

  return ret;
}
#endif

/****************************************************************************
 * Name: cmd_lomtd
 ****************************************************************************/

#if !defined(CONFIG_DISABLE_MOUNTPOINT) && defined(CONFIG_MTD_LOOP) && \
    !defined(CONFIG_NSH_DISABLE_LOMTD)
int cmd_lomtd(FAR struct nsh_vtbl_s *vtbl, int argc, FAR char **argv)
{
  FAR char *loopdev = NULL;
  FAR char *filepath = NULL;
  struct mtd_losetup_s setup;
  bool teardown = false;
  int erasesize = -1;
  int sectsize = -1;
  off_t offset = 0;
  bool badarg = false;
#  ifndef CONFIG_MTD_CONFIG_NONE
  int configdata = 0;
#  endif
  int ret = ERROR;
  int option;
  int fd;

  /* Get the lomtd options:  Two forms are supported:
   *
   *   lomtd -d <loop-device>
   *   lomtd [-o <offset>] [-e erasesize] [-b sectsize] [-c configdata]
   *         <loop-device> <filename>
   *
   * NOTE that the -o and -r options are accepted with the -d option, but
   * will be ignored.
   */
#  ifndef CONFIG_MTD_CONFIG_NONE
  while ((option = getopt(argc, argv, "d:o:e:b:c:")) != ERROR)
#  else
  while ((option = getopt(argc, argv, "d:o:e:b:")) != ERROR)
#  endif
    {
      switch (option)
        {
          case 'd':
            loopdev  = nsh_getfullpath(vtbl, optarg);
            teardown = true;
            break;

          case 'e':
            erasesize = atoi(optarg);
            break;

          case 'o':
            offset = atoi(optarg);
            break;

          case 'b':
            sectsize = atoi(optarg);
            break;

#  ifndef CONFIG_MTD_CONFIG_NONE
          case 'c':
            configdata = atoi(optarg);
            break;
#  endif

          case '?':
          default:
            nsh_error(vtbl, g_fmtarginvalid, argv[0]);
            badarg = true;
            break;
        }
    }

  /* If a bad argument was encountered,
   * then return without processing the command
   */

  if (badarg)
    {
      goto errout_with_paths;
    }

  /* If this is not a tear down operation, then additional command line
   * parameters are required.
   */

  if (!teardown)
    {
      /* There must be two arguments on the command line after the options */

      if (optind + 1 < argc)
        {
          loopdev = nsh_getfullpath(vtbl, argv[optind]);
          optind++;

          filepath = nsh_getfullpath(vtbl, argv[optind]);
          optind++;
        }
      else
        {
          nsh_error(vtbl, g_fmtargrequired, argv[0]);
          goto errout_with_paths;
        }
    }

  /* There should be nothing else on the command line */

  if (optind < argc)
    {
      nsh_error(vtbl, g_fmttoomanyargs, argv[0]);
      goto errout_with_paths;
    }

  /* Open the loop device */

  fd = open("/dev/loopmtd", O_RDONLY);
  if (fd < 0)
    {
      nsh_error(vtbl, g_fmtcmdfailed, argv[0], "open", NSH_ERRNO);
      goto errout_with_paths;
    }

  /* Perform the teardown operation */

  if (teardown)
    {
      /* Tear down the loop device. */

      ret = ioctl(fd, MTD_LOOPIOC_TEARDOWN,
                  (unsigned long)((uintptr_t)loopdev));
      if (ret < 0)
        {
          nsh_error(vtbl, g_fmtcmdfailed, argv[0], "ioctl", NSH_ERRNO);
          goto errout_with_fd;
        }
    }
  else
    {
      /* Set up the loop device */

      setup.devname    = loopdev;    /* The loop block device to be created */
      setup.filename   = filepath;   /* The file or character device to use */
      setup.sectsize   = sectsize;   /* The sector size to use with the block device */
      setup.erasesize  = erasesize;  /* The sector size to use with the block device */
      setup.offset     = offset;     /* An offset that may be applied to the device */
#  ifndef CONFIG_MTD_CONFIG_NONE
      setup.configdata = configdata; /* Is a loop mtdconfig device */
#  endif

      ret = ioctl(fd, MTD_LOOPIOC_SETUP,
                  (unsigned long)((uintptr_t)&setup));
      if (ret < 0)
        {
          nsh_error(vtbl, g_fmtcmdfailed, argv[0], "ioctl", NSH_ERRNO);
          goto errout_with_fd;
        }
    }

  ret = OK;

  /* Free resources */

errout_with_fd:
  close(fd);

errout_with_paths:
  if (loopdev)
    {
      free(loopdev);
    }

  if (filepath)
    {
      free(filepath);
    }

  return ret;
}
#endif

/****************************************************************************
 * Name: cmd_ln
 ****************************************************************************/

#if !defined(CONFIG_NSH_DISABLE_LN) && defined(CONFIG_FS_LINKS)
int cmd_ln(FAR struct nsh_vtbl_s *vtbl, int argc, FAR char **argv)
{
  FAR char *linkpath;
  FAR char *tgtpath;
  int ndx;
  int ret;

  /* ln [-s] <target> <link> */

  if (argc == 4)
    {
      if (strcmp(argv[1], "-s") != 0)
        {
          nsh_error(vtbl, g_fmtarginvalid, argv[0]);
          return ERROR;
        }

      ndx = 2;
    }
  else
    {
      ndx = 1;
    }

  /* Get the full path to the link target  */

  if (ndx == 1)
    {
      /* For hardlink, we need the full path */

      tgtpath = nsh_getfullpath(vtbl, argv[ndx]);
    }
  else
    {
      /* For symlink, just use the original content */

      tgtpath = argv[ndx];
    }

  if (tgtpath == NULL)
    {
      goto errout_with_nomemory;
    }

  /* Get the full path to the location where the link will be created */

  linkpath = nsh_getfullpath(vtbl, argv[ndx + 1]);
  if (linkpath == NULL)
    {
      goto errout_with_tgtpath;
    }

  if (ndx == 1)
    {
      ret = link(tgtpath, linkpath);
    }
  else
    {
      ret = symlink(tgtpath, linkpath);
    }

  if (ret < 0)
    {
      nsh_error(vtbl, g_fmtcmdfailed, argv[0], "link", NSH_ERRNO);
      ret = ERROR;
    }

  nsh_freefullpath(linkpath);
  if (ndx == 1)
    {
      nsh_freefullpath(tgtpath);
    }

  return ret;

errout_with_tgtpath:
  if (ndx == 1)
    {
      nsh_freefullpath(tgtpath);
    }

errout_with_nomemory:
  nsh_error(vtbl, g_fmtcmdoutofmemory, argv[0]);
  return ERROR;
}
#endif

/****************************************************************************
 * Name: cmd_ls
 ****************************************************************************/

#ifndef CONFIG_NSH_DISABLE_LS
int cmd_ls(FAR struct nsh_vtbl_s *vtbl, int argc, FAR char **argv)
{
  struct stat st;
  FAR const char *relpath;
  unsigned int lsflags = 0;
  FAR char *fullpath;
  bool badarg = false;
  int len;
  int ret;

  /* Get the ls options */

  int option;

  while ((option = getopt(argc, argv, "lRsh")) != ERROR)
    {
      switch (option)
        {
          case 'l':
            lsflags |= (LSFLAGS_SIZE | LSFLAGS_LONG | LSFLAGS_UID_GID |
                        LSFLAGS_NLINKS);
            break;

          case 'R':
            lsflags |= LSFLAGS_RECURSIVE;
            break;

          case 's':
            lsflags |= LSFLAGS_SIZE;
            break;

          case 'h':
            lsflags |= LSFLAGS_HUMANREADBLE;
            break;

          case '?':
          default:
            nsh_error(vtbl, g_fmtarginvalid, argv[0]);
            badarg = true;
            break;
        }
    }

  /* If a bad argument was encountered,
   * then return without processing the command
   */

  if (badarg)
    {
      return ERROR;
    }

  /* There may be one argument after the options */

  if (optind + 1 < argc)
    {
      nsh_error(vtbl, g_fmttoomanyargs, argv[0]);
      return ERROR;
    }
  else if (optind >= argc)
    {
      relpath = nsh_getcwd(vtbl);
    }
  else
    {
      relpath = argv[optind];
    }

  /* Get the fullpath to the directory */

  fullpath = nsh_getfullpath(vtbl, relpath);
  if (fullpath == NULL)
    {
      nsh_error(vtbl, g_fmtcmdoutofmemory, argv[0]);
      return ERROR;
    }

  /* Trim any trailing '/' characters */

  len = strlen(fullpath) - 1;
  while (len > 0 && fullpath[len] == '/')
    {
      fullpath[len] = '\0';
      len--;
    }

  /* See if it is a single file */

  if (stat(fullpath, &st) < 0)
    {
      nsh_error(vtbl, g_fmtcmdfailed, argv[0], "stat", NSH_ERRNO);
      ret = ERROR;
    }
  else if (!S_ISDIR(st.st_mode))
    {
      /* Pass a null dirent to ls_handler to signify that this is a single
       * file
       */

      ret = ls_handler(vtbl, fullpath, NULL,
                       (FAR void *)((uintptr_t)lsflags));
    }
  else
    {
      /* List the directory contents */

      nsh_output(vtbl, "%s:\n", fullpath);

      ret = nsh_foreach_direntry(vtbl, "ls", fullpath, ls_handler,
                                 (FAR void *)((uintptr_t)lsflags));
      if (ret == OK && (lsflags & LSFLAGS_RECURSIVE) != 0)
        {
          /* Then recurse to list each directory within the directory */

          ret = nsh_foreach_direntry(vtbl, "ls", fullpath, ls_recursive,
                                     (FAR void *)((uintptr_t)lsflags));
        }
    }

  nsh_freefullpath(fullpath);
  return ret;
}
#endif

/****************************************************************************
 * Name: du_print
 ****************************************************************************/

#ifndef CONFIG_NSH_DISABLE_DU
#define DU_FLAG_HUMANREADABLE (1 << 0)  /* -h: human readable sizes */
#define DU_FLAG_ALL           (1 << 1)  /* -a: list all files, not only dirs */

/* Space actually consumed on the media versus the logical size of the data.
 * They differ by the intra-cluster slack of every object, which can dominate
 * on file systems with large allocation units.
 */

struct du_usage_s
{
  off_t allocated;
  off_t apparent;
};

static void du_format_size(FAR struct nsh_vtbl_s *vtbl, off_t bytes,
                           unsigned int flags)
{
  if ((flags & DU_FLAG_HUMANREADABLE) != 0)
    {
      off_t unit;
      char suffix;

      if (bytes >= GB)
        {
          unit = GB;
          suffix = 'G';
        }
      else if (bytes >= MB)
        {
          unit = MB;
          suffix = 'M';
        }
      else if (bytes >= KB)
        {
          unit = KB;
          suffix = 'K';
        }
      else
        {
          nsh_output(vtbl, "%9" PRIdOFF "B", bytes);
          return;
        }

      /* Use integer arithmetic to avoid floating point */

      nsh_output(vtbl, "%7" PRIdOFF ".%" PRIdOFF "%c",
                 bytes / unit, (bytes % unit) * 10 / unit, suffix);
    }
  else
    {
      nsh_output(vtbl, "%10" PRIdOFF, (bytes + 1023) / 1024);
    }
}

static void du_print(FAR struct nsh_vtbl_s *vtbl, FAR const char *path,
                     FAR const struct du_usage_s *usage, unsigned int flags)
{
  du_format_size(vtbl, usage->allocated, flags);
  nsh_output(vtbl, " ");
  du_format_size(vtbl, usage->apparent, flags);

  nsh_output(vtbl, "  %s\n", path);
}

static struct du_usage_s du_recursive(FAR struct nsh_vtbl_s *vtbl,
                                      FAR const char *path,
                                      unsigned int flags, int printlimit,
                                      int depth, off_t blocksize)
{
  FAR struct dirent *entry;
  struct du_usage_s usage;
  FAR char *child;
  struct stat st;
  DIR *dp;

  usage.allocated = 0;
  usage.apparent  = 0;

  if (lstat(path, &st) < 0)
    {
      nsh_error(vtbl, g_fmtcmdfailed, "du", "stat", NSH_ERRNO);
      return usage;
    }

  /* st_size not st_blocks: units differ (NuttX FS=st_blksize, hostfs=512).
   * The allocated size is derived from the statfs() block size instead,
   * which is the unit the file system actually hands out.
   */

  usage.apparent = st.st_size;

  if (!S_ISDIR(st.st_mode))
    {
      usage.allocated = blocksize > 0 ?
                        ALIGN_UP(st.st_size, blocksize) : st.st_size;

      /* A file argument (depth 0) is always shown; nested files need -a. */

      if (depth == 0 ||
          ((flags & DU_FLAG_ALL) != 0 && depth <= printlimit))
        {
          du_print(vtbl, path, &usage, flags);
        }

      return usage;
    }

  /* A directory occupies at least one block even though st_size reports
   * zero for it on most file systems.  hostfs is the exception: it passes
   * the host st_size through, which exceeds one block on large
   * directories, so round up rather than assuming a single block.
   */

  usage.allocated = blocksize;
  if (blocksize > 0 && st.st_size > blocksize)
    {
      usage.allocated = ALIGN_UP(st.st_size, blocksize);
    }

  dp = opendir(path);
  if (dp == NULL)
    {
      nsh_error(vtbl, g_fmtcmdfailed, "du", "opendir", NSH_ERRNO);
    }
  else
    {
      while ((entry = readdir(dp)) != NULL)
        {
          struct du_usage_s sub;

          if (strcmp(entry->d_name, ".") == 0 ||
              strcmp(entry->d_name, "..") == 0)
            {
              continue;
            }

          child = nsh_getdirpath(vtbl, path, entry->d_name);
          if (child == NULL)
            {
              nsh_error(vtbl, g_fmtcmdfailed, "du", "nsh_getdirpath",
                        NSH_ERRNO);
              continue;
            }

          sub = du_recursive(vtbl, child, flags, printlimit, depth + 1,
                             blocksize);
          usage.allocated += sub.allocated;
          usage.apparent  += sub.apparent;
          free(child);
        }

      closedir(dp);
    }

  /* Print this directory's cumulative total unless suppressed by -s/-d. */

  if (depth <= printlimit)
    {
      du_print(vtbl, path, &usage, flags);
    }

  return usage;
}

static void du_print_header(FAR struct nsh_vtbl_s *vtbl, unsigned int flags)
{
  if ((flags & DU_FLAG_HUMANREADABLE) != 0)
    {
      nsh_output(vtbl, "      Used   Apparent  Path\n");
    }
  else
    {
      nsh_output(vtbl, "  Used(KB)   App.(KB)  Path\n");
    }
}

/****************************************************************************
 * Name: du_walk
 *
 * Description:
 *   The allocation unit is queried once per path argument: it is a property
 *   of the file system, not of the individual files below it.
 *
 ****************************************************************************/

static void du_walk(FAR struct nsh_vtbl_s *vtbl, FAR const char *path,
                    unsigned int flags, int printlimit)
{
  struct statfs sfbuf;
  off_t blocksize = 0;

  if (statfs(path, &sfbuf) == 0)
    {
      blocksize = sfbuf.f_bsize;
    }

  du_recursive(vtbl, path, flags, printlimit, 0, blocksize);
}
#endif

/****************************************************************************
 * Name: cmd_du
 ****************************************************************************/

#ifndef CONFIG_NSH_DISABLE_DU
int cmd_du(FAR struct nsh_vtbl_s *vtbl, int argc, FAR char **argv)
{
  unsigned int flags = 0;
  int printlimit = INT_MAX;
  bool summary = false;
  bool badarg = false;
  int option;
  int i;
  int ret = OK;

  /* Get the du options */

  while ((option = getopt(argc, argv, "hsad:")) != ERROR)
    {
      switch (option)
        {
          case 'h':
            flags |= DU_FLAG_HUMANREADABLE;
            break;

          case 's':
            summary = true;
            break;

          case 'a':
            flags |= DU_FLAG_ALL;
            break;

          case 'd':
            printlimit = atoi(optarg);
            break;

          case '?':
          default:
            nsh_error(vtbl, g_fmtarginvalid, argv[0]);
            badarg = true;
            break;
        }
    }

  /* If a bad argument was encountered,
   * then return without processing the command
   */

  if (badarg)
    {
      return ERROR;
    }

  /* -s reports only each argument's own total (depth 0); -d N overrides -s
   * when both are given. -s also suppresses the -a file listing.
   */

  if (summary)
    {
      if (printlimit == INT_MAX)
        {
          printlimit = 0;
        }

      flags &= ~DU_FLAG_ALL;
    }

  /* Walk each path argument (default: current directory). */

  du_print_header(vtbl, flags);

  if (optind >= argc)
    {
#ifndef CONFIG_DISABLE_ENVIRON
      FAR char *fullpath = nsh_getfullpath(vtbl, nsh_getcwd(vtbl));

      if (fullpath == NULL)
        {
          nsh_error(vtbl, g_fmtcmdoutofmemory, argv[0]);
          return ERROR;
        }

      du_walk(vtbl, fullpath, flags, printlimit);
      nsh_freefullpath(fullpath);
#else
      nsh_error(vtbl, g_fmtargrequired, argv[0]);
      return ERROR;
#endif
    }
  else
    {
      for (i = optind; i < argc; i++)
        {
          FAR char *fullpath = nsh_getfullpath(vtbl, argv[i]);

          if (fullpath == NULL)
            {
              nsh_error(vtbl, g_fmtcmdoutofmemory, argv[0]);
              ret = ERROR;
              continue;
            }

          du_walk(vtbl, fullpath, flags, printlimit);
          nsh_freefullpath(fullpath);
        }
    }

  return ret;
}
#endif

/****************************************************************************
 * Name: cmd_mkdir
 ****************************************************************************/

#if defined(NSH_HAVE_DIROPTS) && !defined(CONFIG_NSH_DISABLE_MKDIR)
int cmd_mkdir(FAR struct nsh_vtbl_s *vtbl, int argc, FAR char **argv)
{
  FAR char *fullpath = NULL;
  bool parent = false;
  int ret = ERROR;
  int option;

  while ((option = getopt(argc, argv, "p")) != ERROR)
    {
      switch (option)
        {
          case 'p':
            parent = true;
            break;
        }
    }

  if (optind < argc)
    {
      fullpath = nsh_getfullpath(vtbl, argv[optind]);
    }

  if (fullpath != NULL)
    {
      FAR char *slash = parent ? fullpath : "";

      /* Do not mkdir a root directory, as it must exist.  */

      while (*slash == '/')
        {
          slash++;
        }

      for (; ; )
        {
          slash = strchr(slash, '/');
          if (slash != NULL)
            {
              *slash = '\0';
            }

          ret = mkdir(fullpath, 0777);

          if (ret < 0 && (errno != EEXIST || !parent))
            {
              nsh_error(vtbl, g_fmtcmdfailed,
                        fullpath, "mkdir", NSH_ERRNO);
              break;
            }

          if (slash != NULL)
            {
              *slash++ = '/';
            }
          else
            {
              break;
            }
        }

      nsh_freefullpath(fullpath);
    }

  return ret;
}
#endif

/****************************************************************************
 * Name: cmd_mkfatfs
 ****************************************************************************/

#if !defined(CONFIG_DISABLE_MOUNTPOINT) && defined(CONFIG_FSUTILS_MKFATFS) && \
    !defined(CONFIG_NSH_DISABLE_MKFATFS)
int cmd_mkfatfs(FAR struct nsh_vtbl_s *vtbl, int argc, FAR char **argv)
{
  struct fat_format_s fmt = FAT_FORMAT_INITIALIZER;
  FAR char *fullpath;
  bool badarg;
  int option;
  int rootdirentries;
  int ret = ERROR;

  /* mkfatfs [-F <fatsize>] <block-driver> */

  badarg = false;
  while ((option = getopt(argc, argv, ":F:r:")) != ERROR)
    {
      switch (option)
        {
          case 'F':
            fmt.ff_fattype = atoi(optarg);
            if (fmt.ff_fattype != 0  && fmt.ff_fattype != 12 &&
                fmt.ff_fattype != 16 && fmt.ff_fattype != 32)
              {
                nsh_error(vtbl, g_fmtargrange, argv[0]);
                badarg = true;
              }
            break;

          case 'r':
            rootdirentries = atoi(optarg);
            if (rootdirentries >= 0)
              {
                fmt.ff_rootdirentries = rootdirentries;
              }
            else
              {
                nsh_error(vtbl, g_fmtargrange, argv[0]);
                badarg = true;
              }
            break;

          case ':':
            nsh_error(vtbl, g_fmtargrequired, argv[0]);
            badarg = true;
            break;

          case '?':
          default:
            nsh_error(vtbl, g_fmtarginvalid, argv[0]);
            badarg = true;
            break;
        }
    }

  /* If a bad argument was encountered,
   * then return without processing the command
   */

  if (badarg)
    {
      return ERROR;
    }

  /* There should be exactly one parameter left on the command-line */

  if (optind == argc - 1)
    {
      fullpath = nsh_getfullpath(vtbl, argv[optind]);
      if (fullpath == NULL)
        {
          nsh_error(vtbl, g_fmtcmdoutofmemory, argv[0]);
          return ERROR;
        }
    }
  else if (optind < argc)
    {
      nsh_error(vtbl, g_fmttoomanyargs, argv[0]);
      return ERROR;
    }
  else
    {
      nsh_error(vtbl, g_fmtargrequired, argv[0]);
      return ERROR;
    }

  /* Now format the FAT file system */

  ret = mkfatfs(fullpath, &fmt);
  if (ret < 0)
    {
      nsh_error(vtbl, g_fmtcmdfailed, argv[0], "mkfatfs", NSH_ERRNO);
    }

  nsh_freefullpath(fullpath);
  return ret;
}
#endif

/****************************************************************************
 * Name: cmd_mkfifo
 ****************************************************************************/

#if defined(CONFIG_PIPES) && CONFIG_DEV_FIFO_SIZE > 0 && \
    !defined(CONFIG_NSH_DISABLE_MKFIFO)
int cmd_mkfifo(FAR struct nsh_vtbl_s *vtbl, int argc, FAR char **argv)
{
  UNUSED(argc);

  FAR char *fullpath = nsh_getfullpath(vtbl, argv[1]);
  int ret = ERROR;

  if (fullpath != NULL)
    {
      ret = mkfifo(fullpath, 0777);
      if (ret < 0)
        {
          nsh_error(vtbl, g_fmtcmdfailed, argv[0], "mkfifo", NSH_ERRNO);
        }

      nsh_freefullpath(fullpath);
    }

  return ret;
}
#endif /* CONFIG_PIPES && CONFIG_DEV_FIFO_SIZE > 0 && !CONFIG_NSH_DISABLE_MKFIFO */

/****************************************************************************
 * Name: cmd_mkrd
 ****************************************************************************/

#ifndef CONFIG_NSH_DISABLE_MKRD
int cmd_mkrd(FAR struct nsh_vtbl_s *vtbl, int argc, FAR char **argv)
{
  FAR const char *fmt;
  struct boardioc_mkrd_s desc;
  uint32_t nsectors;
  bool badarg = false;
  int sectsize = 512;
  int minor = 0;
  int ret;

  /* Get the mkrd options */

  int option;

  while ((option = getopt(argc, argv, ":m:s:")) != ERROR)
    {
      switch (option)
        {
          case 'm':
            minor = atoi(optarg);
            if (minor < 0 || minor > 255)
              {
                nsh_error(vtbl, g_fmtargrange, argv[0]);
                badarg = true;
              }
            break;

          case 's':
            sectsize = atoi(optarg);
            if (minor < 0 || minor > 16384)
              {
                nsh_error(vtbl, g_fmtargrange, argv[0]);
                badarg = true;
              }
            break;

          case ':':
            nsh_error(vtbl, g_fmtargrequired, argv[0]);
            badarg = true;
            break;

          case '?':
          default:
            nsh_error(vtbl, g_fmtarginvalid, argv[0]);
            badarg = true;
            break;
        }
    }

  /* If a bad argument was encountered,
   * then return without processing the command
   */

  if (badarg)
    {
      return ERROR;
    }

  /* There should be exactly one parameter left on the command-line */

  if (optind == argc - 1)
    {
      nsectors = (uint32_t)atoi(argv[optind]);
    }
  else if (optind < argc)
    {
      fmt = g_fmttoomanyargs;
      goto errout_with_fmt;
    }
  else
    {
      fmt = g_fmtargrequired;
      goto errout_with_fmt;
    }

  /* Then create the ramdisk */

  desc.minor    = minor;         /* Minor device number of the RAM disk. */
  desc.nsectors = nsectors;      /* The number of sectors in the RAM disk. */
  desc.sectsize = sectsize;      /* The size of one sector in bytes. */
  desc.rdflags  = RDFLAG_WRENABLED | RDFLAG_FUNLINK;

  ret = boardctl(BOARDIOC_MKRD, (uintptr_t)&desc);
  if (ret < 0)
    {
      nsh_error(vtbl, g_fmtcmdfailed, argv[0], "boardctl(BOARDIOC_MKRD)",
                NSH_ERRNO_OF(-ret));
      return ERROR;
    }

  return ret;

errout_with_fmt:
  nsh_output(vtbl, fmt, argv[0]);
  return ERROR;
}
#endif

/****************************************************************************
 * Name: cmd_mksmartfs
 ****************************************************************************/

#if !defined(CONFIG_DISABLE_MOUNTPOINT) && defined(CONFIG_FS_SMARTFS) && \
    defined(CONFIG_FSUTILS_MKSMARTFS) && !defined(CONFIG_NSH_DISABLE_MKSMARTFS)
int cmd_mksmartfs(FAR struct nsh_vtbl_s *vtbl, int argc, FAR char **argv)
{
  FAR char *fullpath = NULL;
  int ret = OK;
  uint16_t  sectorsize = 0;
  int force = 0;
  int opt;
#ifdef CONFIG_SMARTFS_MULTI_ROOT_DIRS
  int nrootdirs = 1;
#endif

  /* Process any options */

  optind = 0;
  while ((opt = getopt(argc, argv, "fs:")) != -1)
    {
      switch (opt)
        {
          case 'f':
            force = 1;
            break;

          case 's':
            sectorsize = atoi(optarg);
            if (sectorsize < 256 || sectorsize > 16384)
              {
                nsh_error(vtbl, "Sector size must be 256-16384\n");
                return EINVAL;
              }

            if (sectorsize & (sectorsize - 1))
              {
                nsh_error(vtbl, "Sector size must be power of 2\n");
                return EINVAL;
              }

            break;

          default:
            break;
        }
    }

  if (optind < argc)
    {
      fullpath = nsh_getfullpath(vtbl, argv[optind]);
    }

  if (fullpath)
    {
      /* Test if number of root directories was supplied */

#ifdef CONFIG_SMARTFS_MULTI_ROOT_DIRS
      if (optind + 1 < argc)
        {
          nrootdirs = atoi(argv[optind + 1]);
        }

      if (nrootdirs > 8 || nrootdirs < 1)
        {
          nsh_error(vtbl, "Invalid number of root directories specified\n");
        }
      else
#endif
      if (force || issmartfs(fullpath) != OK)
        {
#ifdef CONFIG_SMARTFS_MULTI_ROOT_DIRS
          ret = mksmartfs(fullpath, sectorsize, nrootdirs);
#else
          ret = mksmartfs(fullpath, sectorsize);
#endif
          if (ret < 0)
            {
              nsh_error(vtbl, g_fmtcmdfailed, argv[0], "mksmartfs",
                        NSH_ERRNO);
            }
        }

      nsh_freefullpath(fullpath);
    }

  return ret;
}
#endif

/****************************************************************************
 * Name: cmd_mv
 ****************************************************************************/

#if defined(NSH_HAVE_DIROPTS) && !defined(CONFIG_NSH_DISABLE_MV)
int cmd_mv(FAR struct nsh_vtbl_s *vtbl, int argc, FAR char **argv)
{
  UNUSED(argc);

  FAR char *oldpath;
  FAR char *newpath;
  FAR char *target = NULL;
  struct stat st;
  int ret;

  /* Get the full path to the old and new file paths */

  oldpath = nsh_getfullpath(vtbl, argv[1]);
  if (oldpath == NULL)
    {
      nsh_error(vtbl, g_fmtcmdoutofmemory, argv[0]);
      return ERROR;
    }

  newpath = nsh_getfullpath(vtbl, argv[2]);
  if (newpath == NULL)
    {
      nsh_error(vtbl, g_fmtcmdoutofmemory, argv[0]);
      ret = ERROR;
      goto errout_with_oldpath;
    }

  if (stat(newpath, &st) == 0 && S_ISDIR(st.st_mode))
    {
      FAR char *name = strdup(oldpath);

      if (name == NULL)
        {
          nsh_error(vtbl, g_fmtcmdoutofmemory, argv[0]);
          ret = ERROR;
          goto errout_with_newpath;
        }

      /* Keep a terminal destination symlink for rename() to replace. */

      ret = asprintf(&target, "%s/%s", newpath, basename(name));
      free(name);
      if (ret < 0)
        {
          nsh_error(vtbl, g_fmtcmdoutofmemory, argv[0]);
          ret = ERROR;
          goto errout_with_newpath;
        }
    }

  ret = rename(oldpath, target != NULL ? target : newpath);
  if (ret < 0)
    {
      nsh_error(vtbl, g_fmtcmdfailed, argv[0], "rename", NSH_ERRNO);
    }

  /* Free the file paths */

  free(target);

errout_with_newpath:
  nsh_freefullpath(newpath);

errout_with_oldpath:
  nsh_freefullpath(oldpath);
  return ret;
}
#endif

/****************************************************************************
 * Name: cmd_readlink
 ****************************************************************************/

#if !defined(CONFIG_NSH_DISABLE_READLINK) && defined(CONFIG_FS_LINKS)
int cmd_readlink(FAR struct nsh_vtbl_s *vtbl, int argc, FAR char **argv)
{
  UNUSED(argc);

  FAR char *fullpath;
  ssize_t len;

  /* readlink <link> */

  /* Get the fullpath to the directory */

  fullpath = nsh_getfullpath(vtbl, argv[1]);
  if (fullpath == NULL)
    {
      nsh_error(vtbl, g_fmtcmdoutofmemory, argv[0]);
      return ERROR;
    }

  len = readlink(fullpath, vtbl->iobuffer, IOBUFFERSIZE - 1);
  nsh_freefullpath(fullpath);

  if (len < 0)
    {
      nsh_error(vtbl, g_fmtcmdfailed, "ls", "readlink", NSH_ERRNO);
      return ERROR;
    }

  /* readlink() does not null-terminate the string, add it here */

  vtbl->iobuffer[len] = '\0';

  nsh_output(vtbl, "%s\n", vtbl->iobuffer);
  return OK;
}
#endif

/****************************************************************************
 * Name: cmd_rm
 ****************************************************************************/

#if defined(NSH_HAVE_DIROPTS) && !defined(CONFIG_NSH_DISABLE_RM)
struct rm_context_s
{
  FAR struct nsh_vtbl_s *vtbl;
  FAR const char *cmd;
  FAR char *path;              /* Path being removed */
  struct stat stat;
  bool force;
};

/* Report that ctx->path could not be removed; -f ignores entries that do
 * not exist.
 */

static int rm_error(FAR struct rm_context_s *ctx)
{
  /* nsh_error() refers to vtbl by name without variadic macros */

  FAR struct nsh_vtbl_s *vtbl = ctx->vtbl;

  if (ctx->force && errno == ENOENT)
    {
      return OK;
    }

  nsh_error(vtbl, g_fmtcmdfailed, ctx->cmd, ctx->path, NSH_ERRNO);
  return ERROR;
}

/* Remove ctx->path.  Each failure is reported with its path and the walk
 * goes on with the other entries.  A directory that still holds an entry
 * is left in place without a second report.
 */

static int unlink_recursive(FAR struct rm_context_s *ctx)
{
  FAR char *path = ctx->path;
  struct dirent *d;
  bool failed = false;
  size_t base;
  size_t len;
  int ret;
  DIR *dp;

  if (lstat(path, &ctx->stat) < 0)
    {
      return rm_error(ctx);
    }

  if (!S_ISDIR(ctx->stat.st_mode))
    {
      return unlink(path) < 0 ? rm_error(ctx) : OK;
    }

  dp = opendir(path);
  if (dp == NULL)
    {
      return rm_error(ctx);
    }

  /* Drop a trailing slash, but keep "/" itself.  The entries are appended
   * at base, after the slash of "/".
   */

  len = strlen(path);
  if (len > 1 && path[len - 1] == '/')
    {
      path[--len] = '\0';
    }

  base = path[len - 1] == '/' ? len - 1 : len;

  while ((d = readdir(dp)) != NULL)
    {
      if (strcmp(d->d_name, ".") == 0 || strcmp(d->d_name, "..") == 0)
        {
          continue;
        }

      ret = snprintf(&path[base], PATH_MAX - base, "/%s", d->d_name);
      if ((size_t)ret >= PATH_MAX - base)
        {
          errno = ENAMETOOLONG;
          rm_error(ctx);
          failed = true;
        }
      else if (unlink_recursive(ctx) < 0)
        {
          failed = true;
        }
    }

  path[len] = '\0';
  ret = closedir(dp);
  if (failed)
    {
      return ERROR;
    }

  if (ret < 0)
    {
      return rm_error(ctx);
    }

  return rmdir(path) < 0 ? rm_error(ctx) : OK;
}

int cmd_rm(FAR struct nsh_vtbl_s *vtbl, int argc, FAR char **argv)
{
  bool recursive = false;
  bool force = false;
  FAR char *fullpath;
  int ret = ERROR;
  int c;

  while ((c = getopt(argc, argv, "rf")) != ERROR)
    {
      switch (c)
        {
          case 'r':
            recursive = true;
            break;
          case 'f':
            force = true;
            break;
          case '?':
            nsh_output(vtbl, "Unknown option 0x%x\n", optopt);
            return ret;
          default:
            nsh_error(vtbl, g_fmtargrequired, argv[0]);
            return ret;
        }
    }

  if (optind >= argc)
    {
      if (force)
        {
          ret = OK;
        }
      else
        {
          nsh_error(vtbl, g_fmtargrequired, argv[0]);
        }

      return ret;
    }

  fullpath = nsh_getfullpath(vtbl, argv[optind]);
  if (fullpath != NULL)
    {
      if (recursive)
        {
          struct rm_context_s ctx;

          ctx.path = lib_get_pathbuffer();
          if (ctx.path == NULL)
            {
              nsh_error(vtbl, g_fmtcmdoutofmemory, argv[0]);
              nsh_freefullpath(fullpath);
              return ERROR;
            }

          ctx.vtbl  = vtbl;
          ctx.cmd   = argv[0];
          ctx.force = force;
          strlcpy(ctx.path, fullpath, PATH_MAX);
          ret = unlink_recursive(&ctx);
          lib_put_pathbuffer(ctx.path);
        }
      else
        {
          ret = unlink(fullpath);
          if (ret < 0 && force && errno == ENOENT)
            {
              ret = 0;
            }

          if (ret < 0)
            {
              nsh_error(vtbl, g_fmtcmdfailed, argv[0], fullpath,
                        NSH_ERRNO);
            }
        }

      nsh_freefullpath(fullpath);
    }

  return ret;
}
#endif

/****************************************************************************
 * Name: cmd_rmdir
 ****************************************************************************/

#if defined(NSH_HAVE_DIROPTS) && !defined(CONFIG_NSH_DISABLE_RMDIR)
int cmd_rmdir(FAR struct nsh_vtbl_s *vtbl, int argc, FAR char **argv)
{
  UNUSED(argc);

  FAR char *fullpath = nsh_getfullpath(vtbl, argv[1]);
  int ret = ERROR;

  if (fullpath != NULL)
    {
      ret = rmdir(fullpath);
      if (ret < 0)
        {
          nsh_error(vtbl, g_fmtcmdfailed, argv[0], "rmdir", NSH_ERRNO);
        }

      nsh_freefullpath(fullpath);
    }

  return ret;
}
#endif

/****************************************************************************
 * Name: cmd_source
 ****************************************************************************/

#if !defined(CONFIG_NSH_DISABLESCRIPT) && !defined(CONFIG_NSH_DISABLE_SOURCE)
int cmd_source(FAR struct nsh_vtbl_s *vtbl, int argc, FAR char **argv)
{
  return nsh_script(vtbl, argc, argv, true);
}
#endif

/****************************************************************************
 * Name: cmd_cmp
 ****************************************************************************/

#ifndef CONFIG_NSH_DISABLE_CMP
int cmd_cmp(FAR struct nsh_vtbl_s *vtbl, int argc, FAR char **argv)
{
  UNUSED(argc);

  FAR char *path1 = NULL;
  FAR char *path2 = NULL;
  int fd1 = -1;
  int fd2 = -1;
  int ret = ERROR;

  /* Get the full path to the two files */

  path1 = nsh_getfullpath(vtbl, argv[1]);
  if (path1 == NULL)
    {
      nsh_error(vtbl, g_fmtargrequired, argv[0]);
      goto errout;
    }

  path2 = nsh_getfullpath(vtbl, argv[2]);
  if (path2 == NULL)
    {
      nsh_error(vtbl, g_fmtargrequired, argv[0]);
      goto errout_with_path1;
    }

  /* Open the files for reading */

  fd1 = open(path1, O_RDONLY);
  if (fd1 < 0)
    {
      nsh_error(vtbl, g_fmtcmdfailed, argv[0], "open", NSH_ERRNO);
      goto errout_with_path2;
    }

  fd2 = open(path2, O_RDONLY);
  if (fd2 < 0)
    {
      nsh_error(vtbl, g_fmtcmdfailed, argv[0], "open", NSH_ERRNO);
      goto errout_with_fd1;
    }

  /* The loop until we hit the end of file or find a difference in the two
   * files.
   */

  for (; ; )
    {
      char buf1[128];
      char buf2[128];

      /* Read the file data */

      ssize_t nbytesread1 = read(fd1, buf1, sizeof(buf1));
      ssize_t nbytesread2 = read(fd2, buf2, sizeof(buf2));

      if (nbytesread1 < 0)
        {
          nsh_error(vtbl, g_fmtcmdfailed, argv[0], "read", NSH_ERRNO);
          goto errout_with_fd2;
        }

      if (nbytesread2 < 0)
        {
          nsh_error(vtbl, g_fmtcmdfailed, argv[0], "read", NSH_ERRNO);
          goto errout_with_fd2;
        }

      /* Compare the file data */

      if (nbytesread1 != nbytesread2 ||
          memcmp(buf1, buf2, nbytesread1) != 0)
        {
          nsh_error(vtbl, "files differ: byte %zd\n",
                    nbytesread1 > nbytesread2 ? nbytesread2 : nbytesread1);
          goto errout_with_fd2;
        }

      /* A partial read indicates the end of file (usually) */

      if (nbytesread1 < (ssize_t)sizeof(buf1))
        {
          break;
        }
    }

  /* The files are the same, i.e., the end of file was encountered
   * without finding any differences.
   */

  ret = OK;

errout_with_fd2:
  close(fd2);
errout_with_fd1:
  close(fd1);
errout_with_path2:
  nsh_freefullpath(path2);
errout_with_path1:
  nsh_freefullpath(path1);
errout:
  return ret;
}
#endif

/****************************************************************************
 * Name: cmd_truncate
 ****************************************************************************/

#if !defined(CONFIG_DISABLE_MOUNTPOINT) && !defined(CONFIG_NSH_DISABLE_TRUNCATE)
int cmd_truncate(FAR struct nsh_vtbl_s *vtbl, int argc, FAR char **argv)
{
  UNUSED(argc);

  FAR char *fullpath;
  FAR char *endptr;
  struct stat buf;
  unsigned long length;
  int ret;

  /* truncate -s <length> <file-path> */

  if (strcmp(argv[1], "-s") != 0)
    {
      nsh_error(vtbl, g_fmtarginvalid, argv[0]);
      return ERROR;
    }

  length = strtoul(argv[2], &endptr, 0);
  if (*endptr != '\0')
    {
      nsh_error(vtbl, g_fmtarginvalid, argv[0]);
      return ERROR;
    }

  /* Get the full path to the file */

  fullpath = nsh_getfullpath(vtbl, argv[3]);
  if (fullpath == NULL)
    {
      nsh_error(vtbl, g_fmtcmdoutofmemory, argv[0]);
      return ERROR;
    }

  /* stat the file */

  ret = stat(fullpath, &buf);
  if (ret < 0)
    {
      int errval = errno;

      /* If stat() failed because the file does not exist, then try to
       * create it.
       */

      if (errval == ENOENT)
        {
          int fd = creat(fullpath, 0666);

          if (fd < 0)
            {
              nsh_error(vtbl, g_fmtcmdfailed, argv[0], "stat", NSH_ERRNO);
              ret = ERROR;
            }
          else
            {
              /* We successfully performed the create and now have a zero-
               * length file.  Perform the truncation to extend the
               * allocation (unless we really wanted a zero-length file).
               */

              ret = OK;
              if (length > 0)
                {
                  /* Extend the file to length */

                  ret = ftruncate(fd, length);
                  if (ret < 0)
                    {
                      nsh_error(vtbl, g_fmtcmdfailed, argv[0], "ftruncate",
                                 NSH_ERRNO);
                    }
                }

              close(fd);
            }
        }
      else
        {
          nsh_error(vtbl, g_fmtcmdfailed, argv[0], "stat",
                     NSH_ERRNO_OF(errval));
          ret = ERROR;
        }
    }
  else if (!S_ISREG(buf.st_mode))
    {
      nsh_error(vtbl, g_fmtarginvalid, argv[0]);
      ret = ERROR;
    }
  else
    {
      /* Everything looks good... perform the truncation */

      ret = truncate(fullpath, length);
      if (ret < 0)
        {
          nsh_error(vtbl, g_fmtcmdfailed, argv[0], "truncate", NSH_ERRNO);
        }
    }

  nsh_freefullpath(fullpath);
  return ret;
}
#endif

/****************************************************************************
 * Name: cmd_fdinfo
 ****************************************************************************/

#if defined(CONFIG_FS_PROCFS) && !defined(CONFIG_NSH_DISABLE_FDINFO)
int cmd_fdinfo(FAR struct nsh_vtbl_s *vtbl, int argc, FAR char **argv)
{
  UNUSED(argc);

  if (argv[1] != NULL)
    {
      FAR char *fdpath = NULL;
      int ret;

      /* The directories of the processes are displayed numerically */

      if (!isdigit(argv[1][0]))
        {
          nsh_error(vtbl, g_fmtcmdfailed, "fdinfo",
                   "not process id", NSH_ERRNO);
          return ERROR;
        }

      ret = asprintf(&fdpath, "%s/%s/group/fd",
                     CONFIG_NSH_PROC_MOUNTPOINT, argv[1]);
      if (ret < 0)
        {
          return ret;
        }

      ret = nsh_catfile(vtbl, argv[0], fdpath);
      free(fdpath);
      return ret;
    }

  return nsh_foreach_direntry(vtbl, "fdinfo", CONFIG_NSH_PROC_MOUNTPOINT,
                              fdinfo_callback, NULL);
}
#endif
