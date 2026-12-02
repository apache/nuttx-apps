/****************************************************************************
 * apps/wireless/bluetooth/bluedroid/bluedroid_main.c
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

/* bluedroid [-d device] [play <address> [seconds]]
 *
 * Start the stack on the controller behind the device
 * (CONFIG_BLUEDROID_HCI_DEVICE by default) and show the controller's
 * version and address, read by the stack when it starts, and the stack's
 * local name.  With "play", also connect to an A2DP sink (headphones,
 * speaker), pairing with it if needed, and play a short melody to it.
 * Then stop the stack.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <errno.h>
#include <inttypes.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/param.h>

#include "esp_bt_device.h"
#include "esp_bt_main.h"
#ifdef CONFIG_BLUEDROID_CLASSIC
#  include "esp_gap_bt_api.h"
#endif
#ifdef CONFIG_BLUEDROID_A2DP
#  include "esp_a2dp_api.h"
#  include "esp_a2dp_legacy_api.h"
#  include "esp_avrc_api.h"
#endif

#include "bluedroid_hci.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define WAIT_SECONDS              30      /* For each step of "play" */
#define PLAY_RATE                 44100   /* The stack's PCM: 16 bits, stereo */
#define NOTE_SAMPLES              (PLAY_RATE / 4)

/****************************************************************************
 * Private Data
 ****************************************************************************/

/* What the stack's callbacks report, for main() to wait on */

#ifdef CONFIG_BLUEDROID_CLASSIC
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cond = PTHREAD_COND_INITIALIZER;
static bool g_name_done;
static char g_name[ESP_BT_GAP_MAX_BDNAME_LEN + 1];
#endif

#ifdef CONFIG_BLUEDROID_A2DP
static int g_prof_state = -1;           /* The last esp_a2d_init_state_t */
static int g_conn_state = ESP_A2D_CONNECTION_STATE_DISCONNECTED;
static esp_a2d_media_ctrl_t g_ack_cmd = ESP_A2D_MEDIA_CTRL_NONE;
static int g_ack_status;

/* One period of a sine wave, and the melody's notes as a step through it
 * per sample, in 1/1024 of an entry (A4 C#5 E5 A5 E5 C#5 A4).
 */

static const int16_t g_sine[64] =
{
  0, 784, 1561, 2322, 3061, 3771, 4445, 5075, 5657, 6184, 6652, 7055,
  7391, 7656, 7846, 7961, 8000, 7961, 7846, 7656, 7391, 7055, 6652,
  6184, 5657, 5075, 4445, 3771, 3061, 2322, 1561, 784, 0, -784, -1561,
  -2322, -3061, -3771, -4445, -5075, -5657, -6184, -6652, -7055, -7391,
  -7656, -7846, -7961, -8000, -7961, -7846, -7656, -7391, -7055, -6652,
  -6184, -5657, -5075, -4445, -3771, -3061, -2322, -1561, -784
};

static const uint32_t g_notes[] =
{
  440, 554, 659, 880, 659, 554, 440
};

static uint32_t g_phase;                /* In 1/1024 of an entry */
static uint32_t g_sample;
#endif

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/* Wait until what *cond points to is true, for at most WAIT_SECONDS */

#ifdef CONFIG_BLUEDROID_CLASSIC
static bool wait_for(FAR volatile bool *cond)
{
  struct timespec abstime;
  int ret = 0;

  clock_gettime(CLOCK_REALTIME, &abstime);
  abstime.tv_sec += WAIT_SECONDS;

  pthread_mutex_lock(&g_lock);
  while (!*cond && ret != ETIMEDOUT)
    {
      ret = pthread_cond_timedwait(&g_cond, &g_lock, &abstime);
    }

  pthread_mutex_unlock(&g_lock);
  return *cond;
}

static void signal_change(void)
{
  pthread_mutex_lock(&g_lock);
  pthread_cond_broadcast(&g_cond);
  pthread_mutex_unlock(&g_lock);
}
#endif

static void print_addr(FAR const char *what, FAR const uint8_t *addr)
{
  printf("%s: %02x:%02x:%02x:%02x:%02x:%02x\n", what,
         addr[0], addr[1], addr[2], addr[3], addr[4], addr[5]);
}

#ifdef CONFIG_BLUEDROID_CLASSIC
static void gap_callback(esp_bt_gap_cb_event_t event,
                         FAR esp_bt_gap_cb_param_t *param)
{
  switch (event)
    {
      case ESP_BT_GAP_GET_DEV_NAME_CMPL_EVT:
        if (param->get_dev_name_cmpl.status == ESP_BT_STATUS_SUCCESS)
          {
            strlcpy(g_name, param->get_dev_name_cmpl.name,
                    sizeof(g_name));
          }

        g_name_done = true;
        signal_change();
        break;

      /* Secure Simple Pairing: accept (headphones have no display) */

      case ESP_BT_GAP_CFM_REQ_EVT:
        printf("Pairing: confirming %06" PRIu32 "\n",
               param->cfm_req.num_val);
        esp_bt_gap_ssp_confirm_reply(param->cfm_req.bda, true);
        break;

      case ESP_BT_GAP_KEY_NOTIF_EVT:
        printf("Pairing: passkey %06" PRIu32 "\n",
               param->key_notif.passkey);
        break;

      case ESP_BT_GAP_PIN_REQ_EVT:
        {
          esp_bt_pin_code_t pin =
          {
            '0', '0', '0', '0'
          };

          printf("Pairing: legacy, PIN 0000\n");
          esp_bt_gap_pin_reply(param->pin_req.bda, true, 4, pin);
        }
        break;

      case ESP_BT_GAP_AUTH_CMPL_EVT:
        printf("Pairing: %s with %s\n",
               param->auth_cmpl.stat == ESP_BT_STATUS_SUCCESS ?
               "authenticated" : "failed", param->auth_cmpl.device_name);
        break;

      default:
        break;
    }
}
#endif

#ifdef CONFIG_BLUEDROID_A2DP
static void a2d_callback(esp_a2d_cb_event_t event,
                         FAR esp_a2d_cb_param_t *param)
{
  switch (event)
    {
      /* esp_a2d_source_init() and _deinit() only queue the request to the
       * stack's thread: the profile can be used once this event says so.
       */

      case ESP_A2D_PROF_STATE_EVT:
        g_prof_state = param->a2d_prof_stat.init_state;
        break;

      case ESP_A2D_CONNECTION_STATE_EVT:
        printf("A2DP: connection state %d\n", param->conn_stat.state);
        g_conn_state = param->conn_stat.state;
        break;

      case ESP_A2D_AUDIO_STATE_EVT:
        printf("A2DP: audio state %d\n", param->audio_stat.state);
        break;

      case ESP_A2D_MEDIA_CTRL_ACK_EVT:
        g_ack_cmd    = param->media_ctrl_stat.cmd;
        g_ack_status = param->media_ctrl_stat.status;
        break;

      case ESP_A2D_AUDIO_CFG_EVT:
        printf("A2DP: codec type %d configured\n",
               param->audio_cfg.mcc.type);
        break;

      default:
        break;
    }

  signal_change();
}

/* A sink opens the remote control channel (AVRCP) too; nothing is done
 * with it here.
 */

static void avrc_callback(esp_avrc_ct_cb_event_t event,
                          FAR esp_avrc_ct_cb_param_t *param)
{
  UNUSED(event);
  UNUSED(param);
}

/* The stack asks for len bytes of PCM to encode: 16-bit stereo samples */

static int32_t a2d_data(FAR uint8_t *data, int32_t len)
{
  FAR int16_t *pcm = (FAR int16_t *)data;
  int32_t n = len / 4;
  int32_t i;

  for (i = 0; i < n; i++)
    {
      uint32_t note = (g_sample / NOTE_SAMPLES) % nitems(g_notes);
      int16_t value = g_sine[(g_phase >> 10) & 63];

      pcm[2 * i]     = value;
      pcm[2 * i + 1] = value;
      g_phase += g_notes[note] * 64 * 1024 / PLAY_RATE;
      g_sample++;
    }

  return n * 4;
}

static bool media_ctrl(esp_a2d_media_ctrl_t cmd)
{
  bool acked;
  struct timespec abstime;
  int ret = 0;

  pthread_mutex_lock(&g_lock);
  g_ack_cmd = ESP_A2D_MEDIA_CTRL_NONE;
  pthread_mutex_unlock(&g_lock);

  if (esp_a2d_media_ctrl(cmd) != ESP_OK)
    {
      return false;
    }

  clock_gettime(CLOCK_REALTIME, &abstime);
  abstime.tv_sec += WAIT_SECONDS;

  pthread_mutex_lock(&g_lock);
  while (g_ack_cmd != cmd && ret != ETIMEDOUT)
    {
      ret = pthread_cond_timedwait(&g_cond, &g_lock, &abstime);
    }

  acked = g_ack_cmd == cmd &&
          g_ack_status == ESP_A2D_MEDIA_CTRL_ACK_SUCCESS;
  pthread_mutex_unlock(&g_lock);
  return acked;
}

/* Wait until *state, set by a callback, is value */

static bool wait_state(FAR int *state, int value)
{
  struct timespec abstime;
  int ret = 0;

  clock_gettime(CLOCK_REALTIME, &abstime);
  abstime.tv_sec += WAIT_SECONDS;

  pthread_mutex_lock(&g_lock);
  while (*state != value && ret != ETIMEDOUT)
    {
      ret = pthread_cond_timedwait(&g_cond, &g_lock, &abstime);
    }

  ret = *state == value;
  pthread_mutex_unlock(&g_lock);
  return ret;
}

static int parse_addr(FAR const char *str, esp_bd_addr_t addr)
{
  unsigned int b[6];
  int i;

  if (sscanf(str, "%x:%x:%x:%x:%x:%x", &b[0], &b[1], &b[2], &b[3],
             &b[4], &b[5]) != 6)
    {
      return -EINVAL;
    }

  for (i = 0; i < 6; i++)
    {
      addr[i] = b[i];
    }

  return 0;
}

/* Connect to the sink, play for the given time, and disconnect */

static int play(esp_bd_addr_t peer, int seconds)
{
  int ret = -EIO;

  g_phase      = 0;
  g_sample     = 0;
  g_prof_state = -1;
  esp_avrc_ct_register_callback(avrc_callback);
  esp_avrc_ct_init();
  esp_a2d_register_callback(a2d_callback);
  esp_a2d_source_register_data_callback(a2d_data);
  if (esp_a2d_source_init() != ESP_OK ||
      !wait_state(&g_prof_state, ESP_A2D_INIT_SUCCESS))
    {
      fprintf(stderr, "bluedroid: A2DP source init failed\n");
      goto errout;
    }

  print_addr("A2DP: connecting to", peer);
  if (esp_a2d_source_connect(peer) != ESP_OK ||
      !wait_state(&g_conn_state, ESP_A2D_CONNECTION_STATE_CONNECTED))
    {
      fprintf(stderr, "bluedroid: no A2DP connection\n");
      goto errout;
    }

  if (!media_ctrl(ESP_A2D_MEDIA_CTRL_CHECK_SRC_RDY) ||
      !media_ctrl(ESP_A2D_MEDIA_CTRL_START))
    {
      fprintf(stderr, "bluedroid: the stream does not start\n");
      goto errout_with_conn;
    }

  printf("A2DP: playing for %d s\n", seconds);
  sleep(seconds);
  media_ctrl(ESP_A2D_MEDIA_CTRL_SUSPEND);
  printf("A2DP: %" PRIu32 " samples sent\n", g_sample);
  ret = 0;

errout_with_conn:
  esp_a2d_source_disconnect(peer);
  wait_state(&g_conn_state, ESP_A2D_CONNECTION_STATE_DISCONNECTED);

errout:

  /* In the reverse order of the init: the stack wants AVRCP stopped first */

  esp_avrc_ct_deinit();
  if (esp_a2d_source_deinit() == ESP_OK)
    {
      wait_state(&g_prof_state, ESP_A2D_DEINIT_SUCCESS);
    }

  return ret;
}
#endif

static void show(void)
{
  struct bluedroid_hci_version_s version;
  FAR const uint8_t *addr;

  if (bluedroid_hci_version(&version) == 0)
    {
      printf("HCI version %u revision 0x%04x, LMP version %u subversion "
             "0x%04x, manufacturer 0x%04x\n",
             version.hci_version, version.hci_revision,
             version.lmp_version, version.lmp_subversion,
             version.manufacturer);
    }

  addr = esp_bt_dev_get_address();
  if (addr != NULL)
    {
      print_addr("Address", addr);
    }

#ifdef CONFIG_BLUEDROID_CLASSIC
  /* The local name the stack holds: a request and its answer through the
   * stack's threads (the controller is not asked).
   */

  g_name_done = false;
  esp_bt_gap_register_callback(gap_callback);
  if (esp_bt_gap_get_device_name() == ESP_OK &&
      wait_for(&g_name_done) && g_name[0] != '\0')
    {
      printf("Name: %s\n", g_name);
    }
#endif
}

static void usage(FAR const char *progname)
{
  fprintf(stderr, "Usage: %s [-d device]%s\n", progname,
#ifdef CONFIG_BLUEDROID_A2DP
          " [play <address> [seconds]]"
#else
          ""
#endif
          );
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  esp_bluedroid_config_t cfg = BT_BLUEDROID_INIT_CONFIG_DEFAULT();
  FAR const char *devpath = NULL;
#ifdef CONFIG_BLUEDROID_A2DP
  esp_bd_addr_t peer;
  bool doplay = false;
  int seconds = 5;
#endif
  esp_err_t err;
  int ret;
  int i = 1;

  if (i + 1 < argc && strcmp(argv[i], "-d") == 0)
    {
      devpath = argv[i + 1];
      i += 2;
    }

#ifdef CONFIG_BLUEDROID_A2DP
  if (i + 1 < argc && strcmp(argv[i], "play") == 0)
    {
      if (parse_addr(argv[i + 1], peer) < 0)
        {
          usage(argv[0]);
          return 1;
        }

      doplay = true;
      i += 2;
      if (i < argc)
        {
          seconds = atoi(argv[i++]);
        }
    }
#endif

  if (i != argc)
    {
      usage(argv[0]);
      return 1;
    }

  ret = bluedroid_hci_attach(devpath);
  if (ret < 0)
    {
      fprintf(stderr, "bluedroid: cannot open %s: %d\n",
              devpath != NULL ? devpath : CONFIG_BLUEDROID_HCI_DEVICE, ret);
      return 1;
    }

  err = esp_bluedroid_init_with_cfg(&cfg);
  if (err != ESP_OK)
    {
      fprintf(stderr, "bluedroid: init failed: %d\n", err);
      goto errout_with_hci;
    }

  err = esp_bluedroid_enable();
  if (err != ESP_OK)
    {
      fprintf(stderr, "bluedroid: enable failed: %d\n", err);
      goto errout_with_init;
    }

  show();

#ifdef CONFIG_BLUEDROID_A2DP
  if (doplay && play(peer, seconds) < 0)
    {
      err = ESP_FAIL;
    }
#endif

  esp_bluedroid_disable();

errout_with_init:
  esp_bluedroid_deinit();

errout_with_hci:
  bluedroid_hci_detach();
  return err == ESP_OK ? 0 : 1;
}
