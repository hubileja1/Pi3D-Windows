"""Changes APR makes to Mesa's OpenGL driver (src/gallium/drivers/v3d). Same rules as
mesa_patches.py: each old text occurs exactly once. SPDX-License-Identifier: MIT"""
import re

D = 'gallium/drivers/v3d/'
P = [
    # Same BCL entry header as in V3DV, see "CL entry header" in mesa_patches.py.
    (D + 'v3d_cl.c', '        space = align(space + unusable_size, devinfo->page_size);\n',
     '        const uint32_t header = cl == &cl->job->bcl ? V3D_CL_ENTRY_BYTES : 0;\n'
     '        space = align(space + unusable_size + header, devinfo->page_size);\n'),
    (D + 'v3d_cl.c', 'branch.address = cl_address(new_bo, 0);', 'branch.address = cl_address(new_bo, header);'),
    (D + 'v3d_cl.c', '        cl->size = cl->bo->size - unusable_size;\n        cl->next = cl->base;\n',
     '        cl->size = cl->bo->size - unusable_size;\n        memset(cl->base, 1 /* NOP */, header);\n        cl->next = cl->base + header;\n'),
    (D + 'v3d_cl.h', 'struct v3d_cl {\n', '#define V3D_CL_ENTRY_BYTES 5\n\nstruct v3d_cl {\n'),
    (D + 'v3d_job.c', '        job->submit.rcl_end = job->rcl.bo->offset + cl_offset(&job->rcl);\n',
     '''        job->submit.rcl_end = job->rcl.bo->offset + cl_offset(&job->rcl);
        if (job->bcl.bo->offset != job->submit.bcl_start) {
                const uint32_t target = job->submit.bcl_start + V3D_CL_ENTRY_BYTES;
                const uint8_t entry[V3D_CL_ENTRY_BYTES] = {
                        16 /* BRANCH */, target, target >> 8, target >> 16, target >> 24
                };
                memcpy(job->bcl.base, entry, sizeof(entry));
                job->submit.bcl_start = job->bcl.bo->offset;
        }
'''),
    # The kernel driver's TFU packet cannot describe a UIF source.
    (D + 'v3dx_tfu.c', '        struct v3d_context *v3d = v3d_context(pctx);\n        struct v3d_screen *screen = v3d->screen;\n',
     '        struct v3d_context *v3d = v3d_context(pctx);\n        struct v3d_screen *screen = v3d->screen;\n\n'
     '        if (screen)\n                return false;\n\n'),
    # Window buffers are CPU-cached; they must not enter the BO cache.
    (D + 'v3d_bufmgr.c', '        bo = v3d_bo_from_cache(screen, size, name);\n',
     '        const bool window = strcmp(name, "apr_wsi") == 0;\n        bo = window ? NULL : v3d_bo_from_cache(screen, size, name);\n'),
    (D + 'v3d_bufmgr.c', '        bo->private = true;\n', '        bo->private = !window;\n'),
    (D + 'v3d_bufmgr.c', '                .size = size\n        };\n', '                .size = size,\n                .flags = window,\n        };\n'),
    (D + 'v3d_resource.c', '''        bo = v3d_bo_alloc(v3d_screen(pscreen), rsc->size + V3D_TFU_READAHEAD_SIZE,
                          "resource");
''', '''        bo = v3d_bo_alloc(v3d_screen(pscreen), rsc->size + V3D_TFU_READAHEAD_SIZE,
                          prsc->flags & PIPE_RESOURCE_FLAG_DRV_PRIV ? "apr_wsi" : "resource");
'''),
    # Early depth test for shaders with discard, as in mesa_patches.py (V3D 7.1.10 record).
    (D + 'v3dx_draw.c', '                        shader.turn_off_early_z_test =\n                                v3d->prog.fs->prog_data.fs->disable_ez;\n',
     '                        shader.turn_off_early_z_test =\n                                v3d->prog.fs->prog_data.fs->disable_ez &&\n'
     '                                !v3d->prog.fs->prog_data.fs->apr_ez_discard;\n'),
    # apr_wgl.c waits for the GPU in its own thread, so the program need not.
    ('gallium/frontends/wgl/stw_st.c', 'if (flags & ST_FLUSH_END_OF_FRAME && !stwfb->fb->winsys_framebuffer && !stw_dev->zink)', 'if (0)'),
    # V3D always filters across cube map edges (`gl_test cube`). Programs can ask for it, but
    # cannot turn it off. It was all that kept the core profile at 3.1 instead of 3.3.
    (D + 'v3d_screen.c', '        caps->cube_map_array = true;\n', '        caps->cube_map_array = true;\n        caps->seamless_cube_map = true;\n'),
]


def apply(src, overlay, write):
    """The driver's directory is copied whole, its files include each other by name."""
    text = {}
    for f in (src / D).iterdir():
        if f.suffix in ('.c', '.h'):
            text[D + f.name] = f.read_text(encoding='utf-8')
    for path, old, new in P:
        if path not in text:
            text[path] = (src / path).read_text(encoding='utf-8')
        n = text[path].count(old)
        if n != 1:
            raise SystemExit(f'gl patch for {path} matches {n} times: {old[:80]!r}')
        text[path] = text[path].replace(old, new)
    for path, t in text.items():
        t = re.sub(r'\bfcntl\(([\w>-]+), F_DUPFD_CLOEXEC, 3\)', r'apr_dup(\1)', t)
        write(overlay / path, t.replace('#include <libsync.h>', '#include "util/libsync.h"'))      # the shim's
