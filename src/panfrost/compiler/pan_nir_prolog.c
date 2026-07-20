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
 * distance is negative. It also reads the linear 0/1 cull quantity from
 * VARYING_SLOT_CULL_PRIMITIVE and demotes fragments where it is identically
 * zero across the primitive. The prolog is compiled against the VS's varying
 * layout and ends with a jump to the main FS.
 */
nir_shader *
pan_nir_build_fs_prolog(const struct pan_fs_prolog_key *key,
                        const nir_shader_compiler_options *options)
{
   assert(key->clip_distance_array_size + key->cull_distance_array_size > 0);
   assert(key->clip_distance_array_size + key->cull_distance_array_size <= 8);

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

   /* Cull: a primitive is culled where the linear 0/1 quantity is
    * identically zero, i.e. a zero value with zero screen-space derivatives.
    */
   unsigned cull_slots = DIV_ROUND_UP(key->cull_distance_array_size, 4);
   for (unsigned s = 0; s < cull_slots; s++) {
      unsigned var_slot = VARYING_SLOT_CULL_PRIMITIVE + s;
      unsigned ncomps = MIN2(key->cull_distance_array_size - s * 4, 4);

      nir_def *load =
         nir_load_interpolated_input(&b, ncomps, 32, barycentric,
                                     nir_imm_int(&b, 0),
                                     .base = num_slots + s,
                                     .io_semantics.location = var_slot,
                                     .io_semantics.num_slots = 1);
      nir_def *q = nir_fmul(&b, load, fragcoord_w);
      nir_def *culled =
         nir_bany(&b, nir_iand(&b, nir_feq_imm(&b, q, 0.0),
                               nir_iand(&b, nir_feq_imm(&b, nir_ddx(&b, q), 0.0),
                                        nir_feq_imm(&b, nir_ddy(&b, q), 0.0))));
      cond = cond ? nir_ior(&b, cond, culled) : culled;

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
is_clip_or_cull_dist_loc(unsigned loc)
{
   return loc == VARYING_SLOT_CLIP_DIST0 || loc == VARYING_SLOT_CLIP_DIST1 ||
          loc == VARYING_SLOT_CULL_PRIMITIVE ||
          loc == VARYING_SLOT_CULL_PRIMITIVE + 1;
}

/* The common Vulkan runtime merges gl_CullDistance into the CLIP_DIST0/1 slots
 * after clip, so the cull output variable sits at CLIP_DIST0 + clip_size/4.
 * Emit a companion output at VARYING_SLOT_CULL_PRIMITIVE holding the linear
 * quantity (cull distance >= 0). The fragment prolog culls a primitive whose
 * quantity is zero at every vertex. The real cull distances stay in CLIP_DIST
 * for gl_CullDistance reads.
 *
 * This runs before nir_assign_io_var_locations so the companion output gets a
 * driver location and enters the varying layout.
 */
struct lower_cull_distance_vs_state {
   nir_variable *cull_var;
   nir_variable *prim_var;
   unsigned cull_size;
};

static bool
lower_cull_distance_vs_store(nir_builder *b, nir_intrinsic_instr *intr,
                             void *data)
{
   struct lower_cull_distance_vs_state *state = data;

   if (intr->intrinsic != nir_intrinsic_store_deref)
      return false;

   nir_deref_instr *deref = nir_src_as_deref(intr->src[0]);
   if (!deref || deref->deref_type != nir_deref_type_array ||
       nir_deref_instr_get_variable(deref) != state->cull_var)
      return false;

   if (!state->prim_var) {
      state->prim_var = nir_variable_create(
         b->shader, nir_var_shader_out,
         glsl_array_type(glsl_float_type(), state->cull_size, 0),
         "gl_CullPrimitive");
      state->prim_var->data.location = VARYING_SLOT_CULL_PRIMITIVE;
      state->prim_var->data.compact = true;
   }

   b->cursor = nir_after_instr(&intr->instr);
   nir_def *q = nir_b2f32(b, nir_fge_imm(b, intr->src[1].ssa, 0.0));
   nir_store_array_var(b, state->prim_var, deref->arr.index.ssa, q, 0x1);

   return true;
}

bool
pan_nir_lower_cull_distance_vs(nir_shader *shader)
{
   assert(shader->info.stage == MESA_SHADER_VERTEX);

   unsigned clip_size = shader->info.clip_distance_array_size;
   unsigned cull_size = shader->info.cull_distance_array_size;

   if (cull_size == 0)
      return false;

   unsigned cull_loc = VARYING_SLOT_CLIP_DIST0 + clip_size / 4;
   unsigned cull_frac = clip_size % 4;
   struct lower_cull_distance_vs_state state = {
      .cull_size = cull_size,
   };
   nir_foreach_shader_out_variable(var, shader) {
      if (var->data.location == cull_loc &&
          var->data.location_frac == cull_frac && glsl_type_is_array(var->type)) {
         state.cull_var = var;
         break;
      }
   }
   if (!state.cull_var)
      return false;

   bool progress = nir_shader_intrinsics_pass(
      shader, lower_cull_distance_vs_store, nir_metadata_control_flow, &state);

   if (state.prim_var)
      shader->info.outputs_written |= BITFIELD64_RANGE(
         VARYING_SLOT_CULL_PRIMITIVE, DIV_ROUND_UP(cull_size, 4));

   return progress;
}

static bool
multiply_clip_store_by_pos_w(nir_builder *b, nir_intrinsic_instr *intrin,
                             void *data)
{
   nir_def *pos_w = data;

   if (intrin->intrinsic != nir_intrinsic_store_output)
      return false;

   if (!is_clip_or_cull_dist_loc(nir_intrinsic_io_semantics(intrin).location))
      return false;

   b->cursor = nir_before_instr(&intrin->instr);
   nir_def *scaled = nir_fmul(b, intrin->src[0].ssa, pos_w);
   nir_src_rewrite(&intrin->src[0], scaled);

   return true;
}

bool
pan_nir_lower_clip_cull_distance_vs(nir_shader *shader, unsigned clip_size,
                                    unsigned cull_size)
{
   assert(shader->info.stage == MESA_SHADER_VERTEX);

   if (clip_size + cull_size == 0)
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
lower_clip_cull_distance_fs_instr(nir_builder *b, nir_intrinsic_instr *intrin,
                                  UNUSED void *data)
{
   if (intrin->intrinsic != nir_intrinsic_load_interpolated_input)
      return false;

   if (!is_clip_or_cull_dist_loc(nir_intrinsic_io_semantics(intrin).location))
      return false;

   b->cursor = nir_after_instr(&intrin->instr);
   nir_def *fragcoord = nir_load_frag_coord(b);
   nir_def *fragcoord_w = nir_channel(b, fragcoord, 3);
   nir_def *corrected = nir_fmul(b, &intrin->def, fragcoord_w);

   nir_def_rewrite_uses_after(&intrin->def, corrected);

   return true;
}

bool
pan_nir_lower_clip_cull_distance_fs(nir_shader *shader)
{
   assert(shader->info.stage == MESA_SHADER_FRAGMENT);

   if (shader->info.clip_distance_array_size +
       shader->info.cull_distance_array_size == 0)
      return false;

   return nir_shader_intrinsics_pass(shader, lower_clip_cull_distance_fs_instr,
                                     nir_metadata_control_flow, NULL);
}
