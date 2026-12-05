/****************************************************************************
 * apps/testing/fs/ioctlcmd/ioctlcmd_main.c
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

/* The encoding of the ioctl commands: _IOC(dir, type, nr, size) with the
 * direction in bits 31-30, the argument size in bits 29-16, the type in
 * bits 15-8 and the number in bits 7-0, as in Linux.
 *
 * _IOC_DIR(), _IOC_SIZE(), _IOC_TYPE() and _IOC_NR() must give back the
 * values of each command, _IO(), _IOR(), _IOW() and _IOWR() must give the
 * direction and the size of the argument type, and the commands must be
 * constants that a switch can use.  The commands of the system must have
 * the direction and the size of their argument.  A driver must refuse a
 * command that has the type and the number of one of its commands but
 * another direction or size.
 *
 * With an int of 16 bits, a command holds only the type and the number,
 * and _IOC_DIR() and _IOC_SIZE() give _IOC_NONE and 0.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <sys/ioctl.h>
#include <sys/param.h>

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#if INT_MAX > 32767
#  define IOCTLCMD_ENCODED 1
#endif

#define CMD_NONE      _IO('d', 0x1f)
#define CMD_READ      _IOR('d', 0x1f, struct small_s)
#define CMD_WRITE     _IOW('d', 0x1f, struct small_s)
#define CMD_RW        _IOWR('d', 0x1f, struct small_s)
#define CMD_RWLARGE   _IOWR('d', 0x1f, struct large_s)
#define CMD_RWMAX     _IOWR('d', 0x1f, struct max_s)
#define CMD_READ0     _IOC(_IOC_READ, 'd', 0x1f, 0)
#define CMD_NR2       _IOR('d', 0x20, struct small_s)
#define CMD_TYPE2     _IOR('e', 0x1f, struct small_s)

/* FIONREAD with another direction or size */

#define CMD_FIONREAD_NONE  _IO(_FIOCBASE, _IOC_NR(FIONREAD))
#define CMD_FIONREAD_W     _IOW(_FIOCBASE, _IOC_NR(FIONREAD), int)
#define CMD_FIONREAD_SHORT _IOR(_FIOCBASE, _IOC_NR(FIONREAD), short)

#define CHECK(c, ...) \
  do \
    { \
      if (c) \
        { \
          pass++; \
        } \
      else \
        { \
          fail++; \
          printf("ioctlcmd: FAIL line %d: ", __LINE__); \
          printf(__VA_ARGS__); \
          printf("\n"); \
        } \
    } \
  while (0)

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct small_s
{
  int a;
};

struct large_s
{
  char data[4096];
};

/* The largest argument that the 14-bit size holds */

struct max_s
{
  char data[16383];
};

struct cmd_s
{
  FAR const char *name;
  int cmd;
  unsigned int dir;
  unsigned int size;
  unsigned int type;
  unsigned int nr;
  uint32_t value;
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

/* The test commands.  The values are fixed: they show the layout. */

static const struct cmd_s g_cmds[] =
{
  {
    "none", CMD_NONE, _IOC_NONE, 0, 'd', 0x1f, 0x0000641f
  },
  {
    "read", CMD_READ, _IOC_READ, 4, 'd', 0x1f, 0x8004641f
  },
  {
    "write", CMD_WRITE, _IOC_WRITE, 4, 'd', 0x1f, 0x4004641f
  },
  {
    "rw", CMD_RW, _IOC_READ | _IOC_WRITE, 4, 'd', 0x1f, 0xc004641f
  },
  {
    "rwlarge", CMD_RWLARGE, _IOC_READ | _IOC_WRITE, 4096, 'd', 0x1f,
    0xd000641f
  },
  {
    "rwmax", CMD_RWMAX, _IOC_READ | _IOC_WRITE, 16383, 'd', 0x1f,
    0xffff641f
  },
  {
    "read0", CMD_READ0, _IOC_READ, 0, 'd', 0x1f, 0x8000641f
  },
  {
    "nr2", CMD_NR2, _IOC_READ, 4, 'd', 0x20, 0x80046420
  },
  {
    "type2", CMD_TYPE2, _IOC_READ, 4, 'e', 0x1f, 0x8004651f
  },
  {
    "fionread0", CMD_FIONREAD_NONE, _IOC_NONE, 0, _FIOCBASE, 0x06, 0x0306
  },
  {
    "fionreadw", CMD_FIONREAD_W, _IOC_WRITE, 4, _FIOCBASE, 0x06,
    0x40040306
  },
  {
    "fionreads", CMD_FIONREAD_SHORT, _IOC_READ, 2, _FIOCBASE, 0x06,
    0x80020306
  },
};

/* Commands of the system with the direction and the size of their
 * argument.  The value is 0 where it depends on the configuration.
 */

static const struct cmd_s g_sys[] =
{
  {
    "FIONREAD", FIONREAD, _IOC_READ, sizeof(int), _FIOCBASE, 0x06,
    0x80040306
  },
  {
    "FIONWRITE", FIONWRITE, _IOC_READ, sizeof(int), _FIOCBASE, 0x07,
    0x80040307
  },
  {
    "FIONSPACE", FIONSPACE, _IOC_READ, sizeof(int), _FIOCBASE, 0x08,
    0x80040308
  },
  {
    "FIONUSERFS", FIONUSERFS, _IOC_WRITE, 0, _FIOCBASE, 0x09, 0x40000309
  },
  {
    "FIONBIO", FIONBIO, _IOC_WRITE, sizeof(int), _FIOCBASE, 0x0a,
    0x4004030a
  },
  {
    "FIOCLEX", FIOCLEX, _IOC_NONE, 0, _FIOCBASE, 0x0b, 0x030b
  },
  {
    "FIONCLEX", FIONCLEX, _IOC_NONE, 0, _FIOCBASE, 0x0c, 0x030c
  },
  {
    "FIOGCLEX", FIOGCLEX, _IOC_READ, sizeof(int), _FIOCBASE, 0x18,
    0x80040318
  },
  {
    "FIOC_FILEPATH", FIOC_FILEPATH, _IOC_READ, PATH_MAX, _FIOCBASE, 0x03,
    0
  },
  {
    "BIOC_FLUSH", BIOC_FLUSH, _IOC_NONE, 0, _BIOCBASE, 0x0d, 0x050d
  },
  {
    "TCGETS", TCGETS, _IOC_READ, sizeof(struct termios), _TIOCBASE, 0x01,
    0
  },
  {
    "TCSETS", TCSETS, _IOC_WRITE, sizeof(struct termios), _TIOCBASE, 0x02,
    0
  },
  {
    "TIOCGWINSZ", TIOCGWINSZ, _IOC_READ, sizeof(struct winsize),
    _TIOCBASE, 0x0b, 0x8008010b
  },
  {
    "TIOCSWINSZ", TIOCSWINSZ, _IOC_WRITE, sizeof(struct winsize),
    _TIOCBASE, 0x0c, 0x4008010c
  },
  {
    "TCFLSH", TCFLSH, _IOC_NONE, 0, _TIOCBASE, 0x14, 0x0114
  },
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

#ifdef IOCTLCMD_ENCODED
/* All the commands are constants and differ, or the compiler stops at a
 * duplicate case label.
 */

static FAR const char *cmd_name(int cmd)
{
  switch (cmd)
    {
      case CMD_NONE:
        return "none";
      case CMD_READ:
        return "read";
      case CMD_WRITE:
        return "write";
      case CMD_RW:
        return "rw";
      case CMD_RWLARGE:
        return "rwlarge";
      case CMD_RWMAX:
        return "rwmax";
      case CMD_READ0:
        return "read0";
      case CMD_NR2:
        return "nr2";
      case CMD_TYPE2:
        return "type2";
      case CMD_FIONREAD_NONE:
        return "fionread0";
      case CMD_FIONREAD_W:
        return "fionreadw";
      case CMD_FIONREAD_SHORT:
        return "fionreads";
      case FIONREAD:
        return "FIONREAD";
      default:
        return "?";
    }
}
#endif

/* Check the fields of one command */

static void check_cmd(FAR const struct cmd_s *c, FAR int *passp,
                      FAR int *failp)
{
  int pass = 0;
  int fail = 0;

  printf("ioctlcmd: %-13s 0x%08x dir %u size %u\n", c->name,
         (unsigned int)c->cmd, (unsigned int)_IOC_DIR(c->cmd),
         (unsigned int)_IOC_SIZE(c->cmd));

  CHECK((unsigned int)_IOC_TYPE(c->cmd) == c->type, "type of %s",
        c->name);
  CHECK((unsigned int)_IOC_NR(c->cmd) == c->nr, "number of %s", c->name);

#ifdef IOCTLCMD_ENCODED
  CHECK((unsigned int)c->cmd ==
        (c->dir << 30 | c->size << 16 | c->type << 8 | c->nr),
        "layout of %s", c->name);
  CHECK(c->value == 0 || (uint32_t)(unsigned int)c->cmd == c->value,
        "%s is not 0x%08lx", c->name, (unsigned long)c->value);
  CHECK(_IOC_DIR(c->cmd) == c->dir, "direction of %s", c->name);
  CHECK(_IOC_SIZE(c->cmd) == c->size, "size of %s", c->name);
  CHECK(_IOC_IS_READ(c->cmd) == ((c->dir & _IOC_READ) != 0),
        "_IOC_IS_READ() of %s", c->name);
  CHECK(_IOC_IS_WRITE(c->cmd) == ((c->dir & _IOC_WRITE) != 0),
        "_IOC_IS_WRITE() of %s", c->name);
#else
  CHECK((unsigned int)c->cmd == (c->type << 8 | c->nr), "%s is 0x%04x",
        c->name, (unsigned int)c->cmd);
  CHECK(_IOC_DIR(c->cmd) == _IOC_NONE && _IOC_SIZE(c->cmd) == 0,
        "direction or size of %s", c->name);
#endif

  *passp += pass;
  *failp += fail;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  static const unsigned int types[] =
  {
    0x00, 0x5a, 0xff
  };

  static const unsigned int nrs[] =
  {
    0x00, 0xa5, 0xff
  };

  static const unsigned int sizes[] =
  {
    0, 1, 4, 0x2a5a, _IOC_SIZEMASK
  };

  int pass = 0;
  int fail = 0;
  unsigned int dir;
  size_t i;
  size_t j;
  size_t k;
#ifdef CONFIG_PIPES
  int fds[2];
  int v;
  int ret;
#endif

  /* _IOC() of each direction, type, number and size gives them back */

  for (dir = 0; dir <= _IOC_DIRMASK; dir++)
    {
      for (i = 0; i < nitems(types); i++)
        {
          for (j = 0; j < nitems(nrs); j++)
            {
              for (k = 0; k < nitems(sizes); k++)
                {
                  int cmd = _IOC(dir, types[i], nrs[j], sizes[k]);

                  CHECK(_IOC_TYPE(cmd) == types[i] && _IOC_NR(cmd) == nrs[j],
                        "type or number of _IOC(%u, 0x%x, 0x%x, %u)", dir,
                        types[i], nrs[j], sizes[k]);
#ifdef IOCTLCMD_ENCODED
                  CHECK(_IOC_DIR(cmd) == dir && _IOC_SIZE(cmd) == sizes[k],
                        "direction or size of _IOC(%u, 0x%x, 0x%x, %u)",
                        dir, types[i], nrs[j], sizes[k]);
#endif
                }
            }
        }
    }

  /* _IO(), _IOR(), _IOW() and _IOWR() are _IOC() with the direction and
   * the size of the type.  _IO() keeps the value of a 16-bit command.
   */

  CHECK(_IO(0x5a, 0xa5) == 0x5aa5, "_IO() is 0x%x", _IO(0x5a, 0xa5));
  CHECK(_IOR(0x5a, 0xa5, struct large_s) ==
        _IOC(_IOC_READ, 0x5a, 0xa5, sizeof(struct large_s)), "_IOR()");
  CHECK(_IOW(0x5a, 0xa5, struct large_s) ==
        _IOC(_IOC_WRITE, 0x5a, 0xa5, sizeof(struct large_s)), "_IOW()");
  CHECK(_IOWR(0x5a, 0xa5, struct large_s) ==
        _IOC(_IOC_READ | _IOC_WRITE, 0x5a, 0xa5, sizeof(struct large_s)),
        "_IOWR()");
  CHECK(_IOC_TYPECHECK(struct max_s) == 16383 &&
        _IOC_TYPECHECK(char[1]) == 1, "_IOC_TYPECHECK()");

  /* The test commands */

  for (i = 0; i < nitems(g_cmds); i++)
    {
      check_cmd(&g_cmds[i], &pass, &fail);

#ifdef IOCTLCMD_ENCODED
      CHECK(strcmp(cmd_name(g_cmds[i].cmd), g_cmds[i].name) == 0,
            "switch gave %s for %s", cmd_name(g_cmds[i].cmd),
            g_cmds[i].name);
#endif
    }

  /* The commands of the system and their type checks */

  for (i = 0; i < nitems(g_sys); i++)
    {
      check_cmd(&g_sys[i], &pass, &fail);
    }

  CHECK(_FIOCVALID(FIONREAD) && _FIOCVALID(FIOCLEX), "_FIOCVALID()");
  CHECK(!_FIOCVALID(TCGETS), "_FIOCVALID(TCGETS)");
  CHECK(_TIOCVALID(TCGETS) && _TIOCVALID(TCFLSH), "_TIOCVALID()");
  CHECK(!_TIOCVALID(FIONREAD), "_TIOCVALID(FIONREAD)");

#ifdef CONFIG_PIPES
  /* A pipe answers FIONREAD and refuses the command with the same type
   * and number but another direction or size.  FIONBIO, FIOCLEX,
   * FIONCLEX and FIOGCLEX go to the file system.
   */

  ret = pipe(fds);
  CHECK(ret == 0, "pipe() errno %d", errno);
  if (ret == 0)
    {
      CHECK(write(fds[1], "abc", 3) == 3, "write() to the pipe");
      v = -1;
      ret = ioctl(fds[0], FIONREAD, &v);
      CHECK(ret == 0 && v == 3, "FIONREAD gave %d, %d bytes", ret, v);

#ifdef IOCTLCMD_ENCODED
      v = -1;
      ret = ioctl(fds[0], CMD_FIONREAD_NONE, &v);
      CHECK(ret < 0 && errno == ENOTTY && v == -1,
            "the pipe took FIONREAD without direction: ret %d v %d", ret,
            v);
      ret = ioctl(fds[0], CMD_FIONREAD_W, &v);
      CHECK(ret < 0 && errno == ENOTTY && v == -1,
            "the pipe took FIONREAD with _IOC_WRITE: ret %d v %d", ret, v);
      ret = ioctl(fds[0], CMD_FIONREAD_SHORT, &v);
      CHECK(ret < 0 && errno == ENOTTY && v == -1,
            "the pipe took FIONREAD of a short: ret %d v %d", ret, v);
#endif

      v = 1;
      ret = ioctl(fds[0], FIONBIO, &v);
      CHECK(ret == 0 && (fcntl(fds[0], F_GETFL) & O_NONBLOCK) != 0,
            "FIONBIO 1: ret %d", ret);
      v = 0;
      ret = ioctl(fds[0], FIONBIO, &v);
      CHECK(ret == 0 && (fcntl(fds[0], F_GETFL) & O_NONBLOCK) == 0,
            "FIONBIO 0: ret %d", ret);

      ret = ioctl(fds[0], FIOCLEX, 0);
      v = -1;
      CHECK(ret == 0 && ioctl(fds[0], FIOGCLEX, &v) == 0 &&
            v == FD_CLOEXEC, "FIOCLEX: ret %d v %d", ret, v);
      ret = ioctl(fds[0], FIONCLEX, 0);
      v = -1;
      CHECK(ret == 0 && ioctl(fds[0], FIOGCLEX, &v) == 0 && v == 0,
            "FIONCLEX: ret %d v %d", ret, v);

      close(fds[0]);
      close(fds[1]);
    }
#endif

  printf("ioctlcmd: %d passed, %d failed\n", pass, fail);
  return fail == 0 ? 0 : 1;
}
