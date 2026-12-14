# G11 原生 LVGL 界面

**G11 界面。** 用顶部工具栏切换图传与点云。仪表、消息和演示在右侧展开。点云工作区支持三种视角、触屏吸附与 XYZ、局部放大和实体摇杆选点。[完整用法与对接清单](../docs/g11-pointcloud.md)

**2026-12-12 NetBridge 0.8.0 更新。** G11 应用和原生通信库已完成 ARMv7 构建，ARM 仿真已接收 A 路飞机状态和 B 路实时点云。上机使用原 `controller/dist/g11` 目录，操作与真机待验证项见 [上机试跑说明](../docs/g11-netbridge-v080.md)。

2026-12-09：官方仓库已完整取得；原厂基线和集成版本均通过 GCC 8.2.1 ARM 交叉编译。电脑 SDL 预览使用 SDK 内置的真实 LVGL，状态机测试及 13 项触控流程通过。**这些结果尚不包含遥控器实机运行、视频性能或飞机联调。**

## 打开界面

双击 `D:\地面站\启动G11原生界面预览.cmd`，通过 WSL Ubuntu 打开已编译的预览。缺少可执行文件时会自动构建。开发修改后，可在终端运行同一个 CMD 并加上 `--rebuild` 重新构建。启动出错时，CMD 会显示日志。逻辑画布为 1920×1080，初始窗口为 1280×720，按 Esc 或关闭窗口退出。

1. 默认离线，遥测显示未知，飞行按钮锁定。
2. 点顶部“演示 → 开始模拟演示”。模拟电量、卫星数和高度只属于飞机示例数据，遥控器本机读数仍显示未知。
3. 点“一键起飞”或“开始巡检”，按住确认条左侧箭头滑到最右侧。滑块到位后显示“确认中”，短暂停留再关闭弹窗并开始演练。半程松开会复位。按下下方的“取消”即可关闭确认框。
4. “演示”中可暂停 / 恢复样本、断开 / 恢复模拟、退出模拟。暂停超过 1.5 秒后标记过期；断线保留最后样本并继续显示其年龄。
5. “点云”打开本地地图预览，工具和 XYZ 在右侧。“仪表”展开定位、模块和遥控器链路，“消息”展开事件列表。点击“关闭”或再次点同一个入口可收起侧栏。G11 上的“设置”打开厂商设置界面。

原 `启动遥控器界面.cmd` 和 `启动遥控器通信联调.cmd` 用于 Qt / Python 电脑预览。启用现场通信时，G11 原生界面显示 A 状态和 B 实时点云，附带的终端观察器支持查询和下载。

## 文件位置

| 路径 | 用途 |
|---|---|
| `D:\地面站\g11-sdk` | 官方仓库独立 checkout，本地分支 `codex/g11-groundstation` |
| `controller/lvgl/src` | 原生模块的主源码；修改后同步到 SDK，避免两处各自修改 |
| `g11-sdk/app/yunzhuo/lvgl_ui/gcs_native` | 复制到厂商工程的集成代码 |
| `controller/lvgl/simulator` | SDL 显示和指针输入、自动验收入口 |
| `controller/lvgl/tests` | 原生状态机测试 |
| `D:\地面站\工具\g11-native-preview` | 电脑原生预览构建目录 |
| `D:\地面站\工具\g11-arm-build` | Linux ARM 构建目录，使用 Git archive 恢复真实符号链接 |
| `controller/dist/g11/app` | 集成新界面的 ARM ELF 程序；不是 Windows 程序或 OTA 包 |
| `controller/dist/g11/vendor-baseline-app` | 同一工具链编译的未经修改厂商基线 |
| `D:\地面站\验收记录\G11原生迁移_2026-12-09` | 清单、截图、构建日志、ELF / hash 与验收结果 |

## 已完成和边界

G11 产品说明书列出的标称规格为：Linux、4.5 英寸 1920×1080 触控屏、128 MB 运行内存、128 MB 系统存储、10000 mAh 电池和 11 个通道。该说明书文件名带 V1_2，但封面内部版本写 V1.1；开发资料图片中的 `128 MiB` 是 NAND 闪存日志，不能当成 RAM。仍需袁思哲协助核对实机硬件/固件版本及可用内存。

| 内容 | 当前结果 |
|---|---|
| LVGL 原生界面 | 深色状态栏、操作按钮、地图覆盖层、消息、模拟控制、滑动确认；不需要遥控器常驻 Qt / Python / Electron |
| 状态规则 | 离线 / 模拟 / 外部源分离；缺失字段未知；单调接收年龄；1.5 秒过期；epoch / 序号过滤；固定 16 条消息 |
| 本机 HAL 适配 | 按真实头文件读取遥控器电量、RF、Wi-Fi、播放器状态，工作队列中执行；已编译，未实机验证 |
| 团队数据入口 | 可选加载 0.8.0 ARM 原生库，以最新样本更新电压、GPS、模块等五类状态；真机网络待验收 |
| 视频 | 厂商 RTSP/UDP 播放器和码流状态，终端可查 C 服务状态。WebRTC 画面待确定解码或桥接方案 |
| 地图 | 本地点云、三视角、触屏和摇杆选点，B 路三维预览。正式任务和坐标变换待联调 |
| 飞行 | 只做本地模拟；外部数据模式始终禁用飞行按钮 |
| 性能 / 安装 | ARM 链接和电脑触控测试已通过；RAM、CPU、触控物理尺寸、解码时延和持续运行需实机测试；未安装、刷写或打 OTA |

SDK 已提供 NFS 临时调试步骤和固件打包/恢复资料，但不代表本项目已在设备运行。下一阶段先核对实机和恢复方式，再走 NFS 临时试跑；暂不刷 OTA。厂商 `make update_image` 会 strip `package/` 下的库文件，生成更新包前应在 SDK 隔离副本操作。

`stream_active` 只代表播放器报告有码流；PICTURE 占位模式不标为有效图传。现有接口不提供逐帧时效，界面明确显示“有视频码流，帧时效待核验”。本机电量与飞机电量独立，RF / Wi-Fi 也不替代 A 路数据有效性。

## SDK 与编译

固定基线：`b3917ed3c3a0eef0afc6548ba6a00cffc61d2293`。仓库 README 是 SDK 1.1.5（2026-08-26），PDF / README 标注 LVGL 8.2，实际 `app/lvgl/lvgl.h` 为 8.3.0-dev，直接使用 SDK 内置源码。仓库无子模块 / LFS 指针；HAL 以头文件和 `package/lib/libyz_hal.so` 提供，底层源码未公开在该仓库中。

同步主源码（Windows PowerShell，在 `groundstation` 目录）：

```powershell
& 'C:\Users\17456\AppData\Local\Programs\Python\Python313\python.exe' -X utf8 controller/tools/prepare_g11_sdk.py --sdk 'D:\地面站\g11-sdk'
wsl.exe -d Ubuntu -- bash /mnt/d/地面站/groundstation/controller/tools/build-g11-native.sh
```

同步脚本检查基线及替换上下文，重复执行保持幂等；源码 hash 记录在 `gcs-overlay.json` 和产物的 `source.json`。工具链在 `D:\地面站\工具\G11工具链`，来源与下载校验见该目录 `source.json`。

SDK 中 `GCS_NATIVE_UI=1` 启用新界面，`0` 保留厂商原界面；直接切换编译开关时需确保受影响对象重新编译。推荐使用上述构建脚本。脚本只调用 Makefile 的 `default` 目标，避免原 `all: default install` 在并行构建时安装旧产物。厂商基线单独保存。

当前 ELF 为 ARMv7 / ELF32 / hard-float，解释器 `/lib/ld-linux-armhf.so.3`。原厂基线与集成程序的直接符号版本要求均包含 `GLIBC_2.28`，应核对实机 libc，而不能仅凭 CPU 架构断言可运行。链接仍保留厂商依赖库（包括 `libmavlink_control.so`），新界面模式下跳过默认 MAVLink 初始化；不代表已切换团队协议。依赖细表在验收目录 `arm-elf.txt`。

## 原生通信适配接口

`src/g11_platform.h` 提供内部 C 接口，不是空地协议：

```c
gcs_g11_external_connection(epoch, true);  /* 每次新连接递增 epoch */
gcs_g11_submit_sample(epoch, &sample);    /* 网络线程可调用，数据立即复制 */
gcs_g11_external_connection(epoch, false);
```

`sample.valid` 明确提供了哪些字段，不能把缺失字段补成 0；使用 SI 单位和已核对的参考系。一个连接内序号单调增加，重复 / 乱序样本和旧 epoch 丢弃，不刷新接收年龄。接收时间由本地单调时钟记录。该入口只做遥测，不能发送命令。字体是界面用字子集，正式状态文字应映射到已定义词条，新增文字时重新生成字库。

HAL 调用复用厂商 `async_worker`；UI 100 ms 消费快照，只有文字变化时更新控件。本机读取约 500 ms 排队一次，队列繁忙时跳过；字段超过 2500 ms 不再视为有效，不另起播放器控制客户端或串口所有者。厂商设置及其他线程的 HAL 并发行为仍需实机核验。

## 本地验收

```powershell
wsl.exe -d Ubuntu -- cmake -S /mnt/d/地面站/groundstation/controller/lvgl -B /mnt/d/地面站/工具/g11-native-preview -DCMAKE_BUILD_TYPE=Release
wsl.exe -d Ubuntu -- cmake --build /mnt/d/地面站/工具/g11-native-preview --parallel 4
wsl.exe -d Ubuntu -- ctest --test-dir /mnt/d/地面站/工具/g11-native-preview --output-on-failure
wsl.exe -d Ubuntu -- /mnt/d/地面站/工具/g11-native-preview/gcs-g11-preview --self-test /mnt/d/地面站/验收记录/G11原生迁移_2026-12-09
```

验收使用真实指针事件驱动控件，覆盖离线锁定、显式模拟、半程复位、完整滑动只确认一次、取消、断线取消、重连、过期锁定、恢复、地图、消息、退出及外部只读。Release 构建保留测试 assert。未改动 Qt 运行源码，本轮不将旧 Qt 测试冒充原生测试。

中文字体由 `tools/generate_g11_font.py` 生成，使用 Noto Sans SC / OFL 及 `lv_font_conv`；字体来源、版本、字形范围见 `font-source.json`，许可在 `src/NotoSansSC-OFL.txt`。

## 后续对接

- **袁思哲**：提供实机及 SDK / 固件 / 硬件对应关系，核对 libc、显示 / 触控、原 app 可恢复方式与视频限制。先验证原厂基线，再验证新界面。
- **王祖炽**：提供 0.8.0 站点角色与 A/B/C/D 地址，联调轻量 B 路预览档，明确 WebRTC 与厂商 RTSP/UDP 的衔接。详见 [当前清单](../docs/g11-netbridge-v080.md)。
- **武俊成、王子棋**：drone_monitor 起飞 / 巡检等命令、前置条件、受理 / 执行 / 完成 / 失败、去重与断线规则。
- **肖青芳**：正式地图 / 拓扑 / 任务格式、坐标和遥控器需要显示的任务信息。
