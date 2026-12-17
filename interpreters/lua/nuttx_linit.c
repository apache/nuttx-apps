/****************************************************************************
 * apps/interpreters/lua/nuttx_linit.c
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

#include <stddef.h>

#include <lua.h>
#include <lualib.h>
#include <lauxlib.h>

#include <nuttx/config.h>

#include "luamod_proto.h"

/* The modules Kconfig selects: the build generates luamod_list.h with one
 * {name, luaopen_name} initializer per line, so it is included here.
 */

static const luaL_Reg g_loadedlibs[] =
{
#ifdef CONFIG_INTERPRETERS_LUA_CORELIBS
  {LUA_GNAME, luaopen_base},
#endif
#include "luamod_list.h"
  {NULL, NULL},
};

/****************************************************************************
 * Public Functions
 ****************************************************************************/

#if LUA_VERSION_NUM >= 505

/****************************************************************************
 * Name: luaL_openselectedlibs
 *
 *   Make core and user-defined modules available to the Lua interpreter.
 *   Lua 5.5 defines luaL_openlibs(L) as luaL_openselectedlibs(L, ~0, 0).
 *   Kconfig (luamod_list.h) chooses the libraries, not the masks: with any
 *   bit of load set they are all loaded, otherwise with any bit of preload
 *   set they are all put into package.preload. Loading also sets the
 *   collector pause to INTERPRETER_LUA_GCPAUSE.
 *
 ****************************************************************************/

void luaL_openselectedlibs(lua_State *L, int load, int preload)
{
  const luaL_Reg *lib;

  if (load != 0)
    {
      /* Lua 5.5 raised the built-in pause from 200 to 250. */

      lua_gc(L, LUA_GCPARAM, LUA_GCPPAUSE, CONFIG_INTERPRETER_LUA_GCPAUSE);

      for (lib = g_loadedlibs; lib->func; lib++)
        {
          luaL_requiref(L, lib->name, lib->func, 1);
          lua_pop(L, 1);
        }
    }
  else if (preload != 0)
    {
      luaL_getsubtable(L, LUA_REGISTRYINDEX, LUA_PRELOAD_TABLE);
      for (lib = g_loadedlibs; lib->func; lib++)
        {
          lua_pushcfunction(L, lib->func);
          lua_setfield(L, -2, lib->name);
        }

      lua_pop(L, 1);
    }
}

#else

/****************************************************************************
 * Name: luaL_openlibs
 *
 *   Make core and user-defined modules available to the Lua interpreter.
 *   This function is called from lua.c during interpreter initialization.
 *
 ****************************************************************************/

void luaL_openlibs(lua_State *L)
{
  const luaL_Reg *lib;

  for (lib = g_loadedlibs; lib->func; lib++)
    {
      luaL_requiref(L, lib->name, lib->func, 1);
      lua_pop(L, 1);
    }
}

#endif
