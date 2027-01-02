# 模块测试

测试按固件模块组织，每个目录包含独立的 `CMakeLists.txt`、`prj.conf` 和 `src/`，需要被 Twister 发现的套件还包含 `tests.yaml`：

- `message/`：统一消息编解码
- `router/`：六口路由内核
- `startup/`：启动故障判定、D6 模式选择与路由不可用时的 Shell 响应
- `run_led/`：PE10/D6 运行灯状态、时序与驱动错误恢复（实板验收步骤见 `../docs/BRINGUP.md`）

新增测试时使用模块名作为目录名，不使用里程碑或阶段编号。`tests.yaml` 是 Twister 发现测试的依据；缺少它时 Twister 会输出 “No testsuites found” 并以 0 退出，所以纳入 Twister 的套件必须带上，`tools/test_repo_contract.py` 会检查。测试源不绑定固定仿真平台。

`run_led` 测试使用 `led_fake` 驱动验证调度，不验证 PE10 电气波形。为避免测试改动实际运行灯引脚，`tests/run_led/boards/bianliu_comm_f765vg.overlay` 禁用板级 `status_led`，`tests/run_led/prj.conf` 设置 `CONFIG_LED_GPIO=n`；实板测试构建应核对 `.config` 与设备树。`run_led/boards/bianliu_comm_f765vg.conf` 追加实板 RTT Ztest 输出配置并启用 `CONFIG_GPIO=y`，使测试期间板级 PC7/PD8 gpio-hogs 生效，同时保持 `CONFIG_LED_GPIO=n` 不配置 PE10。

## Twister 模块测试

在仓库根目录执行：

```powershell
python tools/dev.py test-firmware
```

该命令通过 Twister 在 `qemu_x86` 上构建并运行 `message`、`router`、`startup`、`run_led` 四套模块测试，报告保存在 `build/twister-out/`。各测试目录的 `CMakeLists.txt` 把 Zephyr 的工具链能力缓存重定向到 `build/test-cache/`，配置和运行测试不会写入只读的 Zephyr 工作区。

Twister 在 PATH 上找不到 QEMU 时只编译测试，并且仍以 0 退出。为了避免这种“通过但什么都没跑”的结果，`tools/dev.py` 会对照 `testplan.json` 核对 `twister.json`：四套场景必须都实际执行，平台和 `run_id` 必须一致，计划中的每个用例都必须通过。

构建耗时取决于主机，各用例在 QEMU 内通常不到 1 秒。Windows 上 Twister 读取 QEMU 控制台较慢，四套用例会耗费数分钟，因此 `tools/dev.py` 在 Windows 上串行执行并放宽单用例超时。需要快速反复运行单个模块时，先激活 Zephyr 环境，再执行以下命令直接构建并运行（当前终端的 `PATH` 需能优先找到 SDK 中的 QEMU 和匹配的 MinGW 运行时；输出即时打印到终端，先按 `Ctrl-A`、再按 `X` 退出 QEMU）：

```powershell
$env:PYTHONDONTWRITEBYTECODE = '1'
$env:GIT_OPTIONAL_LOCKS = '0'
west build -b qemu_x86 -s tests/router -d build/zr-router
west build -d build/zr-router -t run
```

`build/twister-out/`、`build/test-cache/` 和 `build/zr-*` 都是可随时删除的本地产物，已由 `.gitignore` 忽略。

测试构建日志会记录 Zephyr 板级、配置及其调用参数产生的告警。告警数量、来源和处置按具体验证记录核对；命令成功不等于零告警。这里的 QEMU 结果只验证仿真软件逻辑，实板验收按 `.github/CONTRIBUTING.md` 单独记录。

## CI 模块测试

GitHub Actions 的 `Firmware build` 先用 Zephyr 4.5.1 的 `native_sim/native/64` 直接构建并运行四个模块。在 `Run message, router, startup and run_led Ztests` 步骤中展开对应模块可查看逐例结果。任一模块构建失败、执行失败、运行超过 60 秒、没有通过的用例或缺少成功结束标志，都会使检查失败。

在已安装主机编译工具、设备树编译器及 Zephyr Python 依赖的 Linux 环境，从工程根目录执行以下命令可复现 `native_sim` 测试。`ZEPHYR_BASE` 指向已完成 `west update` 的 Zephyr 源码目录。

```bash
(
  set -e
  export ZEPHYR_TOOLCHAIN_VARIANT=host PYTHONDONTWRITEBYTECODE=1
  for module in message router startup run_led; do
    west build -b native_sim/native/64 -d "build/ztest/$module" "tests/$module"
    timeout 60s "build/ztest/$module/zephyr/zephyr.exe"
  done
)
```

随后 CI 安装包含 ARM、x86_64 和 QEMU 的 Zephyr SDK 1.0.1，并在 `Run Twister module tests` 步骤执行 `python -B tools/dev.py test-firmware`。这一步从干净检出验证四份 `tests.yaml`、Twister 计划、真实 QEMU 执行和完整用例集，不依赖本地 `build/` 中的旧结果。

仿真只验证软件逻辑，真实接口和实板验收仍需另行记录。

## 覆盖范围

- `message`（9 个用例）：帧编解码、CRC 向量与各类非法输入。
- `router`（19 个用例）：六种来源 × 两种侧向的全部路径、来源内顺序与复制所有权、入口满与目的队列满、禁用与 readiness 丢失时的清理和代次失效、统计口径、保留 ID、参数校验与未初始化时的 `-EACCES`，以及两个来源线程交错提交时各来源内部顺序保持和失败路径的线程回收。
- `startup`（10 个用例）：正常启动选择 1 Hz 模式、三个安全 GPIO 不可用、三个安全 GPIO 配置失败、D6 初始化失败、D6 模式设置失败，以及 Router 不可用时的 4 Hz 故障模式、无 `ready` 横幅与 Shell 响应。
- `run_led`（8 个用例）：未初始化和非法模式、初始化失败与幂等、1 Hz/4 Hz 周期与重复设置、模式切换取消旧调度、驱动错误恢复与重试，以及工作周期和模式切换中的 `led_on` 失败路径。

测试钩子 `comm_router_test_reset()`/`comm_router_test_resume()` 只在 `CONFIG_ZTEST` 下编译，声明在 `firmware/include/router_test.h`；`run_led_test_reset()` 同样只在 `CONFIG_ZTEST` 下编译。

开发工具与发布脚本的离线回归测试位于 `tools/test_*.py`，通过 `python tools/dev.py test` 运行。
