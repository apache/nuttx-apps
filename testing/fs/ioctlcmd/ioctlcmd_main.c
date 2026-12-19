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

/* The ioctl commands of _IOR(), _IOW(), _IOWR() and _IOC_CMD().
 *
 * Each command must give back its direction, size, type and number, must
 * be a positive int that a switch can use, and must differ from the other
 * commands and from the 16-bit commands of the system, also when its type
 * byte and number are those of a 16-bit command.  The 16-bit commands keep
 * their values and have no direction and no size.  With pipes, a pipe must
 * refuse a command whose low 16 bits are FIONREAD: the command must reach
 * the driver whole.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <sys/ioctl.h>
#include <sys/param.h>

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define CMD_NONE      _IOC_CMD(_IOC_NONE, 'd', 0x1f, 0)
#define CMD_READ      _IOR('d', 0x1f, struct small_s)
#define CMD_WRITE     _IOW('d', 0x1f, struct small_s)
#define CMD_RW        _IOWR('d', 0x1f, struct small_s)
#define CMD_RWLARGE   _IOWR('d', 0x1f, struct large_s)
#define CMD_RWMAX     _IOWR('d', 0x1f, struct max_s)
#define CMD_NR2       _IOR('d', 0x20, struct small_s)
#define CMD_TYPE2     _IOR('e', 0x1f, struct small_s)
#define CMD_READ0     _IOC_CMD(_IOC_READ, 'E', 0x06, 0)

/* The type bytes of these commands are those of 16-bit command types:
 * 'A' (0x41) of _PCIBASE, and 0x03 of _FIOCBASE with the number of
 * FIONREAD.
 */

#define CMD_LOW       _IOR('A', 0x01, int)
#define CMD_FIONREAD  _IOR(_FIOCBASE >> 8, _IOC_NR(FIONREAD), int)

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

struct max_s
{
  char data[8191];
};

struct cmd_s
{
  FAR const char *name;
  int cmd;
  unsigned long dir;
  unsigned long size;
  int type;
  int nr;
  int value;
};

struct old_s
{
  FAR const char *name;
  int cmd;
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

/* The values are fixed: they show the layout of the command */

static const struct cmd_s g_cmds[] =
{
  {
    "none", CMD_NONE, _IOC_NONE, 0, 'd', 0x1f, 0x0001641f
  },
  {
    "read", CMD_READ, _IOC_READ, 4, 'd', 0x1f, 0x4004641f
  },
  {
    "write", CMD_WRITE, _IOC_WRITE, 4, 'd', 0x1f, 0x2004641f
  },
  {
    "rw", CMD_RW, _IOC_READ | _IOC_WRITE, 4, 'd', 0x1f, 0x6004641f
  },
  {
    "rwlarge", CMD_RWLARGE, _IOC_READ | _IOC_WRITE, 4096, 'd', 0x1f,
    0x6000641f | (4096 << 16)
  },
  {
    "rwmax", CMD_RWMAX, _IOC_READ | _IOC_WRITE, 8191, 'd', 0x1f, 0x7fff641f
  },
  {
    "nr2", CMD_NR2, _IOC_READ, 4, 'd', 0x20, 0x40046420
  },
  {
    "type2", CMD_TYPE2, _IOC_READ, 4, 'e', 0x1f, 0x4004651f
  },
  {
    "read0", CMD_READ0, _IOC_READ, 0, 'E', 0x06, 0x40004506
  },
  {
    "low", CMD_LOW, _IOC_READ, sizeof(int), 'A', 0x01,
    0x40044101
  },
  {
    "fionread", CMD_FIONREAD, _IOC_READ, sizeof(int), _FIOCBASE >> 8,
    _IOC_NR(FIONREAD), 0x40040000 | FIONREAD
  },
};

/* 16-bit commands of the system */

static const struct old_s g_old[] =
{
  {
    "FIONREAD", FIONREAD
  },
  {
    "FIONBIO", FIONBIO
  },
  {
    "FIOCLEX", FIOCLEX
  },
  {
    "BIOC_FLUSH", BIOC_FLUSH
  },
  {
    "TCGETS", TCGETS
  },
  {
    "TIOCGWINSZ", TIOCGWINSZ
  },
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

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
      case CMD_NR2:
        return "nr2";
      case CMD_TYPE2:
        return "type2";
      case CMD_READ0:
        return "read0";
      case CMD_LOW:
        return "low";
      case CMD_FIONREAD:
        return "fionread";
      case FIONREAD:
        return "FIONREAD";
      case FIONBIO:
        return "FIONBIO";
      case TCGETS:
        return "TCGETS";
      case TIOCGWINSZ:
        return "TIOCGWINSZ";
      case 0x4101: /* The low 16 bits of CMD_LOW */
        return "0x4101";
      default:
        return "?";
    }
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  int pass = 0;
  int fail = 0;
  size_t i;
  size_t j;
#ifdef CONFIG_PIPES
  int fds[2];
  int v = 0;
  int ret;
#endif

  for (i = 0; i < nitems(g_cmds); i++)
    {
      FAR const struct cmd_s *c = &g_cmds[i];

      printf("ioctlcmd: %-8s 0x%08x dir %lu size %lu\n", c->name, c->cmd,
             _IOC_DIR(c->cmd), _IOC_SIZE(c->cmd));
      CHECK(c->cmd == c->value, "%s is 0x%08x, not 0x%08x", c->name,
            c->cmd, c->value);
      CHECK(strcmp(cmd_name(c->cmd), c->name) == 0, "switch gave %s for %s",
            cmd_name(c->cmd), c->name);
      CHECK(c->cmd > 0xffff, "%s can be equal to a 16-bit command",
            c->name);
      CHECK(_IOC_DIR(c->cmd) == c->dir, "direction of %s", c->name);
      CHECK(_IOC_SIZE(c->cmd) == c->size, "size of %s", c->name);
      CHECK(_IOC_NR(c->cmd) == c->nr, "number of %s", c->name);
      CHECK(((c->cmd >> 8) & 0xff) == c->type, "type of %s", c->name);

      for (j = i + 1; j < nitems(g_cmds); j++)
        {
          CHECK(c->cmd != g_cmds[j].cmd, "%s == %s", c->name,
                g_cmds[j].name);
        }
    }

  /* A 16-bit command has no direction and no size, and _IO() with its
   * command base still gives it.
   */

  for (i = 0; i < nitems(g_old); i++)
    {
      int cmd = g_old[i].cmd;

      CHECK(cmd > 0 && cmd <= 0xffff, "%s is 0x%x", g_old[i].name, cmd);
      CHECK(_IOC_DIR(cmd) == _IOC_NONE && _IOC_SIZE(cmd) == 0,
            "direction or size of %s", g_old[i].name);
      CHECK(_IO(_IOC_TYPE(cmd), _IOC_NR(cmd)) == cmd, "_IO() of %s",
            g_old[i].name);
    }

  /* The checks of a command type are false for the new commands, also
   * when the type byte is the same.
   */

  CHECK(_FIOCVALID(FIONREAD), "_FIOCVALID(FIONREAD)");
  CHECK(!_FIOCVALID(CMD_FIONREAD), "_FIOCVALID() of the new command");
  CHECK(_TIOCVALID(TCGETS), "_TIOCVALID(TCGETS)");
  CHECK(!_TIOCVALID(_IOR(_TIOCBASE >> 8, _IOC_NR(TCGETS), struct termios)),
        "_TIOCVALID() of the new command");
  CHECK(_IOC_TYPE(CMD_LOW) != _PCIBASE, "_IOC_TYPE() of the new command");

#ifdef CONFIG_PIPES
  /* The command must reach the driver whole: a pipe answers FIONREAD and
   * refuses the command with the same low 16 bits.
   */

  ret = pipe2(fds, O_CLOEXEC);
  CHECK(ret == 0, "pipe2() errno %d", errno);
  if (ret == 0)
    {
      CHECK(write(fds[1], "abc", 3) == 3, "write() to the pipe");
      ret = ioctl(fds[0], FIONREAD, &v);
      CHECK(ret == 0 && v == 3, "FIONREAD gave %d, %d bytes", ret, v);

      v = -1;
      ret = ioctl(fds[0], CMD_FIONREAD, &v);
      CHECK(ret < 0 && errno == ENOTTY && v == -1,
            "the pipe took the command: ret %d errno %d v %d", ret, errno,
            v);

      close(fds[0]);
      close(fds[1]);
    }
#endif

  printf("ioctlcmd: %d passed, %d failed\n", pass, fail);
  return fail == 0 ? 0 : 1;
}
