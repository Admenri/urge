# miniaudio（URGE 维护的内嵌副本）

本目录使用 [miniaudio 0.11.22](https://github.com/mackron/miniaudio/tree/0.11.22)，
采用上游 `extras/miniaudio_split/` 的 `miniaudio.c` / `miniaudio.h`。
本副本包含本地修改；升级时请保留 URGE 的构建接入，并检查、重新应用仍需要的源码补丁。
许可证见 [LICENSE](LICENSE)。

- [本地修改说明与升级步骤](LOCAL_CHANGES.md)
- [核心源码补丁](patches/0001-urge-core.patch)：覆盖当前 `miniaudio.c` 相对官方版本的全部差异。
- [URGE 构建接入补丁](patches/0002-urge-build-integration.patch)：记录本目录 CMake 文件相对本仓库初始导入的变化。

补丁仅用于维护升级，当前源码已经应用，无需在正常配置或构建时重复应用。
