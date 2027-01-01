# Third-party software

## In this repository

- `vc7_abi_min.h` is a subset of RasPutWin's `drivers/vc7km/vc7_abi.h`, and the control-list bytes in `hw_clear.c` follow
  RasPutWin's `tools/windows/vc7_m2_test.c`. Copyright (c) 2026, RasPutWin Project. BSD-2-Clause-Patent, see
  [licenses/RasPutWin-LICENSE.txt](licenses/RasPutWin-LICENSE.txt).
- `mesa_patches.py` and `gl/gl_patches.py` quote short pieces of Mesa 26.3.2 to say where a change goes. Mesa is mostly under
  the MIT license, see [licenses/Mesa-license.rst](licenses/Mesa-license.rst) and [licenses/Mesa-MIT.txt](licenses/Mesa-MIT.txt).

## In Pi3DSetup.exe

- The Vulkan and OpenGL libraries contain Mesa 26.3.2.
- The optional Direct3D 11 part contains unmodified files of RasPutWin 0.4.5.0: `vc7km.sys`, `vc7hevcmft.dll`, `vc7km.inf`
  and `vc7km.cat` (BSD-2-Clause-Patent) and `vc7umd11.dll` (MIT, with the notices in
  [licenses/RasPutWin-umd-THIRD_PARTY_NOTICES.md](licenses/RasPutWin-umd-THIRD_PARTY_NOTICES.md)).

The installer carries the same license files and puts them in `Program Files\Pi3D\licenses`.
