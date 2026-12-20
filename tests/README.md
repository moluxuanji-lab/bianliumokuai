# 模块测试

测试按固件模块组织，每个目录包含独立的 `CMakeLists.txt`、`prj.conf`、`tests.yaml` 和 `src/`：

- `message/`：统一消息编解码
- `router/`：六口路由内核

新增测试时使用模块名作为目录名，不使用里程碑或阶段编号。`tests.yaml` 是 twister 发现测试的依据；缺少它时 twister 会输出 “No testsuites found” 并以 0 退出，所以新模块必须带上，`tools/test_repo_contract.py` 会检查。

## 运行

在仓库根目录执行：

```powershell
python tools/dev.py test-firmware
```

该命令通过 twister 在 `qemu_x86` 上构建并运行全部模块测试，报告保存在 `build/twister-out/`。各测试目录的 `CMakeLists.txt` 把 Zephyr 的工具链能力缓存重定向到 `build/test-cache/`，配置测试不会写入只读的 Zephyr 工作区。CI 执行同一条命令。

twister 在 PATH 上找不到 QEMU 时只编译测试，并且仍以 0 退出。为了避免这种“通过但什么都没跑”的结果，该命令会核对 `build/twister-out/twister.json`：两套用例必须都实际执行，且每个用例都通过，否则命令失败。

在 Linux（CI）上两套用例几秒内跑完。Windows 上 twister 逐字节读取 QEMU 控制台，两套用例合计约 8 KiB 的输出要两分钟左右才能读完，因此 `tools/dev.py` 在 Windows 上让用例串行执行并放宽超时；用例本身在 QEMU 中不到三秒结束。需要快速反复运行单个模块时，可以直接构建并运行它，输出即时打印到终端（先按 `Ctrl-A`、再按 `X` 退出 QEMU）：

```powershell
west build -b qemu_x86 -s tests/router -d build/zr-router
west build -d build/zr-router -t run
```

`build/twister-out/`、`build/test-cache/` 和 `build/zr-*` 都是可随时删除的本地产物，已由 `.gitignore` 忽略。

测试构建会打出几条 Zephyr 自带的告警：`qemu_x86` 板级设备树中 `sim_flash` 分区写法的 dtc 告警，以及 QEMU 没有真随机源时启用的 `TEST_RANDOM_GENERATOR` 的“不安全”提示。它们来自 Zephyr 的板级文件和 Kconfig，与被测代码无关；固件的目标板构建没有任何告警。

这是仿真结果，不是实板验收；实板验收按 `.github/CONTRIBUTING.md` 单独记录。

## 覆盖范围

- `router`（16 个用例）：六种来源 × 两种侧向的全部路径、来源内顺序与复制所有权、入口满与目的队列满、禁用与 readiness 丢失时的清理和代次失效、统计口径、保留 ID、参数校验与未初始化时的 `-EACCES`，以及两个来源线程并发提交时各来源内部顺序保持。
- `message`（9 个用例）：帧编解码、CRC 向量与各类非法输入。

测试钩子 `comm_router_test_reset()`/`comm_router_test_resume()` 只在 `CONFIG_ZTEST` 下编译，声明在 `firmware/include/router_test.h`。

开发工具与发布脚本的离线回归测试位于 `tools/test_*.py`，通过 `python tools/dev.py test` 运行。
