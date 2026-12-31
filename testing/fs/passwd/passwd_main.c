/****************************************************************************
 * apps/testing/fs/passwd/passwd_main.c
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
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "fsutils/passwd.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define GOODPW1 "Passw0rd!"
#define GOODPW2 "Diff3rent!"
#define BADPW   "short"

/****************************************************************************
 * Private Data
 ****************************************************************************/

static int g_nerrors;

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void check(FAR const char *name, bool ok)
{
  printf("%s: %s\n", name, ok ? "OK" : "FAILED");
  if (!ok)
    {
      g_nerrors++;
    }
}

/* A rejected password must leave the account as it was */

static void test_rejected_update(void)
{
  check("add user", passwd_adduser("alice", GOODPW1) == 0);
  check("weak password is rejected",
        passwd_update("alice", BADPW) == -EINVAL);
  check("old password still works",
        passwd_verify("alice", GOODPW1) == 0);
  check("valid update", passwd_update("alice", GOODPW2) == 0);
  check("new password works", passwd_verify("alice", GOODPW2) == 0);
  check("old password is refused", passwd_verify("alice", GOODPW1) != 0);
  unlink(CONFIG_FSUTILS_PASSWD_PATH);
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  if (access(CONFIG_FSUTILS_PASSWD_PATH, F_OK) == 0)
    {
      printf("passwd test: %s exists, not run\n",
             CONFIG_FSUTILS_PASSWD_PATH);
      return EXIT_FAILURE;
    }

  test_rejected_update();

  printf("passwd test: %d errors\n", g_nerrors);
  return g_nerrors > 0 ? EXIT_FAILURE : EXIT_SUCCESS;
}
