/****************************************************************************
 * apps/examples/httpserver/httpserver_io.c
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

#include <sys/ioctl.h>

#include <fcntl.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <nuttx/input/buttons.h>
#include <nuttx/leds/userled.h>

#include "httpserver.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define LED_DEVICE     "/dev/userleds"
#define BUTTON_DEVICE  "/dev/buttons"
#define BUTTON_SIGNAL  SIGUSR1

/****************************************************************************
 * Private Data
 ****************************************************************************/

#ifdef CONFIG_USERLED
static int g_led = -1;
#endif

#ifdef CONFIG_INPUT_BUTTONS
static int g_button = -1;
static volatile unsigned int g_presses;
#endif

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: io_pressed
 *
 * Description:
 *   Count a press, also when no page is open.
 *
 ****************************************************************************/

#ifdef CONFIG_INPUT_BUTTONS
static void io_pressed(int signo)
{
  g_presses++;
}
#endif

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: io_initialize
 ****************************************************************************/

void io_initialize(FAR sigset_t *waitmask)
{
#ifdef CONFIG_INPUT_BUTTONS
  struct btn_notify_s notify;
  struct sigaction act;
  sigset_t set;
#endif

#ifdef CONFIG_USERLED
  g_led = open(LED_DEVICE, O_RDWR | O_CLOEXEC);
#endif

#ifdef CONFIG_INPUT_BUTTONS
  g_button = open(BUTTON_DEVICE, O_RDONLY | O_CLOEXEC);
  if (g_button >= 0)
    {
      memset(&act, 0, sizeof(act));
      act.sa_handler = io_pressed;
      sigaction(BUTTON_SIGNAL, &act, NULL);

      sigemptyset(&set);
      sigaddset(&set, BUTTON_SIGNAL);
      sigprocmask(SIG_BLOCK, &set, waitmask);
      sigdelset(waitmask, BUTTON_SIGNAL);

      memset(&notify, 0, sizeof(notify));
      notify.bn_press              = 1;
      notify.bn_event.sigev_notify = SIGEV_SIGNAL;
      notify.bn_event.sigev_signo  = BUTTON_SIGNAL;
      ioctl(g_button, BTNIOC_REGISTER, (unsigned long)&notify);
    }
#endif
}

/****************************************************************************
 * Name: io_handler
 *
 * Description:
 *   Send the state of the first LED and of the first button.  PUT with the
 *   query "led=1" or "led=0" sets the LED before that.
 *
 ****************************************************************************/

int io_handler(FAR struct http_request_s *req, enum http_event_e event,
               FAR struct http_response_s *resp)
{
#ifdef CONFIG_USERLED
  struct userled_s led;
  userled_set_t leds;
#endif
#ifdef CONFIG_INPUT_BUTTONS
  btn_buttonset_t buttons;
#endif
  FAR char *buffer = resp->buffer;
  size_t len = 1;

  if (event != HTTP_EVENT_FINAL)
    {
      return 0;
    }

#ifdef CONFIG_USERLED
  if (req->method == HTTP_PUT)
    {
      led.ul_led = 0;
      led.ul_on  = strcmp(req->query, "led=1") == 0;
      if (!led.ul_on && strcmp(req->query, "led=0") != 0)
        {
          return 400;
        }

      ioctl(g_led, ULEDIOC_SETLED, (unsigned long)&led);
    }

  if (ioctl(g_led, ULEDIOC_GETALL, (unsigned long)&leds) >= 0)
    {
      len += snprintf(&buffer[len], resp->buflen - len, ",\"led\":%s",
                      (leds & 1) != 0 ? "true" : "false");
    }
#endif

#ifdef CONFIG_INPUT_BUTTONS
  if (read(g_button, &buttons, sizeof(buttons)) == sizeof(buttons))
    {
      len += snprintf(&buffer[len], resp->buflen - len,
                      ",\"button\":{\"pressed\":%s,\"presses\":%u}",
                      (buttons & 1) != 0 ? "true" : "false", g_presses);
    }
#endif

  if (len + 1 >= resp->buflen)
    {
      return 414;
    }

  /* The first field is after a comma: put the brace in the place of it */

  buffer[len++] = '}';
  if (len > 2)
    {
      buffer++;
      len--;
    }

  buffer[0]  = '{';
  resp->type = "application/json";
  resp->body = buffer;
  resp->len  = len;
  return 0;
}
