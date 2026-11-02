/****************************************************************************
 * apps/nshlib/nsh_mntcmds.c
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

#include <sys/types.h>
#include <sys/mount.h>
#include <sys/param.h>
#include <sys/statfs.h>

#include <inttypes.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <nuttx/debug.h>
#include <netdb.h>

#include <netinet/in.h>
#include <arpa/inet.h>

#include <nuttx/fs/nfs.h>

#include "nsh.h"
#include "nsh_console.h"

#if !defined(CONFIG_DISABLE_MOUNTPOINT) && !defined(CONFIG_NSH_DISABLE_MOUNT)
/****************************************************************************
 * Private Types
 ****************************************************************************/

struct mount_flag_s
{
  FAR const char *name;  /* Option name in the -o list */
  unsigned long set;     /* Mount flags that the option sets */
  unsigned long clear;   /* Mount flags that the option clears */
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

static const struct mount_flag_s g_mount_flags[] =
{
  { "ro",      MS_RDONLY,      0              },
  { "rw",      0,              MS_RDONLY      },
  { "noexec",  MS_NOEXEC,      0              },
  { "exec",    0,              MS_NOEXEC      },
  { "nosuid",  MS_NOSUID,      0              },
  { "suid",    0,              MS_NOSUID      },
  { "nodev",   MS_NODEV,       0              },
  { "dev",     0,              MS_NODEV       },
  { "sync",    MS_SYNCHRONOUS, 0              },
  { "async",   0,              MS_SYNCHRONOUS },
  { "noatime", MS_NOATIME,     0              },
  { "atime",   0,              MS_NOATIME     },
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: mount_parse_options
 *
 * Description:
 *   Remove the generic options (ro, noexec, ...) from the comma-separated
 *   list in options, and return them as mount flags.  The other options
 *   stay in options for the file system.  options is empty if no option
 *   is left.
 *
 ****************************************************************************/

static unsigned long mount_parse_options(FAR char *options)
{
  FAR char *src = options;
  FAR char *dst = options;
  unsigned long flags = 0;
  FAR char *end;
  size_t len;
  int i;

  while (*src != '\0')
    {
      end = strchrnul(src, ',');
      len = end - src;

      for (i = 0; i < nitems(g_mount_flags); i++)
        {
          if (strncmp(g_mount_flags[i].name, src, len) == 0 &&
              g_mount_flags[i].name[len] == '\0')
            {
              break;
            }
        }

      if (i < nitems(g_mount_flags))
        {
          flags |= g_mount_flags[i].set;
          flags &= ~g_mount_flags[i].clear;
        }
      else if (len > 0)
        {
          /* Keep an option of the file system */

          if (dst != options)
            {
              *dst++ = ',';
            }

          memmove(dst, src, len);
          dst += len;
        }

      src += len;
      if (*src == ',')
        {
          src++;
        }
    }

  *dst = '\0';
  return flags;
}
#endif

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: df_print_human
 ****************************************************************************/

#if !defined(CONFIG_DISABLE_MOUNTPOINT) && !defined(CONFIG_NSH_DISABLE_DF)
static void df_print_human(FAR struct nsh_vtbl_s *vtbl, uint64_t bytes)
{
  static const char labels[] =
  {
    'B', 'K', 'M', 'G', 'T'
  };

  size_t which = 0;

  /* Same scaling as usage_entry() in fs_procfs_mount.c, so that df -h
   * prints the same unit with and without a path.
   */

  while ((bytes >= 9999 || ((bytes & 0x3ff) == 0 && bytes != 0)) &&
         which < sizeof(labels) - 1)
    {
      which++;
      bytes >>= 10;
    }

  nsh_output(vtbl, " %8" PRIu64 "%c", bytes, labels[which]);
}

/****************************************************************************
 * Name: df_statfs_path
 *
 * Description:
 *   'path' may name the mountpoint itself or any file below it: statfs()
 *   resolves it to the enclosing mountpoint.
 *
 ****************************************************************************/

static int df_statfs_path(FAR struct nsh_vtbl_s *vtbl, FAR const char *cmd,
                          FAR const char *path, bool humanreadable)
{
  FAR char *fullpath;
  struct statfs buf;
  uint64_t used;
  int ret;

  fullpath = nsh_getfullpath(vtbl, path);
  if (fullpath == NULL)
    {
      nsh_error(vtbl, g_fmtcmdoutofmemory, cmd);
      return ERROR;
    }

  ret = statfs(fullpath, &buf);
  if (ret < 0)
    {
      nsh_error(vtbl, g_fmtcmdfailed, cmd, "statfs", NSH_ERRNO);
      nsh_freefullpath(fullpath);
      return ERROR;
    }

  used = buf.f_bavail <= buf.f_blocks ?
         buf.f_blocks - buf.f_bavail : 0;

  if (humanreadable)
    {
      uint64_t total = (uint64_t)buf.f_bsize * buf.f_blocks;

      /* The file system type is not available to applications, so the
       * Filesystem column is left as a placeholder.
       */

      nsh_output(vtbl, "  %-10s", "-");
      df_print_human(vtbl, total);
      df_print_human(vtbl, used * buf.f_bsize);

      /* The Available column carries an extra leading space in the shared
       * header, so match it here.
       */

      nsh_output(vtbl, " ");
      df_print_human(vtbl, (uint64_t)buf.f_bsize * buf.f_bavail);
      nsh_output(vtbl, " %s\n", fullpath);
    }
  else
    {
      /* f_blocks and f_bavail are fsblkcnt_t, whose width is independent
       * of off_t, so widen explicitly instead of using PRIuOFF.
       */

      nsh_output(vtbl, "%6zu %10" PRIu64 " %10" PRIu64 "  %10" PRIu64
                 " %s\n",
                 (size_t)buf.f_bsize, (uint64_t)buf.f_blocks, used,
                 (uint64_t)buf.f_bavail, fullpath);
    }

  nsh_freefullpath(fullpath);
  return OK;
}
#endif

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: cmd_df
 ****************************************************************************/

#if !defined(CONFIG_DISABLE_MOUNTPOINT) && !defined(CONFIG_NSH_DISABLE_DF)
int cmd_df(FAR struct nsh_vtbl_s *vtbl, int argc, FAR char **argv)
{
  bool humanreadable = false;
  bool badarg = false;
  int option;
  int ret = OK;
  int i;

  while ((option = getopt(argc, argv, "h")) != ERROR)
    {
      switch (option)
        {
          case 'h':
            humanreadable = true;
            break;

          case '?':
          default:
            nsh_error(vtbl, g_fmtarginvalid, argv[0]);
            badarg = true;
            break;
        }
    }

  if (badarg)
    {
      return ERROR;
    }

  /* procfs lists every mountpoint; a single one needs statfs() */

  if (optind < argc)
    {
      if (humanreadable)
        {
          nsh_output(vtbl,
            "  Filesystem      Size      Used  Available Mounted on\n");
        }
      else
        {
          nsh_output(vtbl, "  Block    Number\n");
          nsh_output(vtbl,
            "  Size     Blocks       Used   Available Mounted on\n");
        }

      for (i = optind; i < argc; i++)
        {
          if (df_statfs_path(vtbl, argv[0], argv[i], humanreadable) != OK)
            {
              ret = ERROR;
            }
        }

      return ret;
    }

#if defined(HAVE_DF_HUMANREADBLE) && defined(HAVE_DF_BLOCKOUTPUT)
  if (humanreadable)
    {
      return nsh_catfile(vtbl, argv[0],
                         CONFIG_NSH_PROC_MOUNTPOINT "/fs/usage");
    }

  return nsh_catfile(vtbl, argv[0],
                     CONFIG_NSH_PROC_MOUNTPOINT "/fs/blocks");
#elif defined(HAVE_DF_HUMANREADBLE)
  return nsh_catfile(vtbl, argv[0],
                     CONFIG_NSH_PROC_MOUNTPOINT "/fs/usage");
#else
  return nsh_catfile(vtbl, argv[0],
                     CONFIG_NSH_PROC_MOUNTPOINT "/fs/blocks");
#endif
}
#endif

/****************************************************************************
 * Name: cmd_mount
 ****************************************************************************/

#if !defined(CONFIG_DISABLE_MOUNTPOINT) && !defined(CONFIG_NSH_DISABLE_MOUNT)
int cmd_mount(FAR struct nsh_vtbl_s *vtbl, int argc, FAR char **argv)
{
  FAR const char *source;
  FAR char *fullsource;
  FAR const char *target;
  FAR char *fulltarget;
  FAR const char *filesystem = NULL;
  FAR char *options = NULL;
  unsigned long flags = 0;
  bool badarg = false;
  int option;
  int ret;

  /* The mount command behaves differently if no parameters are provided. */

#ifdef HAVE_MOUNT_LIST
  if (argc < 2)
    {
      return nsh_catfile(vtbl, argv[0],
                         CONFIG_NSH_PROC_MOUNTPOINT "/fs/mount");
    }
#endif

  /* Get the mount options.  NOTE: getopt() is not thread safe nor re-
   * entrant.  To keep its state proper for the next usage, it is necessary
   * to parse to the end of the line even if an error occurs.  If an error
   * occurs, this logic just sets 'badarg' and continues.
   */

  while ((option = getopt(argc, argv, ":o:t:")) != ERROR)
    {
      switch (option)
        {
          case 't':
            filesystem = optarg;
            break;

          case 'o':
            options = optarg;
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

  /* If a bad argument was encountered, then return without processing the
   * command.
   */

  if (badarg)
    {
      return ERROR;
    }

  /* There may be one or two required arguments after the options: the source
   * and target paths.  Some file systems do not require the source parameter
   * so if there is only one parameter left, it must be the target.
   */

  if (optind >= argc)
    {
      nsh_error(vtbl, g_fmtargrequired, argv[0]);
      return ERROR;
    }

  source = NULL;
  target = argv[optind];
  optind++;

  if (optind < argc)
    {
      source = target;
      target = argv[optind];
      optind++;

      if (optind < argc)
        {
          nsh_error(vtbl, g_fmttoomanyargs, argv[0]);
          return ERROR;
        }
    }

  /* While the above parsing for the -t argument looks nice, the -t argument
   * not really optional.
   */

  if (!filesystem)
    {
      nsh_error(vtbl, g_fmtargrequired, argv[0]);
      return ERROR;
    }

  /* The source and target paths might be relative to the current
   * working directory.
   */

  fullsource = NULL;
  fulltarget = NULL;

  if (source)
    {
      fullsource = nsh_getfullpath(vtbl, source);
      if (!fullsource)
        {
          return ERROR;
        }
    }

  fulltarget = nsh_getfullpath(vtbl, target);
  if (!fulltarget)
    {
      ret = ERROR;
      goto errout;
    }

  /* Take the generic options (ro, noexec, ...) out of the -o list.  The
   * rest goes to the file system.
   */

  if (options)
    {
      flags = mount_parse_options(options);
    }

  /* Perform the mount */

  ret = mount(fullsource, fulltarget, filesystem, flags,
              options && *options != '\0' ? options : NULL);
  if (ret < 0)
    {
      nsh_error(vtbl, g_fmtcmdfailed, argv[0], "mount", NSH_ERRNO);
    }

errout:
  if (fullsource)
    {
      nsh_freefullpath(fullsource);
    }

  if (fulltarget)
    {
      nsh_freefullpath(fulltarget);
    }

  return ret;
}
#endif

/****************************************************************************
 * Name: cmd_nfsmount
 ****************************************************************************/

#if !defined(CONFIG_DISABLE_MOUNTPOINT) && defined(CONFIG_NET) && \
    defined(CONFIG_NFS) && !defined(CONFIG_NSH_DISABLE_NFSMOUNT)
int cmd_nfsmount(FAR struct nsh_vtbl_s *vtbl, int argc, FAR char **argv)
{
  struct nfs_args data;
  FAR char *address;
  FAR char *lpath;
  FAR char *rpath;
  int ret;

  /* The fist argument on the command line should be the NFS server IP
   * address in standard IPv4 (or IPv6) dot format.
   */

  address = argv[1];
  if (!address)
    {
      return ERROR;
    }

  /* Get the remote mount point path */

  rpath = argv[3];

  /* Place all of the NFS arguments into the nfs_args structure */

  memset(&data, 0, sizeof(data));

  /* Convert the IP address string into its binary form */

#ifdef CONFIG_LIBC_NETDB
  if (data.addrlen == 0)
    {
      FAR struct addrinfo *res;
      char serv[16];

      itoa(NFS_PMAPPORT, serv, 10);
      ret = getaddrinfo(address, serv, NULL, &res);
      if (ret == OK)
        {
          data.addrlen = res->ai_addrlen;
          memcpy(&data.addr, res->ai_addr, res->ai_addrlen);
          freeaddrinfo(res);
        }
    }
#endif

#ifdef CONFIG_NET_IPv6
  if (data.addrlen == 0)
    {
      FAR struct sockaddr_in6 *sin;

      sin = (FAR struct sockaddr_in6 *)&data.addr;
      ret = inet_pton(AF_INET6, address, &sin->sin6_addr);
      if (ret == 1)
        {
          sin->sin6_family = AF_INET6;
          sin->sin6_port   = htons(NFS_PMAPPORT);
          data.addrlen     = sizeof(struct sockaddr_in6);
        }
    }
#endif

#ifdef CONFIG_NET_IPv4
  if (data.addrlen == 0)
    {
      FAR struct sockaddr_in *sin;

      sin = (FAR struct sockaddr_in *)&data.addr;
      ret = inet_pton(AF_INET, address, &sin->sin_addr);
      if (ret == 1)
        {
          sin->sin_family = AF_INET;
          sin->sin_port   = htons(NFS_PMAPPORT);
          data.addrlen    = sizeof(struct sockaddr_in);
        }
    }
#endif

  if (data.addrlen == 0)
    {
      return ERROR;
    }

  if (argc > 4 && strcmp(argv[4], "udp") == 0)
    {
      data.sotype         = SOCK_DGRAM;
    }
  else
    {
      data.sotype         = SOCK_STREAM;
    }

  data.path               = rpath;
  data.flags              = 0;       /* 0=Use all defaults */

  /* The local mount point path (lpath) might be relative to the current
   * working directory.
   */

  lpath = nsh_getfullpath(vtbl, argv[2]);
  if (!lpath)
    {
      return ERROR;
    }

  /* Perform the mount */

  ret = mount(NULL, lpath, "nfs", 0, (FAR void *)&data);
  if (ret < 0)
    {
      nsh_error(vtbl, g_fmtcmdfailed, argv[0], "mount", NSH_ERRNO);
    }

  /* We no longer need the allocated mount point path */

  nsh_freefullpath(lpath);
  return ret;
}
#endif

/****************************************************************************
 * Name: cmd_umount
 ****************************************************************************/

#if !defined(CONFIG_DISABLE_MOUNTPOINT) && !defined(CONFIG_NSH_DISABLE_UMOUNT)
int cmd_umount(FAR struct nsh_vtbl_s *vtbl, int argc, FAR char **argv)
{
  unsigned int flags = 0;
  FAR char *fullpath;
  int ret = ERROR;
  int option;

  while ((option = getopt(argc, argv, "f")) != ERROR)
    {
      switch (option)
        {
          case 'f':
            flags |= MNT_FORCE;
            break;

          default:
            nsh_error(vtbl, g_fmtarginvalid, argv[0]);
            return ERROR;
        }
    }

  if (optind >= argc)
    {
      nsh_error(vtbl, g_fmtargrequired, argv[0]);
      return ret;
    }

  fullpath = nsh_getfullpath(vtbl, argv[optind]);
  if (fullpath)
    {
      /* Perform the umount */

      ret = umount2(fullpath, flags);
      if (ret < 0)
        {
          nsh_error(vtbl, g_fmtcmdfailed, argv[0], "umount", NSH_ERRNO);
        }

      nsh_freefullpath(fullpath);
    }

  return ret;
}
#endif
