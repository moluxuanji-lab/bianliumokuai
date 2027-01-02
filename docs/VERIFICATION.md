# 验证记录

日期：2027-01-02。版本：0.1.0。Zephyr 4.5.1、SDK 1.0.1、GNU Arm 14.3.0，Windows 原生构建。

本次 RTT 修复基于最新 `main` `2242f417accbe754d0c56ddea374feabeac1f701`，仅增加 RTT 配置并更新验收文档；当前 PR 提交的构建与实板证据见下节。其后的 `2027-01-01 基线记录` 保留为 board/BSP 与既有接口的历史证据。

## 2027-01-02 RTT DTCM 修复验证

- 根因：旧配置 `CONFIG_SEGGER_RTT_SECTION_CUSTOM=y` 把 RTT 控制块与上下行环放在可缓存写回 SRAM0，D-Cache 开启且无 cache 维护，主机与 CPU 共享 cache line；同时 1024 B 上行环在 Shell 突发输出下会丢写入。调查对照记录保存在本地未跟踪目录 `build/rtt-investigation/`，不提交进分支。
- 修复：`firmware/prj.conf` 增加 `CONFIG_SEGGER_RTT_SECTION_DTCM=y`、`CONFIG_SEGGER_RTT_BUFFER_SIZE_UP=4096`；下行环保持 16 B。构建成功且实际检查 warning 0 行；`.config` 同时确认 `CONFIG_DCACHE=y`、DTCM 分段和上行 4096 B。
- 当前基于 `main` `2242f417...` 的产物：BIN 64,872 B，SHA-256 `01DF34DC5878A9A7BFD75E876109BACF00BF0CC77C660ED746EC9B0619AC11E6`；HEX SHA-256 `8C35FCB2C4E6BAC8CC2D1561944088554BF933AE04898DE917D5C8530026B0D8`。ELF `size`：text 60,220 / data 4,644 / bss 133,143，静态 RAM 137,787 B；FLASH/RAM 仍在 384/256 KiB 预算内。相对 main 既有 60,600 B/134,723 B 基线，BIN 增加 4,272 B、静态 RAM 增加 3,064 B。
- map/ELF：`.dtcm_data @ 0x20000000` 共 4,280 B；`_acDownBuffer=0x20000000`（16 B）、`_acUpBuffer=0x20000010`（4096 B）、`_SEGGER_RTT=0x20001010`（168 B）。D-Cache/I-Cache 保持开启，RTT 全部位于非缓存 DTCM。
- J-Link Commander V10.12/SWD 1000 kHz 在 STM32F765VG 上执行 `loadfile`，Program & Verify 通过；独立 `savebin` 回读 64,872 B，SHA-256 与 BIN 一致。未写 option bytes。
- 实板 RTT 回归：完整执行 4 轮 `version`、`status`、`route status`、`route stats`、`kernel thread stacks`、`route enable usb off`、`route status`、`route enable usb on`、`route status`。目标侧四轮均完整：`status` 六口 `enabled=1 ready=0 tx_queue=0/16`；`route stats` 完整 989 字符且 `tx_enqueued=0` 等计数为零；`kernel thread stacks` 含 `comm_router`；off 后仅 USB `enabled=0 ready=0`，on 后恢复 `enabled=1 ready=0`。
- 采集交叉核对：上述轮次中 3 轮 JLinkRTTLogger 文件完整匹配全部 9 条响应；1 轮 Logger 文件漏掉 `status`、`route stats`、`kernel thread stacks` 的部分内容，但同轮 `savebin` 转储目标 `_acUpBuffer` 含全部响应、提示符与正确回显，后续 off/on 也执行成功。另一次首次探测同样出现 Logger 漏 `status`，目标 RAM 中存在完整六口状态。结论为固件侧缓存一致性/缓冲丢失已修复；JLinkRTTLogger V10.12 的缓冲、强制结束和捕获误差仍须用目标 RAM 交叉核对，不能单独据此判固件失败。
- USB 关闭后复位再查询：`status` 恢复 `usb enabled=1 ready=0`，其余五口 enabled=1；复位后的完整 9 条回归也通过。
- `python tools/dev.py test`：当前 main 基线 109 项通过、2 项 Windows symlink 限制跳过，退出 0。本 PR 不修改桌面端，桌面测试不适用。
## 2027-01-01 基线执行记录

- STM32F765VG 目标镜像构建成功，设备树/Kconfig 无错误或配置警告。目标启用 MPU 硬件栈保护。
- 开发 BIN 60,600 B；静态 RAM 134,723 B（text 60,220 / data 364 / bss 134,359），均小于 384/256 KiB 预算。CI `zephyr.bin` SHA-256 为 `597226A996230E904F1526B37E9C074F36649C71E2A8B2A57BB8B817D0F3DA38`，`zephyr.hex` SHA-256 为 `B2A803BE34C3536C57DE9BC2A6333E6CE45587FC6348CB99DF65A592096C2BF8`。
- 已检查 Zephyr、STM32 HAL、CMSIS 和 SEGGER 的 Git 工作树均无改动。Zephyr 工作区保持只读；基线文件未修改。
- 软件回归仅使用 `native_sim/native/64`，不使用 QEMU，也不替代实板结果。精确提交的 CI #53025115838 全绿：`message` 9/9、`router` 14/14、`startup` 11/11、桌面端 `ctest` 1/1、工具脚本 50/50。`startup` 11 项覆盖正常启动与 1 Hz 周期、三个安全 GPIO 各自不可用、三个安全 GPIO 各自配置失败、D6 不可用/配置失败/写入失败，以及 Router 初始化失败后 `status`、`route status`、`route stats`、`route enable` 返回 `Router unavailable (-13)` 且 `version` 仍可响应。故障由 fake `comm_startup_io`、日志捕获后端和 Shell dummy backend 注入，不等同于实板故障注入；正常 Router 下的 Shell 输出格式仍由实板正常路径覆盖。
- 当前提交实板验收见 [BRINGUP.md](BRINGUP.md)：J-Link/SWD 对 60,600 B 镜像执行擦除、编程和 `Program & Verify`；另起只读会话以 15 段 `CPU_ReadMem`（前 14 段各 4096 B，末段为对齐读取 3264 B，实际导出范围 `0x08000000–0x0800ECB7` 共 60,600 B），未出现 `Read from flash cache`，直接回读与 CI BIN 逐字节一致。RTT 正常路径核对启动横幅、六口状态、`tx_queue`/`tx_enqueued`、栈水位和 USB 管理开关；GPIO 寄存器确认 PC7=0、PD8=0、PC6=1、PE10 约每 500 ms 翻转。`bd90a57` 的时钟、复位原因和 SWD-only 复用等完整台架记录仅作为历史证据保留，不替代当前提交复验。PR #4 已列出的外部仪表、目检与断电计时项目由维护者明确决定本轮不检，保持未验证且不阻塞；后续接口功能验收不受此决定影响。

## 可复现验证

在应用本地运行 `python tools/dev.py firmware` 可重新执行目标板编译，并在控制台输出固件大小报告和编译警告/错误；编译输出保留在 `firmware/build/primary/` 下。验证证据的归档由独立流程负责。

## 维护者明确不检项（未验证，不阻塞 PR #4）

维护者于 2027-01-01 明确不再检查 PH0 物理波形、GPIO 静态电压/上电毛刺、D6 目检、真实断电冷启动计时，以及 VCAP 电容参数/电压/纹波。以上项目未执行或数值未取得，不由本次编译或 SWD/RTT 结果推断为通过。

## 后续功能阶段

六口物理收发；CAN/RS485 分片重组；USB 运行期保护；Ethernet DMA/cache 压力；文件系统、持久化、MCUmgr/MCUboot、签名及回滚、看门狗和真实最坏栈水位验收仍按对应模块 PR 单独执行。

## 原生能力适配

目标板保留原生 MPU 栈保护；软件栈哨兵与其在 Zephyr Kconfig 中互斥，因此修订 NFR-014 为目标板优先启用硬件保护。

## 2026-12-21：PR #1（分支 `docs/review-main-28ed716`）

对象：对 `main` @ `28ed716` 的审查修复，审查报告与逐条处理状态见 [审查报告](review/2026-12-21-main-28ed716.md)。环境：Windows 10、Python 3.13、Zephyr 4.5.1、Zephyr SDK 1.0.1（GNU Arm 14.3.0），本机原生构建。

**以下全部是编译、离线回归和 QEMU 仿真结果，不是实板验收；本次改动没有做实板验收。**

| 项目 | 结果 |
| --- | --- |
| `python -B tools/dev.py test` | 54 个用例：53 通过、1 跳过（需要符号链接权限的 POSIX 用例），退出码 0 |
| `python -B tools/dev.py test-firmware` | twister 在 `qemu_x86` 上执行 2 套测试、25 个用例：25 通过、0 失败、0 错误（`router` 16、`message` 9），退出码 0。报告在 `build/twister-out/`。本机耗时约 150 s，几乎全是 Windows 上 twister 读取 QEMU 控制台的时间（见 `tests/README.md`） |
| `python -B tools/dev.py firmware-rebuild` | 删除 `firmware/build/` 后从零配置并编译：退出码 0，完整日志中没有任何含 “warning” 的行。FLASH 60,360 B（text 59,980 + data 364）≤ 384 KiB；静态 RAM 134,723 B（data 364 + bss 134,359）≤ 256 KiB |
| `.config` 对比 | 与 `28ed716` 的构建逐项比较，只有 `CONFIG_PINCTRL=y` 变为未设置（当前没有驱动使用 pinctrl），其余配置相同 |
| 只读工作区 | 上述命令执行后，`deps/zephyr`、`hal/stm32`、`hal/cmsis`、`segger` 四个仓库没有已修改或未跟踪的文件。固件与测试的工具链能力缓存分别落在 `firmware/build/workbench-cache/` 和 `build/test-cache/`。排查超时问题时曾直接运行 `west twister` 而没有设置 `PYTHONDONTWRITEBYTECODE=1`，在 `deps/zephyr/scripts/` 下写入了 38 个被 git 忽略的 `.pyc`；这些文件和因此新建的 3 个空目录已删除，原有缓存未动 |
| CI | 同一组命令由 GitHub Actions 在 Ubuntu 24.04 上执行；运行链接、实际检出 SHA 和结果记录在 PR #1 的描述里。CI 的第一次通过并不成立：twister 在 PATH 上找不到 QEMU，把两套用例标为 “Test was built only” 仍然以 0 退出，作业显示成功（[运行 50673800298](https://github.com/moluxuanji-lab/bianliumokuai/actions/runs/50673800298)）。此后 `test-firmware` 会核对 twister 报告，CI 也把 SDK 的 QEMU 加入 PATH |

### 本次覆盖的范围

- 工具回归新增：本机工具文件的读取与报错、固件测试子命令的参数、Zephyr 版本检查、告警正则、只读布局检查、版本号解析复用、Windows junction 重定向守卫、twister 报告核对（只编译、有用例失败或缺少套件都判为失败）、工作流与仓库契约的否定断言。
- 路由测试新增：来源口 readiness 丢失后旧入口消息失效、不可用来源上的 `submit_wire` 不计数、无可用目的口时 `rx_dispatched` 仍递增、端口不可用时 `submit(port, NULL)` 仍返回 `-EINVAL`、两个来源线程并发提交时各来源内部顺序保持；套件初始化前断言全部入口的 `-EACCES`。

### 尚未执行（需要实板）

实板 SWD/烧录、启动耗时、电气电平与 D6 验证；六口物理收发；CAN/RS485 分片重组；USB 运行期保护；Ethernet DMA/cache 压力；文件系统、持久化、MCUmgr/MCUboot、签名及回滚、看门狗和真实栈水位验收；路由临界区在目标板上的实际时长；PE4 空闲电平、PB3/PB4/PA15 的 JTAG 切换、上电时 GPIO hog 的毛刺。以上不由编译或仿真结果推断为通过。

## 2026-11-09 记录

日期：2026-11-09。版本：0.1.0。Zephyr 4.5.1、SDK 1.0.1、GNU Arm 14.3.0，Windows 原生构建。

### 已执行

- STM32F765VG 目标镜像构建成功，设备树/Kconfig 无错误或配置警告。目标启用 MPU 硬件栈保护。
- 开发 BIN 约 58.7 KiB；静态 RAM 约 131.6 KiB，均小于 384/256 KiB 预算。精确数字以目标构建生成的 `zephyr.bin` 与 GNU size 输出为准。
- 已检查 Zephyr、STM32 HAL、CMSIS 和 SEGGER 的 Git 工作树均无改动。原工作区没有创建应用或构建输出；基线文件为原需求/引脚表的副本。

### 可复现验证

在应用本地运行 `python tools/dev.py firmware` 可重新执行目标板编译，并在控制台输出固件大小报告和编译警告/错误；编译输出保留在 `firmware/build/primary/` 下。验证证据的归档由独立流程负责。

### 尚未执行

实板 SWD/烧录、启动耗时、电气电平与 D6 验证；六口物理收发；CAN/RS485 分片重组；USB 运行期保护；Ethernet DMA/cache 压力；文件系统、持久化、MCUmgr/MCUboot、签名及回滚、看门狗和真实栈水位验收。以上不由本次编译结果推断为通过。

### 原生能力适配

目标板保留原生 MPU 栈保护；软件栈哨兵与其在 Zephyr Kconfig 中互斥，因此修订 NFR-014 为目标板优先启用硬件保护。
