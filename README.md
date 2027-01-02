# Pi3D

Experimental **Vulkan** and **OpenGL** drivers for the Raspberry Pi 5 GPU (VideoCore VII, V3D 7.1) on
**Windows 11 ARM64**. They are a port of Mesa's V3DV and V3D drivers. Everything is rendered by the GPU itself:
no Direct3D translation layer and no software renderer.

![Installer](images/installer.png)

> **Experimental.** These drivers have not passed the Vulkan or OpenGL conformance tests and say so in their
> version string. Expect bugs. Use them at your own risk.

## What you need

- Raspberry Pi 5
- Windows 11 ARM64, build 26100 or newer
- [RasPutWin](https://github.com/jay0lee/RasPutWin) firmware and display driver. Pi3D was made and tested with
  driver **0.4.5.0**. It talks to RasPutWin's kernel driver `vc7km.sys` and cannot work without it.

## Install

Run `Pi3DSetup.exe` from the Releases page, choose the parts, confirm the administrator prompt and restart Windows.

| Part | Selected | Notes |
|---|---|---|
| Vulkan | yes | For ARM64 programs and for x64 programs under emulation |
| OpenGL 3.3 | yes | For ARM64 programs. x64 programs keep the OpenGL that comes with Windows |
| Direct3D 11 (RasPutWin 0.4.5.0) | no | Only offered where RasPutWin's driver is missing. Original, unmodified RasPutWin files |

What the installer changes:

- It makes a code-signing certificate **on your computer**, trusts it (Trusted Root and Trusted Publishers) and deletes
  its private key right after signing. Windows accepts the driver packages because of it.
- It adds the packages to the Windows driver store. An installed RasPutWin driver is never modified.
- It turns on **Windows test mode** only if you select the Direct3D 11 part, test mode is off, and you agree in a separate
  question. In test mode Windows loads kernel drivers that Microsoft has not signed, which is weaker protection.

*Advanced → Show the plan* lists every step without changing anything. To remove Pi3D, use *Settings → Apps → Installed
apps*. RasPutWin and test mode stay, because Windows may not start without them on this hardware.

### Windows SmartScreen may block the installer

`Pi3DSetup.exe` is new and not signed by a publisher that Microsoft knows, so Windows may show
**"Windows protected your PC"** or your browser may hold the download back. That warning means "unknown program", not that a virus
was found.

1. Download the file only from this repository's **Releases** page.
2. Compare its checksum with the one in the release notes: `Get-FileHash .\Pi3DSetup.exe`
3. If they match and you trust this project, click **More info**, then **Run anyway**.

If the checksum differs, or your antivirus names a specific threat, do not run the file and please open an issue.
There is no need to turn SmartScreen or your antivirus off.

## What works

| Program | Result on a Raspberry Pi 5 |
|---|---|
| Minecraft Java 26.4.1 (Vulkan renderer) | About 15 to 22 fps in a 1920x1080 window with Sodium, low settings, render distance 3 |
| Minecraft Java 26.4.1 (OpenGL renderer) | About 17 fps, same picture |
| SuperTuxKart 1.5 (OpenGL 3.3, native ARM64) | Low settings: about 76 fps at 1280x720 and 48 fps at 1920x1080. Default settings with dynamic lights: 22 to 25 fps at 1280x720. Measured with 4 karts on one track |
| Blender 5.3, started with `--gpu-backend vulkan` | Solid view and EEVEE draw, but slowly: 5 to 6 full-window redraws per second. The first EEVEE start compiles shaders for one to two minutes. Shadows may be incomplete |

The driver reports Vulkan 1.3. OpenGL is 3.1, or 3.3 in a core profile. BC1 to BC7 textures work (BC4 to BC7 are decoded on
the CPU when they are uploaded).

![SuperTuxKart](images/supertuxkart.jpg)

*[SuperTuxKart](https://supertuxkart.net) 1.5 on a Raspberry Pi 5, 1920x1080, low settings*

![Blender](images/blender.png)

## Known limits

- No tessellation, so many large PC games and DXVK do not work. No OpenGL 4.x.
- Frames are shown through GDI, which costs a few milliseconds per frame. No HDR, no MAILBOX present mode.
- The part of a window that lies under the taskbar is redrawn only twice a second, because Windows redraws the translucent taskbar
  with every change below it. You can notice this when you record such a window.
- `vc7km.sys` 0.4.5.0 does not free all of its page-table memory when a program ends. After roughly 40 starts of a large game
  every new 3D program fails until Windows is restarted.
- Uninstalling has been checked only as a dry run, and installing RasPutWin's Direct3D 11 part or turning on test mode has not been
  tried on a real computer without them.
- Few programs have been tried. Long sessions and running out of GPU memory are untested.

## How it works

    program -> vulkan-1.dll  -> apr_v3dv.dll        (Mesa V3DV)     \
    program -> opengl32.dll  -> libgallium_wgl.dll  (Mesa V3D, WGL)  -> apr_drm.c -> D3DKMT -> vc7km.sys -> V3D 7.1

`apr_drm.c` implements the Linux DRM V3D calls that Mesa expects on top of Windows' D3DKMT functions and RasPutWin's published
command format. Mesa's sources are not in this repository; `mesa_patches.py` and `gl/gl_patches.py` hold every change.
See [BUILDING.md](BUILDING.md).

## Author and contact

Pi3D was made by **HubiL**. Questions, bug reports and ideas are welcome: please open an
[issue](../../issues). For a bug, add the program's name, what you saw, and the output of `.\Pi3DSetup.exe /state | Out-String` in PowerShell.

## Thanks

Many thanks to the creators of [RasPutWin](https://github.com/jay0lee/RasPutWin), jay0lee and contributors. They made Windows 11
usable on the Raspberry Pi 5, and their open kernel driver and documented command format are what Pi3D is built on. Please
report problems with Pi3D here, not to them. Thanks also to the [Mesa](https://mesa3d.org) developers, whose V3DV and V3D drivers do the
real graphics work.

## License

Pi3D's own files are under the [MIT license](LICENSE). For Mesa and RasPutWin see [THIRD_PARTY.md](THIRD_PARTY.md). Most of the code was written
with AI assistants and checked with tests on real hardware.

Pi3D is not affiliated with or endorsed by Raspberry Pi Ltd, Broadcom, the Khronos Group, Mojang, the Blender Foundation or the
RasPutWin project. It is also unrelated to [pi3d](https://github.com/tipam/pi3d), the Python 3D library. Vulkan, OpenGL and
Raspberry Pi are trademarks of their owners.
