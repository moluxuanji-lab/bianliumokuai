# 模块测试

测试按固件模块组织，每个目录包含独立的 `CMakeLists.txt`、`prj.conf` 和 `src/`：

- `message/`：统一消息编解码
- `router/`：六口路由内核
- `run_led/`：PE10/D6 运行灯状态、时序与错误处理（实板验收步骤见 `../docs/BRINGUP.md`）

新增测试时使用模块名作为目录名，不使用里程碑或阶段编号。测试源不绑定固定仿真平台。涉及硬件输出和电气行为的验证，以当前提交在 `bianliu_comm_f765vg` 实板上的结果为准。
`run_led/boards/bianliu_comm_f765vg.conf` 启用实板 RTT Ztest 输出；该测试使用 `led_fake` 验证模块调度，PE10 电气行为仍须实板实测。

## CI 模块测试

GitHub Actions 的 `Firmware build` 在编译 STM32 固件前用 Zephyr 4.5.1 的 `native_sim/native/64` 运行两个模块。在 `Run message and six-port router Ztests` 步骤中展开对应模块可查看逐例结果。任一模块构建失败、执行失败、运行超过 60 秒、没有通过的用例或缺少成功结束标志，都会使检查失败。仿真只验证软件逻辑，真实接口和实板验收仍需另行记录。

在已安装主机编译工具、设备树编译器及 Zephyr Python 依赖的 Linux 环境，从工程根目录执行以下命令可复现测试。`ZEPHYR_BASE` 指向已完成 `west update` 的 Zephyr 源码目录。

```bash
(
  set -e
  export ZEPHYR_TOOLCHAIN_VARIANT=host PYTHONDONTWRITEBYTECODE=1
  for module in message router; do
    west build -b native_sim/native/64 -d "build/ztest/$module" "tests/$module"
    timeout 60s "build/ztest/$module/zephyr/zephyr.exe"
  done
)
```

## 工具测试

开发工具与发布脚本的离线回归测试位于 `tools/test_*.py`，通过 `python tools/dev.py test` 运行。
