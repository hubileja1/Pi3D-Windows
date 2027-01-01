# RasPutWin User-Mode Graphics Driver — Third-Party Open-Source Notices

The RasPutWin kernel-mode display miniport (`drivers/vc7km/`) is a strict clean-room
`BSD-2-Clause-Patent` implementation with zero third-party GPLv2 code.

The RasPutWin user-mode graphics libraries (`umd/vc7v3d/`, `umd/vc7umd11/`, `umd/vc7vk/`)
link against permissive open-source user-mode shader compiler components preserved below:

---

## 1. Mesa 3D (`NIR`, `SPIR-V -> NIR`, Broadcom `V3D 7.1` Compiler, QPU & XML Pack Headers)

- **Source:** https://archive.mesa3d.org/ (`mesa-26.3.2.tar.xz`)
- **Pinned SHA-256:** `A517285DF253E605B5F5CB3ED600C2B2D44540E32CE46AA118D244BEC89B103D`
- **License:** MIT / X11 (with bundled `src/util/blake3` under `CC0-1.0 OR Apache-2.0`)
- **Copyright:**
  - Copyright (C) 1999-2026 Mesa3D Authors
  - Copyright (C) 2014-2026 Broadcom Inc.
  - Copyright (C) 2014-2026 Intel Corporation
  - Copyright (C) 2018-2026 Igalia S.L.
  - Copyright (C) 2019-2020 Samuel Neves and Jack O'Connor (`BLAKE3`, `CC0-1.0 OR Apache-2.0`)

Permission is hereby granted, free of charge, to any person obtaining a copy of this software
and associated documentation files (the "Software"), to deal in the Software without
restriction, including without limitation the rights to use, copy, modify, merge, publish,
distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom
the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or
substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED,
INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR
PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE
FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR
OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
DEALINGS IN THE SOFTWARE.

---

## 2. `dxbc-spirv` (Direct3D 10/11 `DXBC -> SPIR-V` Compiler)

- **Source:** https://github.com/doitsujin/dxbc-spirv
- **Pinned Commit SHA:** `2ecf5bc90a18faf8ed54d2e54f5bb973fdfc445f`
- **License:** MIT
- **Copyright:** Copyright (c) 2024-2026 Philip Rebohle

Permission is hereby granted, free of charge, to any person obtaining a copy of this software
and associated documentation files (the "Software"), to deal in the Software without
restriction, including without limitation the rights to use, copy, modify, merge, publish,
distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom
the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or
substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED,
INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR
PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE
FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR
OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
DEALINGS IN THE SOFTWARE.

---

## 3. Khronos `SPIRV-Headers`

- **Source:** https://github.com/KhronosGroup/SPIRV-Headers (bundled submodule in `dxbc-spirv`)
- **Pinned Commit SHA:** `c8ad050fcb29e42a2f57d9f59e97488f465c436d`
- **License:** MIT
- **Copyright:** Copyright (c) 2014-2026 The Khronos Group Inc.

Permission is hereby granted, free of charge, to any person obtaining a copy of this software
and/or associated documentation files (the "Materials"), to deal in the Materials without
restriction, including without limitation the rights to use, copy, modify, merge, publish,
distribute, sublicense, and/or sell copies of the Materials, and to permit persons to whom
the Materials are furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or
substantial portions of the Materials.

THE MATERIALS ARE PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED,
INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR
PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE
FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR
OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE MATERIALS OR THE USE OR OTHER
DEALINGS IN THE MATERIALS.
