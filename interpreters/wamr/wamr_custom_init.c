/****************************************************************************
 * apps/interpreters/wamr/wamr_custom_init.c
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

#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <stdint.h>
#include <pthread.h>
#include <semaphore.h>
#include <sys/param.h>
#include <sys/types.h>
#include <iconv.h>

#include "wasm_native.h"
#include "wamr_external_module_proto.h"

typedef bool (*module_register_t)(void);

static const module_register_t g_wamr_modules[] =
{
#include "wamr_external_module_list.h"
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

/* All iwasm tasks share one runtime, and registering a module sorts its
 * symbol table in place while other tasks may be resolving imports from
 * it, so only the first user registers the modules.
 */

static pthread_mutex_t g_wamr_init_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_wamr_init_users;

/****************************************************************************
 * Public Functions
 ****************************************************************************/

bool wamr_custom_init(RuntimeInitArgs *init_args)
{
  bool ret;

  pthread_mutex_lock(&g_wamr_init_lock);

  ret = wasm_runtime_full_init(init_args);
  if (!ret)
    {
      goto out;
    }

  if (g_wamr_init_users == 0)
    {
      /* Add extra init hook here */

      for (int i = 0; i < nitems(g_wamr_modules); i++)
        {
          ret = g_wamr_modules[i]();
          if (!ret)
            {
              wasm_runtime_destroy();
              goto out;
            }
        }
    }

  g_wamr_init_users++;

out:
  pthread_mutex_unlock(&g_wamr_init_lock);
  return ret;
}

void wamr_custom_destroy(void)
{
  pthread_mutex_lock(&g_wamr_init_lock);
  wasm_runtime_destroy();
  g_wamr_init_users--;
  pthread_mutex_unlock(&g_wamr_init_lock);
}
