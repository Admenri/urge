<img src="app/resources/urge_favicon_512.png" width="96" align="left" alt="URGE logo" />

# Universal Ruby Game Engine (URGE)

**A 2D / 3D hybrid game engine compatible with RGSS1 / RGSS2 / RGSS3**

[简体中文](README.md) | English

<br clear="left" />

---

## 1. Project Overview

**URGE (Universal Ruby Game Engine)** is an RGSS runtime built from scratch. It is compatible with RPG Maker XP (RGSS1), VX (RGSS2) and VX Ace (RGSS3). The engine implements the window, renderer, input, audio, font and filesystem layers in C++20, and exposes them to an embedded CRuby interpreter through automatically generated bindings. Existing projects for these three RPG Maker versions run without script changes in principle.

WebGPU is the single rendering backend. The 2D screen and 3D world share one device, one set of resources and one frame loop, and `World3D` can composite a 3D render into the 2D scene at a chosen Z order — so classic RGSS projects can add 3D scenes, models and skeletal animation directly.

### Highlights

| Area | Details |
| --- | --- |
| **RGSS compatibility** | RGSS1 / RGSS2 / RGSS3; the version is detected from the `RGSS` field in `Game.ini` or from the script archive extension (`.rxdata` / `.rvdata` / `.rvdata2`); `Window` / `Tilemap` map to the XP or VX implementation; the per-version `RPG` compatibility modules are built in; [Legacy Ruby behavior compatibility](bind/legacy-ruby-compat/README.md) |
| **Script runtime** | Embedded CRuby 4.0.0; executes Marshal + zlib script archives directly, with no external Ruby installation; provides `rgss_main` / `rgss_stop` / `RGSSError` / `RGSSReset` and the usual RGSS entry points |
| **Rendering** | WebGPU (Dawn on native platforms, the browser's WebGPU on the web); WGSL shaders and custom `Effect` passes; per-frame vertex batching and a uniform pool; logical resolution decoupled from physical pixels for high-DPI displays |
| **2D** | `Bitmap` (Blt, gradients, text, pixel access), `Sprite`, `Plane`, `Viewport`, `WindowXP` / `WindowVX`, `TilemapXP` / `TilemapVX`, `Geometry`, `Animation`, sprite batching, 2D cameras |
| **3D** | `Node3D` scene graph, perspective / orthographic cameras, `Light3D` with shadows, glTF model loading, skeletal skinning, animation stacks and state machines, PBR-style materials, `RenderGraph3D`, render targets and compute passes, `World3D` composited with 2D |
| **Direct GPU access** | The `GPU` module exposes WebGPU buffers, textures, samplers, shaders, bind groups, render / compute pipelines and command encoding directly to Ruby |
| **Audio** | BGM / BGS / ME / SE; WAV, Ogg Vorbis and Ogg Opus; MIDI with SoundFont; per-channel volume and output device selection; `AudioStream` for streaming playback and control; decoding and mixing run on a dedicated audio thread (single-threaded where threads are unavailable) |
| **Input** | Keyboard, mouse, gamepad (multiple devices, hot-plug, rumble, triggers / sticks) and multi-touch (up to 16 fingers); key bindings are stored in `Game.ini` |
| **Fonts** | Resolution order is `Fonts/` → system fonts → embedded font; file names and family names are supported, including CJK text; Windows defaults to Microsoft YaHei |
| **Assets** | PhysicsFS virtual filesystem; direct read-only `.rgssad` / `.rgss2a` / `.rgss3a` support; automatic RTP detection on Windows; optional `.acs` containers (requires `admenri/`) |
| **Video** | WebM / AV1 playback (desktop, can be disabled); `Graphics.play_movie` provides a movie event with seek controls |
| **Networking** | HTTP `Fetch` and `WebSocket` (desktop and web, can be disabled) |
| **Diagnostics** | F1 settings panel, F2 frame-rate panel; runtime log; Windows crash dumps and symbolicated reports |

### Platform Support

| Platform | Output | Graphics backend | Notes |
| --- | --- | --- | --- |
| Windows 10 1809+ (x64) | `Game.exe` | Dawn → D3D12 / D3D11 / Vulkan (automatic or selectable) | Full feature set; video and networking on by default |
| WebAssembly (WebGPU-capable browser) | `Game.html` + `Game.wasm` | Browser WebGPU | Video off by default; networking available |
| Android 9+ (API 28, arm64-v8a / x86_64) | APK | Vulkan 1.1 | Video and networking on by default; TLS via the vendored mbedTLS |
| MacOS >= 13.3 (Apple Silicon) | `Game` (Mach-O executable) / `URGE.app` (App package) | Dawn → Metal | Experimental |
| Linux (amd64, glibc 2.28+) | `Game` (ELF) / `urge-linux-amd64.tar.gz` | Dawn → Vulkan / OpenGL; X11 / Wayland | Video and networking on by default; |

### Ruby Script API

Bindings are generated from export markers in `core/**/*.h`. The generated API currently contains 84 classes and 9 modules.

| Category | Classes / modules |
| --- | --- |
| Runtime modules | `Graphics`, `Input`, `Mouse`, `Touch`, `Audio`, `Network`, `Config`, `URGE`, `GPU` |
| 2D | `Node`, `Sprite`, `Plane`, `Viewport`, `WindowXP`, `WindowVX`, `TilemapXP`, `TilemapVX`, `Geometry`, `Effect`, `Camera`, `OrthographicCamera`, `PerspectiveCamera` |
| 3D | `Node3D`, `Scene3D`, `World3D`, `Camera3D`, `Light3D`, `GLTFModel3D`, `Mesh3D`, `MeshRenderer3D`, `Skeleton3D`, `BoneMask3D`, `Animation3D`, `AnimationLayer3D`, `AnimationStack3D`, `AnimationStateMachine3D`, `Material3D`, `MaterialPass3D`, `RenderTarget3D`, `ComputePass3D`, `RenderQueue3D`, `RenderContext3D`, `RenderGraph3D`, `RenderGraphPass3D`, `ForwardPipeline3D` |
| GPU | `GPUObject`, `GPUBuffer`, `GPUTexture`, `GPUTextureView`, `GPUSampler`, `GPUShaderModule`, `GPUBindGroup`, `GPURenderPipeline`, `GPUComputePipeline`, `GPUCommandEncoder`, `GPURenderPassEncoder`, `GPUComputePassEncoder` and the matching `GPU*Descriptor` classes |
| Data and canvas | `Bitmap`, `Image`, `Font`, `Color`, `Rect`, `Tone`, `Table`, `Vector2` / `Vector3` / `Vector4`, `Animation` |
| Other | `Disposable`, `Gamepad`, `AudioStream`, `Video`, `WebSocket`, `Fetch`, `NetworkEvent` |

### Repository Layout

```
urge/
├── app/              Host program (Windows / Web / Android) and entry point
├── core/             Engine core: 2D, 3D, rendering, audio, input, fonts, network, video
├── bind/             CRuby bindings, generators and the Win32API bridge
├── android/          Android Gradle project
├── third_party/      Third-party dependencies (Git submodules and vendored sources)
└── CMakeLists.txt
```

---

## 2. Building

### 2.1 Requirements

Tools needed on every platform:

| Tool | Requirement |
| --- | --- |
| CMake | ≥ 3.30; the Windows preset uses the `Visual Studio 18 2026` generator, so it needs a CMake release that supports it (a recent 4.x) |
| Python | 3.x, with `python` / `python3` / `py` on `PATH` (generates Ruby bindings, builds Dawn’s SPIR-V tools, and indexes web assets) |
| Git | Needed to fetch the submodules |
| C++ compiler | C++20 support |

Platform-specific requirements:

| Platform | Install |
| --- | --- |
| **Windows** | Visual Studio 2026 (generator `Visual Studio 18 2026`) with the "Desktop development with C++" workload (MSVC x64 + Windows SDK) |
| **Web** | Emscripten SDK (run `emsdk_env`, or set `EMSDK` / `EMSCRIPTEN`); Ninja |
| **Android** | Android SDK (Platform 37, Build-Tools 36.0.0) and NDK; JDK 17 or newer; Ninja |

> Android devices need Vulkan 1.1; the minimum Android version is 9 (API 28).

### 2.2 Get the Source

```bash
git clone --recursive https://github.com/Admenri/urge.git
cd urge
```

If the clone is missing submodules:

```bash
git submodule update --init --recursive
```

The repository ships `.github/workflows/build.yml`: pushes to `master` and manual runs build Windows x64, Linux amd64, macOS arm64, an Emscripten bundle (including `build_mapping.py`) and an Android arm64 APK, downloadable from the run's Artifacts. `v*` tags use `.github/workflows/release.yml` to call the same build workflow and attach the artifacts to GitHub Release. Linux builds run in a manylinux 2.28 container and preserve executable permissions. After the container exits, the same Ubuntu 24.04 runner extracts the archive and tests Vulkan, OpenGL and automatic backend selection with Xvfb and Mesa.

### 2.3 Windows (x64)

```bash
cmake --preset win64-vendored-ruby
cmake --build --preset win64-vendored-ruby
```

Output:

- Release: `build/win64-vendored-ruby/app/Release/Game.exe`
- Debug build: `cmake --build --preset win64-vendored-ruby-debug`, output in `build/win64-vendored-ruby/app/Debug/Game.exe`

Without the preset, you can supply your own generator:

```bash
cmake -S . -B build -G "Visual Studio 18 2026" -A x64
cmake --build build --config Release --target Game
```

With a different Visual Studio version, replace `-G` / `-A` with the generator that matches your environment.

The Windows `Game` target uses CMake's `WIN32_EXECUTABLE` property (GUI subsystem), so no console opens by default. This does not select a 32-bit architecture; these presets still build x64.

Set `Backend=opengl` in the `[GFX]` section of `Game.ini` to use desktop OpenGL through system WGL. It requires an OpenGL 4.4-capable graphics driver, but no EGL or ANGLE installation. If an existing build directory cached `DAWN_ENABLE_DESKTOP_GL=OFF`, reconfigure it with `-DDAWN_ENABLE_DESKTOP_GL=ON`. macOS continues to use Metal: Apple's native OpenGL tops out at 4.1, below Dawn's requirement.

### 2.4 Web (WebAssembly)

```bash
# Linux / macOS
source /path/to/emsdk/emsdk_env.sh
# Windows
# emsdk_env.bat

cmake --preset emscripten-wasm32 -DURGE_WEB_ASSETS="/path/to/game"
cmake --build --preset emscripten-wasm32
```

`URGE_WEB_ASSETS` points at the game directory (containing `Game.ini`, `Data/`, and so on). The build output lives in `build/emscripten-wasm32/app/`:

```
Game.html  Game.js  Game.wasm  async_mapping.js  urge-helper.js  assets/
```

The game is published beside the module as `assets/`. Files matching `*.ini`, `*.acs`, `*.rgssad`, `*.rgss2a`, `*.rgss3a` and `Data/Scripts.*` are preloaded before the first frame (adjust with `URGE_WEB_PRELOAD`); everything else is fetched the first time it is requested. Pass `-DURGE_WEB_EMBED_ASSETS=ON` at configure time to pack the game into a single `Game.data` instead.

Serve the directory over HTTP (`localhost` or HTTPS; browsers generally expose WebGPU only in secure contexts):

```bash
python -m http.server 8000 -d build/emscripten-wasm32/app
```

Then open `http://localhost:8000/Game.html`.

### 2.5 Android (arm64-v8a / x86_64)

Build the native libraries (choose the ABIs you need):

```bash
cmake --preset android-arm64
cmake --build --preset android-arm64

# Emulators or x86_64 devices
cmake --preset android-x86_64
cmake --build --preset android-x86_64
```

The build copies `libmain.so` and `libSDL3.so` into `android/app/src/main/jniLibs/<abi>/`; Gradle only packages them.

Mount the game directory into the APK and build a debug package:

```bash
cd android
# Use gradlew.bat on Windows
./gradlew assembleDebug -P urgeGameDir="/path/to/game"
```

The APK is written to `android/app/build/outputs/apk/debug/app-debug.apk`. The game files are placed in the APK's `assets/` and unpacked into the app's private directory on first launch.

Release builds need signing parameters (`urgeStoreFile`, `urgeStorePassword`, `urgeKeyAlias`, `urgeKeyPassword`, supplied through `local.properties`, `-P` or the environment); without them the APK is left unsigned.

### 2.6 Linux (amd64 / WSL2)

Install CMake ≥ 3.30, GCC ≥ 13 (with `std::format`), Ninja, NASM, and the SDL / OpenSSL development dependencies, then:

```sh
python3 -m venv build/linux-tools
. build/linux-tools/bin/activate
cmake --preset linux-amd64
cmake --build --preset linux-amd64 --parallel 4
```

The local output is `build/linux-amd64/app/Game`; CI packages the executable and
license notices as `urge-linux-amd64.tar.gz`.
Place `Game` beside the game's `Game.ini` and run it. Both X11 and Wayland are
supported; Dawn prefers a core adapter (typically Vulkan); `[GFX] Backend=opengl` selects compatibility mode. Windows
users run these commands inside WSL2 and use WSLg for the display. Release
binaries use  AlmaLinux 8 (glibc 2.28); build locally on older distributions.

See the [Linux / WSL2 guide](app/platform/linux/README.md) for dependency packages,
runtime limitations and regression commands.

### macOS Native and Local Signing

Build with `./app/platform/macos/build-native.sh`, then open
`build/macos-native/URGE.app`. The native app uses the URGE icon and provides
**File → Open Game…** (⌘O) to select a folder containing `Game.ini`. The standalone
`Game` keeps its executable-directory layout and standard menu.

The build script ad-hoc signs the app. To sign a modified local copy manually:

```sh
codesign --force --sign - /path/to/game/Game
codesign --verify --strict --verbose=2 /path/to/game/Game
codesign --force --sign - build/macos-native/URGE.app
codesign --verify --deep --strict --verbose=2 build/macos-native/URGE.app
```

Ad-hoc signing (`--sign -`) needs no certificate but does not provide Developer
ID trust or notarization, and may not satisfy Gatekeeper for downloaded copies.
For your own trusted build, use the app-specific **Open Anyway** option under
**System Settings → Privacy & Security**, if offered after an attempted launch.
Do not disable Gatekeeper globally. Public distribution requires Developer ID
signing and notarization. See the [macOS signing guide](app/platform/macos/README.md#local-signing-and-gatekeeper)
and [Apple's instructions](https://support.apple.com/en-gb/102445).

### 2.6 Running a Game

**Windows**: put `Game.exe` in the game directory. The engine uses the executable's directory as the working directory and reads a configuration file with the same stem:

```
MyGame/
├── Game.exe
├── Game.ini
├── Game.acs          # optional: encrypted asset container, takes priority over loose files
├── Data/
│   └── Scripts.rvdata2
├── Graphics/
├── Audio/
└── Fonts/
```

- The configuration file is `<executable stem>.ini` (`Game.exe` → `Game.ini`).
- If `<executable stem>.acs` exists and the build includes `admenri/`, that container is mounted first.
- Original resource containers are discovered by executable stem, in `.rgss3a`, `.rgss2a`, `.rgssad` order; the first existing archive is selected. This is built in and does not require `admenri/`. Unparseable index structure causes a startup error. An incomplete resource payload does not prevent mounting; only opening that resource fails, with normal PhysicsFS fallback to other search paths.
- Resource priority is ACS (when enabled), then RGSS, then the ordinary game directory. RGSS resources are exposed only as read-only virtual streams. Saves and logs remain in the game directory; no assets are extracted and no extraction or decryption-export tool is provided.
- The runtime log is written to `<executable stem>.log`.

**Optional Windows console**: add the exact standalone command-line token `console` (for example, `Game console test` or `Game.exe console test`), or set `WinConsole=true` in the game INI's `[Platform]` section. Either dynamically allocates a console and routes C / Ruby / engine / SDL stdout and stderr to it. Existing `test` / `debug` / `btest` arguments still work, and log files such as `Game.log` are still written. The `console` switch applies only to that launch and is not saved to the INI; `WinConsole` defaults to `false`, and changes to this INI setting take effect on the next start.

Ruby exceptions retain script names, methods and line numbers in `Exception#backtrace`. Native stacks in release builds can show module names and offsets without separate debug symbols.

**Windows crash reports**: an unhandled native exception produces matching `.txt` and `.dmp` files in the game's `crash/` directory. If it is not writable, the engine tries `%LOCALAPPDATA%\URGE\crash`, then `%TEMP%\URGE-crash`. Set `URGE_CRASH_DIR` to try another directory first, `URGE_CRASH_DIALOG=0` to suppress the dialog, or `URGE_CRASH_DUMP=0` to disable capture.

Start with the exception code, faulting module and call stack in the `.txt`. Open the `.dmp` in WinDbg to inspect threads and registers. For source lines, build with `RelWithDebInfo` or `Debug` and keep the matching `Game.pdb`. An attached debugger or immediate termination by another process or the OS can bypass the in-process handler.

**MacOS**: put the executable file 'Game' into the game directory. Alternatively you can launch URGE.app select game.

**Web / Android**: the executable name is fixed to `Game`, so `Game.ini`, `Data/` and the rest live at the site root or under `assets/` in the APK.

Example `Game.ini`:

```ini
[Game]
RGSS = 3
Scripts = Data/Scripts.rvdata2
Title = My Game
; RTP / RTP1 / RTP2 / RTP3 are optional; Windows detects installed runtimes automatically

[Platform]
WinConsole = false

[Display]
Width = 544
Height = 416
Orientation = auto
VSync = true
Fullscreen = false
FrameSkip = false

[Window]
Resizable = none

[Audio]
MIDISoundFont =
MasterVolume = 100

[GFX]
Backend =
SpriteBatch = true

[Input]
PadBindings = true

[KeyBinding]
C = Space,Return,pad:a
```

Configuration reference:

| Section | Key | Default | Notes |
| --- | --- | --- | --- |
| `Game` | `RGSS` | `0` (auto) | `1` = XP, `2` = VX, `3` = VX Ace; `0` infers it from the `Scripts` extension |
| `Game` | `Scripts` | `Data/Scripts.rxdata` | Script archive path |
| `Game` | `IniEncoding` | auto | Source encoding for BOM-less INIs, e.g. `GB18030` / `CP932` / `BIG5`; read only at startup |
| `Game` | `Title` | `(*^▽^*)` | Window title |
| `Game` | `RTP` / `RTP1`–`RTP3` | empty | RPG Maker runtime names; detected automatically on Windows |
| `Platform` | `WinConsole` | `false` | Windows only: dynamically allocate a console at startup and redirect stdout / stderr; changes take effect on the next start |
| `Display` | `Width` / `Height` | XP: `640×480`; others: `544×416` | Logical resolution |
| `Display` | `Orientation` | `auto` | Android startup orientation: `landscape` or `portrait`; `auto` preserves SDL's default behavior |
| `Display` | `VSync` / `Fullscreen` / `FrameSkip` | `false` | Vertical sync, fullscreen and frame skipping |
| `Display` | `BackgroundRunning` | `false` | Keep running while the window is unfocused; when off, the picture, logic and audio pause |
| `Window` | `Resizable` | `none` | `none` / `free` / `ratio` |
| `Audio` | `MIDISoundFont` | Auto | Optional DLS/SF2 path; MIDI is disabled without a usable soundfont |
| `Audio` | `MasterVolume` / `BGMVolume` / `BGSVolume` / `MEVolume` / `SEVolume` | `100` | Volumes |
| `Audio` | `OutputDevice` | empty (system default) | Audio output device |
| `GFX` | `Backend` | empty (auto) | `d3d11` / `d3d12` / `vulkan` / `opengl` / `opengles` / `metal` |
| `GFX` | `SpriteBatch` | `true` | Sprite batching |
| `GFX` | `PresentSampler` | `nearest` | Final present sampling: `nearest` / `linear` |
| `GFX` | `Upscaler` | `off` | Upscaler: `off` / `nearest` / `linear` / `bicubic` / `lanczos` / `fsr1` (only when the window is larger than the logical resolution) |
| `Input` | `PadBindings` | `false` | Whether the default gamepad bindings have been written |
| `Input` | `DisableF1` | `false` | Set to `true` to stop F1 from opening the engine settings panel |
| `Input` | `DisableF2` | `false` | Set to `true` to stop F2 from toggling the frame-rate panel |
| `KeyBinding` | — | — | One line per slot; gamepad entries use `pad:<token>` |

Additional notes:

- **Android screen orientation**: set `Orientation = landscape` or `Orientation = portrait` under `[Display]` in `Game.ini` to pick the startup orientation. During play, call `URGE.set_screen_orientation("landscape")` or `URGE.set_screen_orientation("portrait")`. A return of `true` means the request was submitted; Android applies it asynchronously and may ignore it in multi-window mode or on some large screens. The INI setting controls the game window, not the Android launch splash screen. Values are case-insensitive. Invalid arguments or unsupported platforms return `false`. Switching neither writes back to the INI nor changes the logical resolution. Use `Graphics.resize_screen` separately if your game layout needs a different resolution.
- **F1 / F2**: F1 opens the settings panel (key bindings, graphics, audio and engine information; new key bindings can be added there); F2 toggles the frame-rate display. Disable these engine shortcuts independently in `[Input]` without affecting the game's own key bindings.
- **Fonts**: resolved as `Fonts/` → system fonts → embedded font; both file names (extension optional) and family names work. See [platform discovery and glyph fallback (Chinese)](core/font/README.md) for platform coverage and limits.
- **Gamepads**: keyboard and gamepad map to the same set of slots; gamepads are hot-pluggable, with support for multiple devices, rumble, sticks and triggers.
- **Script encodings**: bundled Ruby statically provides RGSS3's `single_byte`, `utf_16_32`, and `japanese_sjis` modules on all platforms, including WASM. Shift_JIS, Windows-31J/CP932, UTF-16/32, and single-byte code pages support conversion in both directions without system iconv or Win32 conversion APIs. See [encoding module details](third_party/ruby/cmake/RGSS_ENCODINGS.md).
- **INI encoding**: UTF-8 (with or without a BOM) and BOM-marked UTF-16 / UTF-32 are supported. For BOM-less, non-UTF-8 files, Windows uses the active ANSI code page; other platforms use GB18030 (covering GBK/GB2312), independently of the locale. Legacy code pages cannot be identified reliably from short text. Set the ASCII `[Game] IniEncoding=CP932` entry (or `BIG5`, etc.), or override it with `URGE_INI_ENCODING=CP932`. A BOM takes precedence. Conversion covers titles, paths and custom entries. Windows uses Win32 code-page APIs, macOS uses OS-provided iconv, Linux uses iconv when available (otherwise legacy text falls back to ASCII filtering), Android uses Java Charset, and Web uses the browser TextDecoder. No additional encoding library or Homebrew installation is needed. Unsupported encodings, invalid sequences and embedded NULs produce a warning; non-ASCII characters are filtered and loading continues, with saving disabled to preserve the original file. Filtering may invalidate non-ASCII paths; specify the correct encoding or convert the INI to UTF-8 in that case.
- **Saving**: only values changed during the run are written back on exit. Values computed or converted while loading (such as `RGSS` inferred from the `Scripts` extension, or `Title` converted to UTF-8) are left out; `Title` always keeps the file's original text, and other values are saved once they are changed explicitly (including `Config.set_value` from a script). Saves retain the original encoding, BOM and line endings. If a new value cannot be represented, the original file is preserved and the failure is logged. Set `IniEncoding` before startup; runtime changes are rejected. Web can save ASCII changes in legacy INIs while preserving untouched text as original bytes. Since browsers only provide a UTF-8 encoder, new non-ASCII values in legacy INIs produce a saving error; convert the file to UTF-8 first.
- **Reading and writing**: `Config.get_value` / `Config.set_value` operate on the mapped in-memory values, so they stay consistent with the engine's own fields.
- **WMA / MIDI**: built-in C++ WMA v1/v2 (ASF) decoding and sample-based MIDI synthesis use the existing audio output. `[Audio] MIDISoundFont` selects a game-relative or absolute DLS/SF2 path before Windows/macOS system soundfonts. MIDI is disabled if no usable soundfont is found. Looping BGM respects MIDI Controller 111 while preserving the intro on the first pass. See the [decoder notes (Chinese)](core/audio/decoders/README.md) for coverage and limits.
- **URGE::Clipboard** supports UTF-8 text and PNG images. `URGE::Clipboard.set_text(text)` and `URGE::Clipboard.set_image(image)` return a success flag. Windows also publishes a bitmap (`CF_DIB`) and an RTF document with an embedded picture. The PNG preserves transparency. Use a CPU-side `Image` or convert with `bitmap.to_image`. Use `URGE::Clipboard.has_text?` and `URGE::Clipboard.has_image?` to check for each format. `URGE::Clipboard.get_text` and `URGE::Clipboard.get_image` return `nil` for missing or unreadable data, including empty text. The legacy `URGE.clipboard` getter still returns an empty string for missing text.
  Call these methods from the main thread. SDL on Android supports text only. WASM uses the [browser Clipboard API](https://developer.mozilla.org/en-US/docs/Web/API/Clipboard_API) on HTTPS or localhost. Read or write directly in response to a user action. Even format checks can prompt for permission, so avoid polling every frame.
- **Win32API compatibility**: Windows retains native DLL calls. All platforms expose `Win32API.supported?` for capability checks. macOS and WASM provide selected `user32`, `kernel32`, and `msvcrt`/`ucrtbase` APIs for windows, input, INI files, and protected virtual memory. Script-supplied host addresses and original RGSS object layouts are never dereferenced. See the [shim documentation](bind/win32api-shim/README.md) for supported functions, limits, and platform extension points.

### 2.7 Build Options

| Option | Default | Description |
| --- | --- | --- |
| `URGE_DAWN_BACKENDS` | `auto` | Comma-separated graphics backends to compile into native builds. Web uses browser WebGPU. |
| `URGE_RUNNER_MODEL` | Desktop / Android: `poll`; Web: `fiber` | Which side owns the frame loop: the engine's main loop (`poll`) or SDL's callback loop (`fiber`) |
| `URGE_ENABLE_VIDEO` | Desktop / Android `ON`; Web `OFF` | WebM / AV1 video playback |
| `URGE_ENABLE_NETWORK` | All platforms `ON` | HTTP `Fetch` and `WebSocket` (the web build uses the browser's own implementation) |
| `URGE_WIN7_COMPAT` | `OFF` | Link Windows 7 compatibility hooks: route Win8+ imports such as `WaitOnAddress`, `ProcessPrng` and `CreateFile2` to in-image fallbacks |
| `URGE_VIDEO_AV1_8BIT_ONLY` | `OFF` | Build 8-bit AV1 only, reducing size (drops 10 / 12-bit video) |
| `URGE_WEB_ASSETS` | empty | Game directory for the web build |
| `URGE_WEB_PRELOAD` | `*.ini,*.acs,*.rgssad,*.rgss2a,*.rgss3a,Data/Scripts.*` | Files preloaded before the first web frame |
| `URGE_WEB_EMBED_ASSETS` | `OFF` | Pack the game into a single `Game.data` |
| `URGE_BUILD_ACS_PACK` | `ON` | Build the `.acs` container packer when `admenri/` is present |
| `URGE_EMSDK` / `URGE_ANDROID_NDK` | auto-detected | Explicit Emscripten SDK / Android NDK paths |

For a smaller build targeting known devices, choose the Dawn backends at configure time.

```sh
cmake --preset win64-vendored-ruby "-DURGE_DAWN_BACKENDS=d3d11,d3d12"
cmake --preset android-arm64 -DURGE_DAWN_BACKENDS=vulkan
```

Windows supports `d3d11,d3d12,vulkan,opengl`, Linux supports `vulkan,opengl,opengles`, Android supports `vulkan,opengles`, and macOS uses `metal`. Only the selected backends and their shader writers are built. Runtime selection and fallback are limited to these backends. Reconfigure with `-DURGE_DAWN_BACKENDS=auto` to restore Dawn's platform defaults and any existing `DAWN_ENABLE_*` overrides.

> `URGE_WIN7_COMPAT` only handles certain Win8+ imports; it does not make Dawn’s graphics backends supported on Windows 7.

> The Android NDK has no OpenSSL to link against, so the Android network build uses the vendored mbedTLS as libcurl's TLS backend and reads the system certificate directory `/system/etc/security/cacerts`; Windows uses Schannel and other desktop platforms use the system OpenSSL. When the video and network subsystems are built out, the corresponding Ruby modules still exist and raise on use, so the script API stays the same on every platform.

### 2.8 Third-Party Dependencies

The following dependencies are Git submodules and must be fetched with the source (`git submodule update --init --recursive`; `mbedtls` carries its own `framework` submodule):

| Submodule | Purpose |
| --- | --- |
| `glm` | Vectors, matrices and projections |
| `SDL` | Window, input, audio and platform abstraction |
| `SDL_image` | Image decoding (including libwebp) |
| `FreeType` / `CoreText` | Outline-first grayscale rasterization and glyph atlases; CoreText on macOS, vendored FreeType elsewhere |
| `physfs` | Virtual filesystem |
| `zlib` | Script archive decompression |
| `curl` | HTTP and WebSocket |
| `mbedtls` | TLS backend for libcurl on Android |
| `ogg` / `vorbis` / `opus` / `opusfile` | Ogg Vorbis and Ogg Opus decoding |

`third_party/` also vendors `ruby` (CRuby 4.0.0), `miniaudio`, `imgui`, `dav1d`, `webm`, `libffi` and `dawn` (the native WebGPU implementation, including generated C/C++ headers). The web build uses Emscripten’s `emdawnwebgpu` port.

The vendored `miniaudio` contains URGE-specific fixes. Preserve its build integration and review/reapply the source patch when upgrading; see the [miniaudio README](third_party/miniaudio/README.md), [local changes](third_party/miniaudio/LOCAL_CHANGES.md) and [patch](third_party/miniaudio/patches/0001-urge-core.patch).

The optional `admenri/` directory is not part of the open-source repository. When present, the build enables `.acs` encrypted containers and the `urge-acs-pack` packer; without it, ordinary files and original RGSS resource archives remain supported.

---

## 3. License

This project is released under the [MIT License](LICENSE.txt).

```
Copyright (c) 2026 Admenri Adev
```

Third-party dependencies keep their own licenses. RPG Maker runtimes (RTP) and game assets are not part of this repository and remain the property of their respective authors.

---

<div align="center">
  <sub>Licensed under the <a href="LICENSE.txt">MIT License</a> · Copyright (c) 2026 Admenri Adev</sub>
</div>
