# 变流模块通讯板

基于 Zephyr 4.5.1 的独立应用。当前包含 STM32F765VG 板级启动配置、统一消息编解码、六口路由内核、PE10/D6 运行灯模块，以及固定对端 IPv4 UDP 与 CAN3 bxCAN 路由适配器。基础启动/SWD/RTT/D6 已完成实板验证；以太网与 CAN3 适配器目前仅完成编译与仿真验证，真实物理接口尚未实板验收。具体范围见 [BRINGUP.md](docs/BRINGUP.md) 与 [ethernet-can3.md](docs/feature-design/ethernet-can3.md)。

本仓库自有代码采用 GPL-3.0-or-later，覆盖 `firmware/`、`.github/`、`tests/`、`tools/`、`prototype/` 以及 `desktop/` 下除 `third_party/` 外的源码；`desktop/third_party/` 下的第三方组件以 ElaWidgetTools（MIT License）为主，个别文件（如 `qt6.natvis`）保留上游自身许可声明，其余第三方代码沿用各自目录或源文件中的许可证声明。

## 目录结构

| 路径 | 内容 |
| --- | --- |
| `docs/` | 原始需求与引脚基线、SRS 修订、功能设计文档、协议/接口说明、实板验收与状态记录 |
| `firmware/` | Zephyr 固件应用（板级定义、`src/`、`include/`、构建脚本） |
| `tests/` | 按模块组织的测试源（`message`、`router`、`startup`、`run_led`、`can_transport`、`links`） |
| `tools/` | 开发入口、构建清理、发布打包、离线报文向量工具与工具回归测试 |
| `desktop/` | Qt 上位机源码（ElaWidgetTools 空窗口工程，见 `desktop/UPSTREAM.md`） |

## 分支模型

`main` 是集成分支，始终保存最新通过验证的版本。后续改动从当前 `main` 创建分支，验证通过后合并回 `main`；未通过验证不得合并。

不在仓库内按阶段保存多份源码目录快照；`docs/` 中不同版本文档保留当时的记录。当前分支：`main`。

## 开发原则

- `%USERPROFILE%\zephyr_workspace` 整个目录只读，不修改 Zephyr、依赖模块、west manifest 或工作区设置。
- 应用、板级文件、测试、构建缓存和输出全部位于本工程；不向 Zephyr 源码树打补丁。
- 先完成最小实现并验证，再逐口、逐功能扩展。非路由功能优先使用 Zephyr 原生子系统，能力不匹配时修订 SRS。

## 构建

用 VS Code 打开仓库根目录的 `bianliumokuai.code-workspace`。它把 `firmware` 和
`../../../zephyr_workspace/zephyrproject` 分别作为应用和 West 工作区。此相对路径适用于
`%USERPROFILE%/Project/FireSystem/bianliumokuai` 的布局。两台电脑各自设置
`ZEPHYR_BASE` 和 `ZEPHYR_SDK_INSTALL_DIR`，前者应指向该 West 工作区的 `deps/zephyr`。
Qt 工具按系统盘下的 `Qt/6.12.0/mingw_64` 和 `Qt/Tools` 布局配置。

`tools/dev.py` 读取共享的 `.bianliu.json`，默认环境脚本是当前用户的
`~/.zinstaller/env.ps1`。需要单机覆盖时，在仓库根目录新建 Git 忽略的
`.bianliu.local.json`，例如 `{"envScript": "tools/custom-env.ps1"}`。
相对路径以仓库根目录为准。工具路径优先使用环境变量，其次是单机配置，再用共享配置。

现有依赖：Zephyr 4.5.1 工作区、Zephyr SDK 1.0.1、`.zinstaller` Python/主机工具。无需下载依赖。

在仓库根目录使用统一开发入口：

```powershell
python tools/dev.py doctor
python tools/dev.py init
python tools/dev.py firmware
python tools/dev.py firmware-rebuild
python tools/dev.py firmware-clean
python tools/dev.py test-firmware
python tools/dev.py test
python tools/dev.py desktop --profile Debug
python tools/dev.py desktop-rebuild --profile Debug
python tools/dev.py desktop-test --profile Debug
python tools/dev.py desktop-clean --profile Debug
```

`doctor` 打印解析到的工具路径；`init` 只检查工具和 Zephyr 版本，不生成任何文件。`test-firmware` 经 twister 在 `qemu_x86` 上运行模块测试（见 [tests/README.md](tests/README.md)），结果是仿真结果；`test` 运行 `tools/test_*.py` 的离线回归。

桌面端命令的 `--profile Debug` 和 `--profile Release` 分别对应 `desktop/CMakePresets.json` 中的 `debug` 和 `release` 预设。`--jobs` 设置构建并行度。`--profile` 和 `--jobs` 仅适用于桌面端命令。

`tools/dev.py` 支持通过 `BIANLIU_ZEPHYR_BASE`、`BIANLIU_SDK_ROOT`、`BIANLIU_ENV_SCRIPT`、`BIANLIU_QT_DIR`、`BIANLIU_CMAKE`、`BIANLIU_NINJA`、`BIANLIU_MINGW_BIN` 覆盖工具路径。本机路径也可以放在仓库根目录的 `.bianliu.local.json`（已被忽略，不提交），键为 `zephyrBase`、`sdk`、`envScript`、`qtRoot`、`qt`、`cmake`、`ninja`、`mingw`；环境变量优先于该文件，文件不是合法 JSON 对象时脚本直接报错。Windows 上给出 `envScript` 时，west 命令通过 `powershell -NoProfile -ExecutionPolicy Bypass` 在当前进程加载该脚本执行，不改变系统执行策略。固件构建由 `tools/build_firmware.py` 执行：它读取 `firmware/.vscode/settings.json` 中当前激活的 Workbench 构建配置（配置名和板名），使用与 Workbench Build 相同的 `west build` 参数和构建目录 `firmware/build/<配置名>`（默认 `firmware/build/primary`），并复用 CMakeLists 配置的 `firmware/build/workbench-cache` 缓存；因此 Workbench 点击 Build 与命令行构建共享同一构建树和产物。命令行在此基础上额外检查只读工作区布局、Zephyr 4.5.1、构建 warning（编译器、CMake、Kconfig/dtc 的任何告警行都会使构建失败）以及 BIN ≤384 KiB / 静态 RAM ≤256 KiB 预算并打印内存报告。脚本在当前进程设置 `PYTHONDONTWRITEBYTECODE=1`，应用不得放入只读 Zephyr 工作区内，脚本会拒绝该布局。脚本不注册 Workbench 应用，避免注册操作修改原工作区配置。

- `firmware/build/primary`：Workbench 与命令行共用的目标板编译目录；`firmware/build/workbench-cache` 为工具链能力缓存。

脚本只执行构建和大小检查，不复制或归档产物；归档由独立流程处理。

开发镜像从 `0x08000000` 启动，无 MCUboot、签名头或 trailer。脚本要求 BIN ≤384 KiB，静态 RAM（GNU size 的 data+bss）≤256 KiB；运行时栈峰值和最终 OTA 槽占用仍需后续验证。

## CI 与发布

`.github/workflows/build-release.yml` 在 PR、推送到 `main`、推送 `v*` 标签或手动触发时运行工具脚本回归、[消息编解码与六口路由 Ztest](tests/README.md)、STM32 固件编译和桌面端构建测试。推送 `v*` 标签且检查通过后发布 `firmware.elf`、`firmware.hex`、`firmware.bin` 与 `SHA256SUMS.txt`。本地可用 `python tools/release.py --input firmware/build/primary/zephyr --output dist --tag v0.1.0` 生成同套资产。

`.github/workflows/mirror-gitee.yml` 会在 `main` 推送、标签推送、每日定时和手动触发时把 `main` 与全部 tag 镜像到 Gitee；需要在仓库 secret 中配置 `GITEE_TOKEN`，并确保 Gitee 仓库与工作流中的目标地址一致。

## 板级状态

8 MHz HSE bypass，经 PLL M=4/N=216/P=2/Q=9 得到 216 MHz 主时钟；APB1=54 MHz，APB2=108 MHz，PLL Q=48 MHz。主 RAM 使用 384 KiB SRAM；128 KiB DTCM 保留为独立内存区域，当前版本未主动分配数据到 DTCM。

PE10/D6 高有效。PC7 为低电平关闭 VBUS；PD8 为低电平接收；两脚使用 GPIO hog，在 GPIO 驱动初始化时设为低电平，应用再次确认配置。PC6 配置为低有效过流输入。USB 电源保持关闭，因此当前版本尚未实现运行期过流中断和锁定恢复。

RTT Shell 使用通道 0，logging 经原生 Shell 日志后端输出。正常启动后（含单口适配器降级），D6 以 1 Hz 闪烁；基线初始化失败时以 4 Hz 闪烁。以太网默认使用 RFC 5737 试验地址 `192.0.2.1:4242` 与固定对端 `192.0.2.2:4242` 通信，DMA 缓冲禁用 DTCM 并使用原生 nocache SRAM 区域。

目标板使用原生 MPU 硬件栈保护。Zephyr 4.5.1 的 `STACK_SENTINEL` 依赖 `!MPU_STACK_GUARD`，二者不能同时启用；此原生限制已写入需求修订稿。

## RTT 命令

```text
version
status
links
links status
links phy
net iface
route status
route stats
route enable usb off
route enable usb on
kernel thread stacks
```

端口名固定为 `eth can1 can2 rs485 usb can3`，区分大小写。开关只保存在 RAM，复位后默认全部启用；启用不等于链路就绪。适配器按真实状态或链接状态设置 `ready`，Shell 不提供模拟就绪或业务注入命令。`links` 与 `links phy` 分别显示 ETH/CAN3 配置与物理帧/错误/超时/重启计数，以及地址 1 的 PHY ID 和链路状态；`net iface` 为 Zephyr 原生网络接口查询。`kernel thread stacks` 是 Zephyr 自带命令，按线程列出未用栈字节数，可用于 NFR-014 的栈水位读取；`route stats` 中的 `tx_enqueued` 是累计入队计数，`route status` 中的 `tx_queue` 才是当前队列深度。

## 路由接口

接口见 `firmware/include/message.h`、`firmware/include/router.h`，详细约定见 [消息与路由契约](docs/PROTOCOL_AND_ROUTER.md)。

- `comm_message_decode/encode`：严格完整帧编解码。
- `comm_router_submit/submit_wire`：验证并复制到入口队列（另有 `*_at_generation` 变体防止旧代次提交）。
- `comm_router_take_tx`：适配器非阻塞取出完整消息（另有 `comm_router_take_tx_tagged` 返回当前代次）。
- `comm_router_report_tx`：适配器报告真正发送完成或失败。
- `comm_router_set_enabled/set_ready`：管理开关及链路状态。
- `comm_router_get_snapshot`：同时查询全部状态和计数。

## 上板前与下一步

按照 [SWD/RTT 上板步骤](docs/BRINGUP.md) 验证实际硬件，再依次接入以太网↔CAN3、USB、CAN1/CAN2、RS485、存储与配置、MCUmgr/MCUboot 和健壮性功能。

原始需求和引脚表保存在 `docs/baseline`；修订稿为 `docs/SRS_V1.1.md`，落实情况与未决项见 [需求落实矩阵](docs/SCOPE.md)，各功能设计与验收计划见 [feature-design](docs/feature-design)。
