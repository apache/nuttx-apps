/****************************************************************************
 * apps/system/nxcamera/nxcamera.c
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
#include <nuttx/debug.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <poll.h>

#include <nuttx/queue.h>
#include <nuttx/video/video.h>
#include <nuttx/video/fb.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/param.h>
#include <sys/types.h>

#include <system/nxcamera.h>

#ifdef CONFIG_LIBYUV
#  include <libyuv.h>
#endif

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

/* Wrap libyuv mixed-case APIs for nxstyle compliance */

#ifdef CONFIG_LIBYUV
#  define CONVERT_TO_ARGB            ConvertToARGB
#  define CONVERT_ARGB_TO_RGB24      ARGBToRGB24
#  define CONVERT_ARGB_TO_RGB565     ARGBToRGB565
#  define SCALE_ARGB                 ARGBScale
#  define FILTER_BILINEAR            kFilterBilinear
#endif

#define NXCAMERA_STATE_IDLE      0
#define NXCAMERA_STATE_STREAMING 1
#define NXCAMERA_STATE_LOOPING   2
#define NXCAMERA_STATE_PAUSED    3

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * pan_display
 ****************************************************************************/

static void pan_display(int fb_device, FAR struct fb_planeinfo_s *plane_info)
{
  struct pollfd pfd;
  int ret;

  pfd.fd = fb_device;
  pfd.events = POLLOUT;

  ret = poll(&pfd, 1, 0);

  if (ret > 0)
    {
      ioctl(fb_device, FBIOPAN_DISPLAY, plane_info);
    }
}

static int show_image(FAR struct nxcamera_s *pcam, FAR v4l2_buffer_t *buf)
{
#ifdef CONFIG_LIBYUV
  /* Use bytesused for actual data size. For compressed formats (JPEG),
   * bytesused is the actual payload size, which is typically much smaller
   * than buf_sizes (the buffer capacity). This is the correct value to
   * pass to libyuv convert function as sample_size.
   */

  uint32_t sample_size = buf->bytesused > 0 ?
                          buf->bytesused : pcam->buf_sizes[buf->index];

  FAR uint8_t *fbmem = (FAR uint8_t *)pcam->display_pinfo.fbmem;
  int src_w = pcam->fmt.fmt.pix.width;
  int src_h = pcam->fmt.fmt.pix.height;
  int panel_w = pcam->display_vinfo.xres;
  int panel_h = pcam->display_vinfo.yres;
  int dst_w;
  int dst_h;
  int x_off;
  int y_off;
  size_t need_convert;
  size_t need_scale;
  int ret;

  if (src_w <= 0 || src_h <= 0 || panel_w <= 0 || panel_h <= 0)
    {
      return -EINVAL;
    }

  /* Scale the source down/up to fit the panel keeping the aspect ratio,
   * then centre it with black bars on the under-utilised sides.
   */

  if (src_w * panel_h > panel_w * src_h)
    {
      dst_w = panel_w;
      dst_h = src_h * panel_w / src_w;
    }
  else
    {
      dst_h = panel_h;
      dst_w = src_w * panel_h / src_h;
    }

  x_off = (panel_w - dst_w) / 2;
  y_off = (panel_h - dst_h) / 2;

  if (dst_w == 0 || dst_h == 0)
    {
      return -EINVAL;
    }

  /* Lazy-allocate conversion buffers, reused across frames.  conv_buf
   * holds the full-size ARGB conversion of the source frame, scale_buf
   * the scaled result (not needed when the panel itself is RGB32, which
   * consumes the scaled ARGB directly).
   */

  need_convert = (size_t)src_w * src_h * 4;
  need_scale = (size_t)dst_w * dst_h * 4;

  if (pcam->conv_buf_size < need_convert)
    {
      free(pcam->conv_buf);
      pcam->conv_buf = malloc(need_convert);
      if (pcam->conv_buf == NULL)
        {
          pcam->conv_buf_size = 0;
          return -ENOMEM;
        }

      pcam->conv_buf_size = need_convert;
    }

  if (pcam->display_vinfo.fmt != FB_FMT_RGB32 &&
      pcam->scale_buf_size < need_scale)
    {
      free(pcam->scale_buf);
      pcam->scale_buf = malloc(need_scale);
      if (pcam->scale_buf == NULL)
        {
          pcam->scale_buf_size = 0;
          return -ENOMEM;
        }

      pcam->scale_buf_size = need_scale;
    }

  /* Convert the whole source frame into ARGB first.  Keeping crop_width
   * at the capture width satisfies libyuv's MJpegDecoder, which requires
   * crop_width to equal the JPEG width.
   */

  ret = CONVERT_TO_ARGB(pcam->bufs[buf->index],
                       sample_size,
                       pcam->conv_buf,
                       src_w * 4,
                       0,
                       0,
                       src_w,
                       src_h,
                       src_w,
                       src_h,
                       0,
                       pcam->fmt.fmt.pix.pixelformat);
  if (ret != 0)
    {
      verr("ConvertToARGB failed: %d for %dx%d\n",
           ret, src_w, src_h);
      return -EINVAL;
    }

  switch (pcam->display_vinfo.fmt)
    {
      case FB_FMT_RGB32:
        return SCALE_ARGB(pcam->conv_buf, src_w * 4, src_w, src_h,
                         fbmem + y_off * pcam->display_pinfo.stride +
                         x_off * 4,
                         pcam->display_pinfo.stride,
                         dst_w, dst_h, FILTER_BILINEAR);

      case FB_FMT_RGB24:
        ret = SCALE_ARGB(pcam->conv_buf, src_w * 4, src_w, src_h,
                        pcam->scale_buf, dst_w * 4,
                        dst_w, dst_h, FILTER_BILINEAR);
        if (ret != 0)
          {
            return -EINVAL;
          }

        return CONVERT_ARGB_TO_RGB24(pcam->scale_buf, dst_w * 4,
                                     fbmem +
                                     y_off * pcam->display_pinfo.stride +
                                     x_off * 3,
                                     pcam->display_pinfo.stride,
                                     dst_w, dst_h);

      case FB_FMT_RGB16_565:
        ret = SCALE_ARGB(pcam->conv_buf, src_w * 4, src_w, src_h,
                        pcam->scale_buf, dst_w * 4,
                        dst_w, dst_h, FILTER_BILINEAR);
        if (ret != 0)
          {
            return -EINVAL;
          }

        return CONVERT_ARGB_TO_RGB565(pcam->scale_buf, dst_w * 4,
                                      fbmem +
                                      y_off * pcam->display_pinfo.stride +
                                      x_off * 2,
                                      pcam->display_pinfo.stride,
                                      dst_w, dst_h);

      default:
        return -ENOTSUP;
    }
#else
  FAR uint32_t *pbuf;

  pbuf = (FAR uint32_t *)pcam->bufs[buf->index];
  vinfo("show image from %p: %" PRIx32 " %" PRIx32, pbuf, pbuf[0], pbuf[1]);
  return 0;
#endif
}

/****************************************************************************
 * Name: nxcamera_opendevice
 *
 *   nxcamera_opendevice() tries to open the preferred devices as specified.
 *
 * Return:
 *    OK        if compatible device opened (searched or preferred)
 *    -ENODEV   if no compatible device opened.
 *    -ENOENT   if preferred device couldn't be opened.
 *
 ****************************************************************************/

static int nxcamera_opendevice(FAR struct nxcamera_s *pcam)
{
  int errcode;

  if (pcam->capturedev[0] != '\0')
    {
      pcam->capture_fd = open(pcam->capturedev, O_RDWR);
      if (pcam->capture_fd == -1)
        {
          errcode = errno;
          DEBUGASSERT(errcode > 0);

          verr("ERROR: Failed to open pcam->capturedev %d\n", -errcode);
          return -errcode;
        }

      if (pcam->displaydev[0] != '\0')
        {
          pcam->display_fd = open(pcam->displaydev, O_RDWR);
          if (pcam->display_fd == -1)
            {
              errcode = errno;
              DEBUGASSERT(errcode > 0);

              close(pcam->capture_fd);
              pcam->capture_fd = -1;
              verr("ERROR: Failed to open pcam->displaydev %d\n", -errcode);
              return -errcode;
            }

          errcode = ioctl(pcam->display_fd, FBIOGET_PLANEINFO,
                          ((uintptr_t)&pcam->display_pinfo));

          if (errcode == OK)
            {
              pcam->display_pinfo.fbmem = mmap(NULL,
                                               pcam->display_pinfo.fblen,
                                               PROT_READ | PROT_WRITE,
                                               MAP_SHARED | MAP_FILE,
                                               pcam->display_fd,
                                               0);
            }

          if (errcode < 0 || pcam->display_pinfo.fbmem == MAP_FAILED)
            {
              errcode = errno;
              close(pcam->capture_fd);
              close(pcam->display_fd);
              verr("ERROR: ioctl(FBIOGET_PLANEINFO) failed: %d\n", -errcode);
              return -errcode;
            }

          memset(pcam->display_pinfo.fbmem, 0, pcam->display_pinfo.fblen);

          return OK;
        }
      else
        {
          /* File output mode: no display device needed */

          if (pcam->videopath[0] != '\0' ||
              pcam->imagepath[0] != '\0')
            {
              return OK;
            }

          return -ENOTSUP;
        }
    }

  return -ENODEV;
}

/****************************************************************************
 * Name: nxcameraer_jointhread
 ****************************************************************************/

static void nxcamera_jointhread(FAR struct nxcamera_s *pcam)
{
  FAR void *value;
  int id = 0;

  if (gettid() == pcam->loop_id)
    {
      return;
    }

  pthread_mutex_lock(&pcam->mutex);

  if (pcam->loop_id > 0)
    {
      id = pcam->loop_id;
      pcam->loop_id = 0;
    }

  pthread_mutex_unlock(&pcam->mutex);

  if (id > 0)
    {
      pthread_join(id, &value);
    }
}

/****************************************************************************
 * Name: nxcamera_loopthread
 *
 *  This is the thread that streams the video and handles video controls.
 *
 ****************************************************************************/

static void *nxcamera_loopthread(pthread_addr_t pvarg)
{
  FAR struct nxcamera_s   *pcam = (FAR struct nxcamera_s *)pvarg;
  unsigned int            prio;
  ssize_t                 size;
  struct video_msg_s      msg;
  bool                    streaming = true;
  int                     output_fd = -1;
  int                     i;
  int                     ret;
  struct v4l2_buffer      buf;
  uint32_t                type = V4L2_BUF_TYPE_VIDEO_CAPTURE;

  vinfo("Entry\n");
  memset(&buf, 0, sizeof(buf));
  for (i = 0; i < pcam->nbuffers; i++)
    {
      buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
      buf.memory = V4L2_MEMORY_MMAP;
      buf.index = i;
      ret = ioctl(pcam->capture_fd, VIDIOC_QBUF, (uintptr_t)&buf);
      if (ret < 0)
        {
          verr("VIDIOC_QBUF failed: %d\n", ret);
          goto err_out;
        }
    }

  /* VIDIOC_STREAMON start stream */

  ret = ioctl(pcam->capture_fd, VIDIOC_STREAMON, (uintptr_t)&type);
  if (ret < 0)
    {
      verr("VIDIOC_STREAMON failed: %d\n", ret);
      goto err_out;
    }
  else
    {
      pcam->loopstate = NXCAMERA_STATE_STREAMING;
    }

  /* Loop until we specifically break. streaming == true means that we are
   * still looping waiting for the stream to complete.  All of the data
   * may have been sent, but the stream is not complete until we get
   * VIDEO_MSG_STOP message
   *
   * The normal protocol for looping errors detected by the video driver
   * is as follows:
   *
   * (1) The video driver will indicated the error by returning a negated
   *     error value when the next buffer is enqueued.  The upper level
   *     then knows that this buffer was not queued.
   * (2) The video driver must return all queued buffers using the
   *     VIDEO_MSG_DEQUEUE message.
   */

  /* Open output file before the loop (video mode uses append) */

  if (pcam->videopath[0] != '\0')
    {
      output_fd = open(pcam->videopath,
                       O_WRONLY | O_CREAT | O_APPEND, 0644);
    }
  else if (pcam->imagepath[0] != '\0')
    {
      output_fd = open(pcam->imagepath,
                       O_WRONLY | O_CREAT | O_TRUNC, 0644);
    }

  vinfo("output_fd=%d videopath=%s imagepath=%s\n",
        output_fd, pcam->videopath, pcam->imagepath);

  while (streaming)
    {
      size = mq_receive(pcam->mq, (FAR char *)&msg, sizeof(msg), &prio);

      /* Validate a message was received */

      if (size == sizeof(msg))
        {
          /* Perform operation based on message id */

          vinfo("message received size %zd id%d\n", size, msg.msg_id);
          switch (msg.msg_id)
            {
              /* Someone wants to stop the stream. */

              case VIDEO_MSG_STOP:

                /* Send a stop message to the device */

                vinfo("Stopping looping\n");
                ioctl(pcam->capture_fd, VIDIOC_STREAMOFF, (uintptr_t)&type);
                streaming = false;
                goto err_out;

              /* Unknown / unsupported message ID */

              default:
                break;
            }
        }

      ret = ioctl(pcam->capture_fd, VIDIOC_DQBUF, (uintptr_t)&buf);
      if (ret < 0)
        {
          verr("Fail DQBUF %d\n", errno);
          goto err_out;
        }

      if (buf.index >= pcam->nbuffers)
        {
          verr("Invalid buf.index %" PRIu32 "\n", buf.index);
          goto err_out;
        }

      /* Write frame to file if output file is configured */

      if (output_fd >= 0)
        {
          uint32_t frame_size;

          frame_size = buf.bytesused > 0 ?
                       buf.bytesused : pcam->buf_sizes[buf.index];

          ret = write(output_fd, pcam->bufs[buf.index], frame_size);
          if (ret != frame_size)
            {
              verr("write failed: ret=%d frame_size=%" PRIu32
                   " errno=%d\n", ret, frame_size, errno);
            }

          /* Stop after max_frames if specified (0=unlimited) */

          if (pcam->max_frames > 0)
            {
              pcam->max_frames--;
              if (pcam->max_frames == 0)
                {
                  streaming = false;
                  continue;
                }
            }
        }
      else
        {
          ret = show_image(pcam, &buf);
          if (ret < 0)
            {
              verr("Fail to show image %d\n", -ret);
              goto err_out;
            }

          if (pcam->display_pinfo.yres_virtual >
              pcam->display_vinfo.yres)
            {
              pan_display(pcam->display_fd,
                          &pcam->display_pinfo);
            }
        }

      ret = ioctl(pcam->capture_fd, VIDIOC_QBUF, (uintptr_t)&buf);
      if (ret < 0)
        {
          verr("Fail QBUF %d\n", errno);
          goto err_out;
        }
    }

  /* Release our video buffers and unregister / release the device */

err_out:
  vinfo("Clean-up and exit\n");

  /* Close output file if open */

  if (output_fd >= 0)
    {
      close(output_fd);
    }

  /* Cleanup */

  pthread_mutex_lock(&pcam->mutex);  /* Lock the mutex */

  /* The display mapping is taken per stream, so release this one before
   * the next stream re-maps it.
   */

  if (pcam->display_pinfo.fbmem != NULL &&
      pcam->display_pinfo.fbmem != MAP_FAILED)
    {
      munmap(pcam->display_pinfo.fbmem, pcam->display_pinfo.fblen);
      pcam->display_pinfo.fbmem = NULL;
    }

  close(pcam->display_fd);           /* Close the display device */
  close(pcam->capture_fd);           /* Close the capture device */
  pcam->display_fd = -1;             /* Mark display device as closed */
  pcam->capture_fd = -1;             /* Mark capture device as closed */
  mq_close(pcam->mq);                /* Close the message queue */
  mq_unlink(pcam->mqname);           /* Unlink the message queue */
  pcam->loopstate = NXCAMERA_STATE_IDLE;
  for (i = 0; i < pcam->nbuffers; i++)
    {
      munmap(pcam->bufs[i], pcam->buf_sizes[i]);
    }

  free(pcam->bufs);
  free(pcam->buf_sizes);
  pcam->bufs      = NULL;
  pcam->buf_sizes = NULL;
  pcam->nbuffers  = 0;
  pthread_mutex_unlock(&pcam->mutex);     /* Unlock the mutex */

  /* Drop the reference nxcamera_stream() took for this thread */

  nxcamera_release(pcam);

  vinfo("Exit\n");

  return NULL;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: nxcamera_setdevice
 *
 *   nxcamera_setdevice() sets the preferred video device to use with the
 *   provided nxcamera context.
 *
 ****************************************************************************/

int nxcamera_setdevice(FAR struct nxcamera_s *pcam,
                       FAR const char *device)
{
  int                    temp_fd;
  struct v4l2_capability caps;

  DEBUGASSERT(pcam != NULL);
  DEBUGASSERT(device != NULL);

  /* Try to open the device */

  temp_fd = open(device, O_RDWR);
  if (temp_fd == -1)
    {
      /* Error opening the device */

      return -errno;
    }

  /* Validate it's a video device by issuing an VIDIOC_QUERYCAP ioctl */

  if (ioctl(temp_fd, VIDIOC_QUERYCAP, (uintptr_t)&caps) != OK)
    {
      /* Not a video device! */

      close(temp_fd);
      return -errno;
    }

  /* Close the file */

  close(temp_fd);

  /* Save the path of the preferred device */

  if ((caps.capabilities & V4L2_CAP_VIDEO_CAPTURE) == 0)
    {
      return -ENODEV;
    }

  strlcpy(pcam->capturedev, device, sizeof(pcam->capturedev));
  return OK;
}

/****************************************************************************
 * Name: nxcamera_setfb
 *
 *   nxcamera_setfb() sets the output framebuffer device to use with the
 *   provided nxcamera context.
 *
 ****************************************************************************/

int nxcamera_setfb(FAR struct nxcamera_s *pcam, FAR const char *device)
{
  int temp_fd;

  DEBUGASSERT(pcam != NULL);
  DEBUGASSERT(device != NULL);

  /* Try to open the device */

  temp_fd = open(device, O_RDWR);
  if (temp_fd == -1)
    {
      /* Error opening the device */

      return -errno;
    }

  /* Validate it's a fb device by issuing an FBIOGET_VIDEOINFO ioctl */

  if (ioctl(temp_fd, FBIOGET_VIDEOINFO,
            (uintptr_t)&pcam->display_vinfo) != OK)
    {
      /* Not an Video device! */

      close(temp_fd);
      return -errno;
    }

  /* Close the file */

  close(temp_fd);

  if (pcam->display_vinfo.nplanes == 0)
    {
      return -ENODEV;
    }

  /* Save the path of the framebuffer device */

  strlcpy(pcam->displaydev, device, sizeof(pcam->displaydev));
  return OK;
}

/****************************************************************************
 * Name: nxcamera_setfile
 *
 *   nxcamera_setfile() sets the output file path to use with the provided
 *   nxcamera context.
 *
 ****************************************************************************/

int nxcamera_setfile(FAR struct nxcamera_s *pcam, FAR const char *pfile,
                     bool isimage)
{
  int temp_fd;

  DEBUGASSERT(pcam != NULL);
  DEBUGASSERT(pfile != NULL);

  /* Try to open the file */

  temp_fd = open(pfile, O_CREAT | O_RDWR, 0644);
  if (temp_fd == -1)
    {
      /* Error opening the file */

      return -errno;
    }

  /* Close the file */

  close(temp_fd);

  /* Save the path of the output file */

  if (isimage)
    {
      strlcpy(pcam->imagepath, pfile, sizeof(pcam->imagepath));
    }
  else
    {
      strlcpy(pcam->videopath, pfile, sizeof(pcam->videopath));
    }

  return OK;
}

/****************************************************************************
 * Name: nxcamera_stop
 *
 *   nxcamera_stop() stops the current playback to loop and closes the
 *   file and the associated device.
 *
 * Input:
 *   pcam    Pointer to the initialized looper context
 *
 ****************************************************************************/

int nxcamera_stop(FAR struct nxcamera_s *pcam)
{
  struct video_msg_s term_msg;

  DEBUGASSERT(pcam != NULL);

  /* Validate we are not in IDLE state */

  pthread_mutex_lock(&pcam->mutex);          /* Lock the mutex */
  if (pcam->loopstate == NXCAMERA_STATE_IDLE)
    {
      pthread_mutex_unlock(&pcam->mutex);    /* Unlock the mutex */
      return OK;
    }

  /* Notify the stream thread that it needs to cancel the stream */

  term_msg.msg_id = VIDEO_MSG_STOP;
  term_msg.u.data = 0;
  mq_send(pcam->mq, (FAR const char *)&term_msg, sizeof(term_msg),
          CONFIG_NXCAMERA_MSG_PRIO);

  pthread_mutex_unlock(&pcam->mutex);

  /* Join the thread.  The thread will do all the cleanup. */

  nxcamera_jointhread(pcam);

  return OK;
}

/****************************************************************************
 * Name: nxcamera_stream
 *
 *   nxcamera_stream() tries to capture and then display the raw data using
 *   the Video system. If a capture device is specified, it will try to use
 *   that device.
 *
 * Input:
 *   pcam    Pointer to the initialized Looper context
 *   width      Capture frame width
 *   height     Capture frame height
 *   framerate  Capture frame rate
 *   format     Capture frame pixel format
 *
 * Returns:
 *   OK         Video is being looped
 *   -EBUSY     Capture device is busy
 *   -ENOSYS    No supported video format found
 *   -ENODEV    No video capture or framebuffer device suitable
 *
 ****************************************************************************/

int nxcamera_stream(FAR struct nxcamera_s *pcam,
                    uint16_t width, uint16_t height,
                    uint32_t framerate, uint32_t format)
{
  struct mq_attr             attr;
  struct sched_param         sparam;
  pthread_attr_t             tattr;
  int                        ret;
  int                        i;
  struct v4l2_buffer         buf;
  struct v4l2_requestbuffers req;
  struct v4l2_streamparm     param;
  bool                       thread_ref = false;
  bool                       mq_created = false;
  bool                       bufs_alloc = false;

  DEBUGASSERT(pcam != NULL);

  pthread_mutex_lock(&pcam->mutex);          /* Lock the mutex */
  if (pcam->loopstate != NXCAMERA_STATE_IDLE)
    {
      pthread_mutex_unlock(&pcam->mutex);    /* Unlock the mutex */
      return -EBUSY;
    }

  pthread_mutex_unlock(&pcam->mutex);    /* Unlock the mutex */

  vinfo("==============================\n");
  vinfo("streaming video\n");
  vinfo("==============================\n");

  /* Try to open the device */

  ret = nxcamera_opendevice(pcam);
  if (ret < 0)
    {
      /* Error opening the device */

      verr("ERROR: nxcamera_opendevice failed: %d\n", ret);
      return ret;
    }

  /* VIDIOC_S_FMT set format */

  pcam->fmt.type                = V4L2_BUF_TYPE_VIDEO_CAPTURE;
  pcam->fmt.fmt.pix.width       = width;
  pcam->fmt.fmt.pix.height      = height;
  pcam->fmt.fmt.pix.field       = V4L2_FIELD_ANY;
  pcam->fmt.fmt.pix.pixelformat = format;

  ret = ioctl(pcam->capture_fd, VIDIOC_S_FMT, (uintptr_t)&pcam->fmt);
  if (ret < 0)
    {
      ret = -errno;
      verr("VIDIOC_S_FMT failed: %d\n", ret);
      goto err_out;
    }

  memset(&param, 0, sizeof(param));
  param.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
  param.parm.capture.timeperframe.denominator = framerate;
  param.parm.capture.timeperframe.numerator = 1;
  ret = ioctl(pcam->capture_fd, VIDIOC_S_PARM, (uintptr_t)&param);
  if (ret < 0)
    {
      ret = -errno;
      verr("VIDIOC_S_PARM failed: %d\n", ret);
      goto err_out;
    }

  /* VIDIOC_REQBUFS initiate user pointer I/O */

  memset(&req, 0, sizeof(req));
  req.type   = V4L2_BUF_TYPE_VIDEO_CAPTURE;
  req.memory = V4L2_MEMORY_MMAP;
  req.count  = CONFIG_VIDEO_REQBUFS_COUNT_MAX;

  ret = ioctl(pcam->capture_fd, VIDIOC_REQBUFS, (uintptr_t)&req);
  if (ret < 0)
    {
      ret = -errno;
      verr("VIDIOC_REQBUFS failed: %d\n", ret);
      goto err_out;
    }

  if (req.count < 2)
    {
      verr("VIDIOC_REQBUFS failed: not enough buffers\n");
      ret = -ENOMEM;
      goto err_out;
    }

  pcam->nbuffers  = req.count;
  pcam->bufs      = calloc(req.count, sizeof(*pcam->bufs));
  pcam->buf_sizes = calloc(req.count, sizeof(*pcam->buf_sizes));
  bufs_alloc      = true;
  if (pcam->bufs == NULL || pcam->buf_sizes == NULL)
    {
      verr("Cannot allocate buffer pointers\n");
      ret = -ENOMEM;
      goto err_out;
    }

  /* VIDIOC_QBUF enqueue buffer */

  for (i = 0; i < req.count; i++)
    {
      memset(&buf, 0, sizeof(buf));
      buf.type   = req.type;
      buf.memory = V4L2_MEMORY_MMAP;
      buf.index  = i;
      ret = ioctl(pcam->capture_fd, VIDIOC_QUERYBUF, (uintptr_t)&buf);
      if (ret < 0)
        {
          ret = -errno;
          verr("VIDIOC_QUERYBUF failed: %d\n", ret);
          goto err_out;
        }

      pcam->bufs[i] = mmap(NULL, buf.length,
                           PROT_READ | PROT_WRITE, MAP_SHARED,
                           pcam->capture_fd, buf.m.offset);
      if (pcam->bufs[i] == MAP_FAILED)
        {
          ret = -errno;
          verr("MMAP failed\n");
          goto err_out;
        }

      pcam->buf_sizes[i] = buf.length;
    }

  /* Create a message queue for the loopthread */

  memset(&attr, 0, sizeof(attr));
  attr.mq_maxmsg  = 8;
  attr.mq_msgsize = sizeof(struct video_msg_s);

  snprintf(pcam->mqname, sizeof(pcam->mqname), "/tmp/%lx",
           (unsigned long)((uintptr_t)pcam) & 0xffffffff);

  pcam->mq = mq_open(pcam->mqname, O_RDWR | O_CREAT | O_NONBLOCK, 0644,
                     &attr);
  if (pcam->mq == (mqd_t)-1)
    {
      /* Unable to open message queue! */

      ret = -errno;
      verr("ERROR: mq_open failed: %d\n", ret);
      goto err_out;
    }

  mq_created = true;

  /* Check if there was a previous thread and join it if there was
   * to perform clean-up.
   */

  nxcamera_jointhread(pcam);

  pthread_attr_init(&tattr);
  sparam.sched_priority = sched_get_priority_max(SCHED_FIFO) - 9;
  pthread_attr_setschedparam(&tattr, &sparam);
  pthread_attr_setstacksize(&tattr, CONFIG_NXCAMERA_LOOPTHREAD_STACKSIZE);

  /* Add a reference count to the looper for the thread and start the
   * thread.  We increment for the thread to avoid thread start-up
   * race conditions.
   */

  nxcamera_reference(pcam);
  thread_ref = true;
  ret = pthread_create(&pcam->loop_id, &tattr, nxcamera_loopthread,
                       (pthread_addr_t)pcam);
  pthread_attr_destroy(&tattr);
  if (ret != OK)
    {
      ret = -ret;
      verr("ERROR: Failed to create loopthread: %d\n", ret);
      goto err_out;
    }

  /* Name the thread */

  pthread_setname_np(pcam->loop_id, "nxcameraloop");
  return OK;

err_out:

  /* Only the mappings and arrays this call allocated are released here. */

  if (bufs_alloc)
    {
      if (pcam->bufs != NULL)
        {
          for (i = 0; i < pcam->nbuffers; i++)
            {
              if (pcam->bufs[i] != NULL && pcam->bufs[i] != MAP_FAILED)
                {
                  munmap(pcam->bufs[i], pcam->buf_sizes[i]);
                }
            }
        }

      free(pcam->bufs);
      free(pcam->buf_sizes);
      pcam->bufs = NULL;
      pcam->buf_sizes = NULL;
      pcam->nbuffers = 0;
    }

  if (mq_created)
    {
      mq_close(pcam->mq);
      mq_unlink(pcam->mqname);
      pcam->mq = (mqd_t)-1;
    }

  if (thread_ref)
    {
      pthread_mutex_lock(&pcam->mutex);
      pcam->crefs--;
      pthread_mutex_unlock(&pcam->mutex);
    }

  if (pcam->display_pinfo.fbmem != NULL &&
      pcam->display_pinfo.fbmem != MAP_FAILED)
    {
      munmap(pcam->display_pinfo.fbmem, pcam->display_pinfo.fblen);
      pcam->display_pinfo.fbmem = NULL;
    }

  if (pcam->display_fd >= 0)
    {
      close(pcam->display_fd);
      pcam->display_fd = -1;
    }

  if (pcam->capture_fd >= 0)
    {
      close(pcam->capture_fd);
      pcam->capture_fd = -1;
    }

  return ret;
}

/****************************************************************************
 * Name: nxcamera_ioctl
 *
 *   Open the capture device, issue an ioctl, and close.
 *
 ****************************************************************************/

int nxcamera_ioctl(FAR struct nxcamera_s *pcam,
                   int request, unsigned long arg)
{
  bool opened = false;
  int  ret;
  int  fd;

  fd = pcam->capture_fd;
  if (fd < 0)
    {
      fd = open(pcam->capturedev, O_RDWR);
      if (fd < 0)
        {
          return -errno;
        }

      opened = true;
    }

  ret = ioctl(fd, request, arg);
  if (ret < 0)
    {
      ret = -errno;
    }

  if (opened)
    {
      close(fd);
    }

  return ret;
}

/****************************************************************************
 * Name: nxcamera_create
 *
 *   nxcamera_create() allocates and initializes a nxcamera context for
 *   use by further nxcamera operations.  This routine must be called before
 *   to perform the create for proper reference counting.
 *
 * Input Parameters:  None
 *
 * Returned values:
 *   Pointer to the created context or NULL if there was an error.
 *
 ****************************************************************************/

FAR struct nxcamera_s *nxcamera_create(void)
{
  FAR struct nxcamera_s *pcam;
  int err;

  /* Allocate the memory */

  pcam = (FAR struct nxcamera_s *)calloc(1, sizeof(struct nxcamera_s));
  if (pcam == NULL)
    {
      return NULL;
    }

  /* Initialize the context data */

  pcam->loopstate = NXCAMERA_STATE_IDLE;
  pcam->display_fd = -1;
  pcam->capture_fd = -1;
  pcam->crefs = 1;
  err = pthread_mutex_init(&pcam->mutex, NULL);
  if (err)
    {
      verr("ERROR: pthread_mutex_init failed: %d\n", err);
      free(pcam);
      pcam = NULL;
    }

  return pcam;
}

/****************************************************************************
 * Name: nxcamera_release
 *
 *   nxcamera_release() reduces the reference count by one and if it
 *   reaches zero, frees the context.
 *
 * Input Parameters:
 *   pcam    Pointer to the NxCamera context
 *
 * Returned values:    None
 *
 ****************************************************************************/

void nxcamera_release(FAR struct nxcamera_s *pcam)
{
  int      refcount;

  /* Check if there was a previous thread and join it if there was */

  nxcamera_jointhread(pcam);

  /* Lock the mutex */

  pthread_mutex_lock(&pcam->mutex);

  /* Reduce the reference count */

  refcount = pcam->crefs--;
  pthread_mutex_unlock(&pcam->mutex);

  /* If the ref count *was* one, then free the context */

  if (refcount == 1)
    {
#ifdef CONFIG_LIBYUV
      free(pcam->conv_buf);
      free(pcam->scale_buf);
#endif
      pthread_mutex_destroy(&pcam->mutex);
      free(pcam);
    }
}

/****************************************************************************
 * Name: nxcamera_reference
 *
 *   nxcamera_reference() increments the reference count by one.
 *
 * Input Parameters:
 *   pcam    Pointer to the NxCamera context
 *
 * Returned values:    None
 *
 ****************************************************************************/

void nxcamera_reference(FAR struct nxcamera_s *pcam)
{
  /* Lock the mutex */

  pthread_mutex_lock(&pcam->mutex);

  /* Increment the reference count */

  pcam->crefs++;
  pthread_mutex_unlock(&pcam->mutex);
}
