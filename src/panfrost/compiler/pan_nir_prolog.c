/*
 * Copyright © 2026 Google, Inc.
 * SPDX-License-Identifier: MIT
 */

#include "pan_nir_prolog.h"
#include "compiler/nir/nir_builder.h"
#include "compiler/shader_enums.h"
#include "pan_nir.h"

/* Build a standalone fragment shader prolog that interpolates clip distances
 * from VARYING_SLOT_CLIP_DIST0/1 and demotes fragments where any clip
 * distance is negative. The prolog is compiled against the VS's varying
 * layout and ends with a jump to the main FS.
 */
nir_shader *
pan_nir_build_fs_prolog(const struct pan_fs_prolog_key *key,
                        const nir_shader_compiler_options *options)
{
   assert(key->clip_distance_array_size > 0);
   assert(key->clip_distance_array_size <= 8);

   nir_builder b = nir_builder_init_simple_shader(MESA_SHADER_FRAGMENT, options,
                                                  "pan-fs-prolog");

   b.shader->info.io_lowered = true;

   nir_def *barycentric =
      nir_load_barycentric(&b, nir_intrinsic_load_barycentric_pixel,
                           INTERP_MODE_NONE);

   /* The VS stores clip_dist * W. The hardware loads with perspective-correct
    * interpolation, so multiply by fragcoord_w to recover linear values.
    */
   nir_def *fragcoord_w = nir_load_frag_coord_w(&b);

   nir_def *cond = NULL;
   unsigned num_slots = DIV_ROUND_UP(key->clip_distance_array_size, 4);

   for (unsigned s = 0; s < num_slots; s++) {
      unsigned var_slot = VARYING_SLOT_CLIP_DIST0 + s;
      unsigned ncomps = MIN2(key->clip_distance_array_size - s * 4, 4);

      nir_def *load =
         nir_load_interpolated_input(&b, ncomps, 32, barycentric,
                                     nir_imm_int(&b, 0),
                                     .base = s,
                                     .io_semantics.location = var_slot,
                                     .io_semantics.num_slots = 1);

      nir_def *clipdist = nir_fmul(&b, load, fragcoord_w);
      nir_def *negative = nir_bany(&b, nir_flt_imm(&b, clipdist, 0.0));
      cond = cond ? nir_ior(&b, cond, negative) : negative;

      b.shader->info.inputs_read |= BITFIELD64_BIT(var_slot);
   }

   nir_demote_if(&b, cond);
   b.shader->info.fs.uses_discard = true;

   return b.shader;
}

/* Mali only supports perspective-correct or flat interpolation. To get linear
 * interpolation for clip distances (required by Vulkan), the VS stores
 * (clip_dist * W) and the FS divides out by multiplying by FragCoord.w after
 * perspective-correct interpolation.
 *
 * Like pan_nir_lower_noperspective_vs, this must run after
 * nir_lower_viewport_transform. That pass may clamp W, and we must scale by the
 * same W the hardware uses for interpolation. After it, position W holds 1/W,
 * so we take its reciprocal.
 *
 * We do not reuse pan_nir_lower_noperspective_vs. That pass is for user
 * varyings, where the VS and FS interpolation modes can differ, so it uses a
 * runtime mask to pick which stores to multiply by W. Clip distances are
 * always linear and a separate FS prolog reads them back, so here we always
 * multiply and need no mask.
 */

static bool
is_clip_dist_loc(unsigned loc)
{
   return loc == VARYING_SLOT_CLIP_DIST0 || loc == VARYING_SLOT_CLIP_DIST1;
}

static bool
multiply_clip_store_by_pos_w(nir_builder *b, nir_intrinsic_instr *intrin,
                             void *data)
{
   nir_def *pos_w = data;

   if (intrin->intrinsic != nir_intrinsic_store_output)
      return false;

   if (!is_clip_dist_loc(nir_intrinsic_io_semantics(intrin).location))
      return false;

   b->cursor = nir_before_instr(&intrin->instr);
   nir_def *scaled = nir_fmul(b, intrin->src[0].ssa, pos_w);
   nir_src_rewrite(&intrin->src[0], scaled);

   return true;
}

bool
pan_nir_lower_clip_distance_vs(nir_shader *shader,
                               unsigned clip_distance_array_size)
{
   assert(shader->info.stage == MESA_SHADER_VERTEX);

   if (clip_distance_array_size == 0)
      return false;

   nir_builder b;
   nir_def *pos_w = pan_nir_get_pos_w(&b, shader);
   if (!pos_w)
      return false;

   nir_shader_intrinsics_pass(shader, multiply_clip_store_by_pos_w,
                              nir_metadata_control_flow, pos_w);

   return true;
}

static bool
lower_clip_distance_fs_instr(nir_builder *b, nir_intrinsic_instr *intrin,
                             UNUSED void *data)
{
   if (intrin->intrinsic != nir_intrinsic_load_interpolated_input)
      return false;

   if (!is_clip_dist_loc(nir_intrinsic_io_semantics(intrin).location))
      return false;

   b->cursor = nir_after_instr(&intrin->instr);
   nir_def *fragcoord = nir_load_frag_coord(b);
   nir_def *fragcoord_w = nir_channel(b, fragcoord, 3);
   nir_def *corrected = nir_fmul(b, &intrin->def, fragcoord_w);

   nir_def_rewrite_uses_after(&intrin->def, corrected);

   return true;
}

bool
pan_nir_lower_clip_distance_fs(nir_shader *shader)
{
   assert(shader->info.stage == MESA_SHADER_FRAGMENT);

   if (shader->info.clip_distance_array_size == 0)
      return false;

   return nir_shader_intrinsics_pass(shader, lower_clip_distance_fs_instr,
                                     nir_metadata_control_flow, NULL);
}
