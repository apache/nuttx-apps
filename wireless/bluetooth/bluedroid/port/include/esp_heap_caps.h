/****************************************************************************
 * apps/wireless/bluetooth/bluedroid/port/include/esp_heap_caps.h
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

/* Memory with capabilities: the C library's heap on NuttX. */

#ifndef __APPS_WIRELESS_BLUETOOTH_BLUEDROID_PORT_INCLUDE_ESP_HEAP_CAPS_H
#define __APPS_WIRELESS_BLUETOOTH_BLUEDROID_PORT_INCLUDE_ESP_HEAP_CAPS_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <malloc.h>
#include <stdlib.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define MALLOC_CAP_8BIT           (1 << 2)
#define MALLOC_CAP_SPIRAM         (1 << 10)
#define MALLOC_CAP_INTERNAL       (1 << 11)
#define MALLOC_CAP_DEFAULT        (1 << 12)

#define heap_caps_malloc(size, caps)          malloc(size)
#define heap_caps_calloc(n, size, caps)       calloc(n, size)
#define heap_caps_free(ptr)                   free(ptr)
#define heap_caps_malloc_prefer(size, num, ...) malloc(size)
#define heap_caps_calloc_prefer(n, size, num, ...) calloc(n, size)
#define heap_caps_get_allocated_size(ptr)     malloc_usable_size(ptr)
#define heap_caps_get_free_size(caps)         (mallinfo().fordblks)
#define heap_caps_get_largest_free_block(caps) (mallinfo().mxordblk)

#endif /* __APPS_WIRELESS_BLUETOOTH_BLUEDROID_PORT_INCLUDE_ESP_HEAP_CAPS_H */
