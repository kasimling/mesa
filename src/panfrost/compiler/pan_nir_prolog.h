/*
 * Copyright © 2026 Google, Inc.
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "compiler/nir/nir.h"

struct pan_fs_prolog_key {
   uint8_t clip_distance_array_size;
   uint8_t cull_distance_array_size;
};

nir_shader *
pan_nir_build_fs_prolog(const struct pan_fs_prolog_key *key,
                        const nir_shader_compiler_options *options);

bool pan_nir_lower_clip_cull_distance_vs(nir_shader *shader,
                                         unsigned clip_size,
                                         unsigned cull_size);

bool pan_nir_lower_cull_distance_vs(nir_shader *shader);

bool pan_nir_lower_clip_cull_distance_fs(nir_shader *shader);
