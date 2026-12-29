/****************************************************************************
 * apps/system/curl/curl_tls.c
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

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/statfs.h>

#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/error.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>
#ifdef MBEDTLS_PSA_CRYPTO_C
#  include <psa/crypto.h>
#endif

#include "netutils/webclient.h"
#include "curl_tls.h"

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct webclient_tls_connection
{
  mbedtls_net_context net;
  mbedtls_ssl_context ssl;
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void curl_tls_error(FAR struct curl_tls_s *tls, FAR const char *what,
                           int ret)
{
  char msg[96];

  if (tls->silent)
    {
      return;
    }

  mbedtls_strerror(ret, msg, sizeof(msg));
  fprintf(stderr, "curl: %s: -0x%04x %s\n", what, -ret, msg);
}

/* The CA certificates decide which servers are trusted, so they must be as
 * trustworthy as the code: they are read only from a file system that is
 * part of the firmware image (ROMFS or CROMFS, such as /etc), never from
 * one that the device or a user can write.
 */

static int curl_tls_check_cafile(FAR const char *cafile)
{
  struct statfs buf;
  int errcode;

  if (statfs(cafile, &buf) < 0)
    {
      errcode = errno;
      fprintf(stderr, "curl: CA certificate '%s': %d\n", cafile, errcode);
      return -errcode;
    }

  if (buf.f_type != ROMFS_MAGIC && buf.f_type != CROMFS_MAGIC)
    {
      fprintf(stderr, "curl: CA certificate '%s' is not in a read-only "
                      "file system of the firmware (ROMFS, CROMFS)\n",
              cafile);
      return -EPERM;
    }

  return 0;
}

static ssize_t curl_tls_errno(int ret)
{
  switch (ret)
    {
      case MBEDTLS_ERR_SSL_TIMEOUT:
        return -ETIMEDOUT;

      case MBEDTLS_ERR_NET_CONN_RESET:
        return -ECONNRESET;

      case MBEDTLS_ERR_SSL_ALLOC_FAILED:
        return -ENOMEM;

      default:
        return -EIO;
    }
}

static int curl_tls_connect(FAR void *ctx, FAR const char *hostname,
                            FAR const char *port,
                            unsigned int timeout_second,
                            FAR struct webclient_tls_connection **connp)
{
  FAR struct curl_tls_s *tls = ctx;
  FAR struct webclient_tls_connection *conn;
  uint32_t flags;
  int ret;

  conn = calloc(1, sizeof(*conn));
  if (conn == NULL)
    {
      return -ENOMEM;
    }

  mbedtls_net_init(&conn->net);
  mbedtls_ssl_init(&conn->ssl);

  ret = mbedtls_net_connect(&conn->net, hostname, port,
                            MBEDTLS_NET_PROTO_TCP);
  if (ret != 0)
    {
      curl_tls_error(tls, "connect", ret);
      ret = -ECONNREFUSED;
      goto errout;
    }

  ret = mbedtls_ssl_setup(&conn->ssl, &tls->conf);
  if (ret != 0)
    {
      curl_tls_error(tls, "ssl setup", ret);
      ret = curl_tls_errno(ret);
      goto errout;
    }

  /* The name in the URL is checked against the server certificate (DNS
   * name or IP address in subjectAltName).
   */

  ret = mbedtls_ssl_set_hostname(&conn->ssl, hostname);
  if (ret != 0)
    {
      curl_tls_error(tls, "hostname", ret);
      ret = curl_tls_errno(ret);
      goto errout;
    }

  mbedtls_ssl_conf_read_timeout(&tls->conf, timeout_second * 1000);
  mbedtls_ssl_set_bio(&conn->ssl, &conn->net, mbedtls_net_send, NULL,
                      mbedtls_net_recv_timeout);

  while ((ret = mbedtls_ssl_handshake(&conn->ssl)) != 0)
    {
      if (ret != MBEDTLS_ERR_SSL_WANT_READ &&
          ret != MBEDTLS_ERR_SSL_WANT_WRITE)
        {
          break;
        }
    }

  if (ret != 0)
    {
      curl_tls_error(tls, "TLS handshake", ret);
      flags = mbedtls_ssl_get_verify_result(&conn->ssl);
      if (!tls->silent && flags != 0 && flags != UINT32_MAX)
        {
          char info[256];

          mbedtls_x509_crt_verify_info(info, sizeof(info),
                                       "curl: certificate: ", flags);
          fputs(info, stderr);
        }

      ret = curl_tls_errno(ret);
      goto errout;
    }

  if (!tls->silent)
    {
      fprintf(stderr, "curl: %s, %s, certificate verified\n",
              mbedtls_ssl_get_version(&conn->ssl),
              mbedtls_ssl_get_ciphersuite(&conn->ssl));
    }

  *connp = conn;
  return 0;

errout:
  mbedtls_ssl_free(&conn->ssl);
  mbedtls_net_free(&conn->net);
  free(conn);
  return ret;
}

static ssize_t curl_tls_send(FAR void *ctx,
                             FAR struct webclient_tls_connection *conn,
                             FAR const void *buf, size_t len)
{
  int ret;

  do
    {
      ret = mbedtls_ssl_write(&conn->ssl, buf, len);
    }
  while (ret == MBEDTLS_ERR_SSL_WANT_READ ||
         ret == MBEDTLS_ERR_SSL_WANT_WRITE);

  if (ret < 0)
    {
      curl_tls_error(ctx, "TLS send", ret);
      return curl_tls_errno(ret);
    }

  return ret;
}

static ssize_t curl_tls_recv(FAR void *ctx,
                             FAR struct webclient_tls_connection *conn,
                             FAR void *buf, size_t len)
{
  int ret;

  do
    {
      ret = mbedtls_ssl_read(&conn->ssl, buf, len);
    }
  while (ret == MBEDTLS_ERR_SSL_WANT_READ ||
         ret == MBEDTLS_ERR_SSL_WANT_WRITE
#ifdef MBEDTLS_SSL_PROTO_TLS1_3
         || ret == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET
#endif
         );

  if (ret == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY)
    {
      return 0;
    }

  if (ret < 0)
    {
      curl_tls_error(ctx, "TLS recv", ret);
      return curl_tls_errno(ret);
    }

  return ret;
}

static int curl_tls_close(FAR void *ctx,
                          FAR struct webclient_tls_connection *conn)
{
  mbedtls_ssl_close_notify(&conn->ssl);
  mbedtls_ssl_free(&conn->ssl);
  mbedtls_net_free(&conn->net);
  free(conn);
  return 0;
}

static int curl_tls_get_poll_info(FAR void *ctx,
                                  FAR struct webclient_tls_connection *conn,
                                  FAR struct webclient_poll_info *info)
{
  /* curl uses the blocking API only. */

  return -ENOTSUP;
}

/****************************************************************************
 * Public Data
 ****************************************************************************/

const struct webclient_tls_ops g_curl_tls_ops =
{
  curl_tls_connect,
  curl_tls_send,
  curl_tls_recv,
  curl_tls_close,
  curl_tls_get_poll_info,
  NULL                         /* init_connection: no HTTPS proxy */
};

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: curl_tls_init
 *
 * Description:
 *   Load the trusted CA certificates from cafile (PEM or DER), which must
 *   be in a ROMFS or CROMFS file system, and set up a TLS client
 *   configuration that requires a valid server certificate.
 *
 ****************************************************************************/

int curl_tls_init(FAR struct curl_tls_s *tls, FAR const char *cafile)
{
  static const unsigned char pers[] = "nuttx-curl";
  int ret;

  mbedtls_entropy_init(&tls->entropy);
  mbedtls_ctr_drbg_init(&tls->drbg);
  mbedtls_x509_crt_init(&tls->ca);
  mbedtls_ssl_config_init(&tls->conf);

#ifdef MBEDTLS_PSA_CRYPTO_C
  ret = psa_crypto_init();
  if (ret != PSA_SUCCESS)
    {
      fprintf(stderr, "curl: psa_crypto_init: %d\n", ret);
      return -EIO;
    }
#endif

  ret = mbedtls_ctr_drbg_seed(&tls->drbg, mbedtls_entropy_func,
                              &tls->entropy, pers, sizeof(pers) - 1);
  if (ret != 0)
    {
      curl_tls_error(tls, "random seed", ret);
      return -EIO;
    }

  ret = curl_tls_check_cafile(cafile);
  if (ret < 0)
    {
      return ret;
    }

  ret = mbedtls_x509_crt_parse_file(&tls->ca, cafile);
  if (ret != 0)
    {
      char msg[96];

      mbedtls_strerror(ret, msg, sizeof(msg));
      fprintf(stderr, "curl: CA certificate '%s': -0x%04x %s\n", cafile,
              -ret, msg);
      return ret == MBEDTLS_ERR_PK_FILE_IO_ERROR ||
             ret == MBEDTLS_ERR_X509_FILE_IO_ERROR ? -ENOENT : -EINVAL;
    }

  ret = mbedtls_ssl_config_defaults(&tls->conf, MBEDTLS_SSL_IS_CLIENT,
                                    MBEDTLS_SSL_TRANSPORT_STREAM,
                                    MBEDTLS_SSL_PRESET_DEFAULT);
  if (ret != 0)
    {
      curl_tls_error(tls, "ssl config", ret);
      return -EIO;
    }

  mbedtls_ssl_conf_authmode(&tls->conf, MBEDTLS_SSL_VERIFY_REQUIRED);
  mbedtls_ssl_conf_ca_chain(&tls->conf, &tls->ca, NULL);
  mbedtls_ssl_conf_rng(&tls->conf, mbedtls_ctr_drbg_random, &tls->drbg);
  return 0;
}

void curl_tls_free(FAR struct curl_tls_s *tls)
{
  mbedtls_ssl_config_free(&tls->conf);
  mbedtls_x509_crt_free(&tls->ca);
  mbedtls_ctr_drbg_free(&tls->drbg);
  mbedtls_entropy_free(&tls->entropy);
}
