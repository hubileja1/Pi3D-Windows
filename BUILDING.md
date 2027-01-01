# Building

Everything is built on the Raspberry Pi 5 itself, without Visual Studio or the Windows driver kit. Nothing is installed or
registered by the build.

Make a work directory with this content:

| Path in the work directory | What |
|---|---|
| `zig-aarch64-windows-0.14.1\` | [Zig 0.14.1](https://ziglang.org/download/) for Windows ARM64, used as the C compiler |
| `mesa-port\src\mesa-26.3.2\` | `mesa-26.3.2.tar.xz` from [archive.mesa3d.org](https://archive.mesa3d.org/), unpacked and unmodified |
| `mesa-port\py\` | Python 3.13 for Windows ARM64 with `mako`, `markupsafe` and `pyyaml` |
| `mesa-port\flexbison\` | [winflexbison 2.5.25](https://github.com/lexxmark/winflexbison), only for OpenGL |
| `ref-rasputwin-0.4.5.0\` | RasPutWin source, only for the license files that go into the installer |

Then, with `$W` as the work directory and `$P` as this repository:

```powershell
$env:ZIG_GLOBAL_CACHE_DIR = "$W\zigcache"; $env:ZIG_LOCAL_CACHE_DIR = "$W\ziglocal"
$py = "$W\mesa-port\py\python.exe"; $mesa = "$W\mesa-port\src\mesa-26.3.2"; $zig = "$W\zig-aarch64-windows-0.14.1\zig.exe"

& $py "$P\build_v3dv.py" --mesa $mesa --zig $zig --out "$W\apr-build\mesa" -k -j 4                      # Vulkan, ARM64
& $py "$P\build_v3dv.py" --mesa $mesa --zig $zig --out "$W\apr-build\mesa-x64" --arch x64 -k -j 4       # Vulkan, x64
& $py "$P\gl\build_gl.py" --mesa $mesa --zig $zig --out "$W\apr-build\mesa" --flexbison "$W\mesa-port\flexbison" -k -j 4
& "$P\installer\build_setup.ps1" -Work $W
```

The first build takes several minutes per driver. Do not run two builds in the same `--out` directory at once.
`build_setup.ps1` takes RasPutWin's signed files from the driver store, so RasPutWin 0.4.5.0 must be installed.

## Trying a build without installing it

```powershell
& "$P\run_app.ps1" -Work $W -Program C:\path\to\program.exe
```

## Tests

```powershell
& "$P\build_tests.ps1" -Work $W
$M = "$W\apr-build\mesa\apr_v3dv_icd.json"
& "$W\apr-build\tests\hw_clear.exe"
& "$W\apr-build\tests\vk_features.exe" --apr-manifest $M
& "$W\apr-build\tests\vk_minecraft.exe" --apr-manifest $M
& "$W\apr-build\tests\triangle.exe" --apr-manifest $M       # in an empty directory
```

The tests draw on the GPU, read the result back and compare it with values computed on the CPU. They fail if Direct3D or a
software renderer is loaded in the process.

## Useful environment variables

| Variable | Effect |
|---|---|
| `APR_DEBUG=1` | Logs buffers, submitted jobs and images the driver refused |
| `APR_STATS=FILE` | Writes frame rate and GPU jobs per frame every 5 seconds |
| `APR_PROFILE=1` | With `APR_STATS`: GPU time per kind of job. Slows the program down |
| `APR_DRY_RUN=1` | Checks and logs jobs but sends nothing to the GPU |
