/****************************************************************************
 * apps/testing/elffixup/elffixup_main.c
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
#include <assert.h>
#include <stdio.h>
#include <sys/types.h>

/****************************************************************************
 * Private Data
 ****************************************************************************/

static const char g_const_str[] = "This is elffixup test!\n"; /* .rodata section */
static int g_data = 0x1234;                                   /* .data section */
static int g_bss;                                             /* .bss section */

/****************************************************************************
 * Private Function
 ****************************************************************************/

static constructor_fuction void fixedelf_constructor(void)
{
  printf("Run %s\n", __FUNCTION__);
}

static destructor_function void fixedelf_destructor(void)
{
  printf("Run %s\n", __FUNCTION__);
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * fixedelf_main
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  if (g_data != 0x1234)
    {
      printf(".data section not initialize");
      assert(0);
    }

  if (g_bss != 0)
    {
      printf(".bss section not initialize");
      assert(0);
    }

  if (strcmp(g_const_str, "This is elffixup test!\n") != 0)
    {
      printf(".rodata section not initialize");
      assert(0);
    }

  printf("All sections initialized correctly!\n");
  return 0;
}
