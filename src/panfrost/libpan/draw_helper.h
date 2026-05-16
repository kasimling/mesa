/*
 * Copyright 2025 Collabora Ltd.
 * SPDX-License-Identifier: MIT
 */

#include <stdatomic.h>
#include <stdint.h>
#include "compiler/libcl/libcl.h"
#include "genxml/gen_macros.h"

#pragma once

#if PAN_ARCH >= 10
/* Encoding shared between panvk and the libpan CL kernel. Topology
 * is passed as a mesa_prim value (TRIANGLES/STRIP/FAN).
 */
#define PANLIB_EXPAND_TRIS_LINE_MODE_POINT 0
#define PANLIB_EXPAND_TRIS_LINE_MODE_LINE  1

/* src_index_log2 carries u8/u16/u32 as 0/1/2; 3 is the sentinel "no
 * source index buffer, synthesize the index from the element id".
 */
#define PANLIB_EXPAND_TRIS_LOG2_NONINDEXED 3

/* panlib_expand_tris_indirect(..) writes its destination cmd array in
 * VkDrawIndexedIndirectCommand shape (5 dwords) regardless of source.
 */
#define PANLIB_EXPAND_TRIS_INDIRECT_CMD_DW 5
#endif

#if (PAN_ARCH == 6 || PAN_ARCH == 7)
/* Keep in sync with panvk_varying_buf_id */
enum panlib_varying_buf_id {
   PANLIB_VARY_BUF_GENERAL,
   PANLIB_VARY_BUF_POSITION,
   PANLIB_VARY_BUF_PSIZ,

   /* Keep last */
   PANLIB_VARY_BUF_MAX,
};

struct libpan_draw_helper_index_min_max_result {
    uint32_t min;
    uint32_t max;
};

struct libpan_draw_helper_attrib_buf_info {
    uint32_t divisor;
    uint32_t stride;
    bool per_instance;
};

struct libpan_draw_helper_attrib_info {
    uint32_t base_offset;

    /* When the attribute is per instance, the stride otherwise 0 */
    uint32_t stride;
};
#endif
