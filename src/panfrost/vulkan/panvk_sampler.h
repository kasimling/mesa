/*
 * Copyright © 2021 Collabora Ltd.
 * SPDX-License-Identifier: MIT
 */

#ifndef PANVK_SAMPLER_H
#define PANVK_SAMPLER_H

#ifndef PAN_ARCH
#error "PAN_ARCH must be defined"
#endif

#include <stdint.h>

#include "vk_sampler.h"

#include "panvk_macros.h"

/* We use 2 sampler planes for YCbCr conversion with different filters for
 * the Y and CbCr components.
 */
#define PANVK_MAX_DESCS_PER_SAMPLER 2

struct panvk_sampler {
   struct vk_sampler vk;
   struct mali_sampler_packed descs[PANVK_MAX_DESCS_PER_SAMPLER];
   uint8_t desc_count;
};

void panvk_per_arch(sampler_fill_desc_from_state)(
   struct mali_sampler_packed *desc, const struct vk_sampler_state *state,
   bool use_chroma);

VK_DEFINE_NONDISP_HANDLE_CASTS(panvk_sampler, vk.base, VkSampler,
                               VK_OBJECT_TYPE_SAMPLER)

#endif
