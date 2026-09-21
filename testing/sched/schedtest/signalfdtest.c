/****************************************************************************
 * apps/testing/sched/schedtest/signalfdtest.c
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

/* Regression test for the signalfd notify-path use-after-free, faithfully
 * reproducing the monkey/miwear topology that first exposed it:
 *
 *   - Poller and sender are SEPARATE task groups: the poller is spawned via
 *     task_create() (own group), the sender is this test task (own group).
 *   - The poller runs a signalfd (+ timerfd when available) poll() loop with
 *     SIGTERM collected into the signalfd mask, like the monkey component.
 *   - The sender issues a process-directed kill(pid, SIGTERM); dispatch runs
 *     across groups.  On the buggy baseline this drove a per-device
 *     SA_KERNELHAND callback in the SENDER context, walking the poller-group
 *     owned dev->fds[].
 *   - The higher-priority poller is woken by poll_notify()'s nxsem_post()
 *     with an immediate context switch, closes its fds (freeing the device)
 *     and exits, and only then does the sender resume -- walking the freed
 *     device.  With CONFIG_MM_FILL_ALLOCATIONS this is a deterministic UAF.
 *
 * The test also asserts FUNCTIONAL correctness, not merely "no crash": every
 * round the poller must wake via POLLIN on the signalfd, read back the
 * SIGTERM siginfo, and exit(0) to be reaped by waitpid().
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <sys/signalfd.h>
#include <sys/wait.h>
#include <signal.h>
#include <poll.h>
#include <unistd.h>
#include <sched.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <setjmp.h>
#include <stdint.h>
#include <cmocka.h>

#ifdef CONFIG_TIMER_FD
#  include <sys/timerfd.h>
#endif

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define ROUNDS          64
#define SIG_UAF         SIGTERM

/* Poller result codes, published to the sender (flat build shares globals) */

#define PR_NONE         0
#define PR_OK           1
#define PR_ERR_SFD      (-1)
#define PR_ERR_POLL     (-2)
#define PR_ERR_NOPOLLIN (-3)
#define PR_ERR_READ     (-4)
#define PR_ERR_SIGNO    (-5)

/****************************************************************************
 * Private Data
 ****************************************************************************/

static volatile bool g_poller_armed;
static volatile int  g_poller_result;

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/* Poller task (monkey): signalfd (+ timerfd) poll() loop.  Verifies it woke
 * on the signalfd POLLIN and read back SIGTERM, then closes the fds (freeing
 * the device) and exits.
 */

static int poller_main(int argc, FAR char *argv[])
{
  struct signalfd_siginfo ssi;
  struct pollfd pfds[2];
  sigset_t mask;
  nfds_t nfds = 1;
  int result = PR_OK;
  ssize_t n;
  int sfd;
  int ret;
#ifdef CONFIG_TIMER_FD
  struct itimerspec its;
  int tfd;
#endif

  sigemptyset(&mask);
  sigaddset(&mask, SIG_UAF);
  sigprocmask(SIG_BLOCK, &mask, NULL);

  sfd = signalfd(-1, &mask, 0);
  if (sfd < 0)
    {
      g_poller_result = PR_ERR_SFD;
      return 1;
    }

  pfds[0].fd      = sfd;
  pfds[0].events  = POLLIN;
  pfds[0].revents = 0;

#ifdef CONFIG_TIMER_FD
  tfd = timerfd_create(CLOCK_MONOTONIC, 0);
  if (tfd >= 0)
    {
      /* Long timeout so the timer never fires; it only makes poll()
       * multi-fd, matching the monkey event loop shape.
       */

      its.it_value.tv_sec     = 100;
      its.it_value.tv_nsec    = 0;
      its.it_interval.tv_sec  = 0;
      its.it_interval.tv_nsec = 0;
      timerfd_settime(tfd, 0, &its, NULL);

      pfds[1].fd      = tfd;
      pfds[1].events  = POLLIN;
      pfds[1].revents = 0;
      nfds = 2;
    }
#endif

  g_poller_armed = true;
  ret = poll(pfds, nfds, 5000);

  /* Functional assertions: must wake via signalfd POLLIN and read SIGTERM. */

  if (ret <= 0)
    {
      result = PR_ERR_POLL;
    }
  else if (!(pfds[0].revents & POLLIN))
    {
      result = PR_ERR_NOPOLLIN;
    }
  else
    {
      n = read(sfd, &ssi, sizeof(ssi));
      if (n != (ssize_t)sizeof(ssi))
        {
          result = PR_ERR_READ;
        }
      else if (ssi.ssi_signo != (uint32_t)SIG_UAF)
        {
          result = PR_ERR_SIGNO;
        }
    }

  g_poller_result = result;

  /* Wakeup path: free the device while the sender may still be mid-notify. */

  close(sfd);
#ifdef CONFIG_TIMER_FD
  if (nfds == 2)
    {
      close(tfd);
    }
#endif

  return result == PR_OK ? 0 : 1;
}

static void test_signalfd_notify_uaf(FAR void **state)
{
  struct sched_param param;
  int poller_prio;
  int round;

  /* Poller must outrank the sender so nxsem_post() switches to it
   * immediately while the sender is still inside the notify walk.
   */

  assert_int_equal(sched_getparam(0, &param), 0);
  poller_prio = param.sched_priority + 20;
  if (poller_prio > SCHED_PRIORITY_MAX)
    {
      poller_prio = SCHED_PRIORITY_MAX;
    }

  for (round = 0; round < ROUNDS; round++)
    {
      pid_t pid;
      int stat;

      g_poller_armed  = false;
      g_poller_result = PR_NONE;

      pid = task_create("sigfd_poller", poller_prio,
                        CONFIG_TESTING_SCHEDTEST_STACKSIZE,
                        poller_main, NULL);
      assert_true(pid > 0);

      /* Wait until the poller is blocked in poll(). */

      while (!g_poller_armed)
        {
          usleep(1000);
        }

      usleep(2000);

      /* Process-directed kill to the poller's group: dispatch runs in this
       * (sender) context, notifies the poller, which wakes with an immediate
       * switch and frees the device before we resume.
       */

      assert_int_equal(kill(pid, SIG_UAF), 0);

      assert_int_equal(waitpid(pid, &stat, 0), pid);
      assert_true(WIFEXITED(stat));
      assert_int_equal(WEXITSTATUS(stat), 0);
      assert_int_equal(g_poller_result, PR_OK);
    }
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  cmocka_set_message_output(CM_OUTPUT_STDOUT);

  const struct CMUnitTest tests[] =
    {
      cmocka_unit_test(test_signalfd_notify_uaf),
    };

  return cmocka_run_group_tests(tests, NULL, NULL);
}
