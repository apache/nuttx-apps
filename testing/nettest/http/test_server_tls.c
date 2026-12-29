/****************************************************************************
 * apps/testing/nettest/http/test_server_tls.c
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

#include <sys/param.h>
#include <sys/socket.h>

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <cmocka.h>

#include <mbedtls/ctr_drbg.h>
#include <mbedtls/ecp.h>
#include <mbedtls/entropy.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/pk.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>

#include "netutils/http_server.h"

#include "test_http.h"

#ifdef TEST_TLS

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define TEST_DERSIZE    1024
#define TEST_UPLOAD     10000
#define TEST_LARGE      20000
#define TEST_MAXPOLLS   10000

/* The client and the server are in the same thread, so what is sent in one
 * call must fit in the network.
 */

#define TEST_PIECE      1000

#define TEST_NCONN      CONFIG_NETUTILS_HTTPSERVER_TLS_NCONN

#define STATUS_OK       "HTTP/1.1 200 \r\n"

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct test_pair_s
{
  uint8_t cert[TEST_DERSIZE];
  uint8_t key[TEST_DERSIZE];
  struct http_tls_config_s config;
};

struct test_tls_s
{
  FAR struct http_server_s *server;
  mbedtls_ssl_config conf;
  mbedtls_ssl_context ssl;
  size_t piece;                /* The most data in each send() */
  size_t received;
  int sd;
};

/****************************************************************************
 * Private Function Prototypes
 ****************************************************************************/

static int test_upload(FAR struct http_request_s *req,
                       enum http_event_e event,
                       FAR struct http_response_s *resp);

/****************************************************************************
 * Private Data
 ****************************************************************************/

static char g_data[TEST_LARGE];
static struct test_pair_s g_pair;
static mbedtls_entropy_context g_entropy;
static mbedtls_ctr_drbg_context g_drbg;

static const struct http_resource_s g_resources[] =
{
  HTTP_STATIC("/large", g_data, NULL, NULL),
  HTTP_DYNAMIC("/upload", HTTP_PUT, test_upload, NULL),
};

static struct http_server_config_s g_config =
{
  .resources  = g_resources,
  .nresources = nitems(g_resources),
  .tls        = &g_pair.config,
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_upload
 *
 * Description:
 *   Check the data, and send its length.
 *
 ****************************************************************************/

static int test_upload(FAR struct http_request_s *req,
                       enum http_event_e event,
                       FAR struct http_response_s *resp)
{
  uintptr_t offset = (uintptr_t)req->priv;

  if (event == HTTP_EVENT_MORE || event == HTTP_EVENT_FINAL)
    {
      if (memcmp(req->data, &g_data[offset], req->len) != 0)
        {
          return 422;
        }

      req->priv  = (FAR void *)(offset + req->len);
      resp->body = resp->buffer;
      resp->len  = snprintf(resp->buffer, resp->buflen, "%zu",
                            (size_t)(offset + req->len));
    }

  return 0;
}

/****************************************************************************
 * Name: test_pair
 *
 * Description:
 *   Create a key, and a certificate for it.  The functions of mbedTLS write
 *   at the end of the buffer.
 *
 ****************************************************************************/

static void test_pair(FAR struct test_pair_s *pair)
{
  mbedtls_x509write_cert cert;
  mbedtls_pk_context key;
  unsigned char serial = 1;
  int len;

  mbedtls_x509write_crt_init(&cert);
  mbedtls_pk_init(&key);
  assert_int_equal(
    mbedtls_pk_setup(&key, mbedtls_pk_info_from_type(MBEDTLS_PK_ECKEY)), 0);
  assert_int_equal(mbedtls_ecp_gen_key(MBEDTLS_ECP_DP_SECP256R1,
                                       mbedtls_pk_ec(key),
                                       mbedtls_ctr_drbg_random, &g_drbg), 0);

  mbedtls_x509write_crt_set_version(&cert, MBEDTLS_X509_CRT_VERSION_3);
  mbedtls_x509write_crt_set_md_alg(&cert, MBEDTLS_MD_SHA256);
  mbedtls_x509write_crt_set_subject_key(&cert, &key);
  mbedtls_x509write_crt_set_issuer_key(&cert, &key);
  assert_int_equal(mbedtls_x509write_crt_set_subject_name(&cert,
                                                          "CN=test"), 0);
  assert_int_equal(mbedtls_x509write_crt_set_issuer_name(&cert,
                                                         "CN=test"), 0);
  assert_int_equal(mbedtls_x509write_crt_set_serial_raw(&cert, &serial, 1),
                   0);
  assert_int_equal(mbedtls_x509write_crt_set_validity(&cert,
                                                      "19700101000000",
                                                      "20991231235959"), 0);

  len = mbedtls_x509write_crt_der(&cert, pair->cert, TEST_DERSIZE,
                                  mbedtls_ctr_drbg_random, &g_drbg);
  assert_true(len > 0);
  pair->config.cert    = &pair->cert[TEST_DERSIZE - len];
  pair->config.certlen = len;

  len = mbedtls_pk_write_key_der(&key, pair->key, TEST_DERSIZE);
  assert_true(len > 0);
  pair->config.key     = &pair->key[TEST_DERSIZE - len];
  pair->config.keylen  = len;

  mbedtls_pk_free(&key);
  mbedtls_x509write_crt_free(&cert);
}

/****************************************************************************
 * Name: test_setup
 ****************************************************************************/

static void test_setup(void)
{
  size_t i;

  if (g_pair.config.cert == NULL)
    {
      for (i = 0; i < sizeof(g_data); i++)
        {
          g_data[i] = i * 7 + i / 256;
        }

      mbedtls_entropy_init(&g_entropy);
      mbedtls_ctr_drbg_init(&g_drbg);
      assert_int_equal(mbedtls_ctr_drbg_seed(&g_drbg, mbedtls_entropy_func,
                                             &g_entropy, NULL, 0), 0);
      test_pair(&g_pair);
    }
}

/****************************************************************************
 * Name: test_bio_send
 ****************************************************************************/

static int test_bio_send(FAR void *arg, FAR const unsigned char *data,
                         size_t len)
{
  FAR struct test_tls_s *tls = arg;
  ssize_t ret;

  ret = send(tls->sd, data, MIN(len, tls->piece), MSG_NOSIGNAL);
  assert_int_equal(http_server_poll(tls->server, 1), 0);
  return ret < 0 ? MBEDTLS_ERR_NET_SEND_FAILED : ret;
}

/****************************************************************************
 * Name: test_bio_recv
 *
 * Description:
 *   Receive, and run the server while there is nothing.
 *
 ****************************************************************************/

static int test_bio_recv(FAR void *arg, FAR unsigned char *buffer,
                         size_t len)
{
  FAR struct test_tls_s *tls = arg;
  ssize_t ret;
  int i;

  for (i = 0; i < TEST_MAXPOLLS; i++)
    {
      ret = recv(tls->sd, buffer, len, MSG_DONTWAIT);
      if (ret >= 0)
        {
          tls->received += ret;
          return ret;
        }

      if (errno != EAGAIN)
        {
          return MBEDTLS_ERR_NET_RECV_FAILED;
        }

      assert_int_equal(http_server_poll(tls->server, 1), 0);
    }

  return MBEDTLS_ERR_SSL_TIMEOUT;
}

/****************************************************************************
 * Name: test_connect
 ****************************************************************************/

static int test_connect(FAR struct http_server_s *server)
{
  struct sockaddr_in addr;
  int sd;

  memset(&addr, 0, sizeof(addr));
  addr.sin_family      = AF_INET;
  addr.sin_port        = htons(http_server_port(server));
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

  sd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
  assert_true(sd >= 0);
  assert_int_equal(connect(sd, (FAR struct sockaddr *)&addr, sizeof(addr)),
                   0);
  return sd;
}

/****************************************************************************
 * Name: test_open
 *
 * Description:
 *   Open a connection with TLS, but without its handshake.
 *
 ****************************************************************************/

static void test_open(FAR struct test_tls_s *tls,
                      FAR struct http_server_s *server, size_t piece,
                      mbedtls_ssl_protocol_version version)
{
  memset(tls, 0, sizeof(*tls));
  tls->server = server;
  tls->piece  = piece;
  tls->sd     = test_connect(server);

  mbedtls_ssl_config_init(&tls->conf);
  mbedtls_ssl_init(&tls->ssl);
  assert_int_equal(mbedtls_ssl_config_defaults(&tls->conf,
                                               MBEDTLS_SSL_IS_CLIENT,
                                               MBEDTLS_SSL_TRANSPORT_STREAM,
                                               MBEDTLS_SSL_PRESET_DEFAULT),
                   0);
  mbedtls_ssl_conf_authmode(&tls->conf, MBEDTLS_SSL_VERIFY_NONE);
  mbedtls_ssl_conf_rng(&tls->conf, mbedtls_ctr_drbg_random, &g_drbg);
  mbedtls_ssl_conf_min_tls_version(&tls->conf, version);
  mbedtls_ssl_conf_max_tls_version(&tls->conf, version);
  assert_int_equal(mbedtls_ssl_setup(&tls->ssl, &tls->conf), 0);
  assert_int_equal(mbedtls_ssl_set_hostname(&tls->ssl, NULL), 0);
  mbedtls_ssl_set_bio(&tls->ssl, tls, test_bio_send, test_bio_recv, NULL);
}

/****************************************************************************
 * Name: test_handshake
 *
 * Description:
 *   Do the handshake.  The server does one step in each poll, and has some
 *   short ones after the client ends.
 *
 ****************************************************************************/

static void test_handshake(FAR struct test_tls_s *tls)
{
  int i;

  assert_int_equal(mbedtls_ssl_handshake(&tls->ssl), 0);
  for (i = 0; i < 5; i++)
    {
      assert_int_equal(http_server_poll(tls->server, 1), 0);
    }
}

/****************************************************************************
 * Name: test_close
 ****************************************************************************/

static void test_close(FAR struct test_tls_s *tls)
{
  mbedtls_ssl_free(&tls->ssl);
  mbedtls_ssl_config_free(&tls->conf);
  close(tls->sd);
}

/****************************************************************************
 * Name: test_request
 *
 * Description:
 *   Send a request with a body, in as few records as possible, and check the
 *   end of the response, which has headers of an unknown length.
 *
 ****************************************************************************/

static void test_request(FAR struct test_tls_s *tls, FAR const char *head,
                         size_t bodylen, FAR const char *body, size_t len)
{
  FAR char *buffer;
  FAR char *start;
  size_t total = strlen(head) + bodylen;
  size_t done;
  int ret;

  buffer = malloc(MAX(total, len) + 256);
  assert_non_null(buffer);
  memcpy(buffer, head, total - bodylen);
  memcpy(&buffer[total - bodylen], g_data, bodylen);
  for (done = 0; done < total; done += ret)
    {
      ret = mbedtls_ssl_write(&tls->ssl, (FAR unsigned char *)&buffer[done],
                              total - done);
      assert_true(ret > 0);
    }

  done = 0;
  do
    {
      ret = mbedtls_ssl_read(&tls->ssl, (FAR unsigned char *)&buffer[done],
                             len + 255 - done);
#ifdef MBEDTLS_SSL_PROTO_TLS1_3
      if (ret == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET)
        {
          ret = 0;
          start = NULL;
          continue;
        }
#endif

      assert_true(ret > 0);
      done += ret;
      buffer[done] = '\0';
      start = strstr(buffer, "\r\n\r\n");
    }
  while (start == NULL || &buffer[done] - start < 4 + len);

  assert_memory_equal(buffer, STATUS_OK, sizeof(STATUS_OK) - 1);
  assert_int_equal(&buffer[done] - start, 4 + len);
  assert_memory_equal(start + 4, body, len);
  free(buffer);
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_server_tls_open
 ****************************************************************************/

void test_server_tls_open(FAR void **state)
{
  struct http_server_config_s config = g_config;
  FAR struct http_server_s *server;
  struct http_tls_config_s tls;
  FAR struct test_pair_s *other;

  test_setup();
  config.tls = &tls;

  /* The key of another certificate */

  other = calloc(1, sizeof(*other));
  assert_non_null(other);
  test_pair(other);
  tls         = g_pair.config;
  tls.key     = other->config.key;
  tls.keylen  = other->config.keylen;
  assert_int_equal(http_server_open(&config, &server), -EINVAL);
  free(other);

  /* Not a certificate, and not a key */

  tls         = g_pair.config;
  tls.cert    = g_data;
  assert_int_equal(http_server_open(&config, &server), -EINVAL);

  tls         = g_pair.config;
  tls.certlen--;
  assert_int_equal(http_server_open(&config, &server), -EINVAL);

  tls         = g_pair.config;
  tls.keylen  = 0;
  assert_int_equal(http_server_open(&config, &server), -EINVAL);

  tls         = g_pair.config;
  assert_int_equal(http_server_open(&config, &server), 0);
  http_server_close(server);
}

/****************************************************************************
 * Name: test_server_tls_requests
 ****************************************************************************/

void test_server_tls_requests(FAR void **state)
{
  static const mbedtls_ssl_protocol_version versions[] =
    {
#ifdef MBEDTLS_SSL_PROTO_TLS1_2
      MBEDTLS_SSL_VERSION_TLS1_2,
#endif
#ifdef MBEDTLS_SSL_PROTO_TLS1_3
      MBEDTLS_SSL_VERSION_TLS1_3,
#endif
    };

  static const size_t pieces[] =
    {
      TEST_PIECE, 100
    };

  FAR struct http_server_s *server;
  struct test_tls_s tls;
  unsigned char c;
  size_t i;

  test_setup();
  assert_int_equal(http_server_open(&g_config, &server), 0);
  for (i = 0; i < 2 * nitems(versions); i++)
    {
      test_open(&tls, server, pieces[i & 1], versions[i / 2]);
      test_handshake(&tls);

      /* The server uses the data of a long record in many parts, although
       * the socket has nothing more to receive.
       */

      test_request(&tls, "PUT /upload HTTP/1.1\r\nHost: a\r\n"
                   "Content-Length: 10000\r\n\r\n", TEST_UPLOAD, "10000", 5);
      test_request(&tls, "GET /large HTTP/1.1\r\nHost: a\r\n\r\n", 0,
                   g_data, sizeof(g_data));

      /* The client can check that nothing is missing at the end */

      test_request(&tls, "PUT /upload HTTP/1.1\r\nHost: a\r\n"
                   "Connection: close\r\nContent-Length: 1\r\n\r\n", 1,
                   "1", 1);
      assert_int_equal(mbedtls_ssl_read(&tls.ssl, &c, 1),
                       MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY);
      test_close(&tls);
    }

  http_server_close(server);
}

/****************************************************************************
 * Name: test_server_tls_session
 *
 * Description:
 *   A client that comes back receives no certificate.
 *
 ****************************************************************************/

void test_server_tls_session(FAR void **state)
{
#if defined(MBEDTLS_SSL_PROTO_TLS1_2) && \
    defined(MBEDTLS_SSL_SESSION_TICKETS) && defined(MBEDTLS_SSL_TICKET_C)
  FAR struct http_server_s *server;
  mbedtls_ssl_session session;
  struct test_tls_s tls;
  size_t received;

  test_setup();
  mbedtls_ssl_session_init(&session);
  assert_int_equal(http_server_open(&g_config, &server), 0);
  test_open(&tls, server, TEST_PIECE, MBEDTLS_SSL_VERSION_TLS1_2);
  test_handshake(&tls);
  assert_int_equal(mbedtls_ssl_get_session(&tls.ssl, &session), 0);
  received = tls.received;
  test_close(&tls);

  test_open(&tls, server, TEST_PIECE, MBEDTLS_SSL_VERSION_TLS1_2);
  assert_int_equal(mbedtls_ssl_set_session(&tls.ssl, &session), 0);
  test_handshake(&tls);
  assert_true(tls.received + g_pair.config.certlen < received);
  test_request(&tls, "PUT /upload HTTP/1.1\r\nHost: a\r\n"
               "Content-Length: 1\r\n\r\n", 1, "1", 1);
  test_close(&tls);

  mbedtls_ssl_session_free(&session);
  http_server_close(server);
#else
  skip();
#endif
}

/****************************************************************************
 * Name: test_server_tls_clients
 *
 * Description:
 *   Clients that are not of TLS, or that stop, do not keep the others out.
 *
 ****************************************************************************/

void test_server_tls_clients(FAR void **state)
{
  static const char request[] = "GET /large HTTP/1.1\r\nHost: a\r\n\r\n";

  FAR struct http_server_s *server;
  struct test_tls_s tls;
  int sd[TEST_NCONN];
  char buffer[64];
  ssize_t ret;
  size_t i;
  int n;

  test_setup();
  assert_int_equal(http_server_open(&g_config, &server), 0);

  /* HTTP without TLS */

  sd[0] = test_connect(server);
  assert_int_equal(send(sd[0], request, sizeof(request) - 1, 0),
                   sizeof(request) - 1);
  for (i = 0; i < TEST_MAXPOLLS; i++)
    {
      assert_int_equal(http_server_poll(server, 1), 0);
      ret = recv(sd[0], buffer, sizeof(buffer), MSG_DONTWAIT);
      if (ret == 0 || (ret < 0 && errno != EAGAIN))
        {
          break;
        }

      assert_true(ret < 0 || memcmp(buffer, "HTTP", 4) != 0);
    }

  assert_true(i < TEST_MAXPOLLS);
  close(sd[0]);

  /* Clients that send nothing take all the connections, but not for long */

  for (n = 0; n < TEST_NCONN; n++)
    {
      sd[n] = test_connect(server);
      assert_int_equal(http_server_poll(server, 10), 0);
    }

#ifdef MBEDTLS_SSL_PROTO_TLS1_2
  test_open(&tls, server, TEST_PIECE, MBEDTLS_SSL_VERSION_TLS1_2);
#else
  test_open(&tls, server, TEST_PIECE, MBEDTLS_SSL_VERSION_TLS1_3);
#endif
  test_handshake(&tls);
  test_request(&tls, request, 0, g_data, sizeof(g_data));
  test_close(&tls);
  for (n = 0; n < TEST_NCONN; n++)
    {
      close(sd[n]);
    }

  http_server_close(server);
}

#endif /* TEST_TLS */
