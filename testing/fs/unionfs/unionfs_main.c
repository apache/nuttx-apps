/****************************************************************************
 * apps/testing/fs/unionfs/unionfs_main.c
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

#include <sys/mount.h>
#include <sys/stat.h>

#include <errno.h>
#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#if defined(CONFIG_FS_ROMFS) && defined(CONFIG_BUILD_FLAT)
#  include <nuttx/drivers/ramdisk.h>
#  include "unionfs_romfs.h"
#  define UNIONFS_TEST_ROMFS 1
#endif

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define LOWER   "/ovl-lower"
#define UPPER   "/ovl-upper"
#define MERGED  "/ovl"
#define REFERENCE "/ovl-reference"
#define ROMDISK "/dev/ram73"
#define STRESS_ROUNDS 100
#define RLOWER "/rmdir-lower"
#define RUPPER "/rmdir-upper"
#define RMERGED "/rmdir-overlay"
#define RDIR_ROUNDS 20

/****************************************************************************
 * Private Types
 ****************************************************************************/

enum race_op_e
{
  RACE_OPEN,
  RACE_RMDIR,
  RACE_UNLINK,
  RACE_MKDIR,
  RACE_STAT,
  RACE_RENAME
};

struct race_open_s
{
  FAR sem_t *start;
  FAR const char *path;
  FAR const char *target;
  enum race_op_e op;
  int flags;
  char byte;
  int result;
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

static const FAR char * const g_paths[] =
{
  "/file", "/delete", "/lower-rename", "/dir/lower-entry", "/nested/file",
  "/opaque/deep/entry", "/create", "/append", "/trunc", "/metadata",
  "/fmetadata", "/race"
};

static const FAR char * const g_contents[] =
{
  "lower", "remove", "rename", "lower-entry", "nested", "remove", "lower",
  "lower", "lower", "lower", "lower", "lower"
};

#define FILE_COUNT (sizeof(g_paths) / sizeof(g_paths[0]))

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static int write_file(const char *path, const char *text)
{
  int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
  ssize_t len = strlen(text);
  ssize_t written;

  if (fd < 0)
    {
      return -errno;
    }

  written = write(fd, text, len);
  close(fd);
  return written == len ? 0 : -EIO;
}

static int read_file(const char *path, char *buffer, size_t size)
{
  int fd = open(path, O_RDONLY);
  ssize_t nread;

  if (fd < 0)
    {
      return -errno;
    }

  nread = read(fd, buffer, size - 1);
  close(fd);
  if (nread < 0)
    {
      return -errno;
    }

  buffer[nread] = '\0';
  return 0;
}

static int check(bool condition, const char *name)
{
  printf("%s: %s\n", condition ? "PASS" : "FAIL", name);
  return condition ? 0 : 1;
}

static bool has_text(const char *path, const char *expected)
{
  char buf[32];

  return read_file(path, buf, sizeof(buf)) == 0 &&
         strcmp(buf, expected) == 0;
}

static bool fd_text(int fd, FAR const char *expected)
{
  char buf[32];
  ssize_t len;

  if (lseek(fd, 0, SEEK_SET) != 0)
    {
      return false;
    }

  len = read(fd, buf, sizeof(buf));
  return len >= 0 && (size_t)len == strlen(expected) &&
         memcmp(buf, expected, len) == 0;
}

static bool is_deleted(FAR const char *path)
{
  struct stat st;
  int fd = open(path, O_RDONLY);

  if (fd >= 0)
    {
      close(fd);
      return false;
    }

  return errno == ENOENT && stat(path, &st) < 0 && errno == ENOENT;
}

static int unlinked_file(FAR const char *path, FAR const char *contents,
                         bool writable)
{
  int failures = 0;
  int fd = open(path, writable ? O_RDWR : O_RDONLY);
  int other = open(path, O_RDONLY);
  int duplicate = fd >= 0 ? dup(fd) : -1;
  int removed = unlink(path);
  int error = errno;

  printf("unlink %s: result=%d errno=%d\n",
         path, removed, removed < 0 ? error : 0);
  failures += check(fd >= 0 && other >= 0 && duplicate >= 0 &&
                    removed == 0 && is_deleted(path),
                    "unlink with three live descriptors");
  failures += check(fd >= 0 && fd_text(fd, contents) &&
                    other >= 0 && fd_text(other, contents) &&
                    duplicate >= 0 && fd_text(duplicate, contents),
                    "all old descriptors read original bytes");

  if (writable)
    {
      failures += check(write_file(path, "replacement") == 0 &&
                        fd >= 0 && fd_text(fd, contents),
                        "recreated path has a separate file");
      failures += check(fd >= 0 && lseek(fd, 0, SEEK_SET) == 0 &&
                        write(fd, "OLD", 3) == 3 &&
                        fd_text(fd, "OLD") && duplicate >= 0 &&
                        fd_text(duplicate, "OLD") &&
                        has_text(path, "replacement"),
                        "writes to unlinked file cannot modify replacement");
    }

  if (fd >= 0)
    {
      failures += check(close(fd) == 0, "close original descriptor");
    }

  if (other >= 0)
    {
      failures += check(close(other) == 0, "close independent descriptor");
    }

  if (duplicate >= 0)
    {
      bool intact = fd_text(duplicate, writable ? "OLD" : contents);

      failures += check(close(duplicate) == 0 && intact,
                        "close last descriptor");
    }

  failures += check(writable ? has_text(path, "replacement") :
                    is_deleted(path), "pathname after all closes");
  return failures;
}

static int unlinked_cases(void)
{
  int failures;
  int fd;

  failures = unlinked_file(MERGED "/delete", "remove", false);
  failures += check(write_file(MERGED "/live", "old") == 0,
                    "create upper-only descriptor fixture");
  failures += unlinked_file(MERGED "/live", "old", true);
  fd = open(MERGED "/metadata", O_RDWR | O_TRUNC);
  failures += check(fd >= 0 && write(fd, "old", 3) == 3,
                    "create copied-up descriptor fixture");
  if (fd >= 0)
    {
      failures += check(close(fd) == 0, "close copied-up fixture");
    }

  failures += unlinked_file(MERGED "/metadata", "old", true);
  return failures;
}

static bool merged_entries(void)
{
  FAR DIR *dir = opendir(MERGED "/dir");
  FAR struct dirent *entry;
  unsigned int lower;
  unsigned int upper;
  int pass;
  bool ok = dir != NULL;

  if (dir == NULL)
    {
      return false;
    }

  for (pass = 0; pass < 2; pass++)
    {
      lower = 0;
      upper = 0;
      errno = 0;
      while ((entry = readdir(dir)) != NULL)
        {
          lower += strcmp(entry->d_name, "lower-entry") == 0;
          upper += strcasecmp(entry->d_name, "upper") == 0;
          if (strncmp(entry->d_name, ".wh.", 4) == 0 ||
              strncmp(entry->d_name, ".ovl.", 5) == 0)
            {
              ok = false;
            }
        }

      ok = ok && errno == 0 && lower == 1 && upper == 1;
      rewinddir(dir);
    }

  return closedir(dir) == 0 && ok;
}

static int backend_matrix(FAR const char *lower, FAR const char *upper)
{
  FAR const char *lowerdev = NULL;
  FAR const char *upperdev = NULL;
  FAR const char *options = NULL;
  int failures = 0;
  int fd;

#ifdef UNIONFS_TEST_ROMFS
  if (strcmp(lower, "romfs") == 0)
    {
      if (romdisk_register(73, g_unionfs_test_romfs,
                           sizeof(g_unionfs_test_romfs) / 512, 512) < 0)
        {
          return check(false, "register matrix ROMFS");
        }

      lowerdev = ROMDISK;
    }
#endif

  if (strcmp(upper, "littlefs") == 0)
    {
      upperdev = "/dev/ram79";
      options = "forceformat,block_size_factor=4";
    }
  else if (strcmp(upper, "vfat") == 0)
    {
      upperdev = "/dev/ram79";
    }

  mkdir(LOWER, 0777);
  mkdir(REFERENCE, 0777);
  mkdir(UPPER, 0777);
  mkdir(MERGED, 0777);
  if (mount(lowerdev, LOWER, lower, MS_RDONLY, NULL) < 0 ||
      mount(lowerdev, REFERENCE, lower, MS_RDONLY, NULL) < 0 ||
      mount(upperdev, UPPER, upper, 0, options) < 0 ||
      mount(NULL, MERGED, "unionfs", 0,
            "overlay,upperdir=" UPPER ",lowerdir=" LOWER) < 0)
    {
      printf("matrix mount errno=%d\n", errno);
      return check(false, "mount backend matrix");
    }

  failures += check(has_text(MERGED "/file", "lower"), "lower-only read");
  fd = open(MERGED "/file", O_CREAT | O_EXCL | O_WRONLY, 0600);
  failures += check(fd < 0 && errno == EEXIST, "exclusive lower open");
  if (fd >= 0)
    {
      close(fd);
    }

  fd = open(MERGED "/file", O_CREAT | O_APPEND | O_WRONLY, 0600);
  failures += check(fd >= 0 && write(fd, "!", 1) == 1, "copy-up append");
  if (fd >= 0)
    {
      failures += check(close(fd) == 0, "flush appended bytes");
    }

  failures += check(has_text(MERGED "/file", "lower!"), "appended bytes");
  failures += check(write_file(MERGED "/dir/upper", "upper") == 0 &&
                    merged_entries(), "parent creation and merged rewind");
  failures += check(unlink(MERGED "/dir/lower-entry") == 0 &&
                    unlink(MERGED "/dir/upper") == 0 &&
                    rmdir(MERGED "/dir") == 0 &&
                    is_deleted(MERGED "/dir/lower-entry"),
                    "whiteout and marker-only rmdir");
  failures += check(mkdir(MERGED "/dir", 0777) == 0 &&
                    is_deleted(MERGED "/dir/lower-entry"),
                    "opaque recreation");
  failures += check(write_file(MERGED "/trunc", "new") == 0 &&
                    has_text(MERGED "/trunc", "new"), "lower truncate");
  failures += check(rename(MERGED "/lower-rename", MERGED "/renamed") == 0 &&
                    is_deleted(MERGED "/lower-rename") &&
                    has_text(MERGED "/renamed", "rename"), "lower rename");
  failures += unlinked_cases();
  failures += check(umount(MERGED) == 0, "unmount after last close");

  if (upperdev != NULL)
    {
      options = strcmp(upper, "littlefs") == 0 ?
                "block_size_factor=4" : NULL;
      failures += check(mount(upperdev, UPPER, upper, MS_RDONLY, options) ==
                        0 && has_text(UPPER "/file", "lower!") &&
                        has_text(UPPER "/metadata", "replacement") &&
                        has_text(UPPER "/.wh.delete", "") &&
                        has_text(UPPER "/dir/.wh..wh..opq", "") &&
                        umount(UPPER) == 0, "raw upper remount and bytes");
    }
  else
    {
      printf("SKIP: TMPFS raw remount discards contents\n");
    }

  failures += check(has_text(REFERENCE "/file", "lower") &&
                    has_text(REFERENCE "/metadata", "lower") &&
                    has_text(REFERENCE "/delete", "remove") &&
                    has_text(REFERENCE "/trunc", "lower") &&
                    has_text(REFERENCE "/lower-rename", "rename") &&
                    has_text(REFERENCE "/dir/lower-entry", "lower-entry") &&
                    umount(REFERENCE) == 0, "independent lower integrity");
  printf("unionfs matrix %s/%s: %s\n", lower, upper,
         failures == 0 ? "PASS" : "FAIL");
  return failures != 0;
}

#ifdef UNIONFS_TEST_ROMFS
static int snapshot_lower(FAR mode_t *modes, bool compare)
{
  char path[64];
  struct stat st;
  unsigned int i;

  for (i = 0; i < FILE_COUNT; i++)
    {
      snprintf(path, sizeof(path), "%s%s", REFERENCE, g_paths[i]);
      if (!has_text(path, g_contents[i]) || stat(path, &st) < 0 ||
          st.st_size != strlen(g_contents[i]))
        {
          return 1;
        }

      if (compare && modes[i] != st.st_mode)
        {
          return 1;
        }

      modes[i] = st.st_mode;
    }

  return 0;
}
#endif

static FAR void *race_open(FAR void *arg)
{
  FAR struct race_open_s *race = arg;
  struct stat st;
  int fd;
  int ret;

  while (sem_wait(race->start) < 0)
    {
      if (errno != EINTR)
        {
          race->result = errno;
          return NULL;
        }
    }

  switch (race->op)
    {
      case RACE_RMDIR:
        ret = rmdir(race->path);
        break;

      case RACE_UNLINK:
        ret = unlink(race->path);
        break;

      case RACE_MKDIR:
        ret = mkdir(race->path, 0777);
        break;

      case RACE_STAT:
        ret = stat(race->path, &st);
        break;

      case RACE_RENAME:
        ret = rename(race->path, race->target);
        break;

      default:
        fd = open(race->path, race->flags, 0600);
        ret = fd;
        if (fd >= 0)
          {
            if (race->byte != '\0' && write(fd, &race->byte, 1) != 1)
              {
                close(fd);
                race->result = EIO;
                return NULL;
              }

            close(fd);
          }
        break;
    }

  race->result = ret < 0 ? errno : 0;
  return NULL;
}

static bool race_pair(FAR struct race_open_s *race)
{
  sem_t start;
  pthread_t threads[2];
  unsigned int i;
  unsigned int count;

  if (sem_init(&start, 0, 0) < 0)
    {
      return false;
    }

  for (count = 0; count < 2; count++)
    {
      race[count].start = &start;
      if (pthread_create(&threads[count], NULL, race_open,
                         &race[count]) != 0)
        {
          break;
        }
    }

  for (i = 0; i < count; i++)
    {
      sem_post(&start);
    }

  for (i = 0; i < count; i++)
    {
      pthread_join(threads[i], NULL);
    }

  sem_destroy(&start);
  return count == 2;
}

static unsigned int race_exclusive(void)
{
  struct race_open_s race[2];
  unsigned int n;
  unsigned int i;

  memset(race, 0, sizeof(race));
  for (i = 0; i < 2; i++)
    {
      race[i].path = MERGED "/exclusive";
      race[i].flags = O_WRONLY | O_CREAT | O_EXCL;
    }

  for (n = 0; n < STRESS_ROUNDS; n++)
    {
      if (!race_pair(race) ||
          !((race[0].result == 0 && race[1].result == EEXIST) ||
            (race[1].result == 0 && race[0].result == EEXIST)) ||
          unlink(MERGED "/exclusive") < 0)
        {
          break;
        }
    }

  return n;
}

static bool race_copyup(void)
{
  struct race_open_s race[2];
  unsigned int i;

  memset(race, 0, sizeof(race));
  for (i = 0; i < 2; i++)
    {
      race[i].path = MERGED "/race";
      race[i].flags = O_WRONLY | O_APPEND;
      race[i].byte = 'A' + i;
    }

  return race_pair(race) && race[0].result == 0 && race[1].result == 0 &&
         (has_text(MERGED "/race", "lowerAB") ||
          has_text(MERGED "/race", "lowerBA"));
}

static bool no_children(const char *path)
{
  FAR DIR *dir = opendir(path);
  FAR struct dirent *entry;
  bool empty = false;

  if (dir != NULL)
    {
      errno = 0;
      while ((entry = readdir(dir)) != NULL)
        {
          if (strcmp(entry->d_name, ".") != 0 &&
              strcmp(entry->d_name, "..") != 0)
            {
              break;
            }
        }

      empty = entry == NULL && errno == 0;
      closedir(dir);
    }

  return empty;
}

static int rmdir_case(const char *path, int expected)
{
  struct stat st;
  int ret;
  int err;

  ret = rmdir(path);
  err = ret == 0 ? 0 : errno;
  printf("rmdir %s errno=%d expected=%d\n", path, err, expected);
  return check(err == expected &&
               (expected != 0 ||
                (stat(path, &st) < 0 && errno == ENOENT)), path);
}

static bool race_rmdir(enum race_op_e other)
{
  struct race_open_s race[2];
  static const char dir[] = RMERGED "/race-dir";
  static const char child[] = RMERGED "/race-dir/child";
  static const char source[] = RMERGED "/race-source";

  memset(race, 0, sizeof(race));
  race[0].path = dir;
  race[0].op = RACE_RMDIR;
  race[1].path = other == RACE_RMDIR ? dir :
                 other == RACE_RENAME ? source : child;
  race[1].target = child;
  race[1].op = other;
  race[1].flags = O_WRONLY | O_CREAT | O_EXCL;

  if (mkdir(dir, 0777) < 0 ||
      (other == RACE_UNLINK && write_file(child, "child") < 0) ||
      (other == RACE_RENAME && write_file(source, "source") < 0) ||
      !race_pair(race))
    {
      return false;
    }

  if (other == RACE_RMDIR)
    {
      return (race[0].result == 0 && race[1].result == ENOENT) ||
             (race[1].result == 0 && race[0].result == ENOENT);
    }

  if (other == RACE_UNLINK)
    {
      return race[1].result == 0 &&
             (race[0].result == 0 ||
              (race[0].result == ENOTEMPTY && rmdir(dir) == 0));
    }

  if (race[0].result == 0 && race[1].result == ENOENT)
    {
      return other != RACE_RENAME ||
             (has_text(source, "source") && unlink(source) == 0);
    }

  if (race[0].result != ENOTEMPTY || race[1].result != 0)
    {
      return false;
    }

  return (other == RACE_MKDIR ? rmdir(child) :
          unlink(child)) == 0 && rmdir(dir) == 0;
}

static unsigned int race_markers(void)
{
  struct race_open_s race[2];
  struct stat st;
  unsigned int n;

  for (n = 0; n < RDIR_ROUNDS; n++)
    {
      memset(race, 0, sizeof(race));
      race[0].path = RMERGED "/recreate";
      race[0].op = RACE_MKDIR;
      race[1].path = RMERGED "/recreate/a";
      race[1].op = RACE_STAT;
      if (!race_pair(race) || race[0].result != 0 ||
          race[1].result != ENOENT || !no_children(race[0].path) ||
          rmdir(race[0].path) < 0)
        {
          break;
        }

      race[0].path = RMERGED "/race-white";
      race[0].op = RACE_UNLINK;
      race[1].path = race[0].path;
      race[1].op = RACE_OPEN;
      race[1].flags = O_CREAT | O_EXCL | O_WRONLY;
      if (write_file(race[0].path, "original") < 0 || !race_pair(race) ||
          race[0].result != 0 ||
          !((race[1].result == 0 && has_text(race[0].path, "")) ||
            (race[1].result == EEXIST &&
             stat(race[0].path, &st) < 0 && errno == ENOENT)))
        {
          break;
        }
    }

  return n;
}

static int rmdir_cases(void)
{
  int failures = 0;
  unsigned int n;

  if (mkdir(RLOWER, 0777) < 0 || mkdir(RUPPER, 0777) < 0 ||
      mkdir(RMERGED, 0777) < 0 ||
      mount(NULL, RLOWER, "tmpfs", 0, NULL) < 0 ||
      mount(NULL, RUPPER, "tmpfs", 0, NULL) < 0 ||
      mkdir(RLOWER "/multi", 0777) < 0 ||
      mkdir(RLOWER "/parent", 0777) < 0 ||
      mkdir(RLOWER "/parent/single", 0777) < 0 ||
      mkdir(RLOWER "/lower-only", 0777) < 0 ||
      mkdir(RLOWER "/opaque", 0777) < 0 ||
      mkdir(RLOWER "/recreate", 0777) < 0 ||
      write_file(RLOWER "/race-white", "lower") < 0 ||
      write_file(RLOWER "/multi/a", "a") < 0 ||
      write_file(RLOWER "/multi/b", "b") < 0 ||
      write_file(RLOWER "/parent/single/a", "a") < 0 ||
      write_file(RLOWER "/opaque/a", "a") < 0 ||
      write_file(RLOWER "/recreate/a", "a") < 0 ||
      mkdir(RUPPER "/opaque", 0777) < 0 ||
      mkdir(RUPPER "/both", 0777) < 0 ||
      mkdir(RUPPER "/upper-only", 0777) < 0 ||
      mkdir(RUPPER "/malformed", 0777) < 0 ||
      write_file(RUPPER "/opaque/.wh..wh..opq", "") < 0 ||
      write_file(RUPPER "/both/.wh..wh..opq", "") < 0 ||
      write_file(RUPPER "/both/.wh.a", "") < 0 ||
      write_file(RUPPER "/malformed/.wh.a", "user data") < 0 ||
      mount(NULL, RMERGED, "unionfs", 0,
            "overlay,upperdir=" RUPPER ",lowerdir=" RLOWER) < 0)
    {
      return check(false, "marker rmdir fixture setup");
    }

  failures += rmdir_case(RMERGED "/multi", ENOTEMPTY);
  failures += check(unlink(RMERGED "/multi/a") == 0 &&
                    unlink(RMERGED "/multi/b") == 0 &&
                    no_children(RMERGED "/multi"), "multiple whiteouts");
  failures += rmdir_case(RMERGED "/multi", 0);
  failures += check(unlink(RMERGED "/parent/single/a") == 0 &&
                    no_children(RMERGED "/parent/single"),
                    "single nested whiteout");
  failures += rmdir_case(RMERGED "/parent/single", 0);
  failures += rmdir_case(RMERGED "/parent", 0);
  failures += check(no_children(RMERGED "/opaque"), "opaque marker only");
  failures += rmdir_case(RMERGED "/opaque", 0);
  failures += check(no_children(RMERGED "/both"), "whiteout and opaque");
  failures += rmdir_case(RMERGED "/both", 0);
  failures += rmdir_case(RMERGED "/lower-only", 0);
  failures += rmdir_case(RMERGED "/upper-only", 0);
  failures += rmdir_case(RMERGED "/malformed", ENOTEMPTY);
  failures += check(unlink(RMERGED "/recreate/a") == 0 &&
                    rmdir(RMERGED "/recreate") == 0 &&
                    mkdir(RMERGED "/recreate", 0777) == 0 &&
                    no_children(RMERGED "/recreate"),
                    "recreate removed lower directory without resurrection");
  failures += rmdir_case(RMERGED "/recreate", 0);

  if (failures == 0)
    {
      for (n = 0; n < RDIR_ROUNDS; n++)
        {
          if (!race_rmdir(RACE_OPEN) || !race_rmdir(RACE_UNLINK) ||
              !race_rmdir(RACE_MKDIR) || !race_rmdir(RACE_RENAME) ||
              !race_rmdir(RACE_RMDIR))
            {
              break;
            }
        }

      printf("rmdir races: %u rounds in each of five pairings\n", n);
      failures += check(n == RDIR_ROUNDS, "rmdir races");
      n = race_markers();
      printf("marker races: %u rounds in each of two pairings\n", n);
      failures += check(n == RDIR_ROUNDS, "marker races");
    }

  failures += check(umount(RMERGED) == 0, "unmount marker rmdir fixture");
  return failures;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, char **argv)
{
  char buffer[32];
  struct stat st;
  int fd;
  int ret;
  int failures = 0;
  unsigned int i;
  unsigned int rounds;
#ifdef UNIONFS_TEST_ROMFS
  mode_t modes[FILE_COUNT];
#endif

  if (argc == 3)
    {
      return backend_matrix(argv[1], argv[2]);
    }

  mkdir(LOWER, 0777);
  mkdir(UPPER, 0777);
  mkdir(MERGED, 0777);

#ifdef UNIONFS_TEST_ROMFS
  ret = romdisk_register(73, g_unionfs_test_romfs,
                         sizeof(g_unionfs_test_romfs) / 512, 512);
  if (ret < 0)
    {
      return check(false, "register read-only ROM disk");
    }

  mkdir(REFERENCE, 0777);
  if (mount(ROMDISK, REFERENCE, "romfs", MS_RDONLY, NULL) < 0 ||
      snapshot_lower(modes, false) != 0)
    {
      return check(false, "mount and read ROMFS reference");
    }

  ret = mount(ROMDISK, LOWER, "romfs", MS_RDONLY, NULL);
#else
  ret = mount(NULL, LOWER, "tmpfs", 0, NULL);
#endif
  if (ret < 0)
    {
      printf("mount lower failed: %d\n", errno);
      return 1;
    }

  ret = mount(NULL, UPPER, "tmpfs", 0, NULL);
  if (ret < 0)
    {
      printf("mount upper failed: %d\n", errno);
      return 1;
    }

#ifndef UNIONFS_TEST_ROMFS
  if (mkdir(LOWER "/dir", 0777) < 0 || mkdir(LOWER "/nested", 0777) < 0 ||
      mkdir(LOWER "/empty", 0777) < 0 || mkdir(LOWER "/opaque", 0777) < 0 ||
      mkdir(LOWER "/opaque/deep", 0777) < 0)
    {
      return check(false, "create lower directories");
    }

  for (i = 0; i < FILE_COUNT; i++)
    {
      char path[64];

      snprintf(path, sizeof(path), "%s%s", LOWER, g_paths[i]);
      if (write_file(path, g_contents[i]) < 0)
        {
          return check(false, "populate lower file");
        }
    }
#endif

  if (mkdir(UPPER "/dir", 0777) < 0 ||
      mkdir(UPPER "/empty-upper", 0777) < 0 ||
      mkdir(UPPER "/opaque", 0777) < 0 ||
      mkdir(UPPER "/opaque/deep", 0777) < 0 ||
      write_file(UPPER "/opaque/.wh..wh..opq", "") < 0 ||
      write_file(UPPER "/dir/upper-entry", "upper-entry") < 0 ||
      write_file(UPPER "/upper-file", "upper") < 0)
    {
      return check(false, "populate writable upper");
    }

  for (i = 1; i <= 16; i++)
    {
      char path[64];

      snprintf(path, sizeof(path), UPPER "/.ovl.%u", i);
      if (write_file(path, "existing scratch") < 0)
        {
          return check(false, "prepare temporary-name collisions");
        }
    }

  fd = open(LOWER "/file", O_RDONLY);
  failures += check(fd >= 0 &&
                    mount(NULL, MERGED, "unionfs", 0,
                          "overlay,upperdir=" UPPER
                          ",lowerdir=" LOWER) < 0 &&
                    errno == EBUSY, "source mount with live descriptor");
  if (fd >= 0)
    {
      close(fd);
    }

  failures += check(mount(NULL, MERGED, "unionfs", 0,
                          "overlay,upperdir=" UPPER) < 0 && errno == EINVAL,
                    "invalid mount options");
  failures += check(mount(NULL, MERGED, "unionfs", 0,
                          "overlay,upperdir=" UPPER
                          ",lowerdir=" LOWER "/nested") < 0
                    && errno == EINVAL, "reject a path within a source");
  failures += check(mount(NULL, MERGED "-missing", "unionfs", 0,
                          "overlay,upperdir=" UPPER
                          ",lowerdir=" LOWER) < 0 &&
                    errno == ENOENT, "reject a missing overlay target");

  ret = mount(NULL, MERGED, "unionfs", 0,
              "overlay,upperdir=" UPPER ",lowerdir=" LOWER);
  if (ret < 0)
    {
      printf("mount overlay failed: %d\n", errno);
      return 1;
    }

  ret = read_file(MERGED "/file", buffer, sizeof(buffer));
  failures += check(ret == 0 && strcmp(buffer, "lower") == 0,
                    "lower lookup");

  fd = open(MERGED "/create", O_RDWR | O_CREAT, 0600);
  failures += check(fd < 0 && errno == EEXIST &&
                    has_text(MERGED "/create", "lower"),
                    "copy-up collision exhaustion preserves lower data");
  if (fd >= 0)
    {
      close(fd);
    }

  fd = open(MERGED "/.OVL.1", O_WRONLY | O_CREAT, 0600);
  failures += check(fd < 0 && errno == EINVAL,
                    "reject reserved marker name");
  if (fd >= 0)
    {
      close(fd);
    }

  fd = open(MERGED "/create", O_WRONLY | O_CREAT | O_EXCL, 0600);
  failures += check(fd < 0 && errno == EEXIST, "exclusive lower create");
  if (fd >= 0)
    {
      close(fd);
    }

  fd = open(MERGED "/create", O_RDWR | O_CREAT, 0600);
  failures += check(fd >= 0 && has_text(MERGED "/create", "lower"),
                    "O_CREAT preserves lower data");
  if (fd >= 0)
    {
      close(fd);
    }

#ifdef UNIONFS_TEST_ROMFS
  failures += check(snapshot_lower(modes, true) == 0, "ROMFS after create");
#endif

  fd = open(MERGED "/file", O_RDWR);
  ret = -EIO;
  if (fd >= 0)
    {
      ret = write(fd, "upper", 5);
      close(fd);
    }

  failures += check(ret == 5 && read_file(MERGED "/file", buffer,
                                          sizeof(buffer)) == 0 &&
                    strcmp(buffer, "upper") == 0,
                    "regular-file copy-up");

#ifdef UNIONFS_TEST_ROMFS
  failures += check(snapshot_lower(modes, true) == 0, "ROMFS after write");
#endif

  fd = open(MERGED "/nested/file", O_WRONLY | O_TRUNC);
  ret = fd >= 0 ? write(fd, "upper-nested", 12) : -EIO;
  if (fd >= 0)
    {
      close(fd);
    }

  failures += check(ret == 12 && read_file(MERGED "/nested/file", buffer,
                                           sizeof(buffer)) == 0 &&
                    strcmp(buffer, "upper-nested") == 0,
                    "nested parent copy-up");

#ifdef UNIONFS_TEST_ROMFS
  failures += check(snapshot_lower(modes, true) == 0, "ROMFS after O_TRUNC");
#endif

  fd = open(MERGED "/append", O_WRONLY | O_APPEND | O_CREAT, 0600);
  failures += check(fd >= 0 && write(fd, "!", 1) == 1 &&
                    has_text(MERGED "/append", "lower!"), "O_APPEND");
  if (fd >= 0)
    {
      close(fd);
    }

#ifdef UNIONFS_TEST_ROMFS
  failures += check(snapshot_lower(modes, true) == 0, "ROMFS after append");
#endif

  failures += check(truncate(MERGED "/trunc", 2) == 0 &&
                    has_text(MERGED "/trunc", "lo"), "truncate");
#ifdef UNIONFS_TEST_ROMFS
  failures += check(snapshot_lower(modes, true) == 0,
                    "ROMFS after truncate");
#endif

  failures += check(chmod(MERGED "/metadata", 0640) == 0 &&
                    stat(MERGED "/metadata", &st) == 0 &&
                    (st.st_mode & 0777) == 0640, "path metadata promotion");
#ifdef UNIONFS_TEST_ROMFS
  failures += check(snapshot_lower(modes, true) == 0, "ROMFS after chmod");
#endif

  fd = open(MERGED "/fmetadata", O_RDONLY);
  failures += check(fd >= 0 && fchmod(fd, 0600) == 0 &&
                    fstat(fd, &st) == 0 && (st.st_mode & 0777) == 0600,
                    "descriptor metadata promotion");
  if (fd >= 0)
    {
      close(fd);
    }

#ifdef UNIONFS_TEST_ROMFS
  failures += check(snapshot_lower(modes, true) == 0, "ROMFS after fchmod");
#endif

  failures += check(stat(MERGED "/dir/lower-entry", &st) == 0,
                    "merged lower directory entry");
  failures += check(stat(MERGED "/dir/upper-entry", &st) == 0,
                    "merged upper directory entry");

  {
    FAR DIR *dir = opendir(MERGED "/dir");
    FAR struct dirent *entry;
    unsigned int lower = 0;
    unsigned int upper = 0;

    if (dir != NULL)
      {
        while ((entry = readdir(dir)) != NULL)
          {
            lower += strcmp(entry->d_name, "lower-entry") == 0;
            upper += strcmp(entry->d_name, "upper-entry") == 0;
          }

        closedir(dir);
      }

    failures += check(lower == 1 && upper == 1, "merged readdir");
  }

  failures += check(unlink(MERGED "/delete") == 0 &&
                    stat(MERGED "/delete", &st) < 0 && errno == ENOENT,
                    "lower whiteout");
#ifdef UNIONFS_TEST_ROMFS
  failures += check(snapshot_lower(modes, true) == 0, "ROMFS after unlink");
#endif

  failures += check(write_file(MERGED "/delete", "recreated") == 0 &&
                    read_file(MERGED "/delete", buffer,
                              sizeof(buffer)) == 0 &&
                    strcmp(buffer, "recreated") == 0,
                    "whiteout recreation");

#ifdef UNIONFS_TEST_ROMFS
  failures += check(snapshot_lower(modes, true) == 0,
                    "ROMFS after recreate");
#endif

  failures += check(rename(MERGED "/dir", MERGED "/empty-upper") < 0 &&
                    errno == EXDEV &&
                    stat(MERGED "/empty-upper", &st) == 0 &&
                    S_ISDIR(st.st_mode),
                    "merged directory rename preserves existing upper");
  failures += check(rename(MERGED "/lower-rename",
                            MERGED "/moved-lower") == 0 &&
                    has_text(MERGED "/moved-lower", "rename") &&
                    stat(MERGED "/lower-rename", &st) < 0 && errno == ENOENT,
                    "rename lower file with copy-up and whiteout");
#ifdef UNIONFS_TEST_ROMFS
  failures += check(snapshot_lower(modes, true) == 0, "ROMFS after rename");
#endif

  failures += check(rename(MERGED "/upper-file", MERGED "/moved") == 0 &&
                    stat(MERGED "/moved", &st) == 0,
                    "upper rename");

  failures += check(rmdir(MERGED "/empty") == 0 &&
                    mkdir(MERGED "/empty", 0777) == 0,
                    "remove and recreate lower directory");
  failures += check(stat(MERGED "/opaque/deep/entry", &st) < 0 &&
                    errno == ENOENT, "opaque ancestor hides lower data");

  fd = open(MERGED "/race", O_RDONLY);
  failures += check(race_copyup(), "concurrent append and copy-up");
  failures += check(fd >= 0 &&
                    fchmod(fd, 0600) < 0 && errno == ESTALE &&
                    (has_text(MERGED "/race", "lowerAB") ||
                     has_text(MERGED "/race", "lowerBA")),
                    "stale descriptor cannot replace upper data");
  if (fd >= 0)
    {
      failures += check(umount(MERGED) < 0 && errno == EBUSY,
                        "unmount with live descriptor");
      close(fd);
    }

  fd = open(MERGED "/moved", O_RDONLY);
  ret = fd >= 0 ? dup(fd) : -1;
  failures += check(fd >= 0 && ret >= 0 && unlink(MERGED "/moved") == 0 &&
                    read(ret, buffer, 5) == 5 &&
                    memcmp(buffer, "upper", 5) == 0,
                    "duplicate survives unlink");
  if (ret >= 0)
    {
      close(ret);
    }

  if (fd >= 0)
    {
      close(fd);
    }

  rounds = race_exclusive();
  printf("Exclusive-create race completed %u of %u rounds\n",
         rounds, STRESS_ROUNDS);
  failures += check(rounds == STRESS_ROUNDS, "exclusive-create race");

#ifdef UNIONFS_TEST_ROMFS
  failures += check(snapshot_lower(modes, true) == 0,
                    "ROMFS after directory, metadata and race cases");
#endif

  ret = umount(MERGED);
  if (ret < 0)
    {
      printf("umount errno: %d\n", errno);
    }

  failures += check(ret == 0, "unmount after closing handles");
#ifdef UNIONFS_TEST_ROMFS
  failures += check(snapshot_lower(modes, true) == 0, "ROMFS after unmount");
  failures += check(umount(REFERENCE) == 0 &&
                    romdisk_unregister(ROMDISK) == 0,
                    "release ROMFS reference and disk");
#endif

  failures += rmdir_cases();
  printf("unionfs regression: %s\n", failures == 0 ? "PASS" : "FAIL");
  return failures == 0 ? 0 : 1;
}
