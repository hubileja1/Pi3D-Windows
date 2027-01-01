/* Subset of the published RasPutWin kernel/user contract used by APR.
 * Derived from drivers/vc7km/vc7_abi.h, github.com/jay0lee/rasputwin,
 * commit ee9a2955b7d6704e211497debba8b01f4d59836a (driver 0.4.5.0).
 * Copyright (c) 2026, RasPutWin Project. SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef APR_VC7_ABI_MIN_H
#define APR_VC7_ABI_MIN_H
#include <stdint.h>
#include <stddef.h>

#define VC7_UMD_INFO_MAGIC    0x49563756u
#define VC7_ALLOC_PRIV_MAGIC  0x41563756u
#define VC7_CMD_STREAM_MAGIC  0x53433756u
#define VC7_CMD_MAX_PACKETS   96u
#define VC7_USER_GPU_VA_MIN   0x00010000ull
#define VC7_USER_GPU_VA_LIMIT 0x7E000000ull

#define VC7_FEAT_V3D_71_TBDR   (1u << 0)
#define VC7_FEAT_V3D_71_CSD    (1u << 1)
#define VC7_FEAT_ABI_V2_SEAMS  (1u << 3)

enum { VC7_TIER_WRITE_COMBINED = 0, VC7_TIER_NONCACHED = 1, VC7_TIER_CACHED_READBACK = 2 };
#define VC7_ALLOC_FLAG_CPU_READBACK (1u << 2)
#define VC7_CMD_FLAG_DST_CACHED     (1u << 0)
enum { VC7_CMD_CSD_DISPATCH = 3, VC7_CMD_CL_SUBMIT = 4 };

typedef struct {
    uint32_t magic, version, wddm_mode, hvs_version;
    uint32_t hub_ident[4], core0_ident[3];
    uint32_t v3d_clock_hz, cle_readahead, max_texture_dim;
    uint64_t local_vram, user_va_limit;
    uint32_t abi_minor, features, nodes, dcache_line;
    uint32_t hvs_lbm, hvs_ubm, overflow_pool, build;
    uint64_t sys_aperture, hevc_carveout, reserved;
} vc7_adapter_info;
_Static_assert(sizeof(vc7_adapter_info) == 128 && offsetof(vc7_adapter_info, abi_minor) == 0x48, "abi");

typedef struct {
    uint32_t magic, version, tier, flags;
    uint64_t size;
    uint32_t width, height, pitch, format, layout, vidpn, reserved, pad;
    uint16_t mips, layers;
    uint32_t dxgi_format, tiling, uif_padded_height, layer_stride;
    uint32_t plane1_offset, plane1_pitch, color_space;
    uint64_t cookie;
} vc7_alloc_priv;
_Static_assert(sizeof(vc7_alloc_priv) == 96 && offsetof(vc7_alloc_priv, mips) == 0x38, "abi");

typedef struct {
    uint32_t opcode, flags, size, reserved;
    union {
        struct {
            uint64_t bcl_start, bcl_end, rcl_start, rcl_end, qma;
            uint32_t qms, qts;
            uint64_t target, target_bytes;
            uint32_t qts_bytes, extra;
            uint64_t aux_target;
        } cl;
        struct {
            uint32_t cfg[8];
            uint64_t output, output_bytes, shader, shader_bytes, input, input_bytes;
        } csd;
        uint64_t raw[10];
    };
} vc7_cmd_packet;
_Static_assert(sizeof(vc7_cmd_packet) == 96, "abi");

typedef struct { uint32_t magic, version, count, bytes; } vc7_stream_header;
_Static_assert(sizeof(vc7_stream_header) == 16, "abi");
#endif
