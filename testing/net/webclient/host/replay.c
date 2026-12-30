/****************************************************************************
 * apps/testing/net/webclient/host/replay.c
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

/* Run a fuzz target once for each file, also without libFuzzer. */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/compiler.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fake.h"

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

int fuzz_one(FAR const uint8_t *data, size_t size);

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: main
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  static uint8_t buffer[65536];
  FAR uint8_t *data;
  FAR FILE *file;
  size_t size;
  int i;

  for (i = 1; i < argc; i++)
    {
      file = fopen(argv[i], "rb");
      if (file == NULL)
        {
          perror(argv[i]);
          return 1;
        }

      size = fread(buffer, 1, sizeof(buffer), file);
      fclose(file);

      /* Exactly this size, for a sanitizer */

      data = malloc(size);
      memcpy(data, buffer, size);
      fuzz_one(data, size);
      free(data);
    }

  printf("%s: %d files\n", argv[0], argc - 1);
  return 0;
}
