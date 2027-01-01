/* What vc7km keeps after a process ends, by way of ending. Compare kmd_map_check.ps1 before and after.
 *   leak_test clean|device|exit   free every buffer | only destroy the device | just exit
 * Each run maps 96 buffers of 4 MB, so about 96 page tables. SPDX-License-Identifier: MIT */
#include "../apr_winsys.h"
#include <stdio.h>
#include <string.h>
int main(int argc, char **argv)
{
    static apr_device d;
    static apr_bo bo[96];
    const char *how = argc > 1 ? argv[1] : "clean";
    if (apr_device_open(&d)) { printf("FAIL open %s\n", d.where); return 1; }
    for (int i = 0; i < 96; i++)
        if (apr_bo_create(&d, 4 << 20, VC7_TIER_WRITE_COMBINED, &bo[i])) { printf("FAIL alloc %d %s\n", i, d.where); return 1; }
    if (!strcmp(how, "clean")) for (int i = 0; i < 96; i++) apr_bo_destroy(&d, &bo[i]);
    if (strcmp(how, "exit")) apr_device_close(&d);
    return 0;
}
