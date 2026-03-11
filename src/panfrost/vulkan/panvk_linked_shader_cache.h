/*
 * Copyright © 2026 Google, Inc.
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "util/hash_table.h"
#include "util/simple_mtx.h"
#include "pan_nir_prolog.h"
#include "panvk_mempool.h"

struct panvk_fs_prolog_cache_key {
   struct pan_fs_prolog_key prolog;
   bool linked;
};

struct panvk_fs_prolog {
   struct panvk_fs_prolog_cache_key key;
   struct panvk_priv_mem code_mem;
   /* Only for a standalone prolog, a linked one uses the linked entry's */
   struct panvk_priv_mem spd;
   unsigned work_reg_count;
   uint64_t preload;
};

struct panvk_linked_shader_key {
   const void *main_binary;
   struct pan_fs_prolog_key fs_prolog;
};

struct panvk_linked_shader_entry {
   struct panvk_linked_shader_key key;
   struct panvk_priv_mem spd;
};

struct panvk_linked_shader_cache {
   struct hash_table *prologs;
   struct hash_table *ht;
   simple_mtx_t lock;
};

void panvk_linked_shader_cache_init(struct panvk_linked_shader_cache *cache);
void panvk_linked_shader_cache_destroy(struct panvk_linked_shader_cache *cache);

struct panvk_fs_prolog *
panvk_linked_shader_cache_lookup_prolog(
   struct panvk_linked_shader_cache *cache,
   const struct panvk_fs_prolog_cache_key *key);

struct panvk_fs_prolog *
panvk_linked_shader_cache_insert_prolog(struct panvk_linked_shader_cache *cache,
                                        struct panvk_fs_prolog *prolog);

struct panvk_linked_shader_entry *
panvk_linked_shader_cache_lookup(struct panvk_linked_shader_cache *cache,
                                 const struct panvk_linked_shader_key *key);

struct panvk_linked_shader_entry *
panvk_linked_shader_cache_insert(struct panvk_linked_shader_cache *cache,
                                 const struct panvk_linked_shader_key *key,
                                 struct panvk_priv_mem spd);

void
panvk_linked_shader_cache_invalidate(struct panvk_linked_shader_cache *cache,
                                     const void *main_binary);
