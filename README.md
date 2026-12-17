<img src="app/resources/urge_favicon_512.png" width="96" align="left" alt="URGE logo" />

# Universal Ruby Game Engine (URGE)

**兼容 RGSS1 / RGSS2 / RGSS3 的 2D / 3D 混合游戏引擎**

简体中文 | [English](README_EN.md)

<br clear="left" />

---

## 1. 项目概览

**URGE（Universal Ruby Game Engine）** 是一个从零实现的 RGSS 运行时，兼容 RPG Maker XP（RGSS1）、VX（RGSS2）与 VX Ace（RGSS3）。引擎以 C++20 实现窗口、渲染、输入、音频、字体与文件系统，并通过自动生成的绑定层暴露给内嵌的 CRuby 解释器；面向这三代 RPG Maker 的既有工程原则上无需修改脚本即可运行。

渲染后端统一为 WebGPU。2D 画面与 3D 世界共享同一套设备、资源与帧循环，并可通过 `World3D` 按 Z 序把 3D 渲染结果合成进 2D 场景，因此可以在传统 RGSS 工程中直接叠加 3D 场景、模型与骨骼动画。

### 主要特性

| 领域 | 说明 |
| --- | --- |
| **RGSS 兼容** | 支持 RGSS1 / RGSS2 / RGSS3；按 `Game.ini` 的 `RGSS` 字段或脚本归档扩展名（`.rxdata` / `.rvdata` / `.rvdata2`）自动判定版本；`Window` / `Tilemap` 按版本映射到 XP 或 VX 实现；内置各版本所需的 `RPG` 兼容模块；[旧版ruby行为兼容](bind/legacy-ruby-compat/README.md) |
| **脚本运行时** | 内嵌 CRuby 4.0.0，直接执行 Marshal + zlib 脚本归档，无需安装外部 Ruby；提供 `rgss_main` / `rgss_stop` / `RGSSError` / `RGSSReset` 等入口 |
| **渲染** | WebGPU（原生端 Dawn，Web 端浏览器 WebGPU）；WGSL 着色器与自定义 `Effect`；帧顶点批与 uniform 池；逻辑分辨率与物理像素解耦，适配高分屏 |
| **2D** | `Bitmap`（Blt、渐变、文字、像素读写）、`Sprite`、`Plane`、`Viewport`、`WindowXP` / `WindowVX`、`TilemapXP` / `TilemapVX`、`Geometry`、`Animation`、精灵批处理、2D 相机 |
| **3D** | `Node3D` 场景树、透视 / 正交相机、`Light3D`（含阴影）、glTF 模型加载、骨骼蒙皮、动画栈与状态机、PBR 风格材质、`RenderGraph3D`、渲染目标与计算通道、`World3D` 与 2D 合成 |
| **GPU 直通** | `GPU` 模块把 WebGPU 的缓冲区、纹理、采样器、着色器、绑定组、渲染 / 计算管线与命令编码直接暴露给 Ruby |
| **音频** | BGM / BGS / ME / SE；WAV、Ogg Vorbis、Ogg Opus；MIDI + SoundFont；独立音量与输出设备选择；`AudioStream` 支持流式播放与控制；解码与混音运行在独立音频线程（无线程平台回退单线程） |
| **输入** | 键盘、鼠标、手柄（多设备、热插拔、震动、扳机 / 摇杆）、多点触摸（最多 16 指）；键位绑定保存在 `Game.ini` |
| **字体** | `Fonts/` → 系统字库 → 内嵌字体逐级回退；支持文件名与族名、CJK 文本；Windows 默认使用微软雅黑 |
| **资源** | PhysicsFS 虚拟文件系统；直接读取 `.rgssad` / `.rgss2a` / `.rgss3a`；Windows 下自动探测 RTP；可选 `.acs` 容器（需 `admenri/`） |
| **视频** | WebM / AV1 播放（桌面端，可关闭）；`Graphics.play_movie` 提供带进度控制的影片事件 |
| **网络** | HTTP `Fetch` 与 `WebSocket`（桌面与 Web，可关闭） |
| **调试** | F1 设置面板、F2 帧率面板；运行日志；Windows 崩溃转储与符号化报告 |

### 平台支持

| 平台 | 产物 | 图形后端 | 说明 |
| --- | --- | --- | --- |
| Windows 10 1809+（x64） | `Game.exe` | Dawn → D3D12 / D3D11 / Vulkan（自动，也可手动选择） | 功能最完整；视频与网络默认开启 |
| WebAssembly（支持 WebGPU 的浏览器） | `Game.html` + `Game.wasm` | 浏览器 WebGPU | 视频默认关闭；网络可用 |
| Android 9+（API 28，arm64-v8a / x86_64） | APK | Vulkan 1.1 | 视频与网络默认开启；TLS 使用内置 mbedTLS |
| MacOS >= 13.3 (Apple Silicon) | `Game` (Mach-O可执行文件) / `URGE.app` (App包) | Dawn → Metal | 实验性支持 |
| Linux（amd64, glibc 2.28+） | `Game`（ELF）/ `urge-linux-amd64.tar.gz` | Dawn → Vulkan / OpenGL；X11 / Wayland | 视频与网络默认开启；|

### Ruby 脚本 API

绑定由 `core/**/*.h` 中的导出标记自动生成，目前导出 84 个类与 9 个模块。

| 类别 | 类 / 模块 |
| --- | --- |
| 运行时模块 | `Graphics`、`Input`、`Mouse`、`Touch`、`Audio`、`Network`、`Config`、`URGE`、`GPU` |
| 2D | `Node`、`Sprite`、`Plane`、`Viewport`、`WindowXP`、`WindowVX`、`TilemapXP`、`TilemapVX`、`Geometry`、`Effect`、`Camera`、`OrthographicCamera`、`PerspectiveCamera` |
| 3D | `Node3D`、`Scene3D`、`World3D`、`Camera3D`、`Light3D`、`GLTFModel3D`、`Mesh3D`、`MeshRenderer3D`、`Skeleton3D`、`BoneMask3D`、`Animation3D`、`AnimationLayer3D`、`AnimationStack3D`、`AnimationStateMachine3D`、`Material3D`、`MaterialPass3D`、`RenderTarget3D`、`ComputePass3D`、`RenderQueue3D`、`RenderContext3D`、`RenderGraph3D`、`RenderGraphPass3D`、`ForwardPipeline3D` |
| GPU | `GPUObject`、`GPUBuffer`、`GPUTexture`、`GPUTextureView`、`GPUSampler`、`GPUShaderModule`、`GPUBindGroup`、`GPURenderPipeline`、`GPUComputePipeline`、`GPUCommandEncoder`、`GPURenderPassEncoder`、`GPUComputePassEncoder` 及对应的 `GPU*Descriptor` |
| 数据与画布 | `Bitmap`、`Image`、`Font`、`Color`、`Rect`、`Tone`、`Table`、`Vector2` / `Vector3` / `Vector4`、`Animation` |
| 其他 | `Disposable`、`Gamepad`、`AudioStream`、`Video`、`WebSocket`、`Fetch`、`NetworkEvent` |

### 目录结构

```
urge/
├── app/              宿主程序（Windows / Web / Android）与入口
├── core/             引擎核心源码与 CMake 脚本
├── doc/              引擎子系统文档
├── bind/             CRuby 绑定、自动生成器与 Win32API 桥接
├── android/          Android Gradle 工程
├── third_party/      第三方依赖（Git 子模块与内嵌源码）
└── CMakeLists.txt
```

3D 渲染图、Pass 约定及抗锯齿配置见 [Scene3D 管线说明](doc/Scene3D.md)。

---

## 2. 构建方法

### 2.1 环境要求

所有平台都需要的工具：

| 工具 | 要求 |
| --- | --- |
| CMake | ≥ 3.30；Windows 预设使用 `Visual Studio 18 2026` 生成器，需要支持该生成器的 CMake（较新的 4.x） |
| Python | 3.x，且 `python` / `python3` / `py` 位于 `PATH` 中（生成 Ruby 绑定、构建 Dawn 的 SPIR-V 工具、为 Web 构建索引资源） |
| Git | 克隆时需拉取子模块 |
| C++ 编译器 | 支持 C++20 |

各平台的额外要求：

| 平台 | 需要安装 |
| --- | --- |
| **Windows** | Visual Studio 2026（生成器 `Visual Studio 18 2026`），安装“使用 C++ 的桌面开发”工作负载（MSVC x64 + Windows SDK） |
| **Web** | Emscripten SDK（先运行 `emsdk_env`，或设置 `EMSDK` / `EMSCRIPTEN`）；Ninja |
| **Android** | Android SDK（Platform 37、Build-Tools 36.0.0）与 NDK；JDK 17 或更新；Ninja |

> Android 设备需要 Vulkan 1.1；应用最低为 Android 9（API 28）。

### 2.2 获取源码

```bash
git clone --recursive https://github.com/Admenri/urge.git
cd urge
```

已有克隆但依赖不完整时：

```bash
git submodule update --init --recursive
```

仓库自带 `.github/workflows/build.yml`：推送 `master` 或手动触发时，构建 Windows x64、Linux amd64、macOS arm64、Emscripten 包（含 `build_mapping.py`）与 Android arm64 APK，产物在 Actions 的 Artifacts 中下载。`v*` 标签通过 `.github/workflows/release.yml` 调用同一构建流程，并将产物附加到 GitHub Release。Linux 包在 manylinux 2.28 容器中构建，保留可执行权限。容器退出后，同一台 Ubuntu 24.04 运行器会解包并通过 Xvfb 和 Mesa 测试 Vulkan、OpenGL 与自动后端选择。

### 2.3 Windows（x64）

```bash
cmake --preset win64-vendored-ruby
cmake --build --preset win64-vendored-ruby
```

产物：

- Release 配置：`build/win64-vendored-ruby/app/Release/Game.exe`
- 调试构建：`cmake --build --preset win64-vendored-ruby-debug`，产物位于 `build/win64-vendored-ruby/app/Debug/Game.exe`

不使用预设时，也可以自行指定生成器：

```bash
cmake -S . -B build -G "Visual Studio 18 2026" -A x64
cmake --build build --config Release --target Game
```

使用其他 Visual Studio 版本时，把 `-G` / `-A` 换成与你的环境对应的生成器即可。

Windows 的 `Game` 目标使用 CMake `WIN32_EXECUTABLE`（GUI 子系统），默认不打开控制台。这与 32 位架构无关；以上预设仍构建 x64。

可在 `Game.ini` 的 `[GFX]` 段设置 `Backend=opengl`，通过系统 WGL 使用桌面 OpenGL。需要支持 OpenGL 4.4 的显卡驱动，不需要额外安装 EGL 或 ANGLE。旧构建目录如果缓存了 `DAWN_ENABLE_DESKTOP_GL=OFF`，请加上 `-DDAWN_ENABLE_DESKTOP_GL=ON` 重新配置。macOS 继续使用 Metal；Apple 原生 OpenGL 最高为 4.1，达不到 Dawn 后端的要求。

### 2.4 Web（WebAssembly）

```bash
# Linux / macOS
source /path/to/emsdk/emsdk_env.sh
# Windows
# emsdk_env.bat

cmake --preset emscripten-wasm32 -DURGE_WEB_ASSETS="/path/to/game"
cmake --build --preset emscripten-wasm32
```

`URGE_WEB_ASSETS` 指向游戏目录（含 `Game.ini`、`Data/` 等）。构建产物在 `build/emscripten-wasm32/app/`：

```
Game.html  Game.js  Game.wasm  async_mapping.js  urge-helper.js  assets/
```

游戏文件以 `assets/` 形式随模块发布：`*.ini`、`*.acs`、`*.rgssad`、`*.rgss2a`、`*.rgss3a` 与 `Data/Scripts.*` 在首帧前预加载（可用 `URGE_WEB_PRELOAD` 调整），其余文件在首次访问时按需下载。若希望把游戏打包成单个 `Game.data`，配置时加上 `-DURGE_WEB_EMBED_ASSETS=ON`。

通过 HTTP 访问（`localhost` 或 HTTPS；浏览器普遍只在安全上下文中提供 WebGPU）：

```bash
python -m http.server 8000 -d build/emscripten-wasm32/app
```

然后打开 `http://localhost:8000/Game.html`。

### 2.5 Android（arm64-v8a / x86_64）

编译原生库（两个 ABI 可按需选择）：

```bash
cmake --preset android-arm64
cmake --build --preset android-arm64

# 模拟器或 x86_64 设备
cmake --preset android-x86_64
cmake --build --preset android-x86_64
```

构建会把 `libmain.so` 与 `libSDL3.so` 复制到 `android/app/src/main/jniLibs/<abi>/`，Gradle 只负责打包。

将游戏目录挂载进 APK 并构建调试包：

```bash
cd android
# Windows 使用 gradlew.bat
./gradlew assembleDebug -P urgeGameDir="/path/to/game"
```

产物位于 `android/app/build/outputs/apk/debug/app-debug.apk`。游戏文件会进入 APK 的 `assets/`，并在首次启动时解包到应用的私有目录。

发布构建需要签名参数（`urgeStoreFile`、`urgeStorePassword`、`urgeKeyAlias`、`urgeKeyPassword`，可写在 `local.properties` 或通过 `-P` / 环境变量提供）；缺失时 APK 保持未签名。

### 2.6 Linux（amd64 / WSL2）

安装 CMake ≥ 3.30、GCC ≥ 13（含 `std::format`）、Ninja、NASM 与 SDL / OpenSSL 开发依赖后：

```sh
python3 -m venv build/linux-tools
. build/linux-tools/bin/activate
cmake --preset linux-amd64
cmake --build --preset linux-amd64 --parallel 4
```

本地构建产物为 `build/linux-amd64/app/Game`；CI 会将程序与许可说明打包为 `urge-linux-amd64.tar.gz`。把 `Game` 放到游戏目录（与 `Game.ini` 同级）后运行。支持 X11 / Wayland，默认优先使用核心功能级别的适配器（通常是 Vulkan），也可设置 `[GFX] Backend=opengl` 使用兼容模式。Windows 用户需在 WSL2 内运行以上命令；WSLg 提供图形桌面。发布包基于 AlmaLinux 8（glibc 2.28），更旧的发行版请本地编译。

完整依赖安装、运行限制与验证命令见 [Linux / WSL2 指南](app/platform/linux/README.md)。

### macOS Native 与本地签名

```sh
./app/platform/macos/build-native.sh
open build/macos-native/URGE.app
```

Native `URGE.app` 使用 URGE 图标，可通过“文件 → 打开游戏…”（⌘O）选择包含 `Game.ini` 的文件夹。裸 `Game` 不增加选目录菜单，仍放在游戏目录运行。构建脚本已为 `.app` 自动添加本地临时签名；手动修改或替换包内容后，可重新签名：

```sh
# 裸可执行文件：请签名实际运行的那一份。
codesign --force --sign - /path/to/game/Game
codesign --verify --strict --verbose=2 /path/to/game/Game

# Native app。
codesign --force --sign - build/macos-native/URGE.app
codesign --verify --deep --strict --verbose=2 build/macos-native/URGE.app
```

`--sign -` 无需开发者证书，但仅提供 ad-hoc 临时签名，**不等于 Developer ID 签名或 Apple 公证，也不保证下载的文件通过 Gatekeeper**。若确认是自己的可信构建，首次打开被拦截后，可在“系统设置 → 隐私与安全性”中对该应用选择“仍要打开”（如系统提供此选项）。不要全局关闭 Gatekeeper。分发给其他用户需要 Developer ID 签名与公证；详见 [macOS 构建、图标与本地签名说明](app/platform/macos/README.md#local-signing-and-gatekeeper) 和 [Apple 官方说明](https://support.apple.com/en-gb/102445)。

### 2.6 运行游戏

**Windows**：把 `Game.exe` 放进游戏目录即可。引擎以可执行文件所在目录为工作目录，并读取与可执行文件同名的配置：

```
MyGame/
├── Game.exe
├── Game.ini
├── Game.acs          # 可选：加密资源容器，优先于散装文件
├── Data/
│   └── Scripts.rvdata2
├── Graphics/
├── Audio/
└── Fonts/
```

- 配置文件为 `<可执行文件名>.ini`（`Game.exe` → `Game.ini`）。
- 若存在 `<可执行文件名>.acs` 且构建包含 `admenri/`，该容器会被优先挂载。
- 自动探测同名 `.rgss3a`、`.rgss2a`、`.rgssad` 资源档案，按此顺序选择第一个存在者；不依赖 `admenri/`。索引结构无法解析时启动会报错；个别资源数据不完整不会导致整个档案挂载失败，只在读取该资源时失败。
- 资源查找优先级为 ACS（如启用）→ RGSS 档案 → 普通游戏目录。RGSS 资源仅通过只读虚拟文件流加载；存档和日志仍写入普通游戏目录，不会解包资源，也不提供档案提取或解密导出工具。
- 运行日志写入 `<可执行文件名>.log`。

**Windows 可选控制台**：启动时添加完全匹配的独立参数 `console`（例如 `Game console test` 或 `Game.exe console test`），或在游戏 INI 的 `[Platform]` 段设置 `WinConsole=true`，即可动态创建控制台，将 C / Ruby / 引擎 / SDL 的标准输出与标准错误路由到该窗口。原有 `test` / `debug` / `btest` 参数仍正常生效，日志文件（如 `Game.log`）仍正常写入。命令行 `console` 仅对本次启动有效，不会写回 INI；`WinConsole` 默认 `false`，修改此 INI 设置在下次启动时生效。

Ruby 的 `Exception#backtrace` 保留脚本名、方法和行号。默认发布构建无需独立符号文件即可记录原生调用栈，游戏代码通常显示为模块名和偏移量。

**Windows 崩溃报告**：未处理的原生异常会在游戏目录的 `crash/` 下留下同名的 `.txt` 和 `.dmp`。写不进去时，依次尝试 `%LOCALAPPDATA%\URGE\crash`、`%TEMP%\URGE-crash`。`URGE_CRASH_DIR` 可指定优先目录，`URGE_CRASH_DIALOG=0` 可关闭弹窗，`URGE_CRASH_DUMP=0` 可关闭捕获。

先看 `.txt` 中的异常码、故障模块和调用栈；用 WinDbg 打开 `.dmp` 可查看线程和寄存器。若要定位源码行号，需在构建时选择 `RelWithDebInfo` 或 `Debug` 并保存同一次构建的 `Game.pdb`。调试器接管、外部强制结束进程或系统直接终止进程时，引擎内的处理器不能保证留下报告。

**MacOS**: 将Game可执行文件放入游戏目录，确保具有可执行权限。或使用URGE.app启动后选择游戏目录来启动游戏。 

**Web / Android**：可执行名固定为 `Game`，因此配置与资源分别位于站点根目录或 APK 的 `assets/` 下的 `Game.ini`、`Data/` 等路径。

`Game.ini` 示例：

```ini
[Game]
RGSS = 3
Scripts = Data/Scripts.rvdata2
Title = My Game
; RTP / RTP1 / RTP2 / RTP3 可选；Windows 下会自动探测已安装的运行库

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

配置项说明：

| 段 | 键 | 默认值 | 说明 |
| --- | --- | --- | --- |
| `Game` | `RGSS` | `0`（自动） | `1` = XP、`2` = VX、`3` = VX Ace；为 `0` 时按 `Scripts` 扩展名推断 |
| `Game` | `Scripts` | `Data/Scripts.rxdata` | 脚本归档路径 |
| `Game` | `IniEncoding` | 自动 | 无 BOM 时的 INI 源编码，如 `GB18030` / `CP932` / `BIG5`；仅启动时读取 |
| `Game` | `Title` | `(*^▽^*)` | 窗口标题 |
| `Game` | `RTP` / `RTP1`–`RTP3` | 空 | RPG Maker 运行库名称；Windows 下自动探测 |
| `Platform` | `WinConsole` | `false` | 仅 Windows：启动时动态创建控制台并重定向标准输出 / 标准错误；修改后下次启动生效 |
| `Display` | `Width` / `Height` | XP：`640×480`；其余：`544×416` | 逻辑分辨率 |
| `Display` | `Orientation` | `auto` | Android 启动方向：`landscape` 横屏，`portrait` 竖屏；`auto` 保留 SDL 的默认行为 |
| `Display` | `VSync` / `Fullscreen` / `FrameSkip` | `false` | 垂直同步、全屏与跳帧 |
| `Display` | `BackgroundRunning` | `false` | 窗口失焦时是否继续运行；关闭时自动暂停画面、逻辑与音频 |
| `Window` | `Resizable` | `none` | `none` / `free` / `ratio` |
| `Audio` | `MIDISoundFont` | 自动 | 可选 DLS/SF2 音源路径；未找到可用音源时关闭 MIDI |
| `Audio` | `MasterVolume` / `BGMVolume` / `BGSVolume` / `MEVolume` / `SEVolume` | `100` | 音量 |
| `Audio` | `OutputDevice` | 空（系统默认） | 音频输出设备 |
| `GFX` | `Backend` | 空（自动） | `d3d11` / `d3d12` / `vulkan` / `opengl` / `opengles` / `metal` |
| `GFX` | `SpriteBatch` | `true` | 精灵批处理 |
| `GFX` | `PresentSampler` | `nearest` | 最终画面采样：`nearest` / `linear` |
| `GFX` | `Upscaler` | `off` | 放大算法：`off` / `nearest` / `linear` / `bicubic` / `lanczos` / `fsr1`（仅窗口大于逻辑分辨率时生效） |
| `Input` | `PadBindings` | `false` | 是否已写入手柄默认绑定 |
| `Input` | `DisableF1` | `false` | 设为 `true` 后，F1 不再打开引擎设置面板 |
| `Input` | `DisableF2` | `false` | 设为 `true` 后，F2 不再切换帧率面板 |
| `KeyBinding` | — | — | 每个 slot 一行；手柄项写成 `pad:<token>` |

补充说明：

- **Android 横竖屏**：在 `Game.ini` 的 `[Display]` 中设置 `Orientation = landscape` 或 `Orientation = portrait` 指定启动方向。运行中调用 `URGE.set_screen_orientation("landscape")` 或 `URGE.set_screen_orientation("portrait")`；返回 `true` 表示请求已提交，实际旋转由系统异步完成。该配置作用于游戏画面，不改变 Android 的启动闪屏；部分大屏设备或分屏模式下系统可能忽略旋转请求。方向值不区分大小写，无效参数或不支持的平台返回 `false`。运行时切换不会回写 INI，也不会改动游戏逻辑分辨率；需要更换游戏布局大小时，可另行调用 `Graphics.resize_screen`。
- **F1 / F2**：F1 打开设置面板（键位、图形、音频与引擎信息，可在此添加键位绑定），F2 切换帧率显示。可在 `[Input]` 中分别禁用这两个引擎快捷键，不影响游戏自己的键位绑定。
- **字体**：按 `Fonts/` → 系统字库 → 内嵌字体的顺序解析；文件名（可省略扩展名）与族名均可使用。系统字体发现范围与缺字回退见 [字体说明](core/font/README.md)。
- **手柄**：键盘与手柄映射到同一套 slot；手柄热插拔即用，支持多设备、震动与摇杆 / 扳机。
- **脚本编码**：内置 Ruby 在各平台（含 WASM）静态支持 RGSS3 的 `single_byte`、`utf_16_32`、`japanese_sjis`，包括 Shift_JIS、Windows-31J/CP932、UTF-16/32 和单字节代码页的双向转码；不依赖系统 iconv 或 Win32 转码 API。具体范围和来源见 [编码模块说明](third_party/ruby/cmake/RGSS_ENCODINGS.md)。
- **配置编码**：支持 UTF-8（含可选 BOM）及带 BOM 的 UTF-16 / UTF-32。无 BOM 且不是有效 UTF-8 的旧 INI，Windows 默认使用系统 ANSI 代码页，其他平台默认使用 GB18030（兼容 GBK/GB2312），不依赖系统 locale。旧代码页无法可靠自动识别；其他编码请在 `[Game]` 中添加 ASCII 配置项 `IniEncoding=CP932`（或 `BIG5` 等），也可用环境变量 `URGE_INI_ENCODING=CP932` 覆盖。BOM 优先于这两项。转换覆盖标题、路径及自定义配置项。Windows 使用 Win32 代码页 API，macOS 使用系统 iconv，Linux 在可用时使用系统 iconv（构建时未找到则自动降级为 ASCII 过滤），Android 使用 Java Charset，Web 使用浏览器 TextDecoder；无需额外安装编码库或 Homebrew。编码不支持、字节序列非法或含 NUL 时会记录警告，滤除非 ASCII 字符后继续加载，并禁用该次配置写回以保留原文件。过滤可能使非 ASCII 路径失效，此时需要指定正确编码或把 INI 转为 UTF-8。
- **配置保存**：关闭时只把运行期间改动过的项写回 ini。加载时计算或转换得到的值（例如按 `Scripts` 扩展名推断的 `RGSS`、为兼容 ANSI 而转成 UTF-8 的 `Title`）不会回写；`Title` 始终保留文件原文，其余项在显式修改（包括脚本 `Config.set_value`）后才会保存。写回沿用加载时的编码、BOM 和换行；若新值无法用原编码表示，会保留原文件并在日志中报告保存失败。`IniEncoding` 应在启动前设置，运行中不能修改。Web 对旧编码 INI 可保存 ASCII 配置修改，并保留未修改文本的原始字节；由于浏览器只提供 UTF-8 编码器，旧编码中的新增非 ASCII 值会报告保存失败，建议先转为 UTF-8。
- **配置读写**：`Config.get_value` / `Config.set_value` 读写的是映射后的内存值，与引擎内部字段保持一致。
- **WMA / MIDI**：内置 C++ WMA v1/v2（ASF）解码与 MIDI 采样合成，共用现有音频输出。`[Audio] MIDISoundFont` 可指定游戏内或绝对路径的 DLS/SF2 音源，优先于 Windows/macOS 系统音源；无可用音源时关闭 MIDI。循环 BGM 支持 Controller 111 指定的循环起点，首次播放保留前奏。支持范围与限制见 [音频解码说明](core/audio/decoders/README.md)。
- **剪贴板** 使用 `URGE::Clipboard.set_text(text)` 和 `URGE::Clipboard.set_image(image)` 写入 UTF-8 文本和 PNG 图片，返回是否成功。Windows 同时提供系统位图（`CF_DIB`）和内嵌图片的 RTF，供不同编辑器粘贴。透明度保留在 PNG 中。图片使用 CPU 上的 `Image`，可先用 `bitmap.to_image` 转换。`URGE::Clipboard.has_text?` 和 `URGE::Clipboard.has_image?` 检查对应格式。`URGE::Clipboard.get_text` 和 `URGE::Clipboard.get_image` 在内容缺失或无法读取时返回 `nil`，空文本也返回 `nil`。旧的 `URGE.clipboard` 仍以空字符串表示无文本。
  请在主线程调用。Android 的 SDL 后端仅支持文本。WASM 使用[浏览器剪贴板 API](https://developer.mozilla.org/zh-CN/docs/Web/API/Clipboard_API)，需 HTTPS 或 localhost。建议在用户触发复制或粘贴时直接调用写入或读取方法。浏览器可能要求授权，连 `has_text?` 和 `has_image?` 也可能触发提示，请避免每帧轮询。
- **Win32API 兼容**：Windows 保留原生 DLL 调用，各平台均提供 `Win32API.supported?` 能力探测；macOS 和 WASM 提供部分 `user32`、`kernel32` 和 `msvcrt`/`ucrtbase` 接口，支持窗口、输入、INI 和受保护虚拟内存。不会解引用脚本传入的宿主地址或原版 RGSS 对象布局；范围、限制和平台扩展方式见 [Win32API 兼容层](bind/win32api-shim/README.md)。

### 2.7 常用构建选项

| 选项 | 默认值 | 说明 |
| --- | --- | --- |
| `URGE_DAWN_BACKENDS` | `auto` | 原生构建要编入的图形后端，多个名称用英文逗号分隔。Web 使用浏览器 WebGPU。 |
| `URGE_RUNNER_MODEL` | 桌面 / Android：`poll`；Web：`fiber` | 帧循环归属：引擎主循环（`poll`）或 SDL 回调循环（`fiber`） |
| `URGE_ENABLE_VIDEO` | 桌面 / Android `ON`；Web `OFF` | WebM / AV1 视频播放 |
| `URGE_ENABLE_NETWORK` | 全平台 `ON` | HTTP `Fetch` 与 `WebSocket`（Web 端使用浏览器自带实现） |
| `URGE_WIN7_COMPAT` | `OFF` | 链接 Windows 7 兼容钩子：把 `WaitOnAddress`、`ProcessPrng`、`CreateFile2` 等 Win8+ 导入转到内置回退实现 |
| `URGE_VIDEO_AV1_8BIT_ONLY` | `OFF` | 仅编译 8-bit AV1，减小体积（会失去 10 / 12-bit 视频） |
| `URGE_WEB_ASSETS` | 空 | Web 端游戏目录 |
| `URGE_WEB_PRELOAD` | `*.ini,*.acs,*.rgssad,*.rgss2a,*.rgss3a,Data/Scripts.*` | Web 端首帧前预加载的文件 |
| `URGE_WEB_EMBED_ASSETS` | `OFF` | 将游戏打包为单个 `Game.data` |
| `URGE_BUILD_ACS_PACK` | `ON` | 存在 `admenri/` 时构建 `.acs` 容器打包工具 |
| `URGE_EMSDK` / `URGE_ANDROID_NDK` | 自动探测 | 显式指定 Emscripten SDK / Android NDK 路径 |

按需精简 Dawn 时，在配置命令中指定目标设备需要的后端。例如：

```sh
cmake --preset win64-vendored-ruby "-DURGE_DAWN_BACKENDS=d3d11,d3d12"
cmake --preset android-arm64 -DURGE_DAWN_BACKENDS=vulkan
```

Windows 支持 `d3d11,d3d12,vulkan,opengl`，Linux 支持 `vulkan,opengl,opengles`，Android 支持 `vulkan,opengles`，macOS 使用 `metal`。只编入选定后端及对应的着色器编译器。运行时只能在已编入的后端中选择或回退。重新配置时传入 `-DURGE_DAWN_BACKENDS=auto` 可恢复 Dawn 的平台默认值和已有的 `DAWN_ENABLE_*` 设置。

> `URGE_WIN7_COMPAT` 只处理部分 Win8+ 静态导入，不能保证 Dawn 图形后端在 Windows 7 上运行。

> Android NDK 不能链接 OpenSSL，因此 Android 端的网络构建使用随源码内置的 mbedTLS 作为 libcurl 的 TLS 后端，并读取系统证书目录 `/system/etc/security/cacerts`；Windows 使用 Schannel，其余桌面平台使用系统 OpenSSL。视频与网络子系统关闭时，Ruby 侧对应的模块仍然存在，调用会抛出异常，因此脚本 API 在各平台上保持一致。

### 2.8 第三方依赖

以下依赖以 Git 子模块提供，需随源码一并拉取（`git submodule update --init --recursive`，`mbedtls` 自带 `framework` 子模块）：

| 子模块 | 用途 |
| --- | --- |
| `glm` | 向量、矩阵与投影 |
| `SDL` | 窗口、输入、音频与平台抽象 |
| `SDL_image` | 位图解码（含 libwebp） |
| `FreeType` / `CoreText` | 轮廓优先的灰度字体栅格化与字形图集；macOS 使用 CoreText，其余平台使用仓库内 FreeType |
| `physfs` | 虚拟文件系统 |
| `zlib` | 脚本归档解压 |
| `curl` | HTTP 与 WebSocket |
| `mbedtls` | Android 端 libcurl 的 TLS 后端 |
| `ogg` / `vorbis` / `opus` / `opusfile` | Ogg Vorbis 与 Ogg Opus 解码 |

此外，`third_party/` 中还内嵌了 `ruby`（CRuby 4.0.0）、`miniaudio`、`imgui`、`dav1d`、`webm`、`libffi` 与 `dawn`（原生 WebGPU 实现，含预生成的 C/C++ 头文件）。Web 端使用 Emscripten 的 `emdawnwebgpu` 端口。

其中 `miniaudio` 包含 URGE 的本地修复；升级时需保留构建接入并重新检查源码补丁，详见 [miniaudio 说明](third_party/miniaudio/README.md)、[修改记录](third_party/miniaudio/LOCAL_CHANGES.md) 与 [补丁](third_party/miniaudio/patches/0001-urge-core.patch)。

可选的 `admenri/` 目录不在开源仓库中：放入该目录后，构建会自动启用 `.acs` 加密容器与 `urge-acs-pack` 打包工具；没有它时引擎仍可读取普通文件和 RGSS 资源档案。

---

## 3. 开源协议

本项目以 [MIT License](LICENSE.txt) 开源。

```
Copyright (c) 2026 Admenri Adev
```

第三方依赖遵循各自的许可证；RPG Maker 运行库（RTP）与游戏素材不包含在本仓库中，其版权归各自作者所有。

---

<div align="center">
  <sub>Licensed under the <a href="LICENSE.txt">MIT License</a> · Copyright (c) 2026 Admenri Adev</sub>
</div>
