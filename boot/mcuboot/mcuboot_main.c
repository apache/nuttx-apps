/****************************************************************************
 * apps/boot/mcuboot/mcuboot_main.c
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

#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <bootutil/bootutil_public.h>
#include <bootutil/image.h>
#include <flash_map_backend/flash_map_backend.h>
#include <sysflash/sysflash.h>

#ifdef CONFIG_MCUBOOT_COMMAND_SMP
#  include "mcuboot_smp.h"
#endif

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static FAR const char *mcuboot_magic_str(uint8_t magic)
{
  switch (magic)
    {
      case BOOT_MAGIC_GOOD:
        return "good";

      case BOOT_MAGIC_BAD:
        return "bad";

      case BOOT_MAGIC_UNSET:
        return "unset";

      case BOOT_MAGIC_ANY:
        return "any";

      case BOOT_MAGIC_NOTGOOD:
        return "notgood";

      default:
        return "unknown";
    }
}

static FAR const char *mcuboot_swap_type_str(int type)
{
  switch (type)
    {
      case BOOT_SWAP_TYPE_NONE:
        return "none";

      case BOOT_SWAP_TYPE_TEST:
        return "test";

      case BOOT_SWAP_TYPE_PERM:
        return "perm";

      case BOOT_SWAP_TYPE_REVERT:
        return "revert";

      case BOOT_SWAP_TYPE_FAIL:
        return "fail";

      default:
        return "unknown";
    }
}

static FAR const char *mcuboot_flag_str(uint8_t flag)
{
  switch (flag)
    {
      case BOOT_FLAG_SET:
        return "set";

      case BOOT_FLAG_BAD:
        return "bad";

      case BOOT_FLAG_UNSET:
        return "unset";

      case BOOT_FLAG_ANY:
        return "any";

      default:
        return "unknown";
    }
}

/****************************************************************************
 * Name: mcuboot_has_image
 *
 * Description:
 *   Whether a slot starts with an MCUboot image header.
 *
 ****************************************************************************/

static bool mcuboot_has_image(int id)
{
  FAR const struct flash_area *fa;
  struct image_header hdr;
  int ret;

  if (flash_area_open(id, &fa) < 0)
    {
      return false;
    }

  ret = flash_area_read(fa, 0, &hdr, sizeof(hdr));
  flash_area_close(fa);
  return ret == 0 && hdr.ih_magic == IMAGE_MAGIC;
}

/****************************************************************************
 * Name: mcuboot_info_area
 *
 * Description:
 *   Print the image header and the trailer state of one slot.
 *
 ****************************************************************************/

static int mcuboot_info_area(FAR const char *name, int id)
{
  FAR const struct flash_area *fa;
  struct boot_swap_state state;
  struct image_header hdr;
  int ret;

  printf("%s area (%d):\n", name, id);

  ret = flash_area_open(id, &fa);
  if (ret < 0)
    {
      fprintf(stderr, "mcuboot: failed to open %s area: %d\n", name, ret);
      return ret;
    }

  ret = flash_area_read(fa, 0, &hdr, sizeof(hdr));
  flash_area_close(fa);
  if (ret < 0)
    {
      fprintf(stderr, "mcuboot: failed to read %s area header: %d\n",
              name, ret);
      return ret;
    }

  if (hdr.ih_magic == IMAGE_MAGIC)
    {
      printf("  version: %u.%u.%u+%" PRIu32 "\n", hdr.ih_ver.iv_major,
             hdr.ih_ver.iv_minor, hdr.ih_ver.iv_revision,
             hdr.ih_ver.iv_build_num);
      printf("  image size: %" PRIu32 "\n", hdr.ih_img_size);
    }
  else
    {
      printf("  no image\n");
    }

  ret = boot_read_swap_state_by_id(id, &state);
  if (ret < 0)
    {
      fprintf(stderr, "mcuboot: failed to read %s area swap state: %d\n",
              name, ret);
      return ret;
    }

  printf("  magic: %s\n", mcuboot_magic_str(state.magic));
  printf("  swap type: %s\n", mcuboot_swap_type_str(state.swap_type));
  printf("  copy done: %s\n", mcuboot_flag_str(state.copy_done));
  printf("  image ok: %s\n", mcuboot_flag_str(state.image_ok));
  return 0;
}

/****************************************************************************
 * Name: mcuboot_info
 *
 * Description:
 *   Print, for every image, what MCUboot does with it at the next boot and
 *   the state of its slots.  A primary slot without a trailer (written by
 *   a debugger or by the serial recovery) counts as confirmed: MCUboot
 *   does not revert it.
 *
 ****************************************************************************/

static int mcuboot_info(void)
{
  struct boot_swap_state state;
  int image;
  int ret = 0;

  for (image = 0; image < MCUBOOT_IMAGE_NUMBER; image++)
    {
      if (MCUBOOT_IMAGE_NUMBER > 1)
        {
          printf("%simage %d:\n", image > 0 ? "\n" : "", image);
        }

      printf("swap type: %s\n",
             mcuboot_swap_type_str(boot_swap_type_multi(image)));

      if (boot_read_swap_state_by_id(FLASH_AREA_IMAGE_PRIMARY(image),
                                     &state) == 0)
        {
          printf("confirmed: %d\n", state.magic != BOOT_MAGIC_GOOD ||
                                    state.image_ok == BOOT_FLAG_SET);
        }

      printf("\n");
      if (mcuboot_info_area("primary", FLASH_AREA_IMAGE_PRIMARY(image)) < 0)
        {
          ret = -1;
        }

      printf("\n");
      if (mcuboot_info_area("secondary",
                            FLASH_AREA_IMAGE_SECONDARY(image)) < 0)
        {
          ret = -1;
        }
    }

  return ret;
}

/****************************************************************************
 * Name: mcuboot_confirm
 *
 * Description:
 *   Confirm every image: the images that run as a test stay.
 *
 ****************************************************************************/

static int mcuboot_confirm(void)
{
  int image;
  int ret;

  for (image = 0; image < MCUBOOT_IMAGE_NUMBER; image++)
    {
      ret = boot_set_confirmed_multi(image);
      if (ret != 0)
        {
          fprintf(stderr, "mcuboot: failed to confirm image %d: %d\n",
                  image, ret);
          return -1;
        }
    }

  return 0;
}

/****************************************************************************
 * Name: mcuboot_request_upgrade
 *
 * Description:
 *   Boot the secondary slot of an image next, or of every image that has
 *   one when no image number is given.  Arguments: "permanent" and the
 *   image number, in any order.
 *
 ****************************************************************************/

static int mcuboot_request_upgrade(int argc, FAR char *argv[])
{
  bool permanent = false;
  bool found = false;
  long only = -1;
  FAR char *end;
  int image;
  int ret;
  int i;

  for (i = 2; i < argc; i++)
    {
      if (strcmp(argv[i], "permanent") == 0 && !permanent)
        {
          permanent = true;
          continue;
        }

      if (only >= 0)
        {
          fprintf(stderr, "mcuboot: invalid argument '%s'\n", argv[i]);
          return -1;
        }

      only = strtol(argv[i], &end, 0);
      if (*argv[i] == '\0' || *end != '\0' || only < 0 ||
          only >= MCUBOOT_IMAGE_NUMBER)
        {
          fprintf(stderr, "mcuboot: invalid image '%s'\n", argv[i]);
          return -1;
        }
    }

  for (image = 0; image < MCUBOOT_IMAGE_NUMBER; image++)
    {
      if ((only >= 0 && image != only) ||
          !mcuboot_has_image(FLASH_AREA_IMAGE_SECONDARY(image)))
        {
          continue;
        }

      found = true;
      ret = boot_set_pending_multi(image, permanent);
      if (ret != 0)
        {
          fprintf(stderr, "mcuboot: failed to request upgrade of image "
                  "%d: %d\n", image, ret);
          return -1;
        }
    }

  if (!found)
    {
      fprintf(stderr, "mcuboot: no image in the secondary slot\n");
      return -1;
    }

  return 0;
}

/****************************************************************************
 * Name: mcuboot_erase
 *
 * Description:
 *   Erase a slot, but not a primary one: MCUboot boots only when every
 *   image has a valid primary slot.
 *
 ****************************************************************************/

static int mcuboot_erase(FAR const char *arg)
{
  FAR const struct flash_area *fa;
  FAR char *end;
  long id;
  int image;
  int ret;

  id = strtol(arg, &end, 0);
  if (*arg == '\0' || *end != '\0')
    {
      fprintf(stderr, "mcuboot: invalid area id '%s'\n", arg);
      return -1;
    }

  for (image = 0; image < MCUBOOT_IMAGE_NUMBER; image++)
    {
      if (id == FLASH_AREA_IMAGE_PRIMARY(image))
        {
          fprintf(stderr, "mcuboot: cannot erase a primary area\n");
          return -1;
        }
    }

  ret = flash_area_open(id, &fa);
  if (ret < 0)
    {
      fprintf(stderr, "mcuboot: failed to open area %ld: %d\n", id, ret);
      return ret;
    }

  ret = flash_area_erase(fa, 0, flash_area_get_size(fa));
  flash_area_close(fa);
  if (ret < 0)
    {
      fprintf(stderr, "mcuboot: failed to erase area %ld: %d\n", id, ret);
    }

  return ret;
}

static void mcuboot_usage(void)
{
  fprintf(stderr,
          "Usage: mcuboot                 Show the state of the slots\n"
          "       mcuboot confirm         Confirm the running images\n"
#if MCUBOOT_IMAGE_NUMBER > 1
          "       mcuboot request_upgrade [permanent] [image]\n"
          "                               Boot the secondary slot next\n"
          "                               (of every image that has one)\n"
#else
          "       mcuboot request_upgrade [permanent]\n"
          "                               Boot the secondary slot next\n"
#endif
          "       mcuboot erase <area_id> Erase a slot (not a primary "
          "one)\n"
#ifdef CONFIG_MCUBOOT_COMMAND_SMP
          "       mcuboot smp             SMP (MCUmgr) server on the "
          "console\n"
#endif
          );
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  int ret;

  if (argc < 2)
    {
      ret = mcuboot_info();
    }
  else if (strcmp(argv[1], "confirm") == 0 && argc == 2)
    {
      ret = mcuboot_confirm();
    }
  else if (strcmp(argv[1], "request_upgrade") == 0 && argc <= 4)
    {
      ret = mcuboot_request_upgrade(argc, argv);
    }
  else if (strcmp(argv[1], "erase") == 0 && argc == 3)
    {
      ret = mcuboot_erase(argv[2]);
    }
#ifdef CONFIG_MCUBOOT_COMMAND_SMP
  else if (strcmp(argv[1], "smp") == 0 && argc == 2)
    {
      ret = mcuboot_smp();
      if (ret != 0)
        {
          fprintf(stderr, "mcuboot: smp failed: %d\n", ret);
        }
    }
#endif
  else
    {
      mcuboot_usage();
      return EXIT_FAILURE;
    }

  return ret == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
