# ##############################################################################
# cmake/nuttx_generate_inc_file.cmake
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

# ~~~
# nuttx_generate_inc_file
#
# Description:
#   Converts a file to a list of bytes, for an application to include in the
#   initializer of an array.
#
# Usage:
#   nuttx_generate_inc_file(<application> <source> <output> [--gzip])
#
# Parameters:
#   application : the NAME given to nuttx_add_application, which must be
#                 called before
#   source      : the file to convert
#   output      : the generated file
#   Any other argument is passed to tools/mkfsdata.py.
#
# Example:
#   foreach(page index.html app.js)
#     nuttx_generate_inc_file(hello pages/${page}
#                             ${CMAKE_CURRENT_BINARY_DIR}/${page}.gz.inc --gzip)
#   endforeach()
# ~~~

function(nuttx_generate_inc_file application source output)
  get_filename_component(source ${source} ABSOLUTE)
  get_filename_component(name ${output} NAME)
  set(tool ${NUTTX_DIR}/tools/mkfsdata.py)
  set(target ${application}_${name})

  add_custom_command(
    OUTPUT ${output}
    COMMAND ${Python3_EXECUTABLE} ${tool} --inc ${source} -o ${output} ${ARGN}
    DEPENDS ${source} ${tool}
    VERBATIM)
  add_custom_target(${target} DEPENDS ${output})

  # The target of a loadable application has another name

  foreach(prefix "apps_" "ELF_" "")
    if(TARGET ${prefix}${application})
      add_dependencies(${prefix}${application} ${target})
      return()
    endif()
  endforeach()

  message(FATAL_ERROR "nuttx_generate_inc_file: no application ${application}")
endfunction()
