# G11 巡检地面站 · 遥控器端

面向云卓 G11 遥控器的巡检地面站。界面使用厂商 SDK 内置的 LVGL，运行在 ARMv7 Linux 上。遥控器可离线查看点云、选点并绘制巡检路线草稿，也可接入团队的 NetBridge 0.8.0 状态和点云通道。

## 功能

| 功能 | 用法与当前状态 |
| --- | --- |
| 第一视角 | 通过 G11 厂商播放器显示 RTSP 或 UDP 图传。没有码流时显示等待画面。 |
| 三维点云 | 支持旋转、俯仰、双指平移和缩放。可切到俯视、侧视，也可查看局部、淡化地面和叠加拓扑参考。 |
| 选点和路线草稿 | 触屏或摇杆选取点云里的采样点，查看 XYZ，依序加入路线并撤销末尾点。草稿保留在当前会话。 |
| 状态和位置跟随 | NetBridge A 路接收飞机状态，B 路接收实时点云预览。地图与定位坐标系确认一致后，可跟随有效的飞机位置。 |
| 巡检演示 | 可用本地模拟数据体验操作流程。真实起飞和巡检执行待机载接口联调。 |

## 界面截图

### 第一视角主界面

G11 真机截图。点 start 后进入第一视角，画面处于等待图传状态。

![第一视角主界面](controller/docs/screenshots/fpv-home.png)

### 三维点云浏览

电脑预览截图。展示本地点云的全图取景，以及缩放、视角、地面淡化和拓扑参考入口。

![三维点云浏览](controller/docs/screenshots/point-cloud.png)

### 选点与巡检路线草稿

G11 真机调试截图。三个采样点按加入顺序连成路线草稿，右侧显示所选点的 XYZ。

![选点与巡检路线草稿](controller/docs/screenshots/route-draft.png)

## 目录

| 路径 | 内容 |
| --- | --- |
| [controller/lvgl](controller/lvgl/) | G11 界面、点云、输入适配、字体，以及电脑预览和原生测试 |
| [controller/netbridge](controller/netbridge/) | 团队 NetBridge 0.8.0 的 C/C++ 适配和诊断工具 |
| [controller/tools](controller/tools/) | SDK 集成、ARM 构建、启动和地图预处理脚本 |
| [controller/docs](controller/docs/) | 点云使用、通信配置和上机说明 |

## 电脑预览

在 Linux 或 WSL 中准备 C 编译器、CMake、pkg-config 和 SDL2 开发库，并将 [G11 厂商 SDK](https://gitee.com/quanzhou-yunzhuo/g11) 检出到仓库旁边的 `g11-sdk/`。项目使用的 SDK 基线提交为 `b3917ed3c3a0eef0afc6548ba6a00cffc61d2293`。

在仓库根目录运行下面的命令。

```bash
bash controller/tools/run-g11-native-preview.sh --rebuild
```

预览默认从同级资产目录读取 `../assets/maps/1118_topology/controller/cloud.gcp`。如需打开其他地图，在启动前将 `GCS_CLOUD_PATH` 设为对应的 `cloud.gcp`。地图预览文件、拓扑和地面淡化数据由团队单独提供。

## 构建与上机

构建 G11 程序还需厂商 ARMv7 hard-float GCC 8.2.1 工具链。工具链可按仓库默认目录放置，或通过环境变量 `G11_TOOLCHAIN` 指定目录。构建完成后，程序和开机入口脚本位于 `controller/dist/g11/`。

```bash
python3 controller/tools/prepare_g11_sdk.py --sdk ../g11-sdk
bash controller/tools/build-g11-native.sh
```

- **G11 操作。** 已配置自定义启动入口的遥控器，开机后点右下角 **start** 进入第一视角，点顶部 **点云** 查看地图。应用异常退出时，原厂监控可恢复原厂界面。[上机、回退与通信配置](controller/docs/g11-netbridge-v080.md)
- **地图。** 把 `cloud.gcp` 和对应的 `cloud.gcp.topo`、`cloud.gcp.ground` 放在同一目录。后两个文件分别提供拓扑参考和地面淡化。完整 PCD 导出使用团队完整地面站仓库中的点云解析模块。[地图格式和交互说明](controller/docs/g11-pointcloud.md)
- **通信。** 开启现场遥测或实时点云时，另行准备团队 NetBridge 0.8.0 源码、目标架构依赖库和现场配置。按原生适配说明构建 ARM 通信库。[NetBridge 构建说明](controller/netbridge/README.md)

仓库提供项目源码和构建脚本。厂商 SDK、ARM 工具链、固件、完整地图、现场配置及凭证分别管理。已打包的源码可从 [Releases](https://github.com/lebulangshiwo/g11-groundstation/releases) 下载。
