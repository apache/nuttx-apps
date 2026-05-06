/****************************************************************************
 * apps/system/nxflash/nxflash_main.c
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
#include <nuttx/clock.h>

#include <errno.h>
#include <string.h>
#include <syslog.h>
#include <unistd.h>

#include "nxflash.h"

/****************************************************************************
 * Private Data
 ****************************************************************************/

/* Mailbox storage.  Host (OpenOCD nxflash driver) discovers the virtual
 * address and total size by walking .symtab in the stub ELF -- file-static
 * symbols are emitted to .symtab too, so `static` is fine here.
 */

static struct nxflash_s g_nxflash;

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: nxflash_checksum
 *
 * Description:
 *   Additive 32-bit checksum: sum the buffer as an array of u32 words,
 *   then byte-sum any tail of < 4 bytes.  Identical algorithm on host
 *   and target.
 *
 ****************************************************************************/

static uint32_t nxflash_checksum(FAR const void *buf, size_t n)
{
  FAR const uint32_t *w = buf;
  FAR const uint8_t *p = buf;
  size_t words = n / 4;
  size_t rem = n % 4;
  uint32_t sum = 0;
  size_t i;

  for (i = 0; i < words; i++)
    {
      sum += w[i];
    }

  for (i = 0; i < rem; i++)
    {
      sum += p[words * 4 + i];
    }

  return sum;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: main
 *
 * Description:
 *   nxflash daemon entry point.  Initialises the shared mailbox struct
 *   `g_nxflash` (host discovers it by ELF symbol lookup) and enters an
 *   infinite poll loop:
 *
 *     1. wait for state == REQUEST (host has filled buf/len/checksum
 *        and flipped state)
 *     2. recompute the additive checksum over buf[0..len) and compare
 *        against mbox.checksum -- mismatch returns -EILSEQ without
 *        invoking the dispatcher
 *     3. dispatch by opcode (cmd_list/cmd_open/.../cmd_system)
 *     4. write rc to errcode, refresh checksum over the response
 *        payload, and flip state to DONE
 *
 *   The loop never exits; the daemon is meant to run for the entire
 *   debug session and is torn down only when OpenOCD resets the core.
 *
 * Input Parameters:
 *   argc - unused
 *   argv - unused
 *
 * Returned Value:
 *   Zero on (unreachable) clean exit.
 *
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  uint32_t expected;
  int rc;

  /* memset gives state == DONE (0), errcode == 0, len == 0 -- host treats
   * it as "ready, no in-flight request".
   */

  memset(&g_nxflash, 0, sizeof(g_nxflash));
  g_nxflash.magic = NXFLASH_MBOX_MAGIC;

  syslog(LOG_INFO,
         "[nxflash] daemon started, mbox @ %p (buf_size %zu)\n",
         &g_nxflash, sizeof(g_nxflash.buf));

  for (; ; )
    {
      if (g_nxflash.state != NXFLASH_STATE_REQUEST)
        {
          usleep(USEC_PER_TICK);
          continue;
        }

      expected = nxflash_checksum(g_nxflash.buf, g_nxflash.len);
      if (expected != g_nxflash.checksum)
        {
          rc = -EILSEQ;
          g_nxflash.len = 0;
        }
      else
        {
          rc = nxflash_dispatch(&g_nxflash);
        }

      g_nxflash.errcode = rc;
      g_nxflash.checksum = nxflash_checksum(g_nxflash.buf, g_nxflash.len);
      g_nxflash.state = NXFLASH_STATE_DONE;
    }

  return 0;
}
