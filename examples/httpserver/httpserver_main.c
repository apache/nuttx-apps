/****************************************************************************
 * apps/examples/httpserver/httpserver_main.c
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

#include <sys/boardctl.h>
#include <sys/param.h>

#include <ctype.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "httpserver.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#ifdef CONFIG_EXAMPLES_HTTPSERVER_FILES_FORM
#  define FILES_METHODS (HTTP_GET | HTTP_POST)
#else
#  define FILES_METHODS HTTP_GET
#endif

/* Each file of the page has a section: the board can choose its memory */

#ifdef CONFIG_EXAMPLES_HTTPSERVER_SECTION
#  define PAGE_SECTION(name) \
     locate_data(CONFIG_EXAMPLES_HTTPSERVER_SECTION "." name)
#else
#  define PAGE_SECTION(name)
#endif

/****************************************************************************
 * Private Function Prototypes
 ****************************************************************************/

static int status_handler(FAR struct http_request_s *req,
                          enum http_event_e event,
                          FAR struct http_response_s *resp);
#ifdef CONFIG_EXAMPLES_HTTPSERVER_REBOOT
static int reboot_handler(FAR struct http_request_s *req,
                          enum http_event_e event,
                          FAR struct http_response_s *resp);
#endif

/****************************************************************************
 * Private Data
 ****************************************************************************/

/* The files of the page, compressed by the build */

static const unsigned char g_index_html[] PAGE_SECTION("index_html") =
{
#include "index.html.gz.inc"
};

static const unsigned char g_style_css[] PAGE_SECTION("style_css") =
{
#include "style.css.gz.inc"
};

static const unsigned char g_app_js[] PAGE_SECTION("app_js") =
{
#include "app.js.gz.inc"
};

static const unsigned char g_logo_svg[] PAGE_SECTION("logo_svg") =
{
#include "logo.svg.gz.inc"
};

/* The requests that change something use PUT or DELETE: a browser does not
 * send them for a page of another server.
 */

static const struct http_resource_s g_resources[] =
{
  HTTP_STATIC("/", g_index_html, "text/html", "gzip"),
  HTTP_STATIC("/style.css", g_style_css, "text/css", "gzip"),
  HTTP_STATIC("/app.js", g_app_js, "text/javascript", "gzip"),
  HTTP_STATIC("/logo.svg", g_logo_svg, "image/svg+xml", "gzip"),
#ifdef CONFIG_EXAMPLES_HTTPSERVER_TASKS
  HTTP_DYNAMIC("/api/tasks", HTTP_GET, tasks_handler, NULL),
#endif
#ifdef CONFIG_EXAMPLES_HTTPSERVER_IO
  HTTP_DYNAMIC("/api/io", HTTP_GET | HTTP_PUT, io_handler, NULL),
#endif
#ifdef CONFIG_EXAMPLES_HTTPSERVER_NETWORK
  HTTP_DYNAMIC("/api/network", HTTP_GET, network_handler, NULL),
#endif
#ifdef CONFIG_EXAMPLES_HTTPSERVER_WIFI_SCAN
  HTTP_DYNAMIC("/api/scan", HTTP_GET | HTTP_PUT, scan_handler, NULL),
#endif
#ifdef CONFIG_EXAMPLES_HTTPSERVER_FILES
  HTTP_DYNAMIC("/api/files", FILES_METHODS, files_handler, NULL),
  HTTP_DYNAMIC("/api/files/*", HTTP_PUT | HTTP_DELETE, file_handler, NULL),
  HTTP_FS("/files/*", CONFIG_EXAMPLES_HTTPSERVER_FILES_DIR),
#endif
#ifdef CONFIG_EXAMPLES_HTTPSERVER_REBOOT
  HTTP_DYNAMIC("/api/reboot", HTTP_PUT, reboot_handler, NULL),
#endif
#ifdef CONFIG_EXAMPLES_HTTPSERVER_SHELL
  HTTP_WEBSOCKET("/api/shell", shell_handler, NULL),
#endif
  HTTP_DYNAMIC("/api/status", HTTP_GET, status_handler, NULL)
};

/* What the page can show */

static const char g_status[] =
  "{\"board\":\"" CONFIG_ARCH_BOARD "\""
#ifdef CONFIG_EXAMPLES_HTTPSERVER_TASKS
  ",\"tasks\":true"
#endif
#ifdef CONFIG_EXAMPLES_HTTPSERVER_IO
  ",\"io\":true"
#endif
#ifdef CONFIG_EXAMPLES_HTTPSERVER_NETWORK
  ",\"network\":true"
#endif
#ifdef CONFIG_EXAMPLES_HTTPSERVER_WIFI_SCAN
  ",\"scan\":true"
#endif
#ifdef CONFIG_EXAMPLES_HTTPSERVER_FILES
  ",\"files\":true"
#endif
#ifdef CONFIG_EXAMPLES_HTTPSERVER_REBOOT
  ",\"reboot\":true"
#endif
#ifdef CONFIG_EXAMPLES_HTTPSERVER_SHELL
  ",\"shell\":true"
#endif
  "}";

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: status_handler
 *
 * Description:
 *   Send the options that are in the firmware.
 *
 ****************************************************************************/

static int status_handler(FAR struct http_request_s *req,
                          enum http_event_e event,
                          FAR struct http_response_s *resp)
{
  if (event == HTTP_EVENT_FINAL)
    {
      resp->type = "application/json";
      resp->body = g_status;
      resp->len  = sizeof(g_status) - 1;
    }

  return 0;
}

/****************************************************************************
 * Name: reboot_handler
 *
 * Description:
 *   Restart the board, after the response is sent.
 *
 ****************************************************************************/

#ifdef CONFIG_EXAMPLES_HTTPSERVER_REBOOT
static int reboot_handler(FAR struct http_request_s *req,
                          enum http_event_e event,
                          FAR struct http_response_s *resp)
{
  if (event == HTTP_EVENT_COMPLETE)
    {
      boardctl(BOARDIOC_RESET, 0);
    }

  return 0;
}
#endif

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: json_string
 ****************************************************************************/

size_t json_string(FAR char *buffer, FAR const char *str)
{
  FAR char *p = buffer;

  *p++ = '"';
  for (; *str != '\0'; str++)
    {
      if (*str == '"' || *str == '\\')
        {
          *p++ = '\\';
        }

      *p++ = iscntrl((unsigned char)*str) ? '?' : *str;
    }

  *p++ = '"';
  return p - buffer;
}

/****************************************************************************
 * httpserver_main
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  struct http_server_config_s config;
  FAR struct http_server_s *server;
#ifdef CONFIG_EXAMPLES_HTTPSERVER_IO
  sigset_t waitmask;
#endif
  int ret;

  memset(&config, 0, sizeof(config));
  config.resources  = g_resources;
  config.nresources = nitems(g_resources);
  config.port       = argc > 1 ? strtoul(argv[1], NULL, 10) :
                      CONFIG_EXAMPLES_HTTPSERVER_PORT;

#ifdef CONFIG_EXAMPLES_HTTPSERVER_IO
  sigprocmask(SIG_BLOCK, NULL, &waitmask);
  io_initialize(&waitmask);
  config.waitmask   = &waitmask;
#endif

#ifdef CONFIG_EXAMPLES_HTTPSERVER_TLS
  config.tls = tls_initialize();
  if (config.tls == NULL)
    {
      return EXIT_FAILURE;
    }
#endif

  ret = http_server_open(&config, &server);
  if (ret < 0)
    {
      fprintf(stderr, "ERROR: http_server_open failed: %d\n", ret);
#ifdef CONFIG_EXAMPLES_HTTPSERVER_TLS
      tls_free();
#endif
      return EXIT_FAILURE;
    }

#ifdef CONFIG_EXAMPLES_HTTPSERVER_TLS
  printf("HTTPS server on port %d\n", http_server_port(server));
#else
  printf("HTTP server on port %d\n", http_server_port(server));
#endif

  do
    {
      ret = http_server_poll(server, -1);
    }
  while (ret >= 0);

  fprintf(stderr, "ERROR: http_server_poll failed: %d\n", ret);
  http_server_close(server);
#ifdef CONFIG_EXAMPLES_HTTPSERVER_TLS
  tls_free();
#endif
  return EXIT_FAILURE;
}
