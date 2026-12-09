# RR 与实时节拍串联调试

在仓库根目录执行：

```bash
cmake -S . -B build
cmake --build build -j
./build/OSDesign --rr
```

使用 `--rr` 启动后自动加载 `programFiles` 列出的 5 个文件。文件列表见 [Demo.cpp](../src/scenarios/Demo.cpp)。
直接启动时也运行 RR 演示。CMake 提供 `examples` 的绝对路径。
每个文件创建一个进程，全部在 `t=0` 按列表顺序进入就绪队列：

| 文件 | 覆盖场景 |
| --- | --- |
| `fcfs_cpu.txt` | 连续计算指令，抢占后恢复剩余进度 |
| `fcfs_io.txt` | 计算、I/O 阻塞、恢复计算 |
| `fcfs_read.txt` | 首条指令为 READ，单设备排队 |
| `fcfs_yield.txt` | 主动让出 CPU，重新排到就绪队尾 |
| `fcfs_mixed.txt` | 多次阻塞、空闲等待、YIELD、非零退出码 |

COMPUTE、ACCESS、WRITE、JUMP、P、V 或 CPU 空闲推进全局时钟；每 tick 同时为单个 I/O 设备的队首请求服务一次。
I/O 提交、YIELD、EXIT 和调度不消耗 tick，唤醒不抢占当前进程。
每 tick 等待 100 ms 真实时间，RR 时间片为 5 tick。节拍间隔由 `CLOCK::tickInterval` 配置，时间片由 `Core::timeQuantum` 配置。节拍定义见 [CLOCK.h](../include/kernel/core/CLOCK.h)。
文件末尾未写 EXIT 时按 `EXIT 0` 处理。进程退出码记录在日志中，模拟程序成功完成返回 0。

预期汇总：

```text
SUMMARY finished=5 CPU=16 elapsed=17 idle=1 ready=0 blocked=0
```

需要更换测试程序或顺序时，修改 `Demo.cpp` 的 `programFiles` 列表后重新编译。
执行 `./build/OSDesign --rr` 可观察调度顺序、唤醒时刻和运行汇总。

## 带 JUMP 循环和互斥竞争的生产者—消费者

```bash
./build/OSDesign --producer-consumer
```

在 IDE 中调试时同样传入 `--producer-consumer`。演示加载 `consumer.txt` 和 `producer.txt`，
各创建一个进程。信号量编号为
`0=mutex`、`1=full`、`2=empty`，初值分别为 `1、0、2`。
缓冲区使用 `Dram::buffer[0]` 和 `[1]` 两个槽位，双方都按 0、1 的顺序读写。

两个 txt 都通过 `JUMP 0` 从头循环，每次循环处理两个槽位。主程序记录各进程实际执行的
JUMP 次数，第十次跳转后注入 EXIT，因此双方各完成 20 次读写。txt 本身是无限循环程序，
20 次的结束条件由演示程序提供，不改变 JUMP 的语义。

容量为 1 且只有一对生产者/消费者时，empty/full 已经限制了双方进入临界区的时机，
通常看不到 mutex 阻塞。这里使用容量 2，并在持有 mutex 时执行 `COMPUTE 6`，
超过 5 tick 的时间片，使另一个进程能在持锁者被抢占后尝试 `P 0`，展示真实的锁等待。

日志中可观察：

- `JUMP target=0 loops=...`：实际执行循环跳转。
- `RUNNING → BLOCK semaphore=mutex`：竞争互斥锁失败。
- `BLOCK → READY semaphore=mutex`：释放锁后唤醒等待者。
- `semaphore=full/empty`：等待数据或空位。

约 46 秒完成。最后校验读写序列、双方循环次数、三种等待是否发生，以及信号量是否恢复到
`mutex=1 full=0 empty=2`；汇总中的 `mutex_waits` 是实际因竞争锁而阻塞的次数。
