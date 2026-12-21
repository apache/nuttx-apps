/****************************************************************************
 * apps/testing/libc/net/src/test_lib_netdbent.c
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
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <setjmp.h>
#include <cmocka.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <netdb.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>

#include "cm_lib_netdbent.h"

#ifdef CONFIG_LIBC_NETDB

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define NAME_LEN 32

/****************************************************************************
 * Private Data
 ****************************************************************************/

#ifdef CONFIG_NETDB_HOSTFILE
/* The hosts file that the test writes when there is none.  The line with
 * a bad address must be skipped.
 */

static const char g_hosts[] =
  "# hosts file of cmocka_libc_net\n"
  "127.0.0.1 localhost loopback\n"
  "\n"
  "10.0.0.1\tgateway\n"
  "bad.address badname\n"
  "10.0.0.2 last\n";
#endif

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_getservent_table
 *
 * Description:
 *   getservent() returns each entry of the services table once, and
 *   getservbyname() finds each entry with the same port.  setservent()
 *   and endservent() go back to the first entry.
 *
 ****************************************************************************/

void test_getservent_table(FAR void **state)
{
  FAR struct servent *serv;
  char first[NAME_LEN];
  char name[NAME_LEN];
  char proto[NAME_LEN];
  int count = 0;
  int port;

  setservent(1);
  while ((serv = getservent()) != NULL)
    {
      assert_non_null(serv->s_name);
      assert_non_null(serv->s_proto);
      assert_non_null(serv->s_aliases);
      assert_null(serv->s_aliases[0]);
      assert_true(strcmp(serv->s_proto, "tcp") == 0 ||
                  strcmp(serv->s_proto, "udp") == 0);

      strlcpy(name, serv->s_name, sizeof(name));
      strlcpy(proto, serv->s_proto, sizeof(proto));
      port = serv->s_port;
      if (count == 0)
        {
          strlcpy(first, name, sizeof(first));
        }

      /* getservbyname() writes the same entry, but does not move the
       * position of getservent().
       */

      serv = getservbyname(name, proto);
      assert_non_null(serv);
      assert_int_equal(serv->s_port, port);
      count++;
    }

  assert_true(count > 0);
  assert_null(getservent());

  setservent(0);
  serv = getservent();
  assert_non_null(serv);
  assert_string_equal(serv->s_name, first);

  endservent();
  serv = getservent();
  assert_non_null(serv);
  assert_string_equal(serv->s_name, first);
  endservent();
}

/****************************************************************************
 * Name: test_getnetent_empty
 *
 * Description:
 *   There is no networks database: the network functions find nothing.
 *
 ****************************************************************************/

void test_getnetent_empty(FAR void **state)
{
  setnetent(1);
  assert_null(getnetent());
  assert_null(getnetbyname("loopback"));
  assert_null(getnetbyaddr(127, AF_INET));
  endnetent();
}

/****************************************************************************
 * Name: test_gethostent_file
 *
 * Description:
 *   gethostent() returns the entries of the hosts file in order and NULL
 *   at its end.  sethostent() and endhostent() go back to the first
 *   entry.  If there is no hosts file, the test writes one, checks each
 *   entry and removes the file; else it checks the entries of the file
 *   that is there.
 *
 ****************************************************************************/

void test_gethostent_file(FAR void **state)
{
#ifdef CONFIG_NETDB_HOSTFILE
  FAR const char *path = CONFIG_NETDB_HOSTCONF_PATH;
  FAR struct hostent *host;
  FAR struct in_addr *addr;
  char first[NAME_LEN];
  bool created = false;
  FAR FILE *stream;
  int count = 0;

  stream = fopen(path, "re");
  if (stream != NULL)
    {
      fclose(stream);
    }
  else
    {
      stream = fopen(path, "we");
      if (stream == NULL)
        {
          print_message("cannot write %s: %d\n", path, errno);
          skip();
        }

      assert_int_equal(fwrite(g_hosts, 1, sizeof(g_hosts) - 1, stream),
                       sizeof(g_hosts) - 1);
      assert_int_equal(fclose(stream), 0);
      created = true;
    }

  sethostent(1);
  while ((host = gethostent()) != NULL)
    {
      assert_non_null(host->h_name);
      assert_non_null(host->h_addr_list);
      assert_non_null(host->h_addr_list[0]);
      assert_true(host->h_addrtype == AF_INET ||
                  host->h_addrtype == AF_INET6);
      if (count == 0)
        {
          strlcpy(first, host->h_name, sizeof(first));
        }

      if (created)
        {
          addr = (FAR struct in_addr *)host->h_addr_list[0];
          assert_int_equal(host->h_addrtype, AF_INET);
          assert_int_equal(host->h_length, sizeof(struct in_addr));
          switch (count)
            {
              case 0:
                assert_string_equal(host->h_name, "localhost");
                assert_int_equal(addr->s_addr, htonl(INADDR_LOOPBACK));
                assert_non_null(host->h_aliases);
                assert_string_equal(host->h_aliases[0], "loopback");
                assert_null(host->h_aliases[1]);
                break;

              case 1:
                assert_string_equal(host->h_name, "gateway");
                assert_int_equal(addr->s_addr, inet_addr("10.0.0.1"));
                break;

              case 2:
                assert_string_equal(host->h_name, "last");
                assert_int_equal(addr->s_addr, inet_addr("10.0.0.2"));
                break;

              default:
                fail_msg("entry %d: %s", count, host->h_name);
                break;
            }
        }

      count++;
    }

  if (created)
    {
      assert_int_equal(count, 3);
    }

  assert_null(gethostent());

  if (count > 0)
    {
      sethostent(0);
      host = gethostent();
      assert_non_null(host);
      assert_string_equal(host->h_name, first);

      endhostent();
      host = gethostent();
      assert_non_null(host);
      assert_string_equal(host->h_name, first);
    }

  endhostent();
  if (created)
    {
      assert_int_equal(unlink(path), 0);
    }
#else
  /* Without a hosts file there are no entries */

  sethostent(1);
  assert_null(gethostent());
  endhostent();
#endif
}

#endif /* CONFIG_LIBC_NETDB */
