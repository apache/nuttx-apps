/****************************************************************************
 * apps/testing/libc/rustabi/rustabi_main.c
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

/* Check NuttX against what Rust's libc crate hardcodes for it in
 * src/unix/nuttx/mod.rs.  rustabi_table.h is generated from that file by
 * gen_table.py.  Struct layouts are compared through mirror structs built
 * from Rust's field types, so the check is right for any arch and Kconfig.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <locale.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <pwd.h>
#include <sched.h>
#include <semaphore.h>
#include <signal.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/time.h>
#include <sys/types.h>
#include <sys/uio.h>
#include <sys/un.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <syslog.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

/* The mirror structs */

#define RUSTABI_MIRRORS
#include "rustabi_table.h"
#undef RUSTABI_MIRRORS

/****************************************************************************
 * Private Types
 ****************************************************************************/

enum rustabi_kind_e
{
  RUSTABI_EQUAL,          /* NuttX and Rust must agree */
  RUSTABI_FITS            /* The NuttX object must fit in the Rust one */
};

struct rustabi_layout_s
{
  FAR const char *what;
  size_t nuttx;
  size_t rust;
  enum rustabi_kind_e kind;
};

struct rustabi_const_s
{
  FAR const char *name;
  long long nuttx;
  long long rust;
  bool defined;
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

#define RUSTABI_OPAQUE(c, r) \
  { "sizeof(" #c ")", sizeof(c), sizeof(struct r), RUSTABI_FITS },
#define RUSTABI_SIZE(c, r) \
  { "sizeof(" #c ")", sizeof(c), sizeof(struct r), RUSTABI_EQUAL },
#define RUSTABI_SIZE_MIN(c, r) \
  { "sizeof(" #c ")", sizeof(c), sizeof(struct r), RUSTABI_FITS },
#define RUSTABI_FIELD(c, r, f) \
  { "offsetof(" #c ", " #f ")", offsetof(c, f), \
    offsetof(struct r, r_ ## f), RUSTABI_EQUAL }, \
  { "sizeof(" #c "." #f ")", sizeof(((FAR c *)0)->f), \
    sizeof(((FAR struct r *)0)->r_ ## f), RUSTABI_EQUAL },

static const struct rustabi_layout_s g_layouts[] =
{
#include "rustabi_table.h"
};

#undef RUSTABI_OPAQUE
#undef RUSTABI_SIZE
#undef RUSTABI_SIZE_MIN
#undef RUSTABI_FIELD

#define RUSTABI_CONST(n, v)   { #n, (long long)(n), v, true },
#define RUSTABI_NOCONST(n, v) { #n, 0, v, false },

static const struct rustabi_const_s g_consts[] =
{
#include "rustabi_table.h"
};

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  bool verbose = argc > 1 && strcmp(argv[1], "-v") == 0;
  int nerrors = 0;
  int nmissing = 0;
  size_t i;

  for (i = 0; i < sizeof(g_layouts) / sizeof(g_layouts[0]); i++)
    {
      FAR const struct rustabi_layout_s *l = &g_layouts[i];

      if (l->kind == RUSTABI_EQUAL ? l->nuttx != l->rust :
                                     l->nuttx > l->rust)
        {
          printf("FAIL %s: nuttx=%zu rust=%zu\n", l->what, l->nuttx,
                 l->rust);
          nerrors++;
        }
    }

  for (i = 0; i < sizeof(g_consts) / sizeof(g_consts[0]); i++)
    {
      FAR const struct rustabi_const_s *c = &g_consts[i];

      if (!c->defined)
        {
          if (verbose)
            {
              printf("note %s: not defined in NuttX (rust=%lld)\n",
                     c->name, c->rust);
            }

          nmissing++;
        }
      else if (c->nuttx != c->rust)
        {
          printf("FAIL %s: nuttx=%lld rust=%lld\n", c->name, c->nuttx,
                 c->rust);
          nerrors++;
        }
    }

  printf("rustabi: %zu layout and %zu constant checks, %d failed, "
         "%d constants not in NuttX\n",
         sizeof(g_layouts) / sizeof(g_layouts[0]),
         sizeof(g_consts) / sizeof(g_consts[0]), nerrors, nmissing);

  return nerrors ? EXIT_FAILURE : EXIT_SUCCESS;
}
