/****************************************************************************
 * apps/system/nxcodec/nxcodec_main.c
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

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <poll.h>
#include <getopt.h>
#include <errno.h>

#include "nxcodec.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define NXCODEC_VER    "1.00"

#define NXCODEC_WIDTH  640
#define NXCODEC_HEIGHT 480

#define NXCODEC_POLL_TIMEOUT_MS 1000
#define NXCODEC_IDLE_POLL_LIMIT 3

/****************************************************************************
 * Private Data
 ****************************************************************************/

static const char g_short_options[] = "d:s:hf:i:o:t:";

static const struct option g_long_options[] =
{
  { "device",  required_argument, NULL, 'd' },
  { "size",    required_argument, NULL, 's' },
  { "help",    no_argument,       NULL, 'h' },
  { "format",  required_argument, NULL, 'f' },
  { "infile",  required_argument, NULL, 'i' },
  { "outfile", required_argument, NULL, 'o' },
  { "timeout", required_argument, NULL, 't' },
  { NULL,      0,                 NULL, 0   }
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void usage(FAR const char *progname)
{
  printf("NxCodec Version: "NXCODEC_VER"\n"
         "Usage: %s -d devname -s [wxh] -f [informt] "
         "-i infile -f [outformat] -o outfile [-t timeout_ms]\n"
         "Default settings for decoder parameters\n\n"
         "Options:\n"
         "-d | --device  Video device name\n"
         "-s | --size    Size of stream\n"
         "-h | --help    Print this message\n"
         "-f | --format  Format of stream\n"
         "-i | --infile  Input filename for M2M devices\n"
         "-o | --outfile Outputs stream to filename\n"
         "-t | --timeout Wait for one frame in ms (default: 1000)\n",
         progname);

  exit(EXIT_SUCCESS);
}

static inline bool nxcodec_is_jpeg(FAR nxcodec_t *codec)
{
  uint32_t fmt = codec->output.format.fmt.pix.pixelformat;

  return fmt == V4L2_PIX_FMT_JPEG || fmt == V4L2_PIX_FMT_MJPEG;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * nxcodec_main
 ****************************************************************************/

int main(int argc, FAR char **argv)
{
  nxcodec_t codec;
  int timeout_ms = -1;
  bool input_done = false;
  int idle_polls = 0;
  int poll_timeout;
  int ret;
  char cc[5] =
    {
      0
    };

  /* Default settings for decoder parameters; sizeimage and the rest of
   * the format are left 0 for the driver to choose.
   */

  memset(&codec, 0, sizeof(codec));
  codec.output.format.fmt.pix.width =
  codec.capture.format.fmt.pix.width = NXCODEC_WIDTH;

  codec.output.format.fmt.pix.height =
  codec.capture.format.fmt.pix.height = NXCODEC_HEIGHT;

  codec.output.format.fmt.pix.pixelformat = V4L2_PIX_FMT_H264;
  codec.capture.format.fmt.pix.pixelformat = V4L2_PIX_FMT_YUV420;

  while (1)
    {
      int idx;
      int c;

      c = getopt_long(argc, argv, g_short_options, g_long_options, &idx);
      if (-1 == c)
        {
          break;
        }

      switch (c)
        {
          case 0: /* getopt_long() flag */
            break;

          case 'd':
            memset(codec.devname, 0, sizeof(codec.devname));
            snprintf(codec.devname, sizeof(codec.devname), "%s", optarg);

            printf("nxcodec device name: %s\n", codec.devname);

            break;

          case 's' :
            sscanf(optarg, "%"SCNu32"x%"SCNu32"",
                   &codec.capture.format.fmt.pix.width,
                   &codec.capture.format.fmt.pix.height);

            codec.output.format.fmt.pix.width =
                                codec.capture.format.fmt.pix.width;
            codec.output.format.fmt.pix.height =
                                codec.capture.format.fmt.pix.height;
            printf("nxcodec size: %"PRIu32"x%"PRIu32"\n",
                   codec.output.format.fmt.pix.width,
                   codec.output.format.fmt.pix.height);

            break;

          case 'h':
            usage(argv[0]);

          case 'f':
            memset(cc, 0, 5);
            snprintf(cc, sizeof(cc), "%s", optarg);
            break;

          case 'i':
            memset(codec.output.filename, 0, sizeof(codec.output.filename));
            snprintf(codec.output.filename,
                     sizeof(codec.output.filename), "%s", optarg);

            if (cc[0])
              {
                codec.output.format.fmt.pix.pixelformat =
                                    v4l2_fourcc(cc[0], cc[1], cc[2], cc[3]);
              }

            printf("nxcodec input  file: %s, format %c%c%c%c - %"PRIu32"\n",
                   codec.output.filename,
                   cc[0], cc[1], cc[2], cc[3],
                   codec.output.format.fmt.pix.pixelformat);

            break;

          case 'o':
            memset(codec.capture.filename, 0,
                   sizeof(codec.capture.filename));
            snprintf(codec.capture.filename,
                     sizeof(codec.capture.filename), "%s", optarg);

            if (cc[0])
              {
                codec.capture.format.fmt.pix.pixelformat =
                                     v4l2_fourcc(cc[0], cc[1], cc[2], cc[3]);
              }

            printf("nxcodec output file: %s, format %c%c%c%c - %"PRIu32"\n",
                   codec.capture.filename,
                   cc[0], cc[1], cc[2], cc[3],
                   codec.capture.format.fmt.pix.pixelformat);

            break;

          case 't':
            timeout_ms = atoi(optarg);
            break;

          default:
            usage(argv[0]);
            break;
        }
    }

  if (argc < 2)
    {
      usage(argv[0]);
    }

  ret = nxcodec_init(&codec);
  if (ret < 0)
    {
      printf("nxcodec init failed: %d\n", ret);
      return ret;
    }

  printf("nxcodec init DONE.\n");

  poll_timeout = timeout_ms < 0 ? NXCODEC_POLL_TIMEOUT_MS : timeout_ms;

  ret = nxcodec_start(&codec);
  if (ret < 0)
    {
      printf("nxcodec start failed: %d\n", ret);
      goto end0;
    }

  printf("nxcodec started.\n");

  while (1)
    {
      struct pollfd pfd =
      {
        .events = input_done ? POLLIN : (POLLIN | POLLOUT),
        .fd = codec.fd,
      };

      bool progress = false;

      ret = poll(&pfd, 1, poll_timeout);
      if (ret < 0)
        {
          if (errno == EINTR)
            {
              continue;
            }

          ret = -errno;
          printf("nxcodec poll failed: %s\n", strerror(errno));
          break;
        }

      if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL))
        {
          printf("nxcodec poll error events: 0x%" PRIx32 "\n", pfd.revents);
          ret = -EIO;
          break;
        }

      if (pfd.revents & POLLIN)
        {
          ret = nxcodec_context_dequeue_frame(&codec.capture);
          if (ret < 0 && ret != -EAGAIN)
            {
              printf("nxcodec dequeue frame failed: %s\n", strerror(-ret));
              break;
            }

          progress = ret >= 0;

          if (ret > 0)
            {
              ret = 0;
              break;
            }

          /* For single-frame formats (JPEG/MJPEG), one decoded frame
           * is all we need.  Exit the loop after successfully
           * dequeuing the output.
           */

          if (progress && nxcodec_is_jpeg(&codec))
            {
              break;
            }
        }

      if ((pfd.revents & POLLOUT) && !input_done)
        {
          ret = nxcodec_context_enqueue_frame(&codec.output);
          if (ret == -ENODATA)
            {
              input_done = true;

              ret = nxcodec_context_set_status(&codec.output,
                                               VIDIOC_STREAMOFF);
              if (ret < 0)
                {
                  printf("nxcodec set output VIDIOC_STREAMOFF failed\n");
                  break;
                }
            }
          else if (ret < 0 && ret != -EAGAIN)
            {
              printf("nxcodec enqueue frame failed: %s\n",
                     strerror(-ret));
              break;
            }
          else if (ret == 0)
            {
              progress = true;
            }
        }

      if (progress)
        {
          idle_polls = 0;
          continue;
        }

      if (++idle_polls < NXCODEC_IDLE_POLL_LIMIT)
        {
          continue;
        }

      ret = 0;

      if (!input_done)
        {
          printf("nxcodec no progress for %d polls\n",
                 NXCODEC_IDLE_POLL_LIMIT);
          ret = -ETIMEDOUT;
        }

      break;
    }

  if (ret < 0)
    {
      nxcodec_stop(&codec);
    }
  else
    {
      ret = nxcodec_stop(&codec);
    }

  printf("nxcodec stop DONE.\n");

end0:
  nxcodec_uninit(&codec);
  return ret;
}
