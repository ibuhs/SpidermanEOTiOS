# SpidermanEOTiOS

**Spider-Man: Edge of Time for Xbox 360, statically recompiled to native ARM64 for iOS with direct Metal rendering.**

ReXGlue translates the game's two programs. The app reads levels, films and sound from the player's own disc image. This repository contains the build scripts, host code and patches. Keep the image, generated sources, compiled app, signing material and shader recordings private.

## Contents

[Status](#status) · [How it works](#how-it-works) · [What you need](#what-you-need) · [Build](#build) · [Install and run](#install-and-run) · [Controls](#controls-hud-and-settings) · [Cheats](#cheats) · [Performance](#performance) · [Technical notes](#technical-notes) · [Repository layout](#repository-layout) · [License](#license)

## Status

| Area | Observed behavior |
| --- | --- |
| iPhone Duo | Two sessions of 2.5 and 3 minutes at the game's 30 FPS cap, without a crash. The app returned to 30 FPS after a second in the background |
| macOS | 73 of the game's 158 checkpoints, spread over the whole story, opened and played by script for about half a minute each. The renderer paused and resumed |
| Disc | The hashes of both programs verified |

The game is also in [Xenith](https://github.com/ibuhs/Xenith), one app for all of these ports.

### Known issues

- Bosses and other enemies outside the game's common enemy class are not affected by **One-hit kills**.
- No chapter has been played from start to end in testing.

## How it works

```mermaid
flowchart LR
  ISO[Disc image] --> V[Verify and stage]
  V --> X[default.xex, the engine]
  V --> G[gamelogic.dll, the game]
  X --> R[ReXGlue]
  G --> R
  R --> C[C++] --> A[ARM64 app]
  ISO --> A
  A --> M[XeniOS Metal renderer]
```

| Component | Role |
| --- | --- |
| CPU | ReXGlue 0.13.1 translates PowerPC functions ahead of time. The game's library becomes a library of its own in the app |
| GPU | The Metal driver translates Xbox 360 shaders and records pipelines |
| System | The patched runtime handles guest memory, files and input. RemoteIO plays sound on iOS |

## What you need

Use an Apple Silicon Mac with Xcode, the iPhoneOS SDK, CMake 3.25 or later, Ninja, Python 3, the ReXGlue 0.13.1 ARM64 SDK, MoltenVK and a Release Ninja build of XeniOS. The Metal driver requires iOS 26 or later. Use your own development signing identity and provisioning profile.

### Verified disc revision

| Title ID | Media ID | Version | Disc |
| --- | --- | --- | --- |
| 415608B2 | 13B1B679 | 0.0.0.2 | 1 of 1 |

[disc-manifest.json](disc-manifest.json) pins the executable hashes.

## Build

Run from the project root. Use a private working directory under `local/`.

### 1. Translate the game code

```sh
rexglue_sdk='/path/to/extracted/rexglue-sdk'
iso='/path/to/Spider-Man Edge of Time.iso'
python3 stage.py "$iso"
(cd local && "$rexglue_sdk/bin/rexglue" codegen spidermaneot_manifest.toml)
```

`stage.py` verifies the disc and extracts `default.xex`, the engine, and `data/gamelogic.dll`, the game itself. Codegen translates both.

### 2. Build the iOS runtime

The released ReXGlue 0.13.1 libraries target macOS, so the runtime is built from source with the [runtime patches](runtime-patches) applied. Set `moltenvk_ios` to the full path of `static/MoltenVK.xcframework/ios-arm64/libMoltenVK.a` in the MoltenVK package.

```sh
git clone --branch v0.13.1 --recurse-submodules \
  https://github.com/rexglue/rexglue-sdk.git local/rexglue-source
for patch in runtime-patches/*.patch; do
  git -C local/rexglue-source apply "$PWD/$patch" || exit 1
done
moltenvk_ios='/path/to/ios-arm64/libMoltenVK.a'
ios_sdk=$(xcrun --sdk iphoneos --show-sdk-path)
cmake -S local/rexglue-source -B local/rexglue-source/out/build/ios-arm64 -G Ninja \
  -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT=iphoneos \
  -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=18.0 \
  -DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY -DCMAKE_MACOSX_BUNDLE=OFF \
  -DCMAKE_BUILD_TYPE=Release -DREXGLUE_BUILD_TESTS=OFF -DREXGLUE_ENABLE_TRACY=OFF \
  -DIconv_IS_BUILT_IN=OFF -DIconv_LIBRARY="$ios_sdk/usr/lib/libiconv.tbd" \
  -DREXGLUE_IOS_MOLTENVK_LIBRARY="$moltenvk_ios"
cmake --build local/rexglue-source/out/build/ios-arm64 --parallel 8 --target \
  rexapp rexxam rexxbdm rexfilesystem rexapu rexhid rexui rexgpu-xenos-vulkan \
  rexapu-sdl3 rexhid-sdl3 rexui-sdl3
```

The app expects the finished `.dylib` files in `local/rexglue-source/out/ios-arm64`.

### 3. Build the Metal driver

Build XeniOS for iOS first. The driver applies the [renderer patches](metal-driver/patches) to local copies of the affected source files. When Xcode has replaced the SDK version the XeniOS build was configured with, the scripts use the installed SDK.

```sh
XENIOS_SOURCE='/path/to/XeniOS' \
XENIOS_BUILD='/path/to/XeniOS/ios-release-build' \
REXGLUE_SDK="$rexglue_sdk" \
  metal-driver/build-ios.sh
```

The result is `local/xenios-gpu/ios/librexgpu-xenos-metal.dylib`.

### 4. Build the app

```sh
cmake -S ios-app -B local/build-ios -G Ninja \
  -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT=iphoneos \
  -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=18.0 \
  -DCMAKE_BUILD_TYPE=Release -DREXGLUE_RECOMP_OPTIMIZATION=O1 \
  -DREXGLUE_SDK="$rexglue_sdk" -DREXGLUE_IOS_SOURCE="$PWD/local/rexglue-source" \
  -DSPIDERMANEOT_METAL_DRIVER="$PWD/local/xenios-gpu/ios/librexgpu-xenos-metal.dylib"
cmake --build local/build-ios --parallel 8
```

Place your own recorded `415608B2.xsh` and `415608B2.metal.xpso` in `local/shader-store/` before configuring to bundle them. Without recordings the app builds each pipeline on first use. See [Shader compilation](#shader-compilation).

### Windowed macOS build for testing

Build XeniOS for macOS with Ninja and LTO disabled. Set `XENIOS_SOURCE` and `XENIOS_BUILD` to the source and Mac build directories, respectively.

```sh
REXGLUE_SDK="$rexglue_sdk" sh metal-driver/build-mac.sh
cmake -S local -B local/build-mac -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_OSX_ARCHITECTURES=arm64 -DREXGLUE_RECOMP_OPTIMIZATION=O1 \
  -Drexglue_DIR="$rexglue_sdk/lib/cmake/rexglue"
cmake --build local/build-mac --parallel 8
cp local/xenios-gpu/librexgpu-xenos-metal.dylib local/build-mac/
local/build-mac/spidermaneot --app.root="$PWD/local/mac-run" --title.game_root="$iso" \
  --gpu.driver=metal --apu.mute=true --ui.fullscreen=false --hid.shared_pads=true --kernel.headless=true
```

`SPIDERMANEOT_INPUT=<file>` attaches a scripted gamepad that plays the commands written to that file ([input_script.cpp](mac-app/input_script.cpp)). The Mac build also accepts test commands there ([test_commands.cpp](mac-app/test_commands.cpp)).

## Install and run

Sign the libraries in `local/build-ios/spidermaneot.app/Frameworks` first. Embed a development profile for `org.spidermaneotrecomp.ios` and sign the app with matching entitlements. Install the signed app on the provisioned device. Use Finder file sharing to put the disc in the app's Documents folder as `Spider-Man Edge of Time.iso`.

## Controls, HUD and settings

**Touch controls.** The landscape overlay provides two analog sticks, a D-pad, ABXY, both bumpers and triggers, stick clicks, View and Menu. Tap **Layout** to drag individual controls, then **Done** to play. Positions are saved, and **Reset** restores the default layout. A connected controller hides the touch controls.

The overlay includes a movable control layout, Fit and Fill modes, frame rate, memory and thermal status.

In Settings, **Background shader compilation** takes effect after fully closing and reopening the game. It defaults to off. Turning it on can reduce pauses when new effects appear, but some draws still have to wait and effects can briefly look wrong. Both modes prebuild recorded pipelines at launch.

## Cheats

The **Cheats** button next to Settings opens a panel over the running game. Every switch is off when the game starts, and all of them work for both Spider-Men.

| Switch | Effect |
| --- | --- |
| Invincible | Hits take no health and no shield. What ends the player by the story's rules still does |
| Unlimited stamina | Special moves cost nothing |
| One-hit kills | Enemies that share the game's common enemy class, soldiers and robots among them, fall to one hit |

| Button | Effect |
| --- | --- |
| Full health and shield | Fills both |
| 10,000 or 100,000 Portal Energy | Buys combat abilities in the pause menu |
| 25 Golden Spiders | Buys health and stamina upgrades |
| Skip this part | Loads the next of the game's 158 checkpoints |

The gifts are saved at the next checkpoint. The buttons work in the story, not in menus or loading screens; the panel says when one was not possible. **Skip this part** needs five seconds of play since the last load.

## Performance

The game caps itself at 30 frames per second.

| iPhone Duo session | Windows of 300 frames | Mean | Lowest window | Longest frame |
| --- | --- | --- | --- | --- |
| First launch, 2.5 minutes, thermal level 0 | 11 | 29.9 FPS | 29.3 FPS | 169 ms |
| Second launch, 3 minutes, thermal level 0 | 18 | 29.8 FPS | 29.2 FPS | 199 ms |

Both include menus and loading. The GPU was up to 65% busy, and the app used at most 1,337 MB of memory. The first launch built 3,005 stored pipelines in 27.3 s, and the next one, with 3,073, took 394 ms. A later version with 7,428 pipelines built them in 44.1 s, thermal level 1.

On an Apple Silicon Mac the 73 checkpoints gave 204 windows with a mean of 29.5 FPS. The lowest was 24.6 FPS.

## Technical notes

The [manifest](spidermaneot_manifest.toml) names `setjmp` and `longjmp`, adds the game's library as a module and translates `vexptefp` exactly.

### Two programs, one frame

The engine is `default.xex`; the game is `data/gamelogic.dll`, translated into a library of its own. Its functions can only be hooked inside that library, in [gamelogic_fixes.cpp](game-fixes/gamelogic_fixes.cpp). Once a frame the library calls an engine function that the app has hooked, which runs the [cheats](cheats.cpp) on the game's own main thread and hands back the switches.

### The cheats

The game keeps one record for each of its two Spider-Men and a word that says which one is played, so every cheat asks for it. Damage to the player passes through `sub_88149928` (health) and `sub_881A8CF8` (the shield of the Spider-Man of 2099). A damage of -1 is the game's own way to end the player and is let through. Strikes on enemies pass through `sub_880F11B8`, where a strike by the player is made deadly. The gifts call the game's own functions for Portal Energy and Golden Spiders. Skipping uses the developers' table of start points at `0x883C1750`.

### Render targets nobody uses

Some cutscenes draw to more than a hundred differently shaped targets within seconds. The renderer kept each until the title ended, which took 2.5 GB more after the first fight. Two [renderer patches](metal-driver/patches) add `--free_unused_render_targets`, which deletes the ones not used for a while. It is off in the renderer by default and on in this app.

### Waiting for the GPU

The game's Direct3D library checks whether the GPU has caught up with `sub_82231CF0` and calls it again at once while the answer is "not yet". Its pauses translate to nothing, so a waiting thread would spin a whole core. The hook yields first and then sleeps between checks. It was in place before the first run, so there is no measurement without it.

### Saves

A hook holds `XContentCreate` until the save container is open. It is taken over from earlier ports.

### Shader compilation

The app merges bundled recordings into its cache and displays **Preparing shaders** while Metal builds stored pipelines. A previously unseen shader can pause the game on first use. On macOS the recording is under `~/Library/Caches/rexgpu-xenos-metal/shaders/shareable/`. Use [the merge tool](tools/merge_shader_store.py) with only this title's recordings. Keep the files private because they contain game code.

### Leaving the app

On iOS the app asks the Metal driver to finish its work and stop (`RexMetalSetPaused`) when it loses the foreground, and resumes it on return. On the Mac, pauses of 5, 0.2, 0.1 and 45 seconds each ended with the game going on.

### Runtime patches

| Patch | Purpose |
| --- | --- |
| [0001](runtime-patches/0001-darwin-vm-region.patch) | Memory region queries on Darwin |
| [0002](runtime-patches/0002-ios-runtime-build.patch) | Build the runtime libraries for iPhoneOS |
| [0003](runtime-patches/0003-ios-metal-presentation.patch) | Present through the UIKit window's Metal layer |
| [0004](runtime-patches/0004-ios-guest-memory.patch) | Guest memory backing on iOS |
| [0005](runtime-patches/0005-stream-large-disc-images.patch) | Read large disc images in chunks when a whole-file mapping fails |
| [0006](runtime-patches/0006-ios-gpu-timing.patch) | GPU timing for the HUD |
| [0007](runtime-patches/0007-sdl-display-pixel-density.patch) | Selectable output pixel density |
| [0008](runtime-patches/0008-integer-resolve-destinations.patch) | Correct integer-format render-target copies |
| [0009](runtime-patches/0009-readback-size-limit.patch) | `gpu.xenos.readback_resolve_max_kb` |
| [0010](runtime-patches/0010-idle-yield-sleep.patch) | Idle workers sleep instead of spinning |
| [0011](runtime-patches/0011-guest-memory-uploads-at-submission-start.patch) | `gpu.vulkan.upload_guest_memory_at_submission_start` |
| [0012](runtime-patches/0012-pause-gpu-while-inactive.patch) | Stop GPU work while the app is not active |
| [0013](runtime-patches/0013-resolve-to-texture.patch) | `gpu.xenos.resolve_to_texture` |
| [0014](runtime-patches/0014-no-placeholder-pipelines.patch) | No render-thread stalls for shader compilation |
| [0015](runtime-patches/0015-reset-gpu-ring-on-initialization.patch) | Reset both GPU ring positions when a ring is initialized again |
| [0016](runtime-patches/0016-memexport-readback-changed-words.patch) | Copy back only the words a shader export changed |
| [0017](runtime-patches/0017-stream-large-packages.patch) | Read large STFS packages in chunks when a whole-file mapping fails |

Patches 0008, 0009 and 0011–0016 apply to the Vulkan fallback. On Metal, the app calls `RexMetalSetPaused` when it loses foreground access.

## Repository layout

| Path | Contents |
| --- | --- |
| `ios-app/`, `ios-cpu/` | UIKit host, controls, cheats panel, audio and CPU build |
| [`cheats.cpp`](cheats.cpp), [`game_fixes.cpp`](game_fixes.cpp), `game-fixes/` | Cheats and hooks into the engine and the game's library |
| `mac-app/` | Windowed test host and scripted SDL gamepad |
| `metal-driver/` | Renderer adapter, patches and build scripts |
| `tools/`, `templates/` | Disc verification, shader merging and registration template |
| `local/` | Ignored private build files |

## License

The runtime patches and registration template retain the [ReXGlue license](third-party/ReXGlue-LICENSE). The driver headers mirror XeniOS and Xenia interfaces and retain their [license notice](third-party/XeniOS-LICENSE). The game and its assets belong to their respective owners.
