/****************************************************************************
 * apps/testing/drivers/dmabuf_heaptest/fake_importer.c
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

#include <nuttx/dma-buf.h>
#include <nuttx/fs/fs.h>

#include "heaptest.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

/****************************************************************************
 * Private Function Prototypes
 ****************************************************************************/

static int importer_ioctl(FAR struct file *filep, int cmd,
                          unsigned long arg);

/****************************************************************************
 * Private Data
 ****************************************************************************/

static const struct file_operations g_importer_fops =
{
  .ioctl = importer_ioctl
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static int importer_ioctl(FAR struct file *filep, int cmd, unsigned long arg)
{
  int ret = 0;

  switch (cmd)
    {
      case DMA_BUF_IOCTL_TEST_FD:
        {
          FAR struct dma_buf *dmabuf;
          FAR struct dma_buf_attachment *attachment;
          FAR struct fake_importer_handle_s *data;
          FAR char *buffer;

          data = (FAR struct fake_importer_handle_s *)(uintptr_t)arg;
          dmabuf = dma_buf_get(data->dmabuf_fd);

          attachment = dma_buf_attach(dmabuf);
          if (attachment == NULL)
            {
              return -EIO;
            }

          buffer = (FAR char *)dma_buf_map_attachment(attachment,
                                                      DMA_TO_DEVICE);
          if (buffer == NULL)
            {
              dma_buf_detach(dmabuf, attachment);
              dma_buf_put(dmabuf);
              return -EIO;
            }

          dma_buf_begin_cpu_access(dmabuf, DMA_TO_DEVICE);
          memset(buffer, 0, dmabuf->size);
          dma_buf_end_cpu_access(dmabuf, DMA_TO_DEVICE);

          data->handle = attachment;
          break;
        }

      case DMA_BUF_IOCTL_TEST_FD_CLOSE:
        {
          FAR struct dma_buf_attachment *attachment;
          FAR struct dma_buf *dmabuf;

          attachment = (FAR struct dma_buf_attachment *)(uintptr_t)arg;
          dmabuf = attachment->dmabuf;

          dma_buf_detach(dmabuf, attachment);
          dma_buf_put(dmabuf);
          break;
        }

      default:
        ret = -ENOTTY;
    }

  return ret;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: fake_importer_register
 *
 * Description:
 *   Register a fake importer of dma-buf
 *
 ****************************************************************************/

int fake_importer_register(void)
{
  return register_driver("/dev/fake_dmabuf_importer",
                         &g_importer_fops, 0666, NULL);
}
