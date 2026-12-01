# ##############################################################################
# apps/examples/module/main/CMakeLists.txt
#
# SPDX-License-Identifier: Apache-2.0
#
# Licensed to the Apache Software Foundation (ASF) under one or more contributor
# license agreements.  See the NOTICE file distributed with this work for
# additional information regarding copyright ownership.  The ASF licenses this
# file to you under the Apache License, Version 2.0 (the "License"); you may not
# use this file except in compliance with the License.  You may obtain a copy of
# the License at
#
# http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS, WITHOUT
# WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.  See the
# License for the specific language governing permissions and limitations under
# the License.
#
# ##############################################################################

if(CONFIG_EXAMPLES_MODULE)
  set(MODULE_SYMTAB ${CMAKE_CURRENT_BINARY_DIR}/mod_symtab.c)
  set(MODULE_ROMFS_IMG ${CMAKE_CURRENT_BINARY_DIR}/chardev_romfs.img)
  set(MODULE_ROMFS_SRC ${CMAKE_CURRENT_BINARY_DIR}/chardev_romfs.c)
  set(MODULE_CHARDEV_ELF ${NUTTX_BINARY_DIR}/bin/chardev)

  # Dynamic applications are wrapped in ELF_* helper targets when the build uses
  # the non-ELF-capable compiler path.

  if(CMAKE_C_ELF_COMPILER)
    set(MODULE_CHARDEV_TARGET chardev)
  else()
    set(MODULE_CHARDEV_TARGET ELF_chardev)
  endif()

  # The symbol table exports the symbols that chardev needs, as the Makefile
  # does with mksymtab.sh.

  add_custom_command(
    OUTPUT ${MODULE_SYMTAB}
    COMMAND ${NUTTX_APPS_DIR}/tools/mksymtab.sh ${MODULE_CHARDEV_ELF} g_mod >
            ${MODULE_SYMTAB}
    DEPENDS ${MODULE_CHARDEV_TARGET})

  set_source_files_properties(${MODULE_SYMTAB} PROPERTIES GENERATED TRUE)

  set(MODULE_GENERATED_OUTPUTS ${MODULE_SYMTAB})
  set(MODULE_SRCS module_main.c ${MODULE_SYMTAB})

  if(CONFIG_EXAMPLES_MODULE_ROMFS)
    add_custom_command(
      OUTPUT ${MODULE_ROMFS_IMG}
      COMMAND genromfs -f ${MODULE_ROMFS_IMG} -d ${NUTTX_BINARY_DIR}/bin
      DEPENDS ${MODULE_CHARDEV_TARGET}
      VERBATIM)

    get_filename_component(MODULE_ROMFS_IMG_NAME ${MODULE_ROMFS_IMG} NAME)

    # Run xxd against the bare file name so that the array is named
    # chardev_romfs_img as module_main.c expects, and align it like the Makefile
    # does.

    set(MODULE_ROMFS_SCRIPT ${CMAKE_CURRENT_BINARY_DIR}/chardev_romfs.cmake)
    file(
      WRITE ${MODULE_ROMFS_SCRIPT}
      "execute_process(COMMAND xxd -i ${MODULE_ROMFS_IMG_NAME}\n"
      "  WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}\n"
      "  OUTPUT_VARIABLE XXD_OUT)\n"
      "string(REPLACE \"unsigned char\" \"const unsigned char aligned_data(4)\"\n"
      "  XXD_OUT \"\${XXD_OUT}\")\n"
      "file(WRITE ${MODULE_ROMFS_SRC}\n"
      "  \"#include <nuttx/compiler.h>\\n\${XXD_OUT}\")\n")

    add_custom_command(
      OUTPUT ${MODULE_ROMFS_SRC}
      COMMAND ${CMAKE_COMMAND} -P ${MODULE_ROMFS_SCRIPT}
      DEPENDS ${MODULE_ROMFS_IMG})

    set_source_files_properties(${MODULE_ROMFS_SRC} PROPERTIES GENERATED TRUE)

    list(APPEND MODULE_GENERATED_OUTPUTS ${MODULE_ROMFS_SRC})
    list(APPEND MODULE_SRCS ${MODULE_ROMFS_SRC})
  endif()

  add_custom_target(module_artifacts DEPENDS ${MODULE_GENERATED_OUTPUTS})

  nuttx_add_application(
    NAME
    module
    PRIORITY
    SCHED_PRIORITY_DEFAULT
    STACKSIZE
    ${CONFIG_DEFAULT_TASK_STACKSIZE}
    MODULE
    ${CONFIG_EXAMPLES_MODULE}
    SRCS
    ${MODULE_SRCS}
    DEPENDS
    module_artifacts)
endif()
