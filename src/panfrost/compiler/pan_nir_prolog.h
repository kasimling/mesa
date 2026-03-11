/*
 * Copyright © 2026 Google, Inc.
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "compiler/nir/nir.h"

struct pan_fs_prolog_key {
   uint8_t clip_distance_array_size;
};

nir_shader *
pan_nir_build_fs_prolog(const struct pan_fs_prolog_key *key,
                        const nir_shader_compiler_options *options);
