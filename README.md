# H750 手柄延迟测试仪

面向 STM32H750XBH6 的裸机 C11 工程。默认固件为 **OFFLINE**，关闭 USB Host、PA0 捕获和屏幕，PB13 只允许清低。上电检查计时器是否运行、输出锁存、保护定时器和内部事件队列。板级检查没有实测结论。连接任何设备前先读 [上板验收与缺件](docs/hardware.md)。

## 构建和测试

从仓库根目录运行。使用 Linux、Git、CMake 3.22 以上、Ninja、C11 编译器和 Python 3.9 以上。主机测试不访问网络、不需要 STM32 SDK，测试输入均是合成数据。

```sh
cmake -S . -B build/host -G Ninja
cmake --build build/host
ctest --test-dir build/host --output-on-failure
```

完整检查使用 Arm GNU、Newlib Nano 和 STM32CubeH7 v1.13.0。Debian 13 amd64 可安装构建前提 `build-essential cmake ninja-build git ca-certificates python3 curl libmpc3 libisl23 libzstd1`。如果已有 `arm-none-eabi-gcc`、`objcopy`、`nm`、`size` 及匹配的 Newlib 可跳过第一行。依赖保存在忽略目录 `.local/`。外部 SDK 可设置环境变量 `CUBE_H7` 指向已就绪的仓库根目录。

```sh
sh tools/debian-arm.sh
sh tools/fetch-cube.sh
sh tools/verify.sh
```

`debian-arm.sh` 校验四个 Debian 包后解压到工程内。`fetch-cube.sh` 固定 Cube 提交及 HAL、CMSIS Device、USB Host 子模块，首次需要联网。Git 版 SDK 在配置时复查提交。无 Git 元数据的本地 SDK 只能检查路径，需自行核对版本。`verify.sh` 读取 Git HEAD 或交付压缩包中的 REVISION，重新配置主机与 OFFLINE 两个目录，运行 CTest，交叉链接并检查向量、强中断符号、Flash 边界与校验清单。

也可直接使用 CMake。指定源码版本变更后重新配置。终端命令中的构建目录相互独立。

```sh
export PATH="$PWD/.local/deb/usr/bin:$PATH"
cmake -S . -B build/arm -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/arm.cmake
cmake --build build/arm
(cd build/arm && sha256sum -c SHA256SUMS)
```

`SANITIZE=ON UBSAN_OPTIONS=halt_on_error=1 sh tools/verify.sh` 启用主机地址与未定义行为检查。在 ptrace 沙箱内额外设置 `ASAN_OPTIONS=detect_leaks=0`。GitHub Actions 工作流通过相同脚本生成 `build/offline/`，归档名含提交和运行号。CI 只有只读仓库权限。产物包含 `h750.elf`、`h750.hex`、`h750.bin`、`h750.map`、`build.json`、`SHA256SUMS` 与上游声明。始终保留第三方声明。没有烧录或发布步骤。

## 操作与数据

- MONITOR 和 BENCH 都有硬件前置条件。前者只能监听，后者仍需先完成识别。实物条件未满足时保留 OFFLINE。无串口时可用手柄交互，屏幕输出需接入已核实的屏幕适配器。
- V2 手柄回中 200 ms 后，仅按下并松开 A1。通用 HID 需先后各确认两次 A1、A2，并在每次按下前回中。多键或错键重新识别。就绪后短按 A1 循环 100、1000、10000，默认 1000。长按至少 1.2 秒后松开，稳定回中，3 次试触发均成功才正式计数。测试中 A2 或 STOP 终止。结果页短按翻页，长按松开启动新轮。
- 可选 USART1 为 115200 8N1，以 CR 或 LF 结束。`STATUS` 包括状态、枚举阶段、端点、诊断计数和剩余栈估计。`RAW` 停测后查看最新一包原始字节、时间和成功收包间隔。`TARGET A1` 重新识别。`MODE NORMAL`、`MODE WAKE`、`MODE DEEP` 选择普通、2.5 秒、305 秒空闲组。`MODE CMD`、`MODE EDGE` 选择起点。`RUN 1`、`RUN 100`、`RUN 1000`、`RUN 10000` 只在正确角色和映射后生效。测试中只接受 `STOP` 和 `STATUS`。停测后 `DUMP CSV` 逐行导出，`STOP` 可取消导出。掉电不保存。
- 每行包含起点、触点和报告时间，单位为 10 MHz 原始刻度。带 `_us` 的列单位为微秒。无效值留空，`warmup=1` 不入统计。按下与释放各自按最近秩计算 P50、P95、P99，均值四舍五入到 0.1 µs。慢样本提示暂定为 ≥10 ms，完整参与统计。8 档直方图以 1 ms 为步长，尾档 ≥7 ms。20 档相位以 50 µs 为步长。`issued` 是已发命令，`attempts` 只对释放排除未见按下的周期。超时率分母为当侧 attempts。
- 设备版本未知时报告写 `unknown`。可用 `-DRECEIVER_FW=实际版本号` 记录经核实的版本。所有结果标记未校准。接收 DATA 的间隔不能证明 IN 令牌周期。FS 结果保留原始值，禁止外推 8 kHz 或固定扣减半帧。

## 复核一轮数据

保存从第一行 `# sha=` 开始的单轮完整输出。以下示例只产生合成数据。实际数据保留原始导出，不拼接不同轮次。

```sh
build/host/link_replay
build/host/replay dump > build/synthetic.csv
python3 tools/analyze.py build/synthetic.csv
```

`python3 tools/analyze.py run.csv --reference analyzer.csv` 要求 EDGE 组，以及独立参考文件的列 `run,trial,edge,reference_us`。每条成功且非试触发的记录须对应唯一参考行，边名称为 `press` 或 `release`。参考时长须来自同一实际按键边沿至同一 DATA 包结束点。输出报告分侧给出误差 P99 和是否在 20 µs 内。工具不会授予校准状态。验收还要复核异常、漏采、相位、队列和测量干扰。

## 源码定位

| 路径 | 功能 |
| --- | --- |
| `src/receiver.c` | 配置与受限 HID 描述符解析，帧调度，128 项 SPSC 环形队列 |
| `src/instrument.c` | 手势、会话、触发状态机、回中与异常退出 |
| `src/output.c`、`src/display.c` | 复用单向排序区，CSV，320×240 文本与直方图 |
| `board/host.c` | HAL HCD、Host Core 和自定义 HID / vendor 输入类 |
| `board/platform.c` | 时钟、TIM2 比较和捕获、TIM5 强制关断、IWDG、PB13 |
| `board/main.c`、`board/screen.c` | 裸机循环、非阻塞串口、SPI6 / BDMA 与脏行刷新 |
| `board/h750.ld` | 内部 Flash、DTCM、AXI 样本区和 SRAM4 双缓冲 |
| `tests/` | 逐帧链路回放、故障注入、长测、CSV 复算及构建门槛测试 |
