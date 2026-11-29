# miniaudio 本地修改与升级维护

## 来源与补丁基线

- 上游：https://github.com/mackron/miniaudio
- 版本：`0.11.22`（2025-02-24，标签没有 `v` 前缀）。
- 上游提交：`350784a9467a79d0fa65802132668e5afbcf3777`。
- 原始文件：[miniaudio.c](https://github.com/mackron/miniaudio/blob/350784a9467a79d0fa65802132668e5afbcf3777/extras/miniaudio_split/miniaudio.c)、[miniaudio.h](https://github.com/mackron/miniaudio/blob/350784a9467a79d0fa65802132668e5afbcf3777/extras/miniaudio_split/miniaudio.h)。
- URGE 初始导入：`347a60e6e78bea085f9bc6956eeb45cf751b4275`；这两个文件与上述官方 split 文件逐字节一致。

原始文件 SHA-256：

| 文件 | SHA-256 |
| --- | --- |
| `miniaudio.c` | `ea36284b79b06dd576e5f787edcafc27ecdd71584fe30733243d59e85a3f3f5b` |
| `miniaudio.h` | `605544d636ae4fc245c4ce47bb8f2cd9d80d0f978c7f9258bbe2806566d25b71` |

当前 `miniaudio.h`、`LICENSE`、`decoders/` 与 `nodes/` 相对初始导入没有源码修改。
核心补丁覆盖 `miniaudio.c` 的全部本地差异，包含历史改动，并非只记录最近一次修复。

## 核心源码补丁

文件：[patches/0001-urge-core.patch](patches/0001-urge-core.patch)。
路径以 URGE 仓库根目录为基准。

### 可选的 stb_vorbis 声明入口

- 引入提交：`7ae4be7a`。
- 位置：内置 Vorbis 后端之前。
- 修改：在未定义 `MA_NO_VORBIS` 时，以 `STB_VORBIS_HEADER_ONLY` 包含 `extras/stb_vorbis.c`，使声明可见，实现在独立编译单元中提供。
- 当前状态：URGE 通过外部 libvorbis 后端解码，构建始终定义 `MA_NO_VORBIS`，因此不会进入此分支。仓库已经移除 `extras/stb_vorbis.c`，不要只取消该宏而不补齐对应实现。补丁保留这一历史入口，以便完整重现现有源码。

### 解码初始化失败时只清理一次

- 修复提交：`172b206e`。
- 位置：`ma_decoder_init_memory()`、`ma_decoder_init_file()`、`ma_decoder_init_file_w()`。
- 原因：`ma_decoder__postinit()` 在格式转换器初始化失败时已经调用 `ma_decoder_uninit()`；外层失败路径再次调用后端 `onUninit`，还错误地传入了 `&pDecoder->pBackend`。
- 修改：移除三个入口多余的后端清理，保留失败返回；已打开的后端由 `ma_decoder__postinit()` 唯一清理。
- 验证：实际 URGE MP3 后端的格式转换分配失败可复现非法访问；修复后内存、窄字符路径和宽字符路径的分配失败回归通过，受跟踪分配归零。

### 资源管理器初始化失败时释放对象

- 修复提交：`172b206e`。
- 位置：`ma_engine_init()` 内部创建资源管理器的失败路径。
- 原因：对象已分配，但 `ownsResourceManager` 要等初始化成功才设置；失败后既有错误清理根据该标志跳过释放，产生泄漏。
- 修改：内部初始化失败时释放刚分配的对象并清空指针，再进入既有错误清理；已经成功初始化或由调用方提供的资源管理器所有权不变。
- 验证：引擎分配失败注入原先可留下 1168 字节，修复后相关路径受跟踪分配归零。

### FLAC 无法估算压缩率时使用既有回退

- 修复提交：`172b206e`。
- 位置：`ma_dr_flac__seek_to_pcm_frame__binary_search_internal()`。
- 原因：损坏或截断文件可能只能定位到首帧；以首帧的样本位置和字节位置计算压缩率会产生 `0/0`，随后把 NaN 转为无符号帧/字节偏移。
- 修改：当样本位置为零，或字节位置没有越过首帧时，结束二分估算；沿用函数原有的复位及上层线性定位回退。
- 验证：保留原始 STREAMINFO 总帧数、仅保留首个 FLAC 帧的文件原先触发 UBSan；修复后定位返回失败，正常完整 FLAC 的定位和读取仍成功。

## URGE 构建接入

本目录 `CMakeLists.txt` 由 URGE 维护，不应直接被上游根目录的构建文件替换。
[patches/0002-urge-build-integration.patch](patches/0002-urge-build-integration.patch)
记录它相对 URGE 初始导入 `347a60e6` 的全部差异；其基线是本仓库的构建文件，并非上游根 `CMakeLists.txt`。

- 将 `decoders/libvorbis/`、`decoders/libopus/` 与节点源码编入静态库，链接 `vorbisfile`、`vorbis`、`opusfile`、`opus`、`ogg`。
- 定义 `MA_NO_VORBIS`，关闭内置 stb_vorbis；需要使用当前的外部 Xiph 解码后端和 `external/` 子模块。
- 将配置宏作为 `PUBLIC` 编译定义传递，保证库与使用其头文件的代码采用一致配置；保留现有编译器和警告选项。
- Emscripten 不启用 `MA_ENABLE_AUDIO_WORKLETS`；当前音频设备由 SDL 管理，无需为 miniaudio 启用额外的共享内存音频设备后端。

本目录之外还需保留 `third_party/CMakeLists.txt` 中的 Xiph 目标和
`MINIAUDIO_NO_DEVICEIO=ON` 设置；输出设备由 SDL 管理。
`core/audio/` 中的自定义 WMA/MIDI/MP3 后端、`AudioService` 的部分初始化保护、线程交接和关闭顺序属于 URGE，未混入第三方核心补丁。
独立 `third_party/dr_mp3/` 的新版 MP3 解码器也不属于 miniaudio 补丁。

## 升级与重新应用

1. 保留本目录的 `CMakeLists.txt`、说明、补丁、`decoders/`、`nodes/` 和 `external/`。更新时使用新版的 **split** 核心文件，不要将单头文件版本或上游整个根目录直接覆盖到这里。
2. 记录新版标签、提交、原始文件来源和 SHA-256，确认上游是否已包含上述修复。只迁移仍需要的改动；已由上游修复的部分应从本地补丁删除。
3. 在 URGE 根目录对尚未打补丁的核心文件执行检查，然后应用：

   ```sh
   git apply --check third_party/miniaudio/patches/0001-urge-core.patch
   git apply third_party/miniaudio/patches/0001-urge-core.patch
   ```

   该补丁可以精确应用到 `0.11.22`。新版若出现上下文冲突，逐项检查对应函数并手动移植；不要用忽略失败的方式跳过修复。当前仓库已经打过补丁，可用 `git apply --reverse --check third_party/miniaudio/patches/0001-urge-core.patch` 检查已有内容。

4. 通常直接保留现有 CMake 接入。如果需要从 URGE 初始导入恢复此构建文件，再检查、应用 `0002-urge-build-integration.patch`。不要把它直接应用到官方根目录 CMake 文件。
5. 验证成功/失败初始化、反复打开关闭、外部音轨在服务退出后销毁、BGM/BGS/ME/SE 切换、MP3 定位/循环及损坏 FLAC 定位。低内存回归应检查只释放一次、无非法访问和无残留分配；Apple arm64 无 LeakSanitizer 时，可结合 ASan/UBSan、显式分配计数与所有权审查，不应将其描述为全进程泄漏检测。
6. 完成原生、Android 和 WASM 编译/链接/打包验证；平台构建成功不等同于设备或浏览器内实际播放通过。随后基于新版未修改文件重新生成补丁并更新本说明，确保补丁能够重建最终源码。

当前两个补丁分别由以下差异生成（仓库根目录执行）：

```sh
git diff --full-index 347a60e6e78bea085f9bc6956eeb45cf751b4275 -- third_party/miniaudio/miniaudio.c
git diff --full-index 347a60e6e78bea085f9bc6956eeb45cf751b4275 -- third_party/miniaudio/CMakeLists.txt
```

升级后应替换上述基线；这两个差异不包含外部子模块更新，也不替代其各自的许可证。
