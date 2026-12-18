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

## 生产者与消费者的循环缓冲区

交互界面启动时自动运行 [producer.txt](producer.txt) 和 [consumer.txt](consumer.txt)。也可以在命令行运行同一对程序。

```bash
./build/OSDesign --producer-consumer
```

生产者每轮依次执行 `PUT 11`、`PUT 22`、`PUT 33`、`PUT 44`，共 5 轮。消费者用 `GET` 取出最早进入缓冲区的产品，共 20 次。读写各有一个指针，访问顺序都是 `0 → 1 → 2 → 3 → 0`。在活动监视器下方的日志里，可以看到每次读写的槽位和数值。

| 信号量 | 初始值 | 作用 |
| --- | ---: | --- |
| `0` mutex | 1 | 两个程序用 `P 0` 和 `V 0` 保护读写及指针更新 |
| `1` full | 0 | 生产者用 `V 1` 发布产品，消费者用 `P 1` 申请产品 |
| `2` empty | 4 | 生产者用 `P 2` 申请空位，消费者用 `V 2` 归还空位 |

示例仍在持锁期间执行 `COMPUTE 6`，便于观察锁竞争。两个进程同时运行时，消费者可能在写满之前就取走产品。要观察写满阻塞，可以在启动时按 `r` 暂停，结束消费者，再单步推进。生产者写满四个槽位后会在下一条 `P 2` 阻塞。在模拟终端执行 `run /examples/consumer.txt`，继续推进，消费者取走产品并执行 `V 2` 后会唤醒生产者。

命令行演示逐次校验实际槽位和产品顺序，最后检查双方各完成 20 次读写、等待队列清空、信号量恢复到 `mutex=1 full=0 empty=4`。汇总中的 `empty_waits` 是生产者因没有空位而阻塞的次数，可以为 0。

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
