# RR 与实时节拍串联调试

在仓库根目录执行：

```bash
cmake -S . -B build
cmake --build build -j
./build/OSDesign
```

启动后自动加载 `programFiles` 列出的 5 个文件，无需启动参数。文件列表见 [Demo.cpp](../src/scenarios/Demo.cpp)。
CMake 提供 `examples` 的绝对路径，也可以直接在 IDE 中运行。
每个文件创建一个进程，全部在 `t=0` 按列表顺序进入就绪队列：

| 文件 | 覆盖场景 |
| --- | --- |
| `fcfs_cpu.txt` | 连续计算指令，抢占后恢复剩余进度 |
| `fcfs_io.txt` | 计算、I/O 阻塞、恢复计算 |
| `fcfs_read.txt` | 首条指令为 READ，单设备排队 |
| `fcfs_yield.txt` | 主动让出 CPU，重新排到就绪队尾 |
| `fcfs_mixed.txt` | 多次阻塞、空闲等待、YIELD、非零退出码 |

COMPUTE、ACCESS、WRITE 或 CPU 空闲推进全局时钟；每 tick 同时为单个 I/O 设备的队首请求服务一次。
I/O 提交、YIELD、EXIT 和调度不消耗 tick，唤醒不抢占当前进程。
每 tick 等待 100 ms 真实时间，RR 时间片为 5 tick。节拍间隔由 `CLOCK::tickInterval` 配置，时间片由 `Core::timeQuantum` 配置。节拍定义见 [CLOCK.h](../include/kernel/core/CLOCK.h)。
文件末尾未写 EXIT 时按 `EXIT 0` 处理。进程退出码记录在日志中，模拟程序成功完成返回 0。

预期汇总：

```text
SUMMARY finished=5 CPU=16 elapsed=17 idle=1 ready=0 blocked=0
```

需要更换测试程序或顺序时，修改 `Demo.cpp` 的 `programFiles` 列表后重新编译。
执行 `./build/OSDesign` 可观察调度顺序、唤醒时刻和运行汇总。
