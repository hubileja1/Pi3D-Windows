#!/usr/bin/env python3
"""Builds OpenGL for VideoCore VII: libgallium_wgl.dll (Mesa's v3d driver and WGL frontend over
the APR D3DKMT winsys) and opengl32.dll beside it. Put both next to a program to use them.

Usage: as build_v3dv.py, plus --flexbison DIR. Shares objects and generated files with it.
SPDX-License-Identifier: MIT
"""
import os, pathlib, re, subprocess, sys

HERE = pathlib.Path(__file__).resolve().parent
sys.path[:0] = [str(HERE), str(HERE.parent)]
i = sys.argv.index('--flexbison')
FB = pathlib.Path(sys.argv[i + 1]).resolve()
del sys.argv[i:i + 2]
import build_v3dv as B
import gl_patches

S, GEN, M = B.S, B.GEN, B.M
G = GEN / 'gl'
API = S / 'mesa/glapi/glapi/gen'
XML = API / 'gl_and_es_API.xml'
XXD = next(str(p.relative_to(S)).replace('\\', '/') for p in (S / 'util').glob('*xxd*.py'))


def steps():
    def out(name, script, *a, capture=True, more=()):
        return script, a, ['gl/' + name, *('gl/' + m for m in more)], capture
    gen = 'mesa/glapi/glapi/gen/'
    syms = S / 'glx/libgl-symbols.txt'
    yield out('glapi_mapi_tmp.h', 'mesa/glapi/mapi_abi.py', '--printer', 'glapi', '--gl_symbols', syms, XML)
    yield out('shared_glapi_mapi_tmp.h', 'mesa/glapi/mapi_abi.py', '--printer', 'shared-glapi', '--gl_symbols', syms, XML)
    for name, script in (('glapi_gentable.c', 'gl_gentable'), ('api_exec_init.c', 'api_exec_init'), ('api_exec_decl.h', 'api_exec_decl_h'),
                         ('api_save_init.h', 'api_save_init_h'), ('api_save.h', 'api_save_h'), ('api_beginend_init.h', 'api_beginend_init_h'),
                         ('api_trace.c', 'api_trace_c')):
        yield out(name, gen + script + '.py', '-f', XML)
    yield out('enums.c', gen + 'gl_enums.py', '-f', S / 'mesa/glapi/glapi/registry/gl.xml')
    yield out('api_hw_select_init.h', gen + 'api_hw_select_init_h.py', '-f', API / 'gl_API.xml')
    yield out('dispatch.h', gen + 'gl_table.py', '-f', XML, '-m', 'dispatch')
    yield out('marshal_generated.h', gen + 'marshal_generated_h.py', XML, 8)
    yield out('unmarshal_table.c', gen + 'unmarshal_table_c.py', XML, 8)
    for n in range(8):
        yield out(f'marshal_generated{n}.c', gen + 'marshal_generated_c.py', XML, n, 8, 8)
    yield out('format_fallback.c', 'mesa/main/format_fallback.py', S / 'mesa/main/formats.csv', G / 'format_fallback.c', capture=False)
    yield out('format_info.h', 'mesa/main/format_info.py', S / 'mesa/main/formats.csv')
    yield out('get_hash.h', 'mesa/main/get_hash_generator.py', '-f', XML)
    for k in ('constant', 'strings'):
        yield out(f'ir_expression_operation_{k}.h', 'compiler/glsl/ir_expression_operation.py', k)
    for h, f, n in (('float64_glsl.h', 'float64.glsl', 'float64_source'), ('bc1_glsl.h', 'bc1.glsl', 'bc1_source'),
                    ('cross_platform_settings_piece_all.h', 'CrossPlatformSettings_piece_all.glsl', 'cross_platform_settings_piece_all_header'),
                    ('bc4_glsl.h', 'bc4.glsl', 'bc4_source'), ('etc2_rgba_stitch_glsl.h', 'etc2_rgba_stitch.glsl', 'etc2_rgba_stitch_source'),
                    ('astc_glsl.h', 'astc_decoder.glsl', 'astc_source')):
        yield out(h, XXD, S / 'compiler/glsl' / f, G / h, '-n', n, capture=False)
    aux = 'gallium/auxiliary/'
    yield out('draw_nir_lower_opcodes.c', aux + 'draw/draw_nir_lower_opcodes.py', '-p', S / 'compiler/nir')
    yield out('tr_util.c', aux + 'driver_trace/enums2names.py', S / 'gallium/include/pipe/p_defines.h', S / 'gallium/include/pipe/p_video_enums.h',
              S / 'util/blend.h', '-C', G / 'tr_util.c', '-H', G / 'tr_util.h', capture=False, more=['tr_util.h'])
    yield out('u_tracepoints.c', aux + 'util/u_tracepoints.py', '-p', S / 'util/perf', '-C', G / 'u_tracepoints.c', capture=False)
    yield out('u_tracepoints.h', aux + 'util/u_tracepoints.py', '-p', S / 'util/perf', '-H', G / 'u_tracepoints.h', capture=False)
    for n in ('u_indices_gen', 'u_unfilled_gen'):
        yield out(n + '.c', aux + f'indices/{n}.py', G / (n + '.c'), capture=False)
    for n, t in (('gallium_wgl', 'wgl'), ('opengl32', 'libgl-gdi')):
        yield out(n + '.def', M / 'bin/gen_vs_module_defs.py', '--in_file', S / f'gallium/targets/{t}/{n}.def.in', '--out_file', G / (n + '.def'),
                  '--compiler_abi', 'gcc', '--compiler_id', 'clang', '--cpu_family', 'x86_64' if B.X64 else 'aarch64', capture=False)


def parsers():
    """Flex and bison output, kept with the other generated files."""
    g = S / 'compiler/glsl'
    jobs = [('win_bison', ['-o', G / 'glsl_parser.cpp', '-p', '_mesa_glsl_', f'--defines={G / "glsl_parser.h"}', g / 'glsl_parser.yy'], 'glsl_parser.cpp'),
            ('win_flex', ['-o', G / 'glsl_lexer.cpp', g / 'glsl_lexer.ll'], 'glsl_lexer.cpp'),
            ('win_bison', ['-o', G / 'glcpp-parse.c', '-p', 'glcpp_parser_', f'--defines={G / "glcpp-parse.h"}', g / 'glcpp/glcpp-parse.y'], 'glcpp-parse.c'),
            ('win_flex', ['-o', G / 'glcpp-lex.c', g / 'glcpp/glcpp-lex.l'], 'glcpp-lex.c'),
            ('win_flex', ['-o', G / 'lex.yy.c', S / 'mesa/program/program_lexer.l'], 'lex.yy.c'),
            ('win_bison', ['-o', G / 'program_parse.tab.c', f'--defines={G / "program_parse.tab.h"}', S / 'mesa/program/program_parse.y'], 'program_parse.tab.c')]
    for exe, args, out in jobs:
        if not (G / out).exists():
            r = subprocess.run([str(FB / (exe + '.exe')), *map(str, args)], capture_output=True)
            if r.returncode or not (G / out).exists():
                sys.exit(f'{exe} {out}: {r.stderr.decode(errors="replace")[-1500:]}')


def listed(meson, start=None, stop=None):
    """C and C++ files named in a part of a meson.build."""
    t = (S / meson).read_text(encoding='utf-8')
    t = t[t.index(start) if start else 0:]
    t = t[:t.index(stop, len(start or ''))] if stop else t
    d = (S / meson).parent
    return [d / f for f in dict.fromkeys(re.findall(r"'([\w/.-]+\.(?:c|cpp))'", t)) if (d / f).exists()]


def sources():
    gl = [HERE, G, B.OVL / 'gallium/drivers', B.OVL / 'gallium/drivers/v3d', M / 'include/drm-uapi', S / 'mesa', S / 'mesa/main', S / 'mesa/glapi',
          S / 'mesa/glapi/glapi', S / 'mesa/program', S / 'compiler/glsl', S / 'compiler/glsl/glcpp', S / 'gallium/auxiliary/util',
          S / 'gallium/drivers', S / 'gallium/winsys', S / 'gallium/frontends/wgl', S / 'loader']
    extra = [x for d in gl for x in ('-I', str(d))]
    extra += ['-D_GDI32_', '-DGALLIUM_V3D', '-DHAVE_OPENGL=1', '-DHAVE_OPENGL_ES_1=1', '-DHAVE_OPENGL_ES_2=1']
    # Window handles stand where Linux has descriptors, in import paths that are never used here.
    posix = ['-include', str(HERE.parent / 'shim/apr_posix.h'), '-Wno-int-conversion']
    roots = [r.as_posix() + '/' for r in (S, B.OVL, GEN)]
    for path, flags, tag in B.sources():        # everything below Vulkan is common
        p = path.as_posix()
        rel = next((p[len(r):] for r in roots if p.startswith(r)), '')
        if rel.startswith(('broadcom/vulkan/', 'vulkan/', 'gl/')) or path.name in ('wsi_apr_win32.c', 'apr_bc.c', 'apr_ds.c'):
            continue
        yield path, flags, tag
    core = listed('mesa/meson.build') + listed('compiler/glsl/meson.build', 'files_libglsl = files(', 'files_libglsl_standalone')
    core += listed('gallium/auxiliary/meson.build', None, 'if draw_with_llvm')
    core += listed('gallium/frontends/wgl/meson.build', 'files_libwgl = files(', 'if target_machine')
    core += [S / 'compiler/glsl/glcpp/pp.c', S / 'gallium/auxiliary/vl/vl_stubs.c']
    for p in core:
        o = B.OVL / p.relative_to(S)
        p = o if o.exists() else p
        if p.name != 'sse_minmax.c':
            yield p, extra + (posix if p.name == 'renderonly.c' else []), ''
    yield S / 'mesa/glapi/shared-glapi/core.c', extra + ['-DMAPI_MODE_SHARED_GLAPI'], ''
    for p in sorted([*G.glob('*.c'), *G.glob('*.cpp')]):
        if p.name != 'glapi_gentable.c':
            yield p, extra, 'gen'
    drv = B.OVL / 'gallium/drivers/v3d'
    for p in sorted(drv.glob('v3d_*.c')):
        yield p, extra + posix, ''
    for v in ('42', '71'):
        for p in sorted(drv.glob('v3dx_*.c')):
            yield p, extra + posix + [f'-DV3D_VERSION={v}'], v
    yield HERE / 'apr_wgl.c', extra + posix, ''


def front():
    """opengl32.dll: the WGL API and the GL entry points on top of libgallium_wgl.dll."""
    extra = ['-D_GDI32_'] + [x for d in (G, S / 'mesa', S / 'mesa/glapi', S / 'mesa/glapi/glapi', S / 'gallium/frontends/wgl') for x in ('-I', str(d))]
    yield S / 'gallium/targets/libgl-gdi/stw_wgl.c', extra, ''
    yield S / 'mesa/glapi/glapi/libgl_public.c', extra, ''


def link(name, objs, libs):
    rsp = B.OBJ / (name + '.rsp')
    rsp.write_text('\n'.join('"' + str(o).replace('\\', '/') + '"' for o in sorted(objs)), encoding='utf-8')
    dll = B.OUT / (name + '.dll')
    d = {'libgallium_wgl': 'gallium_wgl', 'opengl32': 'opengl32'}[name]
    r = subprocess.run([B.A.zig, 'c++', '-target', B.TARGET, '-O2', '-g0', '-shared', '-o', str(dll), '@' + str(rsp), str(G / (d + '.def')),
                        f'-Wl,--out-implib,{B.OBJ / (name + ".lib")}', '-Wl,--gc-sections', *libs], capture_output=True)
    if r.returncode:
        err = r.stderr.decode(errors='replace')
        seen = list(dict.fromkeys(l for l in err.splitlines() if 'error' in l))
        sys.exit(f'LINK {name} FAILED\n' + '\n'.join(seen[:80] or err.splitlines()[:80]))
    print(f'OK {dll} {dll.stat().st_size} bytes')


def main():
    for d in (GEN, B.OBJ, G):
        d.mkdir(parents=True, exist_ok=True)
    B.mesa_patches.apply(S, B.OVL, B.write_if_changed)
    gl_patches.apply(S, B.OVL, B.write_if_changed)
    B.pool(B.gen_one, [*B.steps(), *steps()], 'codegen')
    parsers()
    for h in [*G.glob('*_glsl.h'), G / 'cross_platform_settings_piece_all.h']:        # also included as compiler/glsl/...
        B.write_if_changed(GEN / 'compiler/glsl' / h.name, h.read_bytes())
    B.write_if_changed(GEN / 'program/program_parse.tab.h', (G / 'program_parse.tab.h').read_bytes())
    base = B.flags()
    jobs = [j for j in sources() if not B.A.only or B.A.only in j[0].as_posix()]
    objs = [r[0] for r in B.pool(lambda j: B.compile_one(j, base), jobs, 'compile')]
    if B.A.only:
        return
    synch = B.OBJ / 'synch.lib'
    subprocess.run([B.A.zig, 'dlltool', '-m', 'i386:x86-64' if B.X64 else 'arm64', '-d', str(HERE.parent / 'synch.def'), '-l', str(synch)], check=True)
    sysl = ['-lgdi32', '-luser32', '-ldxgi', '-ldxguid', '-lws2_32', '-lshell32', '-ladvapi32', '-lole32', str(synch)]
    fo = [r[0] for r in B.pool(lambda j: B.compile_one(j, base), list(front()), 'opengl32')]
    link('libgallium_wgl', objs + [o for o in fo if 'libgl_public' in o.name], sysl)        # the gl* entry points belong to both
    link('opengl32', fo, [str(B.OBJ / 'libgallium_wgl.lib'), '-lgdi32', '-luser32'])


main()
