# NetBridge 地面站适配

当前默认构建为 0.8.0。电脑端入口见 [0.8.0 接入说明](../docs/netbridge-v080-upgrade.md)。G11 ARMv7 构建和仿真结果见 [上机试跑说明](../docs/g11-netbridge-v080.md)。下文是 0.7.1 的历史验证记录。

源码对照：王祖炽的 `nonros_preview/netbridge`，0.7.1 / 应用协议 v1，SHA `d599be0421efe8b58abf899301b35be1e3a3a2d1`。参考目录保持原样。本目录不复制其全部工程，直接编译/链接提供的 C++ 状态 SDK；有版本更新需重新核对并编译。

## 两种入口

1. 电脑端：`gcs-netbridge-receive <ground-role-transport.json>` 输出有界的逐行本地 JSON。Electron 的“应用 → NetBridge 0.7.1 只读状态”与 Qt 的 `sdk_process.py` 都能消费。实际空地 Zenoh/Protobuf、只读认证、缓存/重连和独立过期由 C++ SDK 完成。
2. G11：`libgcs_netbridge.so` 通过 `native.h` 内部 ABI 输出 `gcs_sample_t`，由厂商应用里的可选 loader 直接调用。一个 A-only 会话，不启动 B/C/D、Python、Qt、ROS 或业务服务。没有飞行命令入口。

来源模式不是明确 hardware 时标记为测试。历史回放不作为当前测量。电池只显示 V，GPS 椭球高不当相对高度，坐标未确认时显示局部 Z/yaw，飞行模式/返航距离/电量百分比/卫星数保持未知。电脑状态窗口/Qt 通信页分别显示接收新样本、收包、上游适配器观测频率；来源声明的原始频率仅在 SDK 返回数值及 provenance 时展示，不当作地面站自行测得的频率。

## 构建

投影测试仅需要 C++17、CMake、nlohmann-json：

```sh
cmake -S controller/netbridge -B /path/to/gcs-netbridge-test -DCMAKE_BUILD_TYPE=Release
cmake --build /path/to/gcs-netbridge-test --parallel 4
ctest --test-dir /path/to/gcs-netbridge-test --output-on-failure
```

实际 SDK 运行模块额外需要 Protobuf 3.21.12、OpenSSL Crypto、Zenoh C/C++ 1.10.2、Threads；遵照参考包固定版本。官方 Zenoh C 1.10.2 ARMv7 standalone 包已下载并校验 SHA-256 `41d981909c48d30961cdb4e9207e4ff3d81d12a8f0e777964fc72e1e0d4e9a2f`。包内 `.so` 为 ELF32 little-endian ARM hard-float，大小 17,037,744 字节；静态 `.a` 为 37,266,680 字节。共享库依赖 `libdl`、`libgcc_s`、`librt`、`libpthread`、`libm`、`libc`，观察到的 GLIBC 符号版本最高为 2.28。尚未在 G11 rootfs 上链接/加载验证；考虑 G11 标称 128 MB RAM，还需测完整依赖链的 RSS/CPU。其他 SDK 依赖、整机内存与运行性能也未验证。构建目标是只读消费者，因而不引入原工程的 HTTP 文件服务、SQLite 业务执行或视频依赖。

```sh
cmake -S controller/netbridge -B /path/to/gcs-netbridge-build \
  -DGCS_NETBRIDGE_BUILD_RUNTIME=ON \
  -DNETBRIDGE_SOURCE=/path/to/reference/nonros_preview/netbridge \
  -DZENOHCXX_SOURCE=/path/to/zenoh-cpp-1.10.2 \
  -DCMAKE_PREFIX_PATH=/path/to/native-dependencies
cmake --build /path/to/gcs-netbridge-build --parallel 4
```

`NETBRIDGE_SOURCE` 必须指向包含 `cpp/`、`proto/` 的已核对目录。运行时部署相应架构的所有动态依赖；x86_64 `.so`/Windows DLL/arm64 `.deb` 不得当作 G11 armhf 库使用。当前 CMake 运行构建已按 Linux 工具链设计；Windows 的 MSVC 适配与目标依赖仍需另验。

本机通用依赖缓存保留在 `D:\地面站\工具\netbridge-v06`（目录名沿用，与已删除的 0.6 源码无关）；新二进制单独放 `D:\地面站\工具\netbridge-v071\host-build`，验收放 `D:\地面站\验收记录\NetBridge接入_2026-12-11_v071`。WSL 构建入口 `controller/tools/build-netbridge-host.sh` 使用这个目录中已下载、校验的依赖，不修改参考源码或系统安装。

## 电脑连接

将 `controller/config/netbridge-v071.example.json` 复制为自己的界面配置，填写：

- `device_id` 与 ground 角色文件一致。
- `netbridge_sdk.command`：C++ 接收程序的参数数组；可以是 Windows 程序，或开发机 WSL 启动命令。不要填写 shell 字符串。
- `transport_config`：接收程序可读的 ground 角色 `transport.json` 路径。角色文件含实际 environment/device_id/A endpoint/TLS/reader 配置，由王祖炽提供。

选择该配置后显式连接。Electron 只读状态入口和 Qt 通信页都不把数据发给飞控；原本 ROS/Mock 流程独立保留。

新模板默认允许手动缓存查询；SDK 自动初连/重连查询仍由角色文件配置。0.7.1 的 `TelemetryClient` 自动从 `telemetry_reader_id` / `identities_file` 选择 reader，`--query` 调用无参 `query()`；无需另外造 gcs_reader 字段。transport、zenoh、role、identities 与 credentials 应整目录搬移。只读查询不会执行飞机动作。

## G11 原生入口

厂商工程同步/编译照旧使用 `prepare_g11_sdk.py` 与 `build-g11-native.sh`。可选 loader 没有配置时不启动通信线程。取得并验证 G11 匹配架构的库与依赖后，才在临时试跑环境中显式配置：

```sh
export GCS_NETBRIDGE_LIBRARY=/verified/path/libgcs_netbridge.so
export GCS_NETBRIDGE_CONFIG=/verified/path/ground-transport.json
# 按厂商 NFS 临时试跑流程启动集成 app；不要据此直接刷机。
```

G11 当前原生库的 ABI 为 2，追加已确认的位置坐标系。新版应用可与旧 ABI 1 库收取原有状态，真实地图跟随需要 ABI 2。SDK 在后台网络线程校验/cache，5 Hz 投影；UI 线程只消费一个最新样本槽。字段的剩余有效期从 SDK 源年龄和业务流年龄扣除，界面快照不是新测量。尚未取得/验证 G11 原生通信库及其 RAM/CPU 开销，因此本轮不能宣称 G11 已收飞机状态。

速度映射需在 transport 的 `gcs_coordinates` 显式填写 `confirmed=true`、`frame_id`、`z_up=true`，并且里程计/线速度坐标标签一致；坐标负责人未确认前保留未知。即使确认该选项，局部 Z 也不自动等于起飞相对高度，yaw 不自动等于北向航向。

本次补齐项与剩余对接见 [0.7.1 接入说明](../docs/netbridge-v071-upgrade.md)。0.6 需求文件保留为历史对照。验收记录会分别标记合成源、PC、ARM 编译与真机范围。

0.7.1 的构建只编译同一快照的 common.cpp、telemetry.cpp、telemetry_legacy.cpp 与生成协议；不链接 core.cpp、Draco 或文件/视频组件。接收程序与 G11 C ABI 均检查 readonly/ground 角色。PC 输出包含 sdk_version / protocol_major，Qt 与 Electron 会拒绝配置和接收程序混用。旧 0.6 配置兼容分支不参与本轮测试，也不需要恢复已删除的旧源码。
