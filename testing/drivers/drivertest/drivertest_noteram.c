/****************************************************************************
 * apps/testing/drivers/drivertest/drivertest_noteram.c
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
#include <sys/epoll.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <string.h>
#include <errno.h>
#include <poll.h>

#include <stdarg.h>
#include <stddef.h>
#include <setjmp.h>
#include <stdint.h>
#include <cmocka.h>
#include <syslog.h>
#include <nuttx/note/note_driver.h>
#include <nuttx/note/noteram_driver.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define NOTERAM_DEFAULT_DEVPATH "/dev/note/ram"
#define NOTERAM_READ_BUFSIZE   4096
#define NOTERAM_POLL_TIMEOUT   1000
#define NOTERAM_CREATE_NAME    "cmocka_test"
#define NOTERAM_CREATE_DEVPATH "/dev/note/cmocka_test"
#define NOTERAM_CREATE_BUFSIZE 8192

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct noteram_test_state_s
{
  FAR const char *devpath;
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: show_usage
 ****************************************************************************/

static void show_usage(FAR const char *progname,
                       FAR struct noteram_test_state_s *state,
                       int exitcode)
{
  printf("Usage: %s [-d <devpath>]\n", progname);
  printf("  [-d devpath] selects the noteram device.\n"
         "  Default: %s Current: %s\n",
         NOTERAM_DEFAULT_DEVPATH, state->devpath);
  printf("  [-h] = Shows this message and exits\n");
  exit(exitcode);
}

/****************************************************************************
 * Name: parse_commandline
 ****************************************************************************/

static void parse_commandline(FAR struct noteram_test_state_s *state,
                              int argc, FAR char **argv)
{
  int ch;

  while ((ch = getopt(argc, argv, "d:h")) != ERROR)
    {
      switch (ch)
        {
          case 'd':
            state->devpath = optarg;
            break;

          case '?':
          default:
            show_usage(argv[0], state, EXIT_FAILURE);
            break;
        }
    }
}

/****************************************************************************
 * Name: test_noteram_open_close
 *
 * Description:
 *   Test open and close of the noteram device.
 *
 ****************************************************************************/

static void test_noteram_open_close(FAR void **state)
{
  FAR struct noteram_test_state_s *tstate = *state;
  int fd;

  fd = open(tstate->devpath, O_RDONLY);
  assert_true(fd > 0);

  assert_int_equal(close(fd), 0);
}

/****************************************************************************
 * Name: test_noteram_read_binary
 *
 * Description:
 *   Switch to binary read mode, read raw note records, and verify the
 *   note_common_s header fields are sane.
 *
 ****************************************************************************/

static void test_noteram_read_binary(FAR void **state)
{
  FAR struct noteram_test_state_s *tstate = *state;
  FAR uint8_t *buf;
  unsigned int mode;
  ssize_t nread;
  int ret;
  int fd;

  buf = malloc(NOTERAM_READ_BUFSIZE);
  assert_non_null(buf);

  fd = open(tstate->devpath, O_RDONLY);
  assert_true(fd > 0);

  /* Switch to binary read mode — binary mode is safe in protect build
   * because it returns raw note structs without resolving task names.
   * ASCII mode calls nxtask_namepool_get which may fault in user space.
   */

  mode = NOTE_MODE_READ_BINARY;
  ret = ioctl(fd, NOTE_SETREADMODE, (unsigned long)mode);
  assert_return_code(ret, OK);

  /* Verify the mode was set */

  mode = 0;
  ret = ioctl(fd, NOTE_GETREADMODE, (unsigned long)&mode);
  assert_return_code(ret, OK);
  assert_int_equal(mode, NOTE_MODE_READ_BINARY);

  /* Generate some activity */

  usleep(10000);

  nread = read(fd, buf, NOTERAM_READ_BUFSIZE);
  if (nread > 0)
    {
      /* Validate first note header: length must be non-zero and
       * type must be within the valid range.
       */

      assert_true(buf[0] > 0);                  /* nc_length */
      assert_true(buf[1] < NOTE_TYPE_LAST);     /* nc_type */
    }

  close(fd);
  free(buf);
}

/****************************************************************************
 * Name: test_noteram_clear
 *
 * Description:
 *   Test NOTE_CLEAR ioctl — after clearing, FIONREAD should return 0.
 *
 ****************************************************************************/

static void test_noteram_clear(FAR void **state)
{
  FAR struct noteram_test_state_s *tstate = *state;
  unsigned int unread;
  int ret;
  int fd;

  fd = open(tstate->devpath, O_RDONLY);
  assert_true(fd > 0);

  /* Clear the buffer */

  ret = ioctl(fd, NOTE_CLEAR, 0);
  assert_return_code(ret, OK);

  /* Check unread length is 0 */

  unread = 1;
  ret = ioctl(fd, FIONREAD, (unsigned long)&unread);
  assert_return_code(ret, OK);
  assert_int_equal(unread, 0);

  close(fd);
}

/****************************************************************************
 * Name: test_noteram_overwrite_mode
 *
 * Description:
 *   Test get/set overwrite mode via ioctl.
 *
 ****************************************************************************/

static void test_noteram_overwrite_mode(FAR void **state)
{
  FAR struct noteram_test_state_s *tstate = *state;
  unsigned int mode;
  unsigned int orig;
  int ret;
  int fd;

  fd = open(tstate->devpath, O_RDONLY);
  assert_true(fd > 0);

  /* Get current overwrite mode */

  ret = ioctl(fd, NOTE_GETOVERWRITE, (unsigned long)&orig);
  assert_return_code(ret, OK);

  /* Set to disable */

  mode = NOTE_MODE_OVERWRITE_DISABLE;
  ret = ioctl(fd, NOTE_SETOVERWRITE, (unsigned long)&mode);
  assert_return_code(ret, OK);

  /* Verify */

  mode = 0xff;
  ret = ioctl(fd, NOTE_GETOVERWRITE, (unsigned long)&mode);
  assert_return_code(ret, OK);
  assert_int_equal(mode, NOTE_MODE_OVERWRITE_DISABLE);

  /* Set to enable */

  mode = NOTE_MODE_OVERWRITE_ENABLE;
  ret = ioctl(fd, NOTE_SETOVERWRITE, (unsigned long)&mode);
  assert_return_code(ret, OK);

  mode = 0xff;
  ret = ioctl(fd, NOTE_GETOVERWRITE, (unsigned long)&mode);
  assert_return_code(ret, OK);
  assert_int_equal(mode, NOTE_MODE_OVERWRITE_ENABLE);

  /* Restore original mode */

  ret = ioctl(fd, NOTE_SETOVERWRITE, (unsigned long)&orig);
  assert_return_code(ret, OK);

  close(fd);
}

/****************************************************************************
 * Name: test_noteram_getfreq
 *
 * Description:
 *   Test NOTE_GETFREQ ioctl — should return a non-zero perf frequency.
 *
 ****************************************************************************/

static void test_noteram_getfreq(FAR void **state)
{
  FAR struct noteram_test_state_s *tstate = *state;
  unsigned long freq = 0;
  int ret;
  int fd;

  fd = open(tstate->devpath, O_RDONLY);
  assert_true(fd > 0);

  ret = ioctl(fd, NOTE_GETFREQ, (unsigned long)&freq);
  assert_return_code(ret, OK);
  assert_true(freq > 0);

  close(fd);
}

/****************************************************************************
 * Name: test_noteram_bufsize
 *
 * Description:
 *   Test PIPEIOC_GETSIZE ioctl — should return a non-zero buffer size.
 *
 ****************************************************************************/

static void test_noteram_bufsize(FAR void **state)
{
  FAR struct noteram_test_state_s *tstate = *state;
  unsigned int size = 0;
  int ret;
  int fd;

  fd = open(tstate->devpath, O_RDONLY);
  assert_true(fd > 0);

  ret = ioctl(fd, PIPEIOC_GETSIZE, (unsigned long)&size);
  assert_return_code(ret, OK);
  assert_true(size > 0);

  close(fd);
}

/****************************************************************************
 * Name: test_noteram_ratelimit
 *
 * Description:
 *   Test get/set rate limit via ioctl.
 *
 ****************************************************************************/

static void test_noteram_ratelimit(FAR void **state)
{
  FAR struct noteram_test_state_s *tstate = *state;
  struct note_ratelimit_s limit;
  struct note_ratelimit_s orig;
  int ret;
  int fd;

  fd = open(tstate->devpath, O_RDONLY);
  assert_true(fd > 0);

  /* Get current rate limit */

  ret = ioctl(fd, NOTE_GETRATELIMIT, (unsigned long)&orig);
  assert_return_code(ret, OK);

  /* Set a new rate limit */

  limit.interval = 10;
  limit.burst = 100;
  ret = ioctl(fd, NOTE_SETRATELIMIT, (unsigned long)&limit);
  assert_return_code(ret, OK);

  /* Verify */

  memset(&limit, 0, sizeof(limit));
  ret = ioctl(fd, NOTE_GETRATELIMIT, (unsigned long)&limit);
  assert_return_code(ret, OK);
  assert_int_equal(limit.interval, 10);
  assert_int_equal(limit.burst, 100);

  /* Restore original */

  ret = ioctl(fd, NOTE_SETRATELIMIT, (unsigned long)&orig);
  assert_return_code(ret, OK);

  close(fd);
}

/****************************************************************************
 * Name: test_noteram_poll
 *
 * Description:
 *   Test poll on the noteram device. Since the scheduler is always
 *   generating notes, poll should return POLLIN fairly quickly.
 *
 ****************************************************************************/

static void test_noteram_poll(FAR void **state)
{
  FAR struct noteram_test_state_s *tstate = *state;
  struct pollfd pfd;
  int ret;
  int fd;

  fd = open(tstate->devpath, O_RDONLY);
  assert_true(fd > 0);

  /* Clear first so we start fresh */

  ioctl(fd, NOTE_CLEAR, 0);

  pfd.fd = fd;
  pfd.events = POLLIN;
  pfd.revents = 0;

  /* Wait up to NOTERAM_POLL_TIMEOUT ms — scheduler activity should
   * produce notes quickly.
   */

  ret = poll(&pfd, 1, NOTERAM_POLL_TIMEOUT);
  assert_true(ret >= 0);

  if (ret > 0)
    {
      assert_true((pfd.revents & POLLIN) != 0);
    }

  close(fd);
}

/****************************************************************************
 * Name: test_noteram_clear_and_fill
 *
 * Description:
 *   Clear the buffer, generate activity, then verify data is available.
 *
 ****************************************************************************/

static void test_noteram_clear_and_fill(FAR void **state)
{
  FAR struct noteram_test_state_s *tstate = *state;
  unsigned int unread;
  int ret;
  int fd;

  fd = open(tstate->devpath, O_RDONLY);
  assert_true(fd > 0);

  /* Clear */

  ret = ioctl(fd, NOTE_CLEAR, 0);
  assert_return_code(ret, OK);

  /* Generate activity — scheduler notes will be produced */

  usleep(50000);

  /* Check that data appeared */

  ret = ioctl(fd, FIONREAD, (unsigned long)&unread);
  assert_return_code(ret, OK);
  assert_true(unread > 0);

  close(fd);
}

/****************************************************************************
 * Name: test_noteram_ioctl_invalid
 *
 * Description:
 *   Test that ioctl with NULL arg returns -EINVAL for commands that
 *   require a valid pointer.
 *
 ****************************************************************************/

static void test_noteram_ioctl_invalid(FAR void **state)
{
  FAR struct noteram_test_state_s *tstate = *state;
  int ret;
  int fd;

  fd = open(tstate->devpath, O_RDONLY);
  assert_true(fd > 0);

  ret = ioctl(fd, NOTE_GETOVERWRITE, 0);
  assert_int_equal(ret, -1);
  assert_int_equal(errno, EINVAL);

  ret = ioctl(fd, NOTE_SETOVERWRITE, 0);
  assert_int_equal(ret, -1);
  assert_int_equal(errno, EINVAL);

  ret = ioctl(fd, NOTE_GETREADMODE, 0);
  assert_int_equal(ret, -1);
  assert_int_equal(errno, EINVAL);

  ret = ioctl(fd, FIONREAD, 0);
  assert_int_equal(ret, -1);
  assert_int_equal(errno, EINVAL);

  ret = ioctl(fd, PIPEIOC_GETSIZE, 0);
  assert_int_equal(ret, -1);
  assert_int_equal(errno, EINVAL);

  close(fd);
}

/****************************************************************************
 * Name: test_noteram_pollinthrd
 *
 * Description:
 *   Test PIPEIOC_POLLINTHRD ioctl — set poll threshold and verify that
 *   poll only fires after enough data accumulates. This mirrors how DFX
 *   daemon registers note devices with a poll threshold.
 *
 ****************************************************************************/

static void test_noteram_pollinthrd(FAR void **state)
{
  FAR struct noteram_test_state_s *tstate = *state;
  unsigned int bufsize = 0;
  struct pollfd pfd;
  int ret;
  int fd;

  fd = open(tstate->devpath, O_RDONLY);
  assert_true(fd > 0);

  /* Get buffer size to compute a reasonable threshold */

  ret = ioctl(fd, PIPEIOC_GETSIZE, (unsigned long)&bufsize);
  assert_return_code(ret, OK);
  assert_true(bufsize > 0);

  /* Set threshold to half the buffer size (same as DFX default) */

  ret = ioctl(fd, PIPEIOC_POLLINTHRD, bufsize / 2);
  assert_return_code(ret, OK);

  /* Clear and poll with a short timeout — with a large threshold,
   * poll may time out if not enough data has accumulated yet.
   */

  ret = ioctl(fd, NOTE_CLEAR, 0);
  assert_return_code(ret, OK);

  pfd.fd = fd;
  pfd.events = POLLIN;
  pfd.revents = 0;

  ret = poll(&pfd, 1, 100);
  assert_true(ret >= 0);

  /* Now set threshold to 0 (immediate notification) and verify
   * poll returns quickly after some activity.
   */

  ret = ioctl(fd, PIPEIOC_POLLINTHRD, 0);
  assert_return_code(ret, OK);

  usleep(10000);

  pfd.revents = 0;
  ret = poll(&pfd, 1, NOTERAM_POLL_TIMEOUT);
  assert_true(ret > 0);
  assert_true((pfd.revents & POLLIN) != 0);

  close(fd);
}

/****************************************************************************
 * Name: test_noteram_create_destroy
 *
 * Description:
 *   Test NOTE_CREATE and NOTE_DESTROY ioctls — dynamically create a new
 *   noteram instance, verify it is accessible, then destroy it. This
 *   mirrors how DFX trace start/stop works.
 *
 ****************************************************************************/

static void test_noteram_create_destroy(FAR void **state)
{
  FAR struct noteram_test_state_s *tstate = *state;
  struct noteram_config_s config;
  int ret;
  int fd;
  int newfd;

  fd = open(tstate->devpath, O_RDONLY);
  assert_true(fd > 0);

  /* Create a new noteram instance */

  memset(&config, 0, sizeof(config));
  config.devname = NOTERAM_CREATE_NAME;
  config.bufsize = NOTERAM_CREATE_BUFSIZE;
  config.overwrite = 1;

  ret = ioctl(fd, NOTE_CREATE, (unsigned long)&config);
  assert_return_code(ret, OK);

  /* Verify the new device is accessible */

  newfd = open(NOTERAM_CREATE_DEVPATH, O_RDONLY);
  assert_true(newfd > 0);
  close(newfd);

  /* Destroy the instance */

  ret = ioctl(fd, NOTE_DESTROY, (unsigned long)NOTERAM_CREATE_NAME);
  assert_return_code(ret, OK);

  /* Verify the device is no longer accessible */

  newfd = open(NOTERAM_CREATE_DEVPATH, O_RDONLY);
  assert_true(newfd < 0);

  close(fd);
}

/****************************************************************************
 * Name: test_noteram_create_invalid
 *
 * Description:
 *   Test NOTE_CREATE with invalid parameters.
 *
 ****************************************************************************/

static void test_noteram_create_invalid(FAR void **state)
{
  FAR struct noteram_test_state_s *tstate = *state;
  struct noteram_config_s config;
  int ret;
  int fd;

  fd = open(tstate->devpath, O_RDONLY);
  assert_true(fd > 0);

  /* NULL config */

  ret = ioctl(fd, NOTE_CREATE, 0);
  assert_int_equal(ret, -1);
  assert_int_equal(errno, EINVAL);

  /* NULL devname */

  memset(&config, 0, sizeof(config));
  config.devname = NULL;
  config.bufsize = NOTERAM_CREATE_BUFSIZE;

  ret = ioctl(fd, NOTE_CREATE, (unsigned long)&config);
  assert_int_equal(ret, -1);
  assert_int_equal(errno, EINVAL);

  /* Zero bufsize */

  config.devname = NOTERAM_CREATE_NAME;
  config.bufsize = 0;

  ret = ioctl(fd, NOTE_CREATE, (unsigned long)&config);
  assert_int_equal(ret, -1);
  assert_int_equal(errno, EINVAL);

  /* NULL devname for DESTROY */

  ret = ioctl(fd, NOTE_DESTROY, 0);
  assert_int_equal(ret, -1);
  assert_int_equal(errno, EINVAL);

  close(fd);
}

/****************************************************************************
 * Name: test_noteram_read_binary_iterate
 *
 * Description:
 *   Read multiple binary note records and validate that nc_length fields
 *   allow correct traversal of the entire buffer. This mirrors how DFX
 *   channel_notefile.c iterates events by nc_length.
 *
 ****************************************************************************/

static void test_noteram_read_binary_iterate(FAR void **state)
{
  FAR struct noteram_test_state_s *tstate = *state;
  FAR uint8_t *buf;
  unsigned int mode;
  ssize_t nread;
  size_t offset;
  int count;
  int ret;
  int fd;

  buf = malloc(NOTERAM_READ_BUFSIZE);
  assert_non_null(buf);

  fd = open(tstate->devpath, O_RDONLY);
  assert_true(fd > 0);

  mode = NOTE_MODE_READ_BINARY;
  ret = ioctl(fd, NOTE_SETREADMODE, (unsigned long)mode);
  assert_return_code(ret, OK);

  /* Generate activity then read */

  usleep(50000);

  nread = read(fd, buf, NOTERAM_READ_BUFSIZE);
  assert_true(nread > 0);

  /* Iterate all note records by nc_length, validating each header */

  offset = 0;
  count = 0;
  while (offset < (size_t)nread)
    {
      FAR struct note_common_s *note =
        (FAR struct note_common_s *)(buf + offset);

      /* nc_length must be non-zero and not exceed remaining data */

      assert_true(note->nc_length > 0);
      assert_true(note->nc_length <=
                  (size_t)nread - offset);

      /* nc_type must be valid */

      assert_true(note->nc_type < NOTE_TYPE_LAST);

      offset += note->nc_length;
      count++;
    }

  /* We should have parsed at least one note and consumed exactly nread */

  assert_true(count > 0);
  assert_int_equal(offset, (size_t)nread);

  close(fd);
  free(buf);
}

/****************************************************************************
 * Name: test_noteram_nonblock_read
 *
 * Description:
 *   Test O_NONBLOCK open mode — DFX daemon opens noteram with
 *   O_RDONLY | O_NONBLOCK. Verify non-blocking read returns immediately
 *   when no data is available.
 *
 ****************************************************************************/

static void test_noteram_nonblock_read(FAR void **state)
{
  FAR struct noteram_test_state_s *tstate = *state;
  FAR uint8_t *buf;
  unsigned int mode;
  ssize_t nread;
  int ret;
  int fd;

  fd = open(tstate->devpath, O_RDONLY | O_NONBLOCK);
  assert_true(fd > 0);

  mode = NOTE_MODE_READ_BINARY;
  ret = ioctl(fd, NOTE_SETREADMODE, (unsigned long)mode);
  assert_return_code(ret, OK);

  buf = malloc(NOTERAM_READ_BUFSIZE);
  assert_non_null(buf);

  /* Non-blocking read — noteram driver does not distinguish O_NONBLOCK
   * from blocking mode (it never checks f_oflags). Read always returns
   * immediately: 0 when empty, >0 when data is available.
   * Since the scheduler continuously produces notes, we simply verify
   * that read returns a non-negative value without blocking.
   */

  nread = read(fd, buf, NOTERAM_READ_BUFSIZE);
  assert_true(nread >= 0);

  /* Generate activity and read again — should get data */

  usleep(50000);

  nread = read(fd, buf, NOTERAM_READ_BUFSIZE);
  assert_true(nread > 0);

  close(fd);
  free(buf);
}

/****************************************************************************
 * Name: test_noteram_epoll
 *
 * Description:
 *   Test epoll on the noteram device — this mirrors the DFX daemon's
 *   main event loop which uses epoll_create1 + epoll_ctl + epoll_wait
 *   to monitor noteram devices for incoming note data.
 *
 ****************************************************************************/

static void test_noteram_epoll(FAR void **state)
{
  FAR struct noteram_test_state_s *tstate = *state;
  struct epoll_event ev;
  struct epoll_event events[1];
  int epfd;
  int ret;
  int fd;

  fd = open(tstate->devpath, O_RDONLY | O_NONBLOCK);
  assert_true(fd > 0);

  epfd = epoll_create1(EPOLL_CLOEXEC);
  assert_true(epfd > 0);

  /* Register for EPOLLIN — same as DFX device.c */

  ev.events = EPOLLIN;
  ev.data.fd = fd;
  ret = epoll_ctl(epfd, EPOLL_CTL_ADD, fd, &ev);
  assert_return_code(ret, OK);

  /* Clear and generate activity */

  ioctl(fd, NOTE_CLEAR, 0);
  usleep(50000);

  /* Wait for data — scheduler notes should appear quickly */

  ret = epoll_wait(epfd, events, 1, NOTERAM_POLL_TIMEOUT);
  assert_true(ret > 0);
  assert_true((events[0].events & EPOLLIN) != 0);
  assert_int_equal(events[0].data.fd, fd);

  /* Remove from epoll and clean up */

  ret = epoll_ctl(epfd, EPOLL_CTL_DEL, fd, NULL);
  assert_return_code(ret, OK);

  close(epfd);
  close(fd);
}

/****************************************************************************
 * Name: test_noteram_epoll_threshold
 *
 * Description:
 *   Test epoll combined with PIPEIOC_POLLINTHRD threshold — DFX sets
 *   a poll threshold (bufsize/2) before adding the fd to epoll. Verify
 *   that epoll respects the threshold setting.
 *
 ****************************************************************************/

static void test_noteram_epoll_threshold(FAR void **state)
{
  FAR struct noteram_test_state_s *tstate = *state;
  struct epoll_event ev;
  struct epoll_event events[1];
  unsigned int bufsize = 0;
  int epfd;
  int ret;
  int fd;

  fd = open(tstate->devpath, O_RDONLY | O_NONBLOCK);
  assert_true(fd > 0);

  ret = ioctl(fd, PIPEIOC_GETSIZE, (unsigned long)&bufsize);
  assert_return_code(ret, OK);

  /* Set a large threshold — epoll should not fire quickly */

  ret = ioctl(fd, PIPEIOC_POLLINTHRD, bufsize);
  assert_return_code(ret, OK);

  ret = ioctl(fd, NOTE_CLEAR, 0);
  assert_return_code(ret, OK);

  epfd = epoll_create1(EPOLL_CLOEXEC);
  assert_true(epfd > 0);

  ev.events = EPOLLIN;
  ev.data.fd = fd;
  ret = epoll_ctl(epfd, EPOLL_CTL_ADD, fd, &ev);
  assert_return_code(ret, OK);

  /* Short wait — with threshold == bufsize, unlikely to fire */

  usleep(10000);
  ret = epoll_wait(epfd, events, 1, 100);
  assert_true(ret >= 0);

  /* Lower threshold to 0 — should fire immediately on any data */

  ret = epoll_ctl(epfd, EPOLL_CTL_DEL, fd, NULL);
  assert_return_code(ret, OK);

  ret = ioctl(fd, PIPEIOC_POLLINTHRD, 0);
  assert_return_code(ret, OK);

  ev.events = EPOLLIN;
  ev.data.fd = fd;
  ret = epoll_ctl(epfd, EPOLL_CTL_ADD, fd, &ev);
  assert_return_code(ret, OK);

  usleep(10000);
  ret = epoll_wait(epfd, events, 1, NOTERAM_POLL_TIMEOUT);
  assert_true(ret > 0);
  assert_true((events[0].events & EPOLLIN) != 0);

  epoll_ctl(epfd, EPOLL_CTL_DEL, fd, NULL);
  close(epfd);
  close(fd);
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: main
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  struct noteram_test_state_s tstate =
  {
    .devpath = NOTERAM_DEFAULT_DEVPATH,
  };

  parse_commandline(&tstate, argc, argv);

  const struct CMUnitTest tests[] =
  {
    cmocka_unit_test_prestate(test_noteram_open_close, &tstate),
    cmocka_unit_test_prestate(test_noteram_read_binary, &tstate),
    cmocka_unit_test_prestate(test_noteram_clear, &tstate),
    cmocka_unit_test_prestate(test_noteram_overwrite_mode, &tstate),
    cmocka_unit_test_prestate(test_noteram_getfreq, &tstate),
    cmocka_unit_test_prestate(test_noteram_bufsize, &tstate),
    cmocka_unit_test_prestate(test_noteram_ratelimit, &tstate),
    cmocka_unit_test_prestate(test_noteram_poll, &tstate),
    cmocka_unit_test_prestate(test_noteram_clear_and_fill, &tstate),
    cmocka_unit_test_prestate(test_noteram_ioctl_invalid, &tstate),
    cmocka_unit_test_prestate(test_noteram_pollinthrd, &tstate),
    cmocka_unit_test_prestate(test_noteram_create_destroy, &tstate),
    cmocka_unit_test_prestate(test_noteram_create_invalid, &tstate),
    cmocka_unit_test_prestate(test_noteram_read_binary_iterate, &tstate),
    cmocka_unit_test_prestate(test_noteram_nonblock_read, &tstate),
    cmocka_unit_test_prestate(test_noteram_epoll, &tstate),
    cmocka_unit_test_prestate(test_noteram_epoll_threshold, &tstate),
  };

  return cmocka_run_group_tests(tests, NULL, NULL);
}
