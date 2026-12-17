# RR 与实时节拍串联调试

在仓库根目录执行：

```bash
cmake -S . -B build
cmake --build build -j
./build/OSDesign --rr
```

使用 `--rr` 启动后自动加载 `programFiles` 列出的 5 个文件。文件列表见 [Demo.cpp](../src/scenarios/Demo.cpp)。
不带参数启动时进入交互界面。CMake 提供 `examples` 的绝对路径。
每个文件创建一个进程，全部在 `t=0` 按列表顺序进入就绪队列：

| 文件 | 覆盖场景 |
| --- | --- |
| `fcfs_cpu.txt` | 连续计算 6 tick，时间片到期后重新排队执行退出指令 |
| `fcfs_io.txt` | 计算、I/O 阻塞、恢复计算 |
| `fcfs_read.txt` | 首条指令为 READ，单设备排队 |
| `fcfs_yield.txt` | 主动让出 CPU，重新排到就绪队尾 |
| `fcfs_mixed.txt` | 多次阻塞、空闲等待、YIELD、非零退出码 |

COMPUTE、ACCESS、WRITE、JUMP、P、V 或 CPU 空闲推进全局时钟；每 tick 同时为单个 I/O 设备的队首请求服务一次。
I/O 提交、YIELD、EXIT 和调度不消耗 tick，唤醒不抢占当前进程。
每 tick 等待 100 ms 真实时间，RR 默认时间片为 6 tick。节拍间隔由 `CLOCK::tickInterval` 配置，时间片由 `Core::timeQuantum` 配置。节拍定义见 [CLOCK.h](../include/kernel/core/CLOCK.h)。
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
加上读写和释放锁的指令，临界区的执行时间超过 6 tick。持锁者被抢占后，另一个进程可执行 `P 0` 并进入锁等待。

日志中可观察：

- `JUMP target=0 loops=...`：实际执行循环跳转。
- `RUNNING → BLOCK semaphore=mutex`：竞争互斥锁失败。
- `BLOCK → READY semaphore=mutex`：释放锁后唤醒等待者。
- `semaphore=full/empty`：等待数据或空位。

约 46 秒完成。最后校验读写序列、双方循环次数、三种等待是否发生，以及信号量是否恢复到
`mutex=1 full=0 empty=2`；汇总中的 `mutex_waits` 是实际因竞争锁而阻塞的次数。

## 模拟磁盘中的多进程测试

重新启动交互界面，在活动监视器按 `r` 暂停，按 `Alt+3` 打开终端。按顺序运行两个文件，每次 `run` 都会创建一个独立进程。

```text
run /examples/multi_cpu.txt
run /examples/multi_io.txt
tick 20
ps
```

- `multi_cpu.txt` 的主线程建立两个计算线程。三个用户线程共用两个内核线程，两个子线程分别执行三轮计算并在共享区下标 10 写入和读回 101。
- `multi_io.txt` 的主线程计算，子线程每轮先等待 8 个 I/O tick，再在同一位置写入和读回 202。

两个程序都用 `P 0` 和 `V 0` 保护写入至读回的过程。默认 RR 设置下，第 20 拍可在进程表中看到两个进程分别有 3 个和 2 个线程。再输入 `tick 100`、`tick 80` 和 `ps`，两者都已结束，线程数和主存占用都归零，累计 CPU 时间分别为 112 和 47 tick。
