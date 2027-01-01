/* First real V3D 7.1 job from APR: the TLB clears a 64x64 tile and stores it to memory.
 *   hw_clear info    read-only ABI query, creates no GPU objects
 *   hw_clear alloc   memory, GPU VA and CPU mapping, no submission
 *   hw_clear         full test: 3 submissions with different colors
 * Control-list bytes follow CmdTestClOutomem in RasPutWin tools/windows/vc7_m2_test.c
 * (commit ee9a2955b7, BSD-2-Clause-Patent, Copyright (c) 2026 RasPutWin Project). */
#include "apr_winsys.h"
#include <stdio.h>
#include <string.h>

static int die(apr_device *d, const char *what, int rc)
{
    printf("FAIL %s rc=%d at %s NTSTATUS=%08lx\n", what, rc, d->where ? d->where : "-", (ULONG)d->status);
    return 1;
}

static uint32_t emit(uint8_t *dst, uint32_t n, const void *src, uint32_t len)
{
    memcpy(dst + n, src, len);
    return n + len;
}

static void build(uint8_t *cl, uint32_t cl_va, uint32_t rt, uint32_t qma, uint32_t color, vc7_cmd_packet *p)
{
    static const uint8_t bcl[13] = { 119,0, 120,(1<<4)|(1<<2),(3<<3)|3,0,0,63,0,63,0, 6, 4 };
    static const uint8_t ind_head[12] = { 125, 26, 56,2, 54,0,0,0,0, 21,0, 29 };
    static const uint8_t cfg_common[9] = { 121,0x00,64,0,64,0,0x40,0xB8,0x01 };
    static const uint8_t cfg_rt[5] = { 121,0x02,0x00,31<<2,8<<3 };
    static const uint8_t cfg_zs[9] = { 121,0x01,0x00, 0,0,0x80,0x3f, 0,0 };
    static const uint8_t init_super[11] = { 126,0x05, 122,0,0,1,1,1,0x10,0,0 };
    static const uint8_t dummy[20] = { 124,0,0,0, 26, 29,8,0,0,0,0,0,0,0,0,0,0,0, 25, 27 };
    static const uint8_t tail[4] = { 23,0,0, 13 };
    const uint32_t ind_va = cl_va + 0x800, ind_end = ind_va + 26, stride = 256u << 4;

    memset(cl, 0, 65536);           /* includes the 1024-byte CLE read-ahead tail */
    memcpy(cl, bcl, sizeof(bcl));

    uint8_t *ind = cl + 0x800;
    uint32_t n = emit(ind, 0, ind_head, sizeof(ind_head));
    const uint8_t store[8] = { 0x00,0xB0,0x05,(uint8_t)stride,(uint8_t)(stride>>8),(uint8_t)(stride>>16),0,0 };
    n = emit(ind, n, store, sizeof(store));
    n = emit(ind, n, &rt, 4);
    ind[n++] = 27; ind[n++] = 18;

    uint8_t *rcl = cl + 0x1000;
    n = emit(rcl, 0, cfg_common, sizeof(cfg_common));
    n = emit(rcl, n, cfg_rt, sizeof(cfg_rt));
    n = emit(rcl, n, &color, 4);
    n = emit(rcl, n, cfg_zs, sizeof(cfg_zs));
    n = emit(rcl, n, init_super, sizeof(init_super));
    n = emit(rcl, n, dummy, sizeof(dummy));
    n = emit(rcl, n, dummy, sizeof(dummy));
    rcl[n++] = 19;
    rcl[n++] = 123; n = emit(rcl, n, &qma, 4);
    rcl[n++] = 20;  n = emit(rcl, n, &ind_va, 4); n = emit(rcl, n, &ind_end, 4);
    n = emit(rcl, n, tail, sizeof(tail));

    memset(p, 0, sizeof(*p));
    p->opcode = VC7_CMD_CL_SUBMIT;
    p->flags = VC7_CMD_FLAG_DST_CACHED;
    p->size = sizeof(*p);
    p->cl.bcl_start = cl_va;
    p->cl.bcl_end = cl_va + sizeof(bcl);
    p->cl.rcl_start = cl_va + 0x1000;
    p->cl.rcl_end = cl_va + 0x1000 + n;
}

int main(int argc, char **argv)
{
    const char *mode = argc > 1 ? argv[1] : "clear";
    apr_device d;
    int rc = strcmp(mode, "info") ? apr_device_open(&d) : apr_adapter_open(&d);
    const vc7_adapter_info *i = &d.info;
    printf("vc7km abi=%u.%u build=%08x wddm=%u features=%08x nodes=%u core0=%08x,%08x,%08x hub1=%08x clk=%u va_limit=%llx\n",
           i->version, i->abi_minor, i->build, i->wddm_mode, i->features, i->nodes,
           i->core0_ident[0], i->core0_ident[1], i->core0_ident[2], i->hub_ident[1], i->v3d_clock_hz,
           (unsigned long long)i->user_va_limit);
    if (rc) return die(&d, "open", rc);
    if (!strcmp(mode, "info")) { apr_device_close(&d); puts("PASS info"); return 0; }

    enum { PX = 64 * 64, RT_BYTES = PX * 4 };
    apr_bo cl, qma, qts, rt;
    struct { apr_bo *bo; uint64_t size; uint32_t tier; } want[] = {
        { &cl, 65536, VC7_TIER_WRITE_COMBINED }, { &qma, 65536, VC7_TIER_WRITE_COMBINED },
        { &qts, 65536, VC7_TIER_WRITE_COMBINED }, { &rt, RT_BYTES * 2, VC7_TIER_CACHED_READBACK } };
    for (int k = 0; k < 4; k++) {
        if ((rc = apr_bo_create(&d, want[k].size, want[k].tier, want[k].bo)) || (rc = apr_bo_map(&d, want[k].bo)))
            return die(&d, "bo", rc);
        memset(want[k].bo->map, 0, want[k].size);
        printf("bo%d va=%08x size=%llu\n", k, want[k].bo->va, (unsigned long long)want[k].bo->size);
    }
    if (!strcmp(mode, "alloc")) goto done;

    static const uint32_t colors[3] = { 0xFF33AA55u, 0xFF0000FFu, 0x80C01020u };
    volatile uint32_t *px = rt.map;
    for (int pass = 0; pass < 3; pass++) {
        for (int k = 0; k < PX * 2; k++) px[k] = 0xDEADC0DEu;
        memset(qma.map, 0, 65536);
        memset(qts.map, 0, 65536);
        vc7_cmd_packet p;
        build(cl.map, cl.va, rt.va, qma.va, colors[pass], &p);
        p.cl.qma = qma.va; p.cl.qms = 32768; p.cl.qts = qts.va;
        p.cl.target = rt.va; p.cl.target_bytes = RT_BYTES;
        LARGE_INTEGER f, t0, t1;
        QueryPerformanceFrequency(&f);
        QueryPerformanceCounter(&t0);
        UINT64 fence;
        if ((rc = apr_submit(&d, &p, 1, &fence))) return die(&d, "submit", rc);
        if ((rc = apr_wait(&d, fence, 5000))) return die(&d, "wait", rc);
        QueryPerformanceCounter(&t1);
        unsigned bad = 0, spill = 0;
        for (int k = 0; k < PX; k++) bad += px[k] != colors[pass];
        for (int k = PX; k < PX * 2; k++) spill += px[k] != 0xDEADC0DEu;
        printf("pass %d color=%08x first=%08x mismatches=%u guard=%u time=%.1f us\n", pass, colors[pass], px[0],
               bad, spill, (double)(t1.QuadPart - t0.QuadPart) * 1e6 / (double)f.QuadPart);
        if (bad || spill) { puts("FAIL verification"); return 1; }
    }
done:
    for (int k = 0; k < 4; k++) apr_bo_destroy(&d, want[k].bo);
    apr_device_close(&d);
    printf("PASS %s\n", mode);
    return 0;
}
