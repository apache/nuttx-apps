/****************************************************************************
 * apps/examples/lvgldemo/lvgldemo.c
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
#include <unistd.h>
#include <sys/boardctl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>

#include <lvgl/lvgl.h>
#include <lvgl/demos/lv_demos.h>
#ifdef CONFIG_LV_USE_NUTTX_LIBUV
#include <uv.h>
#endif

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

/****************************************************************************
 * Private Types
 ****************************************************************************/

/****************************************************************************
 * Private Data
 ****************************************************************************/

/* A signal handler may only set a flag; the loop thread polls it to stop. */

static volatile sig_atomic_t g_lvgldemo_quit;

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/* NuttX ignores unhandled signals; install handlers so kill can stop us. */

static void lvgldemo_on_signal(int signo)
{
  g_lvgldemo_quit = 1;
}

#ifdef CONFIG_LV_USE_NUTTX_LIBUV
static void lvgldemo_quit_check_cb(uv_check_t *handle)
{
  /* Loop thread: safe to call uv_stop() here. */

  if (g_lvgldemo_quit)
    {
      uv_stop(handle->loop);
    }
}

static void lv_nuttx_uv_loop(uv_loop_t *loop, lv_nuttx_result_t *result)
{
  lv_nuttx_uv_t uv_info;
  void *data;
  uv_check_t quit_check;

  uv_loop_init(loop);

  lv_memset(&uv_info, 0, sizeof(uv_info));
  uv_info.loop = loop;
  uv_info.disp = result->disp;
  uv_info.indev = result->indev;
#ifdef CONFIG_UINPUT_TOUCH
  uv_info.uindev = result->utouch_indev;
#endif

  data = lv_nuttx_uv_init(&uv_info);

  uv_check_init(loop, &quit_check);
  uv_check_start(&quit_check, lvgldemo_quit_check_cb);

  uv_run(loop, UV_RUN_DEFAULT);

  uv_check_stop(&quit_check);
  uv_close((uv_handle_t *)&quit_check, NULL);
  uv_run(loop, UV_RUN_NOWAIT); /* run the close callback */

  lv_nuttx_uv_deinit(&data);
}
#endif

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: main or lv_demos_main
 *
 * Description:
 *
 * Input Parameters:
 *   Standard argc and argv
 *
 * Returned Value:
 *   Zero on success; a positive, non-zero value on failure.
 *
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  lv_nuttx_dsc_t info;
  lv_nuttx_result_t result;

#ifdef CONFIG_LV_USE_NUTTX_LIBUV
  uv_loop_t ui_loop;

  lv_memzero(&ui_loop, sizeof(ui_loop));
#endif

  if (lv_is_initialized())
    {
      LV_LOG_ERROR("LVGL already initialized! aborting.");
      return EXIT_FAILURE;
    }

  if (signal(SIGTERM, lvgldemo_on_signal) == SIG_ERR)
    {
      fprintf(stderr, "signal(SIGTERM) failed: %d\n", errno);
      return EXIT_FAILURE;
    }

  if (signal(SIGINT, lvgldemo_on_signal) == SIG_ERR)
    {
      fprintf(stderr, "signal(SIGINT) failed: %d\n", errno);
      return EXIT_FAILURE;
    }

  g_lvgldemo_quit = 0;

  lv_init();

  lv_nuttx_dsc_init(&info);

#ifdef CONFIG_LV_USE_NUTTX_LCD
  info.fb_path = "/dev/lcd0";
#endif

#ifdef CONFIG_INPUT_TOUCHSCREEN
  info.input_path = CONFIG_EXAMPLES_LVGLDEMO_INPUT_DEVPATH;
#ifdef CONFIG_EXAMPLES_LVGLDEMO_UTOUCH_DEVPATH
  /* A second pointer device, a VNC server's remote pointer, say,
   * alongside the physical touchscreen rather than instead of it.  An
   * empty string means none:  a string option always exists, only its
   * content says whether it was configured.
   */

  if (CONFIG_EXAMPLES_LVGLDEMO_UTOUCH_DEVPATH[0] != '\0')
    {
      info.utouch_path = CONFIG_EXAMPLES_LVGLDEMO_UTOUCH_DEVPATH;
    }
#endif
#endif

  lv_nuttx_init(&info, &result);

  if (result.disp == NULL)
    {
      LV_LOG_ERROR("lv_demos initialization failure!");
      return EXIT_FAILURE;
    }

  if (!lv_demos_create(&argv[1], argc - 1))
    {
      lv_demos_show_help();

      /* we can add custom demos here */

      goto demo_end;
    }

#ifdef CONFIG_LV_USE_NUTTX_LIBUV
  lv_nuttx_uv_loop(&ui_loop, &result);
#else
  while (!g_lvgldemo_quit)
    {
      uint32_t idle;

      idle = lv_timer_handler();

      /* Minimum sleep of 1ms */

      idle = idle ? idle : 1;
      usleep(idle * 1000);
    }
#endif

demo_end:
  lv_nuttx_deinit(&result);
  lv_deinit();

  return EXIT_SUCCESS;
}
