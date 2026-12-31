/****************************************************************************
 * apps/system/settings/storage_text.c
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

#include "system/settings.h"
#include <netinet/in.h>
#include <arpa/inet.h>
#include <ctype.h>
#include <unistd.h>
#include <errno.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <nuttx/config.h>
#include <sys/types.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define BUFFER_SIZE 256 /* Note alignment for Flash writes! */

/****************************************************************************
 * Private Types
 ****************************************************************************/

/****************************************************************************
 * Private Function Prototypes
 ****************************************************************************/

/****************************************************************************
 * Name: getsetting
 *
 * Description:
 *    Gets the setting information from a given key.
 *
 * Input Parameters:
 *    key        - key of the required setting
 *
 * Returned Value:
 *   The setting
 *
 ****************************************************************************/

FAR static setting_t *getsetting(char *key);

/****************************************************************************
 * Name: parse_value
 *
 * Description:
 *    Sets the type and the value of a setting from its text.  A text that
 *    is not completely a boolean, a number or an IP address is a string.
 *
 * Input Parameters:
 *    setting    - the setting to update
 *    val        - the text of the value
 *
 * Returned Value:    none
 *
 ****************************************************************************/

static void parse_value(FAR setting_t *setting, FAR const char *val);

/****************************************************************************
 * Private Data
 ****************************************************************************/

/****************************************************************************
 * Public Data
 ****************************************************************************/

extern setting_t map[CONFIG_SYSTEM_SETTINGS_MAP_SIZE];

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: getsetting
 *
 * Description:
 *    Gets the setting information from a given key.
 *
 * Input Parameters:
 *    key        - key of the required setting
 *
 * Returned Value:
 *   The setting
 *
 ****************************************************************************/

FAR setting_t *getsetting(char *key)
{
  int i;
  size_t keylen;
  FAR setting_t *setting;

  keylen = strnlen(key, CONFIG_SYSTEM_SETTINGS_KEY_SIZE);
  if (keylen >= CONFIG_SYSTEM_SETTINGS_KEY_SIZE)
    {
      return NULL;
    }

  for (i = 0; i < CONFIG_SYSTEM_SETTINGS_MAP_SIZE; i++)
    {
      setting = &map[i];

      if (strncmp(key, setting->key, CONFIG_SYSTEM_SETTINGS_KEY_SIZE) == 0)
        {
          return setting;
        }

      if (setting->type == SETTING_EMPTY)
        {
          strlcpy(setting->key, key, CONFIG_SYSTEM_SETTINGS_KEY_SIZE);
          return setting;
        }
    }

  return NULL;
}

/****************************************************************************
 * Name: parse_value
 *
 * Description:
 *    Sets the type and the value of a setting from its text.  A text that
 *    is not completely a boolean, a number or an IP address is a string.
 *
 * Input Parameters:
 *    setting    - the setting to update
 *    val        - the text of the value
 *
 * Returned Value:    none
 *
 ****************************************************************************/

static void parse_value(FAR setting_t *setting, FAR const char *val)
{
  FAR char *end;
  struct in_addr ip;

  if (strcasecmp(val, "true") == 0 || strcasecmp(val, "false") == 0)
    {
      setting->type = SETTING_BOOL;
      setting->val.i = (strcasecmp(val, "true") == 0);
      return;
    }

  /* strtod() also accepts names like "inf" */

  if (val[0] != '\0' && !isalpha(val[0]))
    {
      if (strchr(val, '.') == NULL)
        {
          long i = strtol(val, &end, 10);

          if (end != val && end[strspn(end, " \t")] == '\0')
            {
              setting->type = SETTING_INT;
              setting->val.i = i;
              return;
            }
        }
      else
        {
          double d = strtod(val, &end);

          if (end != val && end[strspn(end, " \t")] == '\0')
            {
              setting->type = SETTING_FLOAT;
              setting->val.f = d;
              return;
            }

          if (inet_pton(AF_INET, val, &ip) == 1)
            {
              setting->type = SETTING_IP_ADDR;
              setting->val.ip = ip;
              return;
            }
        }
    }

  if (strnlen(val, CONFIG_SYSTEM_SETTINGS_VALUE_SIZE) <
      CONFIG_SYSTEM_SETTINGS_VALUE_SIZE)
    {
      setting->type = SETTING_STRING;
      strlcpy(setting->val.s, val, CONFIG_SYSTEM_SETTINGS_VALUE_SIZE);
    }
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: load_text
 *
 * Description:
 *    Loads text from a storage file.
 *
 * Input Parameters:
 *    file             - the filename of the storage to use
 *
 * Returned Value:
 *   Success or negated failure code
 *
 ****************************************************************************/

int load_text(FAR char *file)
{
  int           ret = OK;
  FAR FILE      *f;
  FAR char      *eq;
  FAR char      *key;
  FAR char      *val;
  FAR char      *backup_file;
  FAR char      *buffer;
  FAR setting_t *setting;
  size_t        filelen;

  /* Check that the file exists */

  filelen = strnlen(file, CONFIG_SYSTEM_SETTINGS_MAX_FILENAME);
  if (filelen >= CONFIG_SYSTEM_SETTINGS_MAX_FILENAME)
    {
      return -EINVAL;
    }

  if (access(file, F_OK) != 0)
    {
      /* If not, try the backup file */

      backup_file = malloc(filelen + 2);
      if (backup_file == NULL)
        {
          return -ENODEV;
        }

      snprintf(backup_file, filelen + 2, "%s~", file);

      if (access(backup_file, F_OK) == 0)
        {
          /* There is a backup file
           * Restore this as the new settings file
           */

          rename(backup_file, file);
        }

      free(backup_file);
    }

  f = fopen(file, "r");
  if (f == NULL)
    {
      return -ENOENT;
    }

  buffer = malloc(BUFFER_SIZE);
  if (buffer == NULL)
    {
      ret = -ENOMEM;
      goto abort;
    }

  while (fgets(buffer, BUFFER_SIZE, f))
    {
      int  i;
      size_t linelen;

      /* Remove any line terminators */

      linelen = strnlen(buffer, BUFFER_SIZE);
      for (i = ((int)linelen - 1); i > 0; i--)
        {
          if (buffer[i] == ';' || buffer[i] == '\n' || buffer[i] == '\r')
            {
              buffer[i] = '\0';
            }
          else
            {
              break;
            }
        }

      /* Separate the key / value pair */

      eq = strchr(buffer, '=');
      if (eq == NULL)
        {
          continue;
        }

      key = buffer;
      val = eq + 1;
      *eq = '\0';

      /* Check if the key is valid */

      if (!isalpha(key[0]))
        {
          continue;
        }

      /* Get the setting slot */

      setting = getsetting(key);
      if (setting == NULL)
        {
          continue;
        }

      /* Parse the value */

      parse_value(setting, val);

      /* Handle parse errors */

      if (setting->type == SETTING_EMPTY)
        {
          memset(setting->key, 0, CONFIG_SYSTEM_SETTINGS_KEY_SIZE);
        }
    }

  free(buffer);

abort:
  fclose(f);

  return ret;
}

/****************************************************************************
 * Name: save_text
 *
 * Description:
 *    Saves text to a storage file.
 *
 * Input Parameters:
 *    file             - the filename of the storage to use
 *
 * Returned Value:
 *   Success or negated failure code
 *
 ****************************************************************************/

int save_text(FAR char *file)
{
  int      ret = OK;
  FAR char *backup_file;
  FAR FILE *f;
  size_t   filelen;
  int      i;

  filelen = strnlen(file, CONFIG_SYSTEM_SETTINGS_MAX_FILENAME);
  if (filelen >= CONFIG_SYSTEM_SETTINGS_MAX_FILENAME)
    {
      return -EINVAL;
    }

  backup_file = malloc(filelen + 2);
  if (backup_file == NULL)
    {
      return -ENODEV;
    }

  snprintf(backup_file, filelen + 2, "%s~", file);

  f = fopen(backup_file, "w");
  if (f == NULL)
    {
      ret = -ENODEV;
      goto abort;
    }

  for (i = 0; i < CONFIG_SYSTEM_SETTINGS_MAP_SIZE; i++)
    {
      if (map[i].type == SETTING_EMPTY)
        {
          break;
        }

      switch (map[i].type)
        {
          case SETTING_STRING:
            {
              fprintf(f, "%s=%s\n", map[i].key,
                      map[i].val.s);
            }
            break;

          case SETTING_INT:
            {
              fprintf(f, "%s=%d\n", map[i].key,
                      map[i].val.i);
            }
            break;
          case SETTING_BOOL:
            {
              fprintf(f, "%s=%s\n", map[i].key,
                      map[i].val.i ?
                      "true" : "false");
            }
            break;

          case SETTING_FLOAT:
            {
              fprintf(f, "%s=%.06f\n", map[i].key,
                      map[i].val.f);
            }
            break;

          case SETTING_IP_ADDR:
            {
              char buffer[20];

              inet_ntop(AF_INET, &map[i].val.ip, buffer, 20);
              fprintf(f, "%s=%s\n", map[i].key, buffer);
            }
            break;

          default:
            {
              return -EINVAL;
            }
            break;
        }
    }

  fclose(f);

  remove(file);
  rename(backup_file, file);

abort:
  free(backup_file);

  return ret;
}
