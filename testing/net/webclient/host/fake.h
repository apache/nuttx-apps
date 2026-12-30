/****************************************************************************
 * apps/testing/net/webclient/host/fake.h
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

#ifndef __APPS_TESTING_NET_WEBCLIENT_HOST_FAKE_H
#define __APPS_TESTING_NET_WEBCLIENT_HOST_FAKE_H

/* A network and a heap that are only functions, for tests on the host.  The
 * Makefile gives them to the library in place of the ones of the C library.
 * So a test needs no server, always has the same result, and can let each
 * single call fail.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>
#include <nuttx/compiler.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/time.h>

#include "netutils/webclient.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define FAKE_MAXANSWERS 4
#define FAKE_MAXSENT    4096
#define FAKE_MAXCALLS   4096
#define FAKE_NEVER      UINT32_MAX
#define FAKE_PATH       "/local/socket"

/* What libFuzzer calls, with a name as in the coding standard */

#define fuzz_one        LLVMFuzzerTestOneInput

/* An error of the test: it ends the program, also a fuzzer */

#define FAKE_CHECK(e) \
  do \
    { \
      if (!(e)) \
        { \
          fake_failed(__FILE__, __LINE__, #e); \
        } \
    } \
  while (0)

/****************************************************************************
 * Public Types
 ****************************************************************************/

/* What a socket can have to wait for */

enum fake_op_e
{
  FAKE_CONNECT,
  FAKE_SEND,
  FAKE_RECV,
  FAKE_NOPS
};

/* What the server sends on one connection.  Behind a proxy this is first the
 * answer to CONNECT, and then the one of the server.
 */

struct fake_answer_s
{
  FAR const char *data;
  size_t len;
};

/* A request that must have a good end, for memory.c and faults.c */

struct fake_case_s
{
  FAR const char *name;
  FAR const char *url;
  FAR const char *proxy;
  FAR const char *answers[FAKE_MAXANSWERS];
  FAR const char *local;       /* The path of a local socket, or NULL */
};

struct fake_s
{
  /* The script */

  struct fake_answer_s answers[FAKE_MAXANSWERS];
  int nanswers;                /* A further connection is refused */
  int fd;                      /* The descriptor of a socket */
  bool nonblock;               /* How TLS connections behave */
  uint32_t seed;               /* The pieces of the data.  0: as large as
                                * possible, 1: single bytes, else random
                                */
  bool interrupt;              /* A signal interrupts each connect() */
  unsigned int timeout;        /* What the request must have, in seconds */
  uint32_t delay[FAKE_NOPS];   /* How long each operation takes, in ms */
  uint32_t signals;            /* A signal comes each so many ms, 0: none */
  bool early;                  /* The first poll() says ready too early, as
                                * for a send() that needs more space
                                */
  bool nohandle;               /* TLS has only one connection, and does not
                                * set *connp
                                */
  bool strip;                  /* TLS without a proxy: skip the answer to
                                * CONNECT, as if there were one
                                */

  /* Which call fails, from 1, and how.  0 is none. */

  int fail_call;
  int fail_errno;

  /* What the library did */

  FAR const char *calls[FAKE_MAXCALLS];
  int ncalls;
  int nconnect;                /* Connections that were made */
  int nopen;                   /* And are open now */
  uint64_t clock;              /* In ms.  Only a socket that waits moves it */
  size_t heap;                 /* Bytes, now */
  size_t peak;                 /* The most at one time */
  unsigned int nblocks;        /* Allocations until now */

  /* All that was sent, for each connection */

  char host[FAKE_MAXANSWERS][CONFIG_WEBCLIENT_MAXHOSTNAME + 8];
  bool tls[FAKE_MAXANSWERS];
  char sent[FAKE_MAXANSWERS][FAKE_MAXSENT];
  size_t nsent[FAKE_MAXANSWERS];
  size_t tunnel[FAKE_MAXANSWERS]; /* Where TLS began in a tunnel, or 0 */
};

/****************************************************************************
 * Public Data
 ****************************************************************************/

extern struct fake_s g_fake;
extern const struct fake_case_s g_fake_cases[];
extern const int g_fake_ncases;
extern const struct webclient_tls_ops g_fake_tls_ops;
extern struct timeval g_fake_timeouts[2]; /* SO_RCVTIMEO, SO_SNDTIMEO */

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

void fake_failed(FAR const char *file, int line, FAR const char *text);
void fake_reset(void);
int fake_socket(int domain, int type, int protocol);
int fake_closefd(int fd);
void fake_answer(FAR const char *data, size_t len);
void fake_check_end(void);
void fake_check_poll(FAR struct webclient_context *ctx, bool callback);
void fake_case(FAR const struct fake_case_s *c,
               FAR struct webclient_context *ctx);
size_t fake_check_request(FAR const char *text, size_t len, bool absolute);

#endif /* __APPS_TESTING_NET_WEBCLIENT_HOST_FAKE_H */
