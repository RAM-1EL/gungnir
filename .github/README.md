# Gungnir: Final Fantasy XIII on the Nintendo Switch 2

> **Download: [Gungnir zip, on the releases page](https://github.com/RAM-1EL/gungnir/releases)**
> (under Assets; the "Source code" archives have no NRO).
> **Do not use fnxf_xiii's own releases on a Switch 2**: they are the Switch 1 build. The fnxf_xiii links on this page
> are credits only.

Gungnir is a Switch 2 port of **[fnxf_xiii](https://github.com/recomp-nx/fnxf_xiii) by recomp-nx**, the static
recompilation of the Xbox 360 release of Final Fantasy XIII for the Switch, running under
[kaiHEN](https://github.com/ouncebrew/kaihen). All the work of the recompilation itself, the renderer, the settings
menu and the language packs is fnxf_xiii's; Gungnir adds the Switch 2 layer.

The name: Gungnir is Odin's spear, and Odin is Lightning's Eidolon.

The game's PowerPC code is translated to native ARM64 code ahead of time (ReXGlue); the graphics go through
drako3d, the Switch 2's deko3d, and the game's shaders are compiled on the console by uam2.

**No game file is included.** You need your own Final Fantasy XIII Xbox 360 discs.

> **Experimental software. Use it at your own risk.** Running homebrew on the Switch 2 through kaiHEN is
> unofficial and carries risks, up to bricking the console. This port writes only to the SD card
> (`sdmc:/switch/fnxf_xiii/`), never to the console's storage, and every build is checked for it (see
> [Safety](#safety)), but it comes with no warranty of any kind (see [LICENSE](../LICENSE)).

The code of this port is written with Claude (Anthropic's AI), under the direction of its author.

## Status

- Plays on the console with picture and sound (tested in short sessions at the start of the game; a full playthrough is not done yet).
- 60 fps at 720p in handheld mode (the game's 60 fps setting); 1080p runs at 45-50 fps in handheld mode, limited by
  the GPU.
- The first start compiles all the game's shaders (about 22,400) in about 8 minutes, once.

## You need

- A Switch 2 running kaiHEN and hbmenu.
- Your own Final Fantasy XIII Xbox 360 discs (Title ID `535107E4`, disc 1 with Media ID `602A3E5A`), their
  contents extracted (for example from your own disc images with an Xbox 360 ISO extractor).
- About 17 GB free on the SD card (the discs' contents take about 15 GB).

## Installing

1. Download `Gungnir-<version>.zip` from [this repository's releases](https://github.com/RAM-1EL/gungnir/releases)
   (not fnxf_xiii's: those are the Switch 1 build) and copy its `switch` folder to the root of the SD card.
2. Copy the contents of **your disc 1** to `sdmc:/switch/fnxf_xiii/assets/`, then the contents of discs 2 and 3,
   skipping every file that is already there under the same name.
3. Start the game from hbmenu.

The result:

```
sdmc:/switch/fnxf_xiii/
├── fnxf_xiii.nro
├── assets/            your discs: default.xex, nxeart, white_data/...
├── lang/              language packs (pl.zip)
└── shaders/           fnxf_xiii_uam_paths_release.txt, fnxf_xiii_variants_release.txt, pipeline_list_release.txt
```

The first start compiles the game's shaders behind a progress screen: **about 8 minutes**, only once. They are kept
in `shaders/`. If the compilation fails or seems stuck after an update, delete `sdmc:/switch/fnxf_xiii/shaders/` and
copy the three `.txt` files of the zip there again.

Saves go to `sdmc:/switch/fnxf_xiii/User/`.

## Settings

The boot menu opens by itself at the first start; after that, hold **A, L or R** while the game starts to open it
again. It sets the language, the frame interval (1 = 60 fps, 2 = 30 fps), the 3D resolution, anti-aliasing and the
upscaler, with separate pages for handheld and docked play and a shared page for anti-aliasing and the upscaler.

Recommended settings:

| Mode | Frame interval | Resolution | Upscaler |
| --- | --- | --- | --- |
| Handheld | 1 (60 fps) | 1280x720 | FSR 1 |
| Handheld, sharper | 1 | 1600x900 | FSR 1 (a little short of 60 fps in busy scenes) |
| Docked | | 1920x1080 | |

1920x1080 in handheld mode runs at 45-50 fps. Press **L3 + R3** in game to show a performance counter (frames per
second, average and longest frame).

## Known limits

- The first start compiles the game's shaders: about 8 minutes, once.
- Short hitches can happen in game when the game needs a shader variant it has not met before; it is compiled on the
  spot and kept for the next time.
- 1920x1080 in handheld mode runs at 45-50 fps: the GPU is the limit there.
- One crash in testing (after about 4 minutes of play) is still unexplained, and could not be reproduced since.
- A crash shows kaiHEN's generic error screen only: see [Reporting a bug](#reporting-a-bug).
- The game's other languages come from fnxf_xiii's language packs (`lang/`), as upstream.

## Reporting a bug

Open an issue and say what you were doing, where in the game, and in which mode (handheld or docked) with which
settings. **After a crash, do not start the game again before you have copied the logs**: a new start can replace
them. Take the SD card's `sdmc:/switch/fnxf_xiii/log` folder (with `rex_crash.log` in it, if there is
one), zip it and attach it to the issue.

No `fnxf_xiii.toml` comes with the release on purpose: the one used in development turns on performance
measurements (frame timing and a GPU profile written to the log every 10 seconds) that cost a little speed. Do not
add one unless you are asked to.

## Safety

Every build runs `switch2/check-elf.sh` before the NRO is written:

- `switch2/nand-guard.sh`: no linked function that writes to the console's NAND or system storage;
- no read of the `cntvct_el0` register (kaiHEN ends the process on it).

The port has no updater. It does not use the network, except a developer log over TCP that is off unless
`log_network` is set in its configuration.

## Building

The NRO is built on Linux (or WSL) with devkitPro's devkitA64, ounce-devkit (libounce) and the drako3d / uam2 libraries
of ouncebrew, from your own `default.xex`: the translated game code is generated on your machine and never stored in
this repository (`app/generated/` is ignored).

1. Put `default.xex` from your disc 1 in `app/assets/`.
2. Generate the code (the host tools must be built without the Switch flags):
   ```
   env -u CFLAGS -u CXXFLAGS -u LDFLAGS -u CPPFLAGS CC=clang-20 CXX=clang++-20 python3 build_switch.py --codegen-only --batched
   ```
3. Configure and build for the Switch 2:
   ```
   cmake -S app -B out/nx2 -G Ninja -DCMAKE_BUILD_TYPE=Release \
       -DCMAKE_TOOLCHAIN_FILE=$PWD/switch2/cmake/switch2-devkitA64.cmake -DREXSDK_DIR=$PWD/sdk \
       -DREX_OUTPUT_DIR=$PWD/out/nx2/sdk-lib
   env -u CFLAGS -u CXXFLAGS -u LDFLAGS -u CPPFLAGS DEVKITPRO=/opt/devkitpro ninja -C out/nx2
   ```
   `app/cmake/fnxf_xiii_renut_gpu.cmake` says where drako3d, uam2rt and the console glslang are expected
   (`FF13_DRAKO3D_ROOT`, `FF13_DRAKO_GLSLANG`). `switch2/drako/drako3d.h`, `drako3d.hpp` and `uam2rt.h`
   are links to the installed headers in `../drako-prefix` (next to this repository): adjust them to your prefix. uam2 needs [`switch2/drako/uam2-raw-handles.patch`](../switch2/drako/uam2-raw-handles.patch)
   (below).
4. `switch2/tools/make-release.sh` builds, checks and packs the release zip (`dist/Gungnir-<version>.zip`).

### The uam2 patch

fnxf_xiii's shaders use bindless textures (`GL_ARB_bindless_texture`), which glslang does not accept for the
Switch 2. `switch2/drako/vulkan_glsl.hpp` rewrites them as arrays of raw texture handles in descriptor set 7, and
[`switch2/drako/uam2-raw-handles.patch`](../switch2/drako/uam2-raw-handles.patch) teaches uam2 (ouncebrew) to compile
those arrays. Apply it to uam2's sources before building uam2rt.

### The drako3d patch

[`switch2/drako/drako3d-queue-memory.patch`](../switch2/drako/drako3d-queue-memory.patch) fixes a crash of drako3d 0.5.1
that closed the game after some loads and cutscenes: with its command memory nearly full and everything already sent to
the GPU, the queue got no new memory and aborted (`DkResult_OutOfMemory`). Apply it to drako3d's sources before
building and installing it.

## Credits

- [fnxf_xiii](https://github.com/recomp-nx/fnxf_xiii) by recomp-nx: the Switch port this one is built on, its
  settings menu, language packs and shader lists, and everyone it thanks: [reNut](https://github.com/masterspike52/reNut),
  [renut_nx_ultimate_base](https://github.com/ChanseyIsTheBest/renut_nx_ultimate_base), XenosRecomp, plume, uam and
  Mesa, AMD FidelityFX Super Resolution
- [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk), itself derived from [Xenia](https://github.com/xenia-project/xenia)
- [ouncebrew](https://github.com/ouncebrew): kaiHEN, libounce (ounce-devkit), drako3d and uam2
- [deko3d](https://github.com/devkitPro/deko3d) by fincs, and [devkitPro](https://github.com/devkitPro) for devkitA64
- The CosmoFF group for the Polish fan translation (in fnxf_xiii's `lang/pl.zip`, with their permission)
- Gungnir (the Switch 2 port): RAMIEL, written with Claude

Third-party code keeps its own licence in its folder; the full list is in [README.md](../README.md#third-party-code).

## License

GPL-3.0, as fnxf_xiii: see [LICENSE](../LICENSE).

Final Fantasy XIII is © SQUARE ENIX. This is a fan project, not affiliated with or endorsed by SQUARE ENIX,
Microsoft or Nintendo.
