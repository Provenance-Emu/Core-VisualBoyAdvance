# Core-VisualBoyAdvance

Static [VisualBoyAdvance-M](https://github.com/visualboyadvance-m/visualboyadvance-m)
(VBA-M) engine for Apple platforms, built for
[Provenance](https://provenance-emu.com), the multi-system emulator for
iPhone, iPad and Apple TV
([App Store](https://apps.apple.com/us/app/provenance-app/id1596862805),
[source](https://github.com/Provenance-Emu/Provenance)). It plays Game Boy
Advance games.

Provenance's Swift and Objective-C++ wrappers live in the Provenance
repository. This repository builds only the emulator engine: the GBA half of
VBA-M 2.2.3's core (`src/core/gba`, `src/core/apu`, `src/core/base`), built as
upstream's desktop (non-libretro) core, so save states and battery saves are
files. The debugger, link cable, `fex` archive reader and Game Boy core are
left out, as in Provenance.

## Use

Add `https://github.com/Provenance-Emu/Core-VisualBoyAdvance.git` at an exact
version and depend on the `libvisualboyadvance` product. VBA-M is C++, so
include its headers from C++ or Objective-C++. They install under
`visualboyadvance/`, with the layout of the engine's `src/` directory:
`#include <visualboyadvance/core/gba/gba.h>`. Compile code that includes them
with `C_CORE`, `FINAL_VERSION`, `NO_LINK` and `TILED_RENDERING` defined, as the
engine was. The module (`libvisualboyadvance`) is C++ only, for Objective-C++
and Swift with C++ interoperability. Link `c++` and `z`; the module map does
this for you.

Exported headers:

- `visualboyadvance/core/base/`: `system.h`, `sound_driver.h`, `message.h`,
  `file_util.h`, `image_util.h`, `port.h`, `sizes.h`
- `visualboyadvance/core/gba/`: `gba.h`, `gbaGlobals.h`, `gbaCheats.h`,
  `gbaCheatSearch.h`, `gbaEeprom.h`, `gbaFlash.h`, `gbaRtc.h`, `gbaSound.h`,
  `gbaPrint.h`
- `visualboyadvance/provenance/legacy_state.h`: `pvvba::LoadState`, which also
  loads save states from the VBA-M 1.8 core Provenance shipped before.

| Platform | Minimum OS | Architectures |
| --- | --- | --- |
| iOS | 17 | arm64 device, arm64 and x86_64 simulator |
| tvOS | 17 | arm64 device, arm64 and x86_64 simulator |
| macOS | 14 | arm64 and x86_64 |
| Mac Catalyst | 17 | arm64 and x86_64 |
| visionOS | 1 | arm64 device and simulator |
| watchOS | 9 | arm64_32 device, arm64 and x86_64 simulator |

The host implements the embedder side of `core/base/system.h`:

- `struct CoreOptions coreOptions;`
- the functions `log`, `systemMessage`, `systemScreenMessage`,
  `systemDrawScreen`, `systemSendScreen`, `systemReadJoypads`,
  `systemReadJoypad`, `systemSoundInit` (returning a `SoundDriver`),
  `systemOnWriteDataToSoundBuffer`, `systemOnSoundShutdown`,
  `systemCanChangeSoundQuality`, `systemGetClock`, `systemFrame`,
  `system10Frames`, `systemShowSpeed`, `systemPauseOnFrame`,
  `systemScreenCapture`, `systemSetTitle`, `systemUpdateMotionSensor`,
  `systemGetSensorX`/`Y`/`Z`, `systemGetSensorDarkness`,
  `systemCartridgeRumble`, `systemPossibleCartridgeRumble`,
  `updateRumbleFrame`, `systemGbPrint` and `systemGbBorderOn`;
- the globals `systemColorMap8`, `systemColorMap16`, `systemColorMap32`,
  `systemColorDepth`, `systemRedShift`, `systemGreenShift`, `systemBlueShift`,
  `systemVerbose`, `systemFrameSkip`, `systemSaveUpdateCounter`, `systemSpeed`,
  `dbgOutput` and `dbgSignal`;
- `int emulating`, which no header declares (`gba.cpp` declares it `extern`).

The host fills `systemColorMap32` itself (2.x no longer does), as the
bridge and `smoke/main.cpp` do. `smoke/main.cpp` has the full list as inert
stubs.

## Layout

- `visualboyadvance-m/`: submodule, Provenance's fork of VBA-M
  ([visualboyadvance-m](https://github.com/Provenance-Emu/visualboyadvance-m),
  branch `Provenance-master`), pinned in `engine.json`.
- `provenance/`: Provenance's glue, compiled into the engine.
  `file_util_provenance.cpp` replaces upstream's `file_util_desktop.cpp` and
  reads plain ROM files instead of going through `fex`. `legacy_state.cpp`
  loads save states from the 1.8-era core. Diff the first against upstream's
  `src/core/base/file_util_desktop.cpp` when bumping the submodule.
- `engine.json`: source allowlist, compiler flags, exported headers.
- `smoke/main.cpp`: test program. It boots a generated GBA program, checks the
  picture and the sound rate, and checks that a state loaded through
  `pvvba::LoadState` replays the same frames.

## Build and release

The build and release tooling is shared by every `Core-*` repository and lives
in [Provenance-Emu/.github](https://github.com/Provenance-Emu/.github/tree/main/scripts/core),
at the commit pinned in `.github/workflows/package.yml`.

1. Update the submodule and `engine.json` together. Re-sync the source list
   with upstream's `src/core/CMakeLists.txt`, `src/core/base` and
   `src/core/apu`.
2. Merge to `master`. **Package XCFramework** builds every slice, links the
   test program for every architecture, runs it on macOS and again as a SwiftPM
   consumer, then releases that exact ZIP as the next patch version.

A merge that changes only CI, docs or `smoke/` releases nothing. For a minor or
major version, run **Package XCFramework** by hand on `master` with the tag
(`vMAJOR.MINOR.PATCH`); later merges count up from it. The first release,
v0.1.0, needs this once.

The release commit points `Package.swift` at the new archive and carries the
tag. It sits on no branch, so `Package.swift` on `master` keeps naming an older
release; depend on a version tag, not on the branch.

## License

VBA-M is distributed under the GNU GPL version 2 or later; see
`visualboyadvance-m/doc/License.txt` and `visualboyadvance-m/doc/gpl.txt`, which
also ship inside the XCFramework.
