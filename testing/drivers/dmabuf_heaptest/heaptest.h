/****************************************************************************
 * apps/testing/drivers/dmabuf_heaptest/heaptest.h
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

#ifndef __APPS_TESTING_DRIVERS_HEAPTEST_H
#define __APPS_TESTING_DRIVERS_HEAPTEST_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/fs/fs.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define DMA_BUF_IOCTL_TEST_FD         _DMABUFIOC(0x100)
#define DMA_BUF_IOCTL_TEST_FD_CLOSE   _DMABUFIOC(0x101)

/****************************************************************************
 * Public Types
 ****************************************************************************/

struct fake_importer_handle_s
{
  int dmabuf_fd;
  FAR void *handle;
};

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

/****************************************************************************
 * Name: fake_importer_register
 *
 * Description:
 *   Register a fake importer of dma-buf
 *
 ****************************************************************************/

int fake_importer_register(void);

#endif /* __APPS_TESTING_DRIVERS_HEAPTEST_H */
