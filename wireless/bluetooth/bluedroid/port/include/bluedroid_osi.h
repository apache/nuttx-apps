/****************************************************************************
 * apps/wireless/bluetooth/bluedroid/port/include/bluedroid_osi.h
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

/* Included first in every file of the stack (the Makefile's -include):
 * the public names of the stack's osi layer (common/osi/include/osi) are
 * generic (list_new(), config_get_int(), hash_map_set() ...), and some
 * are those of NuttX's <nuttx/list.h>.  Give them a prefix, so that they
 * clash neither with NuttX nor with other applications.
 */

#ifndef __APPS_WIRELESS_BLUETOOTH_BLUEDROID_PORT_INCLUDE_BLUEDROID_OSI_H
#define __APPS_WIRELESS_BLUETOOTH_BLUEDROID_PORT_INCLUDE_BLUEDROID_OSI_H

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define buffer_free                        bluedroid_buffer_free
#define buffer_length                      bluedroid_buffer_length
#define buffer_new                         bluedroid_buffer_new
#define buffer_new_ref                     bluedroid_buffer_new_ref
#define buffer_new_slice                   bluedroid_buffer_new_slice
#define buffer_ptr                         bluedroid_buffer_ptr
#define config_free                        bluedroid_config_free
#define config_get_bool                    bluedroid_config_get_bool
#define config_get_int                     bluedroid_config_get_int
#define config_get_string                  bluedroid_config_get_string
#define config_has_key                     bluedroid_config_has_key
#define config_has_key_in_section          bluedroid_config_has_key_in_section
#define config_has_section                 bluedroid_config_has_section
#define config_new                         bluedroid_config_new
#define config_new_empty                   bluedroid_config_new_empty
#define config_remove_key                  bluedroid_config_remove_key
#define config_remove_section              bluedroid_config_remove_section
#define config_save                        bluedroid_config_save
#define config_section_begin               bluedroid_config_section_begin
#define config_section_end                 bluedroid_config_section_end
#define config_section_name                bluedroid_config_section_name
#define config_section_next                bluedroid_config_section_next
#define config_set_bool                    bluedroid_config_set_bool
#define config_set_int                     bluedroid_config_set_int
#define config_set_string                  bluedroid_config_set_string
#define config_update_newest_section \
  bluedroid_config_update_newest_section
#define fixed_pkt_queue_capacity           bluedroid_fixed_pkt_queue_capacity
#define fixed_pkt_queue_dequeue            bluedroid_fixed_pkt_queue_dequeue
#define fixed_pkt_queue_enqueue            bluedroid_fixed_pkt_queue_enqueue
#define fixed_pkt_queue_free               bluedroid_fixed_pkt_queue_free
#define fixed_pkt_queue_is_empty           bluedroid_fixed_pkt_queue_is_empty
#define fixed_pkt_queue_length             bluedroid_fixed_pkt_queue_length
#define fixed_pkt_queue_new                bluedroid_fixed_pkt_queue_new
#define fixed_pkt_queue_process            bluedroid_fixed_pkt_queue_process
#define fixed_pkt_queue_register_dequeue \
  bluedroid_fixed_pkt_queue_register_dequeue
#define fixed_pkt_queue_try_peek_first \
  bluedroid_fixed_pkt_queue_try_peek_first
#define fixed_pkt_queue_unregister_dequeue \
  bluedroid_fixed_pkt_queue_unregister_dequeue
#define fixed_queue_capacity               bluedroid_fixed_queue_capacity
#define fixed_queue_dequeue                bluedroid_fixed_queue_dequeue
#define fixed_queue_enqueue                bluedroid_fixed_queue_enqueue
#define fixed_queue_free                   bluedroid_fixed_queue_free
#define fixed_queue_get_list               bluedroid_fixed_queue_get_list
#define fixed_queue_is_empty               bluedroid_fixed_queue_is_empty
#define fixed_queue_length                 bluedroid_fixed_queue_length
#define fixed_queue_new                    bluedroid_fixed_queue_new
#define fixed_queue_process                bluedroid_fixed_queue_process
#define fixed_queue_register_dequeue \
  bluedroid_fixed_queue_register_dequeue
#define fixed_queue_try_peek_first \
  bluedroid_fixed_queue_try_peek_first
#define fixed_queue_try_peek_last          bluedroid_fixed_queue_try_peek_last
#define fixed_queue_try_remove_from_queue \
  bluedroid_fixed_queue_try_remove_from_queue
#define fixed_queue_unregister_dequeue \
  bluedroid_fixed_queue_unregister_dequeue
#define future_await                       bluedroid_future_await
#define future_free                        bluedroid_future_free
#define future_new                         bluedroid_future_new
#define future_new_immediate               bluedroid_future_new_immediate
#define future_ready                       bluedroid_future_ready
#define hash_function_blob                 bluedroid_hash_function_blob
#define hash_function_integer              bluedroid_hash_function_integer
#define hash_function_naive                bluedroid_hash_function_naive
#define hash_function_pointer              bluedroid_hash_function_pointer
#define hash_function_string               bluedroid_hash_function_string
#define hash_map_clear                     bluedroid_hash_map_clear
#define hash_map_erase                     bluedroid_hash_map_erase
#define hash_map_foreach                   bluedroid_hash_map_foreach
#define hash_map_free                      bluedroid_hash_map_free
#define hash_map_get                       bluedroid_hash_map_get
#define hash_map_has_key                   bluedroid_hash_map_has_key
#define hash_map_new                       bluedroid_hash_map_new
#define hash_map_new_internal              bluedroid_hash_map_new_internal
#define hash_map_set                       bluedroid_hash_map_set
#define list_append                        bluedroid_list_append
#define list_back                          bluedroid_list_back
#define list_back_node                     bluedroid_list_back_node
#define list_begin                         bluedroid_list_begin
#define list_clear                         bluedroid_list_clear
#define list_contains                      bluedroid_list_contains
#define list_delete                        bluedroid_list_delete
#define list_delete_node                   bluedroid_list_delete_node
#define list_end                           bluedroid_list_end
#define list_foreach                       bluedroid_list_foreach
#define list_free                          bluedroid_list_free
#define list_free_node                     bluedroid_list_free_node
#define list_front                         bluedroid_list_front
#define list_get_node                      bluedroid_list_get_node
#define list_insert_after                  bluedroid_list_insert_after
#define list_is_empty                      bluedroid_list_is_empty
#define list_length                        bluedroid_list_length
#define list_new                           bluedroid_list_new
#define list_new_internal                  bluedroid_list_new_internal
#define list_next                          bluedroid_list_next
#define list_node                          bluedroid_list_node
#define list_prepend                       bluedroid_list_prepend
#define list_remove                        bluedroid_list_remove
#define pkt_queue_create                   bluedroid_pkt_queue_create
#define pkt_queue_dequeue                  bluedroid_pkt_queue_dequeue
#define pkt_queue_destroy                  bluedroid_pkt_queue_destroy
#define pkt_queue_enqueue                  bluedroid_pkt_queue_enqueue
#define pkt_queue_flush                    bluedroid_pkt_queue_flush
#define pkt_queue_is_empty                 bluedroid_pkt_queue_is_empty
#define pkt_queue_length                   bluedroid_pkt_queue_length
#define pkt_queue_t                        bluedroid_pkt_queue_t
#define pkt_queue_try_peek_first           bluedroid_pkt_queue_try_peek_first

#endif /* __APPS_WIRELESS_BLUETOOTH_BLUEDROID_PORT_INCLUDE_BLUEDROID_OSI_H */
