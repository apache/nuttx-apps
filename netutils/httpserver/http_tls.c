/****************************************************************************
 * apps/netutils/httpserver/http_tls.c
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

#include <sys/socket.h>

#include <errno.h>
#include <poll.h>
#include <stdint.h>
#include <stdlib.h>

#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/pk.h>
#include <mbedtls/ssl.h>
#include <mbedtls/ssl_ticket.h>
#include <mbedtls/x509_crt.h>
#ifdef MBEDTLS_PSA_CRYPTO_C
#  include <psa/crypto.h>
#endif

#include "http_tls.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

/* With a ticket, a client that comes back needs no operation with a key,
 * which is most of the time of a handshake.  The client keeps the ticket, so
 * it takes no memory here.
 */

#if defined(MBEDTLS_SSL_SESSION_TICKETS) && defined(MBEDTLS_SSL_TICKET_C)
#  define HTTP_TLS_TICKETS
#  define HTTP_TLS_LIFETIME 86400
#endif

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct http_tls_s
{
  mbedtls_ssl_config conf;
  mbedtls_x509_crt cert;
  mbedtls_pk_context key;
  mbedtls_entropy_context entropy;
  mbedtls_ctr_drbg_context drbg;
#ifdef HTTP_TLS_TICKETS
  mbedtls_ssl_ticket_context tickets;
#endif
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: http_tls_bio_send
 ****************************************************************************/

static int http_tls_bio_send(FAR void *arg, FAR const unsigned char *data,
                             size_t len)
{
  ssize_t ret = send((intptr_t)arg, data, len, MSG_NOSIGNAL);

  if (ret < 0)
    {
      return errno == EAGAIN ? MBEDTLS_ERR_SSL_WANT_WRITE :
                               MBEDTLS_ERR_NET_SEND_FAILED;
    }

  return ret;
}

/****************************************************************************
 * Name: http_tls_bio_recv
 ****************************************************************************/

static int http_tls_bio_recv(FAR void *arg, FAR unsigned char *buffer,
                             size_t len)
{
  ssize_t ret = recv((intptr_t)arg, buffer, len, 0);

  if (ret < 0)
    {
      return errno == EAGAIN ? MBEDTLS_ERR_SSL_WANT_READ :
                               MBEDTLS_ERR_NET_RECV_FAILED;
    }

  return ret;
}

/****************************************************************************
 * Name: http_tls_cert
 *
 * Description:
 *   Parse the certificate.  One in DER stays where it is, with no copy.
 *
 ****************************************************************************/

static int http_tls_cert(FAR mbedtls_x509_crt *cert,
                         FAR const struct http_tls_config_s *config)
{
  int ret;

  ret = mbedtls_x509_crt_parse_der_nocopy(cert, config->cert,
                                          config->certlen);
#ifdef MBEDTLS_PEM_PARSE_C
  if (ret != 0)
    {
      ret = mbedtls_x509_crt_parse(cert, config->cert, config->certlen);
    }
#endif

  return ret;
}

/****************************************************************************
 * Name: http_tls_errno
 ****************************************************************************/

static int http_tls_errno(int ret)
{
  switch (ret)
    {
      case MBEDTLS_ERR_SSL_WANT_READ:
      case MBEDTLS_ERR_SSL_WANT_WRITE:
        return EAGAIN;

      case MBEDTLS_ERR_SSL_ALLOC_FAILED:
        return ENOMEM;

      default:
        return ECONNRESET;
    }
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: http_tls_open
 ****************************************************************************/

int http_tls_open(FAR const struct http_tls_config_s *config,
                  FAR struct http_tls_s **tls)
{
  FAR struct http_tls_s *priv;
  int ret = -EIO;

  priv = malloc(sizeof(*priv));
  if (priv == NULL)
    {
      return -ENOMEM;
    }

  mbedtls_ssl_config_init(&priv->conf);
  mbedtls_x509_crt_init(&priv->cert);
  mbedtls_pk_init(&priv->key);
  mbedtls_entropy_init(&priv->entropy);
  mbedtls_ctr_drbg_init(&priv->drbg);
#ifdef HTTP_TLS_TICKETS
  mbedtls_ssl_ticket_init(&priv->tickets);
#endif

#ifdef MBEDTLS_PSA_CRYPTO_C
  if (psa_crypto_init() != PSA_SUCCESS)
    {
      goto errout;
    }
#endif

  if (mbedtls_ctr_drbg_seed(&priv->drbg, mbedtls_entropy_func,
                            &priv->entropy, NULL, 0) != 0)
    {
      goto errout;
    }

  if (http_tls_cert(&priv->cert, config) != 0 ||
      mbedtls_pk_parse_key(&priv->key, config->key, config->keylen, NULL, 0,
                           mbedtls_ctr_drbg_random, &priv->drbg) != 0 ||
      mbedtls_pk_check_pair(&priv->cert.pk, &priv->key,
                            mbedtls_ctr_drbg_random, &priv->drbg) != 0)
    {
      ret = -EINVAL;
      goto errout;
    }

  if (mbedtls_ssl_config_defaults(&priv->conf, MBEDTLS_SSL_IS_SERVER,
                                  MBEDTLS_SSL_TRANSPORT_STREAM,
                                  MBEDTLS_SSL_PRESET_DEFAULT) != 0 ||
      mbedtls_ssl_conf_own_cert(&priv->conf, &priv->cert, &priv->key) != 0)
    {
      ret = -ENOMEM;
      goto errout;
    }

  mbedtls_ssl_conf_rng(&priv->conf, mbedtls_ctr_drbg_random, &priv->drbg);

#ifdef HTTP_TLS_TICKETS
  if (mbedtls_ssl_ticket_setup(&priv->tickets, mbedtls_ctr_drbg_random,
                               &priv->drbg, MBEDTLS_CIPHER_AES_128_GCM,
                               HTTP_TLS_LIFETIME) == 0)
    {
      mbedtls_ssl_conf_session_tickets_cb(&priv->conf,
                                          mbedtls_ssl_ticket_write,
                                          mbedtls_ssl_ticket_parse,
                                          &priv->tickets);
    }
#endif

  *tls = priv;
  return 0;

errout:
  http_tls_close(priv);
  return ret;
}

/****************************************************************************
 * Name: http_tls_close
 ****************************************************************************/

void http_tls_close(FAR struct http_tls_s *tls)
{
#ifdef HTTP_TLS_TICKETS
  mbedtls_ssl_ticket_free(&tls->tickets);
#endif
  mbedtls_ssl_config_free(&tls->conf);
  mbedtls_pk_free(&tls->key);
  mbedtls_x509_crt_free(&tls->cert);
  mbedtls_ctr_drbg_free(&tls->drbg);
  mbedtls_entropy_free(&tls->entropy);
  free(tls);
}

/****************************************************************************
 * Name: http_tls_new
 ****************************************************************************/

FAR struct mbedtls_ssl_context *http_tls_new(FAR struct http_tls_s *tls,
                                             int sd)
{
  FAR mbedtls_ssl_context *ssl = malloc(sizeof(*ssl));

  if (ssl != NULL)
    {
      mbedtls_ssl_init(ssl);
      if (mbedtls_ssl_setup(ssl, &tls->conf) != 0)
        {
          http_tls_free(ssl);
          return NULL;
        }

      mbedtls_ssl_set_bio(ssl, (FAR void *)(intptr_t)sd, http_tls_bio_send,
                          http_tls_bio_recv, NULL);
    }

  return ssl;
}

/****************************************************************************
 * Name: http_tls_free
 ****************************************************************************/

void http_tls_free(FAR struct mbedtls_ssl_context *ssl)
{
  mbedtls_ssl_free(ssl);
  free(ssl);
}

/****************************************************************************
 * Name: http_tls_handshake
 ****************************************************************************/

int http_tls_handshake(FAR struct mbedtls_ssl_context *ssl)
{
  int ret = mbedtls_ssl_handshake_step(ssl);

  switch (ret)
    {
      case 0:

        /* The socket can almost always send, so the next step is soon */

        return mbedtls_ssl_is_handshake_over(ssl) ? 0 : POLLOUT;

      case MBEDTLS_ERR_SSL_WANT_READ:
        return POLLIN;

      case MBEDTLS_ERR_SSL_WANT_WRITE:
        return POLLOUT;

      default:
        return -http_tls_errno(ret);
    }
}

/****************************************************************************
 * Name: http_tls_recv
 ****************************************************************************/

ssize_t http_tls_recv(FAR struct mbedtls_ssl_context *ssl, FAR void *buffer,
                      size_t len)
{
  int ret = mbedtls_ssl_read(ssl, buffer, len);

  if (ret == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY ||
      ret == MBEDTLS_ERR_SSL_CONN_EOF)
    {
      return 0;
    }

  if (ret < 0)
    {
      errno = http_tls_errno(ret);
      return -1;
    }

  return ret;
}

/****************************************************************************
 * Name: http_tls_send
 ****************************************************************************/

ssize_t http_tls_send(FAR struct mbedtls_ssl_context *ssl,
                      FAR const void *data, size_t len)
{
  int ret = mbedtls_ssl_write(ssl, data, len);

  if (ret < 0)
    {
      errno = http_tls_errno(ret);
      return -1;
    }

  return ret;
}

/****************************************************************************
 * Name: http_tls_pending
 ****************************************************************************/

bool http_tls_pending(FAR struct mbedtls_ssl_context *ssl)
{
  return mbedtls_ssl_check_pending(ssl) != 0;
}

/****************************************************************************
 * Name: http_tls_shutdown
 ****************************************************************************/

void http_tls_shutdown(FAR struct mbedtls_ssl_context *ssl)
{
  mbedtls_ssl_close_notify(ssl);
}
