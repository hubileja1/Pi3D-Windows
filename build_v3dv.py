#!/usr/bin/env python3
"""Builds apr_v3dv.dll (Mesa 26.3.2 V3DV over the APR D3DKMT winsys), ARM64.

Usage: python build_v3dv.py --mesa DIR --zig zig.exe --out DIR [-j N] [-k] [--release] [--arch x64]

The Mesa tree is never modified: generated files go to OUT/gen and the few
patched files to OUT/overlay (see mesa_patches.py). SPDX-License-Identifier: MIT
"""
import argparse, concurrent.futures as cf, hashlib, os, pathlib, subprocess, sys, time

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))   # the embeddable Python does not add it
import mesa_patches

ap = argparse.ArgumentParser()
ap.add_argument('--mesa', required=True)
ap.add_argument('--zig', required=True)
ap.add_argument('--out', required=True)
ap.add_argument('-j', type=int, default=3)
ap.add_argument('-k', action='store_true', help='keep going, report every failing file')
ap.add_argument('--release', action='store_true', help='NDEBUG (asserts are on by default)')
ap.add_argument('--arch', choices=('arm64', 'x64'), default='arm64', help='x64 is for games that run under emulation')
ap.add_argument('--only', help='compile only sources whose path contains this text, no link')
A = ap.parse_args()
M = pathlib.Path(A.mesa).resolve()
S = M / 'src'
OUT = pathlib.Path(A.out).resolve()
GEN = OUT / 'gen'
OBJ = OUT / ('obj-release' if A.release else 'obj')
OVL = OUT / 'overlay'
XML = S / 'vulkan/registry/vk.xml'
X64 = A.arch == 'x64'
TARGET = 'x86_64-windows-gnu' if X64 else 'aarch64-windows-gnu'
DLL = 'apr_v3dv_x64' if X64 else 'apr_v3dv'


def write_if_changed(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    if isinstance(data, str):
        data = data.encode('utf-8')
    if not path.exists() or path.read_bytes() != data:
        path.write_bytes(data)


# ---- code generation ------------------------------------------------------
def steps():
    g, s = GEN, S
    U, C, N, V, B = 'util/', 'compiler/', 'compiler/nir/', 'vulkan/', 'broadcom/'
    cap = lambda out, script, *a: (script, a, [out], True)
    run = lambda outs, script, *a: (script, a, outs, False)
    fy = s / 'util/format/u_format.yaml'
    yield cap(U + 'format/u_format_gen.h', U + 'format/u_format_table.py', fy, '--enums')
    yield cap(U + 'format/u_format_pack.h', U + 'format/u_format_table.py', fy, '--header')
    yield cap(U + 'format/u_format_table.c', U + 'format/u_format_table.py', fy)
    yield cap(U + 'format_srgb.c', U + 'format_srgb.py')
    yield cap(U + 'shader_stats.h', U + 'process_shader_stats.py', s / 'util/shader_stats.rnc', s / 'util/shader_stats.xml')
    yield run([U + 'driconf_static.h'], U + 'driconf_static.py', s / 'util/00-mesa-defaults.conf',
              s / 'broadcom/vulkan/00-v3dv-defaults.conf', g / U / 'driconf_static.h')
    yield run([C + 'builtin_types.h'], C + 'builtin_types_h.py', g / C / 'builtin_types.h')
    yield run([C + 'builtin_types.c'], C + 'builtin_types_c.py', g / C / 'builtin_types.c')
    yield cap(C + 'ir_expression_operation.h', C + 'glsl/ir_expression_operation.py', 'enum')
    for n in ('nir_builder_opcodes_h', 'nir_opcodes_h'):
        yield cap(N + n[:-2] + '.h', N + n + '.py')
    for n in ('nir_constant_expressions', ):
        yield cap(N + n + '.c', N + n + '.py')
    yield cap(N + 'nir_opcodes.c', N + 'nir_opcodes_c.py')
    yield run([N + 'nir_opt_algebraic.c'], N + 'nir_opt_algebraic.py', '--out', g / N / 'nir_opt_algebraic.c')
    yield run([N + 'nir_intrinsics.h'], N + 'nir_intrinsics_h.py', '--out', g / N / 'nir_intrinsics.h')
    yield run([N + 'nir_intrinsics_indices.h'], N + 'nir_intrinsics_indices_h.py', '--out', g / N / 'nir_intrinsics_indices.h')
    yield run([N + 'nir_intrinsics.c'], N + 'nir_intrinsics_c.py', '--out', g / N / 'nir_intrinsics.c')
    P = 'compiler/spirv/'
    gr = s / P / 'spirv.core.grammar.json'
    yield run([P + 'vtn_gather_types.c'], P + 'vtn_gather_types_c.py', gr, g / P / 'vtn_gather_types.c')
    yield run([P + 'spirv_info.h', P + 'spirv_info.c'], P + 'spirv_info_gen.py', '--json', gr,
              '--out-h', g / P / 'spirv_info.h', '--out-c', g / P / 'spirv_info.c')
    yield run([P + 'vtn_generator_ids.h'], P + 'vtn_generator_ids_h.py', s / P / 'spir-v.xml', g / P / 'vtn_generator_ids.h')
    for v, x in (('21', 'vc4_packet.xml'), ('42', 'v3d_packet.xml'), ('71', 'v3d_packet.xml')):
        yield cap(B + f'cle/v3d_packet_v{v}_pack.h', B + 'cle/gen_pack_header.py', s / B / 'cle' / x, v)
    yield cap(B + 'cle/v3d_xml.h', U + 'gen_zipped_xml_file.py', s / B / 'cle/vc4_packet.xml', s / B / 'cle/v3d_packet.xml')
    yield cap(B + 'compiler/v3d_nir_lower_algebraic.c', B + 'compiler/v3d_nir_lower_algebraic.py', '-p', s / N)
    X = ('--xml', XML)
    beta = ('--beta', 'false')

    def ch(d, name, script, *extra, outs='ch'):
        o, a = [], []
        for c in outs:
            o.append(f'{d}{name}.{c}')
            a += [f'--out-{c}', g / o[-1]]
        return run(o, V + 'util/' + script, *X, *a, *beta, *extra)
    VU, VR = V + 'util/', V + 'runtime/'
    yield ch(VU, 'vk_dispatch_table', 'vk_dispatch_table_gen.py')
    yield run([VU + 'vk_extensions.c', VU + 'vk_extensions.h'], VU + 'vk_extensions_gen.py', *X,
              '--out-c', g / VU / 'vk_extensions.c', '--out-h', g / VU / 'vk_extensions.h')
    yield run([VU + 'vk_enum_to_str.c', VU + 'vk_enum_to_str.h', VU + 'vk_enum_defines.h'], VU + 'gen_enum_to_str.py', *X,
              '--out-c', g / VU / 'vk_enum_to_str.c', '--out-h', g / VU / 'vk_enum_to_str.h',
              '--out-d', g / VU / 'vk_enum_defines.h', *beta)
    yield run([VU + 'vk_struct_type_cast.h'], VU + 'vk_struct_type_cast_gen.py', *X, '--out', g / VU / 'vk_struct_type_cast.h', *beta)
    ep = 'vk_entrypoints_gen.py'
    yield ch(VR, 'vk_common_entrypoints', ep, '--proto', '--weak', '--prefix', 'vk_common')
    yield ch(VR, 'vk_cmd_enqueue_entrypoints', ep, '--proto', '--weak', '--prefix', 'vk_cmd_enqueue',
             '--prefix', 'vk_cmd_enqueue_unless_primary')
    yield ch(V + 'wsi/', 'wsi_common_entrypoints', ep, '--proto', '--weak', '--prefix', 'wsi')
    yield ch(B + 'vulkan/', 'v3dv_entrypoints', ep, '--proto', '--weak', '--prefix', 'v3dv',
             '--device-prefix', 'ver42', '--device-prefix', 'ver71')
    for n in ('vk_cmd_queue', 'vk_dispatch_trampolines', 'vk_physical_device_features', 'vk_physical_device_properties'):
        yield ch(VR, n, n + '_gen.py')
    for n in ('vk_physical_device_spirv_caps', 'vk_synchronization_helpers'):
        yield ch(VR, n, n + '_gen.py', outs='c')
    yield run([VR + 'vk_format_info.c', VR + 'vk_format_info.h'], VR + 'vk_format_info_gen.py', *X,
              '--out-c', g / VR / 'vk_format_info.c', '--out-h', g / VR / 'vk_format_info.h')
    D = B + 'vulkan/'
    yield run([D + 'v3dv_drirc.c', D + 'v3dv_drirc.h'], D + 'v3dv_drirc_gen.py', '--import-path', s / 'util',
              '--drirc-src', g / D / 'v3dv_drirc.c', '--drirc-hdr', g / D / 'v3dv_drirc.h',
              '--validate', s / D / '00-v3dv-defaults.conf')
    yield run([D + 'v3dv_tracepoints.h', D + 'v3dv_tracepoints_perfetto.h', D + 'v3dv_tracepoints.c'], D + 'v3dv_tracepoints.py',
              '--import-path', s / 'util/perf', '--utrace-hdr', g / D / 'v3dv_tracepoints.h',
              '--perfetto-hdr', g / D / 'v3dv_tracepoints_perfetto.h', '--utrace-src', g / D / 'v3dv_tracepoints.c')


def gen_one(step):
    script, args, outs, capture = step
    outs = [GEN / o for o in outs]
    if all(o.exists() for o in outs):
        return None
    for o in outs:
        o.parent.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ, PYTHONIOENCODING='utf-8', PYTHONUTF8='1')
    # The embeddable Python ignores the script directory, so add it explicitly.
    p = S / script
    boot = (f"import sys,runpy; sys.path.insert(0,{str(p.parent)!r}); "
            f"sys.argv={[str(p)] + [str(a) for a in args]!r}; runpy.run_path({str(p)!r}, run_name='__main__')")
    r = subprocess.run([sys.executable, '-c', boot], capture_output=True, env=env)
    if r.returncode:
        for o in outs:
            o.unlink(missing_ok=True)
        return f'{script}: {r.stderr.decode(errors="replace")[-1500:]}'
    if capture:
        outs[0].write_bytes(r.stdout.replace(b'\r\n', b'\n'))
    return None


# ---- sources --------------------------------------------------------------
UTIL = '''anon_file bitscan blob cnd_monotonic compress thread_sched crc32 dag disk_cache disk_cache_os double
fast_idiv_by_const float8 fossilize_db futex half_float hash_table helpers u_idalloc log lut memstream mesa-blake3
os_time os_file os_file_notify os_memory_fd os_misc os_socket pb_slab perf/u_trace u_process rwlock ralloc rand_xor
range_minimum_query rb_tree register_allocate rgtc set simple_mtx slab softfloat sparse_array string_buffer strndup
strtod u_atomic u_call_once u_dl u_dynarray u_hash_table u_queue u_range_remap u_shader_variant_cache u_string
u_thread u_vector u_math u_mm u_debug u_debug_memory u_cpu_detect u_printf u_worklist vl_zscan_data vma
mesa_cache_db mesa_cache_db_multipart cache_ops_aarch64 u_sync_provider u_debug_stack u_debug_symbol
streaming-load-memcpy xmlconfig blake3/blake3 blake3/blake3_dispatch blake3/blake3_portable
format/u_format format/u_format_bptc format/u_format_etc format/u_format_fxt1 format/u_format_latc
format/u_format_other format/u_format_rgtc format/u_format_s3tc format/u_format_unpack_neon format/u_format_yuv
format/u_format_zs'''.split()
SPIRV = '''gl_spirv spirv_to_nir vtn_alu vtn_amd vtn_cfg vtn_cmat vtn_constants vtn_debug vtn_glsl450 vtn_opencl
vtn_structured_cfg vtn_subgroup vtn_variables'''.split()
RUNTIME = '''rmv/vk_rmv_common rmv/vk_rmv_exporter vk_blend vk_buffer vk_buffer_view vk_cmd_copy vk_cmd_enqueue
vk_command_buffer vk_command_pool vk_debug_report vk_debug_utils vk_deferred_operation vk_descriptor_set_layout
vk_descriptors vk_descriptor_update_template vk_device vk_device_generated_commands vk_device_memory vk_fence
vk_framebuffer vk_frame_pacer vk_graphics_state vk_image vk_log vk_memory vk_meta_object_list vk_object
vk_physical_device vk_pipeline_layout vk_query_pool vk_queue vk_render_pass vk_sampler vk_semaphore
vk_standard_sample_locations vk_sync vk_sync_binary vk_sync_dummy vk_sync_timeline vk_synchronization vk_video
vk_ycbcr_conversion vk_drm_syncobj vk_meta vk_meta_blit_resolve vk_meta_clear vk_meta_copy_fill_update
vk_meta_draw_rects vk_nir vk_nir_convert_ycbcr vk_nir_lower_descriptor_heaps vk_pipeline vk_pipeline_cache vk_shader
vk_shader_module vk_texcompress_etc2 vk_instance'''.split()
V3D_COMMON = '''common/v3d_debug common/v3d_device_info common/v3d_submit_util common/v3d_tiling common/v3d_util
clif/clif_dump cle/v3d_decoder perfcntrs/v3d_perfcntrs qpu/qpu_disasm qpu/qpu_instr qpu/qpu_pack'''.split()
V3D_COMPILER = '''nir_to_vir vir vir_dump vir_live_variables vir_opt_alu vir_opt_constant_alu vir_opt_copy_propagate
vir_opt_dead_code vir_opt_redundant_flags vir_opt_redundant_setnnmode vir_opt_small_immediates vir_register_allocate
vir_to_qpu qpu_schedule qpu_validate v3d_tex v3d_nir_lower_blend v3d_nir_lower_io v3d_nir_lower_image_load_store
v3d_nir_lower_line_smooth v3d_nir_lower_load_store_bitsize v3d_nir_lower_logic_ops v3d_nir_lower_null_descriptors
v3d_nir_lower_scratch v3d_nir_lower_txf_ms v3d_nir_lower_load_output v3d_packing'''.split()
V3DV = '''bo cl cmd_buffer descriptor_set device event formats image meta_clear meta_copy pass pipeline pipeline_cache
query queue uniforms utrace wsi'''.split()
V3DVX = 'cmd_buffer descriptor_set device formats image meta_common pipeline'.split()
# Files that touch DRM descriptors get shim/apr_posix.h force-included.
POSIX = {'vk_drm_syncobj', 'v3dv_pipeline', 'v3dv_device', 'v3dv_queue', 'v3dv_bo', 'v3dv_query', 'v3dv_utrace', 'v3dv_wsi',
         'u_sync_provider'}
GNU = {'vir', 'v3dv_device'}      # asprintf


def sources():
    """Yields (path, extra flags, object suffix)."""
    def src(rel):
        o = OVL / rel
        return o if o.exists() else S / rel
    posix = ['-include', str(HERE / 'shim/apr_posix.h'), '-I', str(M / 'include/drm-uapi')]

    def item(rel, *extra, tag=''):
        stem = pathlib.Path(rel).stem
        return src(rel), list(extra) + (posix if stem in POSIX else []) + (['-D_GNU_SOURCE'] if stem in GNU else []), tag
    yield item('c11/impl/threads_win32.c')
    yield item('c11/impl/threads_win32_tls_callback.cpp')
    if (S / 'c11/impl/time.c').exists():
        yield item('c11/impl/time.c')
    for u in UTIL:
        if X64:
            if u == 'format/u_format_unpack_neon':
                continue
            u = u.replace('cache_ops_aarch64', 'cache_ops_x86')
        extra = ['-DWITH_XMLCONFIG=0', '-DSYSCONFDIR="."', '-DDATADIR="."'] if u == 'xmlconfig' else []
        yield item(f'util/{u}.c', *extra)
    for u in ('u_qsort', 'texcompress_astc_luts', 'texcompress_astc_luts_wrap', 'texcompress_astc'):
        yield item(f'util/{u}.cpp')
    for c in ('glsl_types', 'shader_enums'):
        yield item(f'compiler/{c}.c')
    for f in sorted((S / 'compiler/nir').glob('*.c')):
        if f.name not in ('nir_stub.c', 'nir_opt_algebraic_pattern_test.c'):
            yield item(f'compiler/nir/{f.name}')
    for f in SPIRV:
        yield item(f'compiler/spirv/{f}.c')
    for f in V3D_COMMON:
        yield item(f'broadcom/{f}.c')
    for f in V3D_COMPILER:
        yield item(f'broadcom/compiler/{f}.c')
    for v in ('42', '71'):
        d = f'-DV3D_VERSION={v}'
        yield item('broadcom/clif/v3dx_dump.c', d, tag=v)
        yield item('broadcom/perfcntrs/v3dx_counter.c', d, tag=v)
        for f in V3DVX:
            yield item(f'broadcom/vulkan/v3dvx_{f}.c', d, tag=v)
    for f in V3DV:
        yield item(f'broadcom/vulkan/v3dv_{f}.c')
    for f in ('vk_alloc', 'vk_format', 'vk_util'):
        yield item(f'vulkan/util/{f}.c')
    for f in RUNTIME:
        yield item(f'vulkan/runtime/{f}.c', *(['-DVK_LITE_RUNTIME_INSTANCE=0'] if f == 'vk_instance' else []))
    yield item('vulkan/wsi/wsi_common.c', '-UHAVE_LIBDRM')     # no dma-buf presentation on Windows
    if mesa_patches.WIN32_WSI:
        yield HERE / 'wsi_apr_win32.c', [], ''
    for f in sorted(GEN.rglob('*.c')):
        if f.parent != GEN / 'gl':      # OpenGL only, see gl/build_gl.py
            yield f, [], 'gen'
    yield HERE / 'apr_nir.c', [], ''
    yield HERE / 'apr_bc.c', posix + ['-I', str(OVL / 'broadcom/vulkan')], ''
    yield HERE / 'apr_ds.c', posix + ['-I', str(OVL / 'broadcom/vulkan')], ''
    for f in ('apr_winsys.c', 'apr_drm.c'):
        yield HERE / f, ['-Wall', '-Wextra', '-Werror', '-Wno-missing-field-initializers'], ''


def flags():
    inc = [HERE / 'shim', HERE]
    inc += [GEN / d for d in ('', 'util', 'util/format', 'compiler', 'compiler/nir', 'compiler/spirv', 'broadcom', 'broadcom/cle',
                              'broadcom/compiler', 'broadcom/vulkan', 'vulkan/util', 'vulkan/runtime', 'vulkan/wsi')]
    inc += [OVL, OVL / 'broadcom', OVL / 'broadcom/compiler', M / 'include', S]
    inc += [S / d for d in ('util', 'util/format', 'compiler', 'compiler/nir', 'compiler/spirv', 'broadcom', 'broadcom/cle',
                            'broadcom/compiler', 'gallium/include', 'gallium/auxiliary', 'vulkan/util', 'vulkan/runtime',
                            'vulkan/wsi')]
    defs = '''WIN32 _WIN32 _WINDOWS WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS _USE_MATH_DEFINES
      _WIN32_WINNT=0x0A00 WINVER=0x0A00 __STDC_CONSTANT_MACROS __STDC_FORMAT_MACROS __STDC_LIMIT_MACROS
      HAVE_WINDOWS_PLATFORM HAVE_LIBDRM BLAKE3_USE_NEON=0 MESA_DEBUG=0 USE_V3D_SIMULATOR=0 V3D_BUILD_NEON MESA_VK_LOG=0
      HAVE_STRUCT_TIMESPEC HAVE_TIMESPEC_GET HAVE_QSORT_S=1 USE_GCC_ATOMIC_BUILTINS XXH_FORCE_ALIGN_CHECK=0
      XXH_FORCE_MEMORY_ACCESS=0 HAVE___BUILTIN_BSWAP32 HAVE___BUILTIN_BSWAP64 HAVE___BUILTIN_CLZ HAVE___BUILTIN_CLZLL
      HAVE___BUILTIN_CTZ HAVE___BUILTIN_EXPECT HAVE___BUILTIN_FFS HAVE___BUILTIN_FFSLL HAVE___BUILTIN_POPCOUNT
      HAVE___BUILTIN_POPCOUNTLL HAVE___BUILTIN_UNREACHABLE HAVE___BUILTIN_TYPES_COMPATIBLE_P HAVE_FUNC_ATTRIBUTE_CONST
      HAVE_FUNC_ATTRIBUTE_FLATTEN HAVE_FUNC_ATTRIBUTE_MALLOC HAVE_FUNC_ATTRIBUTE_PURE HAVE_FUNC_ATTRIBUTE_UNUSED
      HAVE_FUNC_ATTRIBUTE_WARN_UNUSED_RESULT HAVE_FUNC_ATTRIBUTE_WEAK HAVE_FUNC_ATTRIBUTE_FORMAT HAVE_FUNC_ATTRIBUTE_PACKED
      HAVE_FUNC_ATTRIBUTE_RETURNS_NONNULL HAVE_FUNC_ATTRIBUTE_ALIAS HAVE_FUNC_ATTRIBUTE_NORETURN
      HAVE_FUNC_ATTRIBUTE_VISIBILITY'''.split()
    if X64:      # the portable BLAKE3 code is enough
        defs = [d for d in defs if d != 'V3D_BUILD_NEON'] + ['BLAKE3_NO_SSE2', 'BLAKE3_NO_SSE41', 'BLAKE3_NO_AVX2', 'BLAKE3_NO_AVX512']
    f = ['-target', TARGET, '-mcpu=x86_64_v2' if X64 else '-mcpu=cortex_a76', '-O2', '-g0', '-fno-sanitize=all', '-fno-strict-aliasing',
         '-ffunction-sections', '-fdata-sections', '-fno-math-errno', '-fno-trapping-math', '-w',
         '-Werror=implicit-function-declaration', '-Werror=int-conversion', '-Werror=incompatible-pointer-types',
         '-D__USE_MINGW_ANSI_STDIO=1', '-DPACKAGE_VERSION="26.3.2"', '-DPACKAGE_BUGREPORT="local APR build"']
    f += ['-D' + d for d in defs]
    if A.release:
        f.append('-DNDEBUG')
    # Asserts contain file names: keep the builder's folders out of the libraries.
    f += [f'-fmacro-prefix-map={r.as_posix()}={n}' for r, n in ((M, 'mesa'), (OUT, 'out'), (HERE, 'pi3d'))]
    for i in inc:
        f += ['-I', str(i)]
    return f


def obj_of(path, tag):
    for root, name in ((GEN, 'gen'), (OVL, 'mesa'), (S, 'mesa'), (HERE, 'apr')):
        try:
            rel = path.relative_to(root)
            break
        except ValueError:
            continue
    n = name + '_' + '_'.join(rel.parts).replace('.', '_')
    return OBJ / (n + (f'_{tag}' if tag and tag != 'gen' else '') + '.obj')


def stale(obj, key, path):
    dep, kf = obj.with_suffix('.d'), obj.with_suffix('.key')
    if not (obj.exists() and dep.exists() and kf.exists()) or kf.read_text() != key:
        return True
    t = obj.stat().st_mtime
    text = dep.read_text(errors='replace').replace('\\\n', ' ').replace('\\\r\n', ' ')
    if path.as_posix() not in text.replace('\\', '/'):      # the source moved into or out of the overlay
        return True
    deps = text.split(': ', 1)[1] if ': ' in text else ''
    for d in deps.replace('\\ ', '\0').split():
        d = d.replace('\0', ' ')
        try:
            if os.stat(d).st_mtime > t:
                return True
        except OSError:
            return True
    return False


def compile_one(job, base):
    path, extra, tag = job
    obj = obj_of(path, tag)
    std = ['c++', '-std=gnu++17', '-fno-exceptions', '-fno-rtti'] if path.suffix == '.cpp' else ['cc', '-std=gnu11']
    # The platform define only matters to Vulkan code; the rest need not be rebuilt for it.
    if mesa_patches.WIN32_WSI and ('vulkan' in str(path).replace('\\', '/').split('/src/')[-1] or path.parent in (HERE,)):
        extra = extra + ['-DVK_USE_PLATFORM_WIN32_KHR']
    cmd = [A.zig, std[0]] + base + std[1:] + extra
    key = hashlib.sha256('\0'.join(cmd).encode()).hexdigest()
    if not stale(obj, key, path):
        return obj, None
    rsp = obj.with_suffix('.rsp')
    rsp.write_text('\n'.join('"' + a.replace('\\', '/').replace('"', '\\"') + '"' for a in cmd[2:]), encoding='utf-8')
    r = subprocess.run([A.zig, std[0], '@' + str(rsp), '-MMD', '-MF', str(obj.with_suffix('.d')), '-c', path.as_posix(), '-o', str(obj)],
                       capture_output=True)
    if r.returncode:
        obj.unlink(missing_ok=True)
        return obj, f'{path}:\n' + r.stderr.decode(errors='replace')[:3000]
    obj.with_suffix('.key').write_text(key)
    return obj, None


def pool(fn, items, what):
    t, errors, results, done = time.time(), [], [], 0
    with cf.ThreadPoolExecutor(A.j) as ex:
        futs = [ex.submit(fn, i) for i in items]
        for f in cf.as_completed(futs):
            r = f.result()
            done += 1
            results.append(r)
            e = r[1] if isinstance(r, tuple) else r
            if e:
                errors.append(e)
                print(f'FAIL {e}\n', flush=True)
                if not A.k:
                    for x in futs:
                        x.cancel()
                    break
            if done % 50 == 0:
                print(f'  {what} {done}/{len(futs)}  {time.time() - t:.0f}s', flush=True)
    print(f'{what}: {done} done, {len(errors)} failed, {time.time() - t:.0f}s', flush=True)
    if errors:
        sys.exit(1)
    return results


def main():
    for d in (GEN, OBJ):
        d.mkdir(parents=True, exist_ok=True)
    write_if_changed(GEN / 'git_sha1.h', '#define MESA_GIT_SHA1 ""\n')
    mesa_patches.apply(S, OVL, write_if_changed)
    # Identifies this exact driver build, replaces the ELF build-id.
    h = hashlib.sha1((M / 'VERSION').read_bytes())
    for f in sorted([*HERE.glob('*.[ch]'), *HERE.glob('shim/**/*.h'), *HERE.glob('*.py')]):
        h.update(f.read_bytes())
    write_if_changed(GEN / 'apr_build_id.h', '#include <stdint.h>\nstatic const uint8_t apr_build_id[20] = {' +
                     ','.join(f'0x{b:02x}' for b in h.digest()) + '};\n')
    pool(gen_one, list(steps()), 'codegen')
    base = flags()
    jobs = [j for j in sources() if not A.only or A.only in str(j[0]).replace('\\', '/')]
    missing = [str(j[0]) for j in jobs if not j[0].exists()]
    if missing:
        sys.exit('missing sources:\n' + '\n'.join(missing))
    objs = [r[0] for r in pool(lambda j: compile_one(j, base), jobs, 'compile')]
    if A.only:
        return
    rsp = OBJ / 'link.rsp'
    rsp.write_text('\n'.join('"' + str(o).replace('\\', '/') + '"' for o in sorted(objs)), encoding='utf-8')
    dll = OUT / (DLL + '.dll')
    synch = OBJ / 'synch.lib'        # Zig ships no import library for WaitOnAddress
    subprocess.run([A.zig, 'dlltool', '-m', 'i386:x86-64' if X64 else 'arm64', '-d', str(HERE / 'synch.def'), '-l', str(synch)], check=True)
    r = subprocess.run([A.zig, 'c++', '-target', TARGET, '-O2', '-g0', '-shared', '-o', str(dll), '@' + str(rsp),
                        str(HERE / 'apr_v3dv.def'), '-Wl,--gc-sections', '-lgdi32', '-luser32', '-ldxgi', '-ldxguid', '-lws2_32',
                        '-lshell32', '-ladvapi32', '-lole32', str(synch)], capture_output=True)
    if r.returncode:
        err = r.stderr.decode(errors='replace')
        seen = list(dict.fromkeys(l for l in err.splitlines() if 'error' in l))
        sys.exit('LINK FAILED\n' + '\n'.join(seen[:80] or err.splitlines()[:80]))
    write_if_changed(OUT / (DLL + '_icd.json'), '{\n  "file_format_version": "1.0.1",\n  "ICD": {\n'
                     '    "library_path": ".\\\\' + DLL + '.dll",\n    "library_arch": "64",\n    "api_version": "1.3.0"\n  }\n}\n')
    print(f'OK {dll} {dll.stat().st_size} bytes')


if __name__ == '__main__':
    main()
