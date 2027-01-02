# 变流模块通讯板上位机原型设计说明

> [!IMPORTANT]
> 本原型（[index.html](file:///c:/Users/Administrator/Project/FireSystem/bianliumokuai/prototype/index.html)）为**完全自包含的离线交互式 HTML 原型**，内置真实字节级协议编解码与全周期仿真状态机。**所有连接、收发计数、存储操作、OTA 流程与自检结果均为仿真数据（SIMULATED），不得表述为真实接口或实板验收通过。**

## 1. 快速预览

- 直接用任意现代浏览器（Edge / Chrome / Firefox）双击打开 [index.html](file:///c:/Users/Administrator/Project/FireSystem/bianliumokuai/prototype/index.html)（`file://` 协议即开即用）。
- **零外部依赖**：不包含任何 CDN 样式、在线字体或外部 JS；所有图标、拓扑与图表均使用内联 SVG。
- **原型基于已移除的 ElaWidgetTools 编写**：本原型用于交互与架构评审；第 2、3、5 节中的组件与路径为历史映射记录。`desktop/` 现已改用 calvinhxx/Fluent-Qt（见 `desktop/UPSTREAM.md`），定稿迁移时应以 Fluent-Qt 控件重新映射。

## 2. 视觉系统（1:1 对齐 `ElaWidgetTools`）

原型浅色 / 深色双主题色表精确提取自 [ElaThemePrivate.cpp](file:///c:/Users/Administrator/Project/FireSystem/bianliumokuai/desktop/third_party/ElaWidgetTools/ElaWidgetTools/private/ElaThemePrivate.cpp)，点击右上角月亮/太阳图标可实时切换：

| 语义角色 | Light (`ElaThemeType::Light`) | Dark (`ElaThemeType::Dark`) |
| --- | --- | --- |
| 窗口底色 | `#F3F3F3` | `#202020` |
| 浮层 / 对话框 | `#F9F9F9` | `#2C2C2C` |
| 卡片内容层 | `rgba(255,255,255,0.78)` | `rgba(255,255,255,0.05)` |
| 统一强调色 | `#0067C0` | `#60CDFF` |
| 成功 / 警告 / 错误 | `#0F7B0F` / `#9D5D00` / `#C42B1C` | `#6CCB5F` / `#FCE100` / `#FF99A4` |

## 3. 信息架构与 8 大核心页面

窗口壳层对应 `ElaWindow`：`ElaAppBar`（连接控制、D6 PE10 五态实时指示灯、自动流量开关、主题切换）+ 可折叠 `ElaNavigationBar` + 内容区 + `ElaStatusBar`（活动端口数、累计扇出、告警、uptime、对时状态）。

| 页面 | 核心功能 | 关键交互与亮点 |
| --- | --- | --- |
| **总览与拓扑** | KPI 总览、六口双向扇出拓扑、事件流、场景快捷工坊 | 动态 SVG 发光粒子演示跨侧扇出（同侧隔离）；点击节点弹出端口快检；一键注入 USB 过流、PHY 断链、CAN2 Bus-Off、对时、软复位 |
| **路由与统计** | 六口控制矩阵、NVS 掩码对比、路由计数与链路计数 | 实时对比 RAM vs NVS 位图；支持 `usb power on` 安全确认、`config save/load/defaults`、14 项路由统计与 9 项链路统计、吞吐趋势图及 CSV 导出 |
| **统一消息调试** | 报文构造、UDP/USB/CAN/RS485 编码透视、逆向解码、抓包表 | 内置真实 `CRC-16/CCITT-FALSE` 与 `CRC-16/MODBUS`；内置全部 4 组黄金向量与异常注入（坏 CRC、保留 ID、超时）；1 Hz 周期发包 |
| **存储与文件** | 内外 Flash 分区可视化、双 LittleFS 卷维护、MCUmgr FS 浏览器 | 可视化 1 MiB 内部 + 32 MiB 外部布局；实现 `storage log on` 锁定 `/lfs/log` 格式化（须复位解锁）、`ERASE` 确认、文件上传校验与 OTA 互斥锁 |
| **参数配置 (NVS)** | SRS DR-005 全部 8 组参数表单与实时校验 | 明确标注 `[M5 NVS 已持久化]` vs `[SRS 规划]`；端口冲突、地址范围（1–247）、RFC 5737 生产提醒、导出 JSON |
| **固件升级 (OTA)** | MCUboot 384 KiB 双槽 direct-XIP 4 步升级向导 | 支持合法签名 / 篡改签名 / 超 384 KiB 越界演示包；上传期间 D6 双闪并锁定回放上传；完整演示验签拒启与失败自动回滚 |
| **维护终端 (Shell)** | RTT Ch0 / Telnet 23 仿真终端与快捷命令面板 | 输出格式对齐 `firmware/src/shell.c` 与 `storage_shell.c`；支持 ↑↓ 历史、Tab 补全、实时异步日志流、导出终端记录 |
| **自检与硬件资源** | 9 项动态自检、线程栈水位/WDT、SRAM/Flash 快照、引脚速查 | 根据当前仿真状态真实输出 PASS/WARN/FAIL；导出 Markdown 自检报告；按接口筛选 LQFP100 核心引脚及硬件注意事项 |

## 4. 固件阶段边界矩阵（M0–M5 vs SRS M6+）

| 能力 | 归属阶段 | 原型处理方式 |
| --- | --- | --- |
| 统一消息编解码与六口路由核 | M0（已实现） | 真实字节算法 + 严格同侧隔离/队列满丢新/代次失效仿真 |
| IPv4 UDP 4242 ↔ CAN3 (`0x4xx/0x5xx`) | M1（已实现） | 完整 A/B 帧与载荷分片、链路 CRC 计算 |
| USB CDC-ACM + PC6/PC7 供电保护 | M2（已实现） | 上电默认关 VBUS；过流立即拉低 PC7 并锁死至系统复位 |
| CAN1 / CAN2 / CAN3 三路独立实例 | M3（已实现） | 独立 TX 队列/过滤器信息、TEC/REC 与 ABOM 恢复演示 |
| USART1 RS485 (`0x64` ADU + PD8 DE) | M4（已实现） | 19200/8N1 真实双层 CRC 与空中传输时间估算 |
| W25Q256 SPI3 / NVS `comm/route` / 双 LittleFS | M5（已实现） | 开关持久化、独立挂载状态、`log_started` 格式化锁 |
| MCUmgr FS / OTA / Telnet 23 / 对时 `0x0001` / WDT | SRS V1.0（M6+ 规划） | 界面显著标注“规划/仿真”，完整验证交互闭环 |

## 5. `desktop/` Qt 6 + `ElaWidgetTools` 控件 1-to-1 映射表

所有控件名均来自仓库现有 `desktop/third_party/ElaWidgetTools/ElaWidgetTools/Ela*.h`：

| 原型界面元素 | 对应 ElaWidgetTools / Qt 类 | 说明 |
| --- | --- | --- |
| 主窗口壳层 | `ElaWindow` | 启用侧边导航与自定义标题栏 |
| 顶部标题栏 / 按钮 | `ElaAppBar` / `ElaToolButton` / `ElaIconButton` | 放置连接状态、D6 LED 自绘控件、主题切换 |
| 左侧可折叠导航 | `ElaNavigationBar` | 按“核心业务 / 存储与维护”分组添加 8 个 `ElaScrollPage` |
| 底部状态栏 | `ElaStatusBar` | 显示连接、可用端口、uptime 与告警入口 |
| 页面容器与分组卡片 | `ElaScrollPage` / `ElaScrollPageArea` | WinUI 3 半透明圆角卡片 |
| 页签切换 | `ElaPivot` + `QStackedWidget` | 路由/链路计数、多链路编码视图、双 FS 卷 |
| 表单与开关控件 | `ElaLineEdit` / `ElaComboBox` / `ElaSpinBox` / `ElaToggleSwitch` / `ElaCheckBox` | 参数配置、报文构造、端口使能 |
| 操作按钮 | `ElaPushButton` / `ElaToggleButton` | 主操作强调色与普通操作按钮 |
| 表格视图 | `ElaTableView` + `QAbstractTableModel` | 端口矩阵、统计、抓包、文件列表、引脚表 |
| 进度条 / 提示文本 | `ElaProgressBar` / `ElaText` / `ElaToolTip` | TX 队列、OTA 上传进度、卷容量、D6 提示 |
| 终端 / 载荷编辑 | `ElaPlainTextEdit` | 等宽字体，配合命令输入与历史队列 |
| 右上角通知条 | `ElaMessageBar` | Success / Warning / Error / Information 通知 |
| 高危操作确认弹窗 | `ElaContentDialog` | `usb power on`、`format ERASE`、`reset` |
| 主题切换 | `ElaTheme` (`eTheme->setThemeMode`) | 一键切换 `Light` / `Dark` |
| 拓扑图 / 吞吐曲线 | `QGraphicsView` / 自绘 `QWidget` (`QPainter`) | 跨侧扇出动画与实时吞吐折线 |

## 6. 后续迁入 `desktop/src/` 的后端分层建议

为确保原型交互无痛对接真实 STM32F765VGT6 通讯板，建议在 `desktop/src/` 下保持以下接口分层（核心业务与界面解耦）：

1. **`core/UnifiedCodec.{h,cpp}`**：按 [PROTOCOL_AND_ROUTER.md](file:///c:/Users/Administrator/Project/FireSystem/bianliumokuai/docs/PROTOCOL_AND_ROUTER.md) 移植原型中的 `ProtocolEngine`（统一消息、CAN 分片、RS485 ADU、两套 CRC 单元测试）。
2. **`transport/ICommTransport.h`**：抽象连接生命周期与收发信号，派生：
   - `SimBoardTransport`（直接对应本原型仿真引擎，用于无实板 CI 与 UI 演示）
   - `UdpBusinessTransport`（`QUdpSocket`，绑定 `192.0.2.2:4242` 对接板端 `192.0.2.1:4242`）
   - `ShellClient`（Telnet 23 / 外部 J-Link RTT 桥接）
   - `McuMgrClient`（SMP UDP 1337，OS / IMG / FS 组）
3. **`model/RouterMonitorModel.{h,cpp}`**：统一缓存 6 口状态、统计快照与告警事件，驱动总览拓扑、统计表和抓包追踪视图。
4. **`ui/pages/*Page.{h,cpp}`**：8 个 `ElaScrollPage` 页面，仅通过信号槽绑定 Model 与 Transport。

## 7. 已校验的内置黄金向量

原型 `<script>` 中的 `ProtocolEngine` 已通过以下基准向量自动化校验：

- `CRC-16/CCITT-FALSE("123456789") = 0x29B1`
- `CRC-16/MODBUS("123456789") = 0x4B37`
- 空载荷（`ID=0x0100, flags=0`）：`01 00 01 00 00 00 01 00 00 7C 00`
- 黄金向量（`ID=0x1234, flags=1, payload=00 7F 80 FF`）：`01 01 12 34 00 00 01 00 04 5B 0C 00 7F 80 FF`
- CAN 黄金向量（`token=0xA5`）：
  - `400#01011234000403A5`
  - `401#3BEFA50000000000`
  - `402#007F80FF00000000`
- RS485 黄金向量（`addr=0x02, token=0xA5`）：`02 64 A5 01 01 12 34 00 00 01 00 04 5B 0C 00 7F 80 FF 0D 16`
