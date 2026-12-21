/****************************************************************************
 * apps/testing/drivers/crypto/stateless.c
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

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <setjmp.h>
#include <cmocka.h>

#include <errno.h>
#include <stdbool.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <crypto/cryptodev.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define DATA_LEN        64
#define GCM_IV_LEN      12
#define GCM_TAG_LEN     16

/****************************************************************************
 * Private Data
 ****************************************************************************/

static int g_fd = -1;
static uint8_t g_key[32];
static uint8_t g_iv[16];
static uint8_t g_aad[20];
static uint8_t g_data[DATA_LEN];

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static int session_update_aad(FAR struct crypt_op *cop)
{
  struct crypt_op request = *cop;
  int ret;

  request.flags = COP_FLAG_UPDATE_AAD;
  request.len = 0;
  request.src = NULL;
  request.dst = NULL;
  request.mac = NULL;
  request.olen = 0;
  ret = ioctl(g_fd, CIOCCRYPT, &request);
  if (ret < 0)
    {
      return -errno;
    }

  return request.status;
}

static int session_update_data(FAR struct crypt_op *cop, uint32_t olen)
{
  struct crypt_op request = *cop;
  int ret;

  request.flags = COP_FLAG_UPDATE;
  request.iv = NULL;
  request.ivlen = 0;
  request.aad = NULL;
  request.aadlen = 0;
  request.mac = NULL;
  request.olen = olen;
  ret = ioctl(g_fd, CIOCCRYPT, &request);
  if (ret < 0)
    {
      return -errno;
    }

  return request.status;
}

static int session_final(FAR struct crypt_op *cop)
{
  struct crypt_op request = *cop;
  int ret;

  request.flags = 0;
  request.iv = NULL;
  request.ivlen = 0;
  request.aad = NULL;
  request.aadlen = 0;
  request.src = NULL;
  request.dst = NULL;
  request.len = 0;
  ret = ioctl(g_fd, CIOCCRYPT, &request);
  if (ret < 0)
    {
      return -errno;
    }

  return request.status;
}

static int session_once(FAR struct crypt_op *cop)
{
  struct crypt_op request = *cop;
  int ret;

  ret = ioctl(g_fd, CIOCCRYPT, &request);
  if (ret < 0)
    {
      return -errno;
    }

  return request.status;
}

static int session_run(FAR struct session_op *sop, FAR struct crypt_op *cop)
{
  struct session_op session = *sop;
  int ret;

  if (ioctl(g_fd, CIOCGSESSION, &session) < 0)
    {
      return -errno;
    }

  cop->ses = session.ses;

  if (cop->aad != NULL)
    {
      /* AEAD: feed the iv and the aad, stream the data, close for
       * the tag.
       */

      ret = session_update_aad(cop);
      if (ret == 0)
        {
          ret = session_update_data(cop, cop->len);
        }

      if (ret == 0)
        {
          ret = session_final(cop);
        }
    }
  else if (cop->mac != NULL && cop->iterations == 0)
    {
      /* MAC: stream the data, close for the digest.
       */

      ret = session_update_data(cop, 0);
      if (ret == 0)
        {
          ret = session_final(cop);
        }
    }
  else
    {
      /* PBKDF2: iterations make it a single call.
       */

      ret = session_once(cop);
    }

  ioctl(g_fd, CIOCFSESSION, &session.ses);
  return ret;
}

static int stateless_run(FAR struct session_op *sop,
                         FAR struct crypt_op *cop)
{
  struct crypt_stateless cst;

  cst.sop = *sop;
  cst.cop = *cop;
  if (ioctl(g_fd, CIOCCRYPTSTATELESS, &cst) < 0)
    {
      return -errno;
    }

  return cst.cop.status;
}

/* Skip, rather than fail, an algorithm the backend does not provide. */

static void check_mac(int mac_alg, size_t key_len, size_t mac_len,
                      size_t data_len, uint32_t iterations)
{
  struct session_op sop;
  struct crypt_op cop;
  uint8_t ref[64];
  uint8_t out[64];
  int ret;

  memset(&sop, 0, sizeof(sop));
  sop.mac = mac_alg;
  sop.mackey = (caddr_t)g_key;
  sop.mackeylen = key_len;
  if (mac_alg == CRYPTO_AES_128_CMAC || mac_alg == CRYPTO_AES_256_CMAC)
    {
      sop.cipher = CRYPTO_AES_CMAC;
      sop.key = (caddr_t)g_key;
      sop.keylen = key_len;
    }

  memset(&cop, 0, sizeof(cop));
  cop.op = COP_ENCRYPT;
  cop.src = (caddr_t)g_data;
  cop.len = data_len;
  cop.olen = mac_len;
  cop.iterations = iterations;

  memset(ref, 0, sizeof(ref));
  cop.mac = (caddr_t)ref;
  ret = session_run(&sop, &cop);
  assert_int_equal(ret, 0);

  memset(out, 0xa5, sizeof(out));
  cop.mac = (caddr_t)out;
  assert_int_equal(stateless_run(&sop, &cop), 0);
  assert_memory_equal(ref, out, mac_len);
}

static void check_cipher(int cipher_alg, size_t key_len, int operation)
{
  struct session_op sop;
  struct crypt_op cop;
  uint8_t ref[DATA_LEN];
  uint8_t out[DATA_LEN];
  uint8_t ctrkey[20];
  int ret;

  memset(&sop, 0, sizeof(sop));
  sop.cipher = cipher_alg;
  sop.key = (caddr_t)g_key;
  sop.keylen = key_len;
  if (cipher_alg == CRYPTO_AES_CTR)
    {
      /* AES-CTR carries a 4-byte nonce at the end of the key buffer */

      memcpy(ctrkey, g_key, 16);
      memset(ctrkey + 16, 0x9e, 4);
      sop.key = (caddr_t)ctrkey;
      sop.keylen = 20;
    }

  sop.op = operation;

  memset(&cop, 0, sizeof(cop));
  cop.op = operation;
  cop.src = (caddr_t)g_data;
  cop.len = DATA_LEN;
  cop.olen = DATA_LEN;
  cop.iv = (caddr_t)g_iv;
  cop.ivlen = sizeof(g_iv);

  cop.dst = (caddr_t)ref;
  ret = session_run(&sop, &cop);
  assert_int_equal(ret, 0);

  memset(out, 0xa5, sizeof(out));
  cop.dst = (caddr_t)out;
  assert_int_equal(stateless_run(&sop, &cop), 0);
  assert_memory_equal(ref, out, DATA_LEN);
}

static void check_gcm(size_t key_len, int operation)
{
  struct session_op sop;
  struct crypt_op cop;
  uint8_t ref[DATA_LEN];
  uint8_t out[DATA_LEN];
  uint8_t reftag[GCM_TAG_LEN];
  uint8_t tag[GCM_TAG_LEN];
  int ret;

  memset(&sop, 0, sizeof(sop));
  sop.cipher = CRYPTO_AES_GCM_16;
  sop.key = (caddr_t)g_key;
  sop.keylen = key_len;
  sop.op = operation;
  sop.mackey = (caddr_t)g_key;
  sop.mackeylen = key_len;
  if (key_len == 16)
    {
      sop.mac = CRYPTO_AES_128_GMAC;
    }
  else
    {
      sop.mac = CRYPTO_AES_256_GMAC;
    }

  memset(&cop, 0, sizeof(cop));
  cop.op = operation;
  cop.src = (caddr_t)g_data;
  cop.len = DATA_LEN;
  cop.olen = GCM_TAG_LEN;
  cop.iv = (caddr_t)g_iv;
  cop.ivlen = GCM_IV_LEN;
  cop.aad = (caddr_t)g_aad;
  cop.aadlen = sizeof(g_aad);

  cop.dst = (caddr_t)ref;
  cop.mac = (caddr_t)reftag;
  ret = session_run(&sop, &cop);
  assert_int_equal(ret, 0);

  memset(out, 0xa5, sizeof(out));
  memset(tag, 0xa5, sizeof(tag));
  cop.dst = (caddr_t)out;
  cop.mac = (caddr_t)tag;
  assert_int_equal(stateless_run(&sop, &cop), 0);
  assert_memory_equal(ref, out, DATA_LEN);
  assert_memory_equal(reftag, tag, GCM_TAG_LEN);
}

static void test_stateless_hash(void **state)
{
  check_mac(CRYPTO_SHA1, 0, 20, DATA_LEN, 0);
  check_mac(CRYPTO_SHA2_256, 0, 32, DATA_LEN, 0);
  check_mac(CRYPTO_SHA2_512, 0, 64, DATA_LEN, 0);
  check_mac(CRYPTO_SHA2_256, 0, 32, 0, 0);
}

static void test_stateless_hmac(void **state)
{
  check_mac(CRYPTO_SHA1_HMAC, 20, 20, DATA_LEN, 0);
  check_mac(CRYPTO_SHA2_256_HMAC, 32, 32, DATA_LEN, 0);
}

static void test_stateless_cmac(void **state)
{
  check_mac(CRYPTO_AES_128_CMAC, 16, 16, DATA_LEN, 0);
  check_mac(CRYPTO_AES_256_CMAC, 32, 16, DATA_LEN, 0);
}

static void test_stateless_pbkdf2(void **state)
{
  check_mac(CRYPTO_PBKDF2_HMAC_SHA1, 16, 20, 16, 1000);
  check_mac(CRYPTO_PBKDF2_HMAC_SHA256, 16, 32, 16, 1000);
}

static void test_stateless_cipher(void **state)
{
  check_cipher(CRYPTO_AES_CBC, 16, COP_ENCRYPT);
  check_cipher(CRYPTO_AES_CBC, 16, COP_DECRYPT);
  check_cipher(CRYPTO_AES_256_CBC, 32, COP_ENCRYPT);
  check_cipher(CRYPTO_AES_CTR, 16, COP_ENCRYPT);
}

static void test_stateless_gcm(void **state)
{
  check_gcm(16, COP_ENCRYPT);
  check_gcm(32, COP_ENCRYPT);
}

static int setup(void **state)
{
  int fd;
  size_t i;

  fd = open("/dev/crypto", O_RDWR, 0);
  if (fd < 0)
    {
      return -1;
    }

  if (ioctl(fd, CRIOGET, &g_fd) < 0)
    {
      close(fd);
      return -1;
    }

  close(fd);
  for (i = 0; i < sizeof(g_key); i++)
    {
      g_key[i] = i * 7 + 1;
    }

  for (i = 0; i < sizeof(g_iv); i++)
    {
      g_iv[i] = i * 13 + 5;
    }

  for (i = 0; i < sizeof(g_aad); i++)
    {
      g_aad[i] = i * 3 + 2;
    }

  for (i = 0; i < sizeof(g_data); i++)
    {
      g_data[i] = i * 31 + 17;
    }

  return 0;
}

static int teardown(void **state)
{
  close(g_fd);
  g_fd = -1;
  return 0;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  const struct CMUnitTest tests[] =
  {
    cmocka_unit_test(test_stateless_hash),
    cmocka_unit_test(test_stateless_hmac),
    cmocka_unit_test(test_stateless_cmac),
    cmocka_unit_test(test_stateless_pbkdf2),
    cmocka_unit_test(test_stateless_cipher),
    cmocka_unit_test(test_stateless_gcm),
  };

  return cmocka_run_group_tests(tests, setup, teardown);
}
