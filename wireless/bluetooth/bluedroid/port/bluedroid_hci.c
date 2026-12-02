/****************************************************************************
 * apps/wireless/bluetooth/bluedroid/port/bluedroid_hci.c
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

/* The HCI transport of the stack: H4 packets over a character device.  The
 * stack hands whole packets, H4 type byte first, to send(); a thread reads
 * the device, cuts the byte stream into packets by their headers and hands
 * each to the stack, which copies it.  It does so under rxlock: when the
 * stack closes its HCI layer it registers empty callbacks, and returns
 * only once no packet is being handed over (patches/0005-*).
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <syslog.h>
#include <sys/file.h>
#include <sys/param.h>
#include <termios.h>
#include <unistd.h>

#include <nuttx/wireless/bluetooth/bt_uart.h>

#include "esp_bluedroid_hci.h"
#include "bluedroid_hci.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define HCI_EVT_CMD_COMPLETE      0x0e
#define HCI_READ_LOCAL_VERSION    0x1001

/* The largest packet taken from the controller: an ACL packet of 1021
 * bytes (BR/EDR 3-DH5) with room to spare.  Larger ones are dropped.
 */

#define HCI_RXBUF_SIZE            (1 + 4 + 1024)

/* How often the reader checks whether it must stop */

#define HCI_POLL_MS               200

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct bluedroid_hci_s
{
  int fd;
  bool running;                         /* The reader must go on */
  bool started;                         /* The reader exists */
  pthread_t reader;
  pthread_mutex_t txlock;               /* Serializes send() */
  pthread_mutex_t rxlock;               /* Guards callbacks while used */
  esp_bluedroid_hci_driver_callbacks_t callbacks;
  struct bluedroid_hci_version_s version;
  bool has_version;                     /* version holds an answer */
  uint8_t rxbuf[HCI_RXBUF_SIZE];
};

/****************************************************************************
 * Private Function Prototypes
 ****************************************************************************/

static void hci_send(FAR uint8_t *data, uint16_t len);
static bool hci_send_available(void);
static esp_err_t
hci_register(FAR const esp_bluedroid_hci_driver_callbacks_t *callbacks);

/****************************************************************************
 * Private Data
 ****************************************************************************/

static struct bluedroid_hci_s g_hci =
{
  .fd     = -1,
  .txlock = PTHREAD_MUTEX_INITIALIZER,
  .rxlock = PTHREAD_MUTEX_INITIALIZER,
};

static const esp_bluedroid_hci_driver_operations_t g_hci_ops =
{
  .send                   = hci_send,
  .check_send_available   = hci_send_available,
  .register_host_callback = hci_register,
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/* Read exactly len bytes.  Returns 0, or -1 when the reader must stop. */

static int hci_read(FAR uint8_t *buf, size_t len)
{
  struct pollfd pfd;
  ssize_t nread;
  bool reported = false;
  int ret;

  while (len > 0)
    {
      if (!g_hci.running)
        {
          return -1;
        }

      pfd.fd      = g_hci.fd;
      pfd.events  = POLLIN;
      pfd.revents = 0;
      ret = poll(&pfd, 1, HCI_POLL_MS);
      if (ret == 0 || (ret < 0 && errno == EINTR))
        {
          continue;
        }

      nread = ret > 0 ? read(g_hci.fd, buf, len) : -1;
      if (nread > 0)
        {
          buf += nread;
          len -= nread;
          continue;
        }

      if (nread < 0 && (errno == EINTR || errno == EAGAIN))
        {
          continue;
        }

      /* End of file or an error: the device went away.  Wait for it to
       * come back rather than spin.
       */

      if (!reported)
        {
          syslog(LOG_ERR, "bluedroid: HCI read: %d\n",
                 nread < 0 ? errno : 0);
          reported = true;
        }

      usleep(HCI_POLL_MS * 1000);
    }

  return 0;
}

/* Keep the controller's answer to Read Local Version Information:
 * 04 0e len ncmd opcode(2) status hci_ver hci_rev(2) lmp_ver manuf(2)
 * lmp_subver(2).
 */

static void hci_check_version(FAR const uint8_t *buf, size_t len)
{
  if (len >= 15 && buf[0] == H4_EVT && buf[1] == HCI_EVT_CMD_COMPLETE &&
      (buf[4] | (buf[5] << 8)) == HCI_READ_LOCAL_VERSION && buf[6] == 0)
    {
      g_hci.version.hci_version    = buf[7];
      g_hci.version.hci_revision   = buf[8] | (buf[9] << 8);
      g_hci.version.lmp_version    = buf[10];
      g_hci.version.manufacturer   = buf[11] | (buf[12] << 8);
      g_hci.version.lmp_subversion = buf[13] | (buf[14] << 8);
      g_hci.has_version            = true;
    }
}

static FAR void *hci_reader(FAR void *arg)
{
  FAR uint8_t *buf = g_hci.rxbuf;
  size_t hdrlen;
  size_t len;

  UNUSED(arg);

  while (hci_read(buf, 1) == 0)
    {
      switch (buf[0])
        {
          case H4_ACL:
          case H4_ISO:
            hdrlen = 4;
            break;

          case H4_SCO:
            hdrlen = 3;
            break;

          case H4_EVT:
            hdrlen = 2;
            break;

          default:
            syslog(LOG_WARNING, "bluedroid: HCI: bad packet type %02x\n",
                   buf[0]);
            continue;
        }

      if (hci_read(&buf[1], hdrlen) < 0)
        {
          break;
        }

      switch (buf[0])
        {
          case H4_ACL:
            len = buf[3] | (buf[4] << 8);
            break;

          case H4_ISO:
            len = (buf[3] | (buf[4] << 8)) & 0x3fff;
            break;

          case H4_SCO:
            len = buf[3];
            break;

          default:
            len = buf[2];
            break;
        }

      if (1 + hdrlen + len > HCI_RXBUF_SIZE)
        {
          /* Too large: read it, and drop it */

          syslog(LOG_WARNING, "bluedroid: HCI: %zu-byte packet dropped\n",
                 len);
          while (len > 0)
            {
              size_t n = MIN(len, HCI_RXBUF_SIZE);

              if (hci_read(buf, n) < 0)
                {
                  return NULL;
                }

              len -= n;
            }

          continue;
        }

      if (hci_read(&buf[1 + hdrlen], len) < 0)
        {
          break;
        }

      pthread_mutex_lock(&g_hci.rxlock);
      hci_check_version(buf, 1 + hdrlen + len);
      if (g_hci.callbacks.notify_host_recv != NULL)
        {
          g_hci.callbacks.notify_host_recv(buf, 1 + hdrlen + len);
        }

      pthread_mutex_unlock(&g_hci.rxlock);
    }

  return NULL;
}

static void hci_send(FAR uint8_t *data, uint16_t len)
{
  ssize_t nwritten;

  pthread_mutex_lock(&g_hci.txlock);
  while (len > 0)
    {
      nwritten = write(g_hci.fd, data, len);
      if (nwritten < 0)
        {
          if (errno == EINTR || errno == EAGAIN)
            {
              continue;
            }

          syslog(LOG_ERR, "bluedroid: HCI write: %d\n", errno);
          break;
        }

      data += nwritten;
      len  -= nwritten;
    }

  pthread_mutex_unlock(&g_hci.txlock);
}

/* Writes block until the device takes the bytes: always available */

static bool hci_send_available(void)
{
  return true;
}

/* The stack registers its callbacks when its HCI layer opens, and empty
 * ones when it closes.  Taking rxlock waits for a packet being handed
 * over.  The reader starts with the first callbacks.
 */

static esp_err_t
hci_register(FAR const esp_bluedroid_hci_driver_callbacks_t *callbacks)
{
  struct sched_param param;
  pthread_attr_t attr;
  int ret;

  pthread_mutex_lock(&g_hci.rxlock);
  g_hci.callbacks = *callbacks;
  pthread_mutex_unlock(&g_hci.rxlock);

  if (g_hci.started || callbacks->notify_host_recv == NULL)
    {
      return ESP_OK;
    }

  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, CONFIG_BLUEDROID_STACKSIZE_MIN);
  pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED);
  param.sched_priority = CONFIG_BLUEDROID_PRIORITY;
  pthread_attr_setschedparam(&attr, &param);

  g_hci.running = true;
  ret = pthread_create(&g_hci.reader, &attr, hci_reader, NULL);
  pthread_attr_destroy(&attr);
  if (ret != 0)
    {
      g_hci.running = false;
      syslog(LOG_ERR, "bluedroid: cannot create the HCI reader: %d\n", ret);
      return ESP_FAIL;
    }

  pthread_setname_np(g_hci.reader, "bt_hci_rx");
  g_hci.started = true;
  return ESP_OK;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int bluedroid_hci_attach(FAR const char *devpath)
{
  struct termios tio;
  esp_err_t err;
  int fd;

  if (g_hci.fd >= 0)
    {
      return -EBUSY;
    }

  if (devpath == NULL)
    {
      devpath = CONFIG_BLUEDROID_HCI_DEVICE;
    }

  fd = open(devpath, O_RDWR | O_NOCTTY | O_CLOEXEC);
  if (fd < 0)
    {
      return -errno;
    }

  /* One stack for each controller: a second program on the device takes
   * packets of the first.  A kernel without file locks gives no check.
   */

  if (flock(fd, LOCK_EX | LOCK_NB) < 0 &&
      (errno == EAGAIN || errno == EACCES || errno == EWOULDBLOCK))
    {
      close(fd);
      return -EBUSY;
    }

  /* A terminal carries bytes as they are; what it holds is stale. */

  if (tcgetattr(fd, &tio) == 0)
    {
      cfmakeraw(&tio);
      tcsetattr(fd, TCSANOW, &tio);
      tcflush(fd, TCIFLUSH);
    }

  g_hci.fd          = fd;
  g_hci.has_version = false;
  err = esp_bluedroid_attach_hci_driver(&g_hci_ops);
  if (err != ESP_OK)
    {
      g_hci.fd = -1;
      close(fd);
      return err == ESP_ERR_INVALID_STATE ? -EBUSY : -EINVAL;
    }

  return 0;
}

void bluedroid_hci_detach(void)
{
  if (g_hci.fd < 0)
    {
      return;
    }

  esp_bluedroid_detach_hci_driver();
  if (g_hci.started)
    {
      g_hci.running = false;
      pthread_join(g_hci.reader, NULL);
      g_hci.started = false;
    }

  pthread_mutex_lock(&g_hci.rxlock);
  memset(&g_hci.callbacks, 0, sizeof(g_hci.callbacks));
  pthread_mutex_unlock(&g_hci.rxlock);
  close(g_hci.fd);
  g_hci.fd = -1;
}

int bluedroid_hci_version(FAR struct bluedroid_hci_version_s *version)
{
  int ret = -ENODATA;

  pthread_mutex_lock(&g_hci.rxlock);
  if (g_hci.has_version)
    {
      *version = g_hci.version;
      ret = 0;
    }

  pthread_mutex_unlock(&g_hci.rxlock);
  return ret;
}
