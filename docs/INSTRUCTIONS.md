# 指令文件与进程启动演示

## 运行

在仓库根目录执行：

```bash
cmake -S . -B build
cmake --build build -j
./build/OSDesign examples/startup.txt
```

`examples/startup.txt` 是实际加载的指令文件：

```text
COMPUTE 3
```

它要求执行 3 个 CPU tick。本次演示只执行其中一个 tick，
观察进程进入 RUNNING 后的执行进度。

## 演示流程

命令行入口位于 `main.cpp`，演示运行逻辑位于 `src/scenarios/Demo.cpp`。

1. `Core::createProcess()` 在主存固定的 16 个 PCB 槽位中寻找 BLANK 槽位，
   分配 PID，将状态改为 CREATING。
2. 建立 `Process::pcb` 与 `PCB::process` 的双向关联。
3. `Core::loadfile()` 读取指令文件，解析并保存到 `Process::programs`。
4. 加载成功后，将 PCB 改为 READY。
5. 将 PCB 交给 `CPU::pcb`，状态改为 RUNNING。
6. 根据 PCB 的 `programCounter` 找到指令，调用 `CPU::execute()` 执行一个 tick，
   由演示入口将全局时钟推进一个 tick。

预期输出：

```text
[t=0 PID=1] BLANK → CREATING：分配主存 PCB，绑定 Process
[t=0 PID=1] CREATING → READY：已载入 1 条指令
[t=0 PID=1] READY → RUNNING：调度到 CPU
[t=1 PID=1] COMPUTE 执行 1 tick，剩余 2 tick，PC=0
SUMMARY state=RUNNING CPU=1 elapsed=1 remaining=2
```

`PC=0` 表示第一条指令尚未完成，再次执行时应继续它的剩余 2 tick。
演示在 RUNNING 状态下停止展示；宿主程序随后返回，不模拟 EXIT 或 PCB 回收，
也不进行时间片切换。

## 当前指令格式

每行一条，大写关键字，允许空白行，不支持行内注释。

| 指令 | 参数 | 当前 CPU 行为 |
| --- | --- | --- |
| `COMPUTE 3` | 正整数时钟数 | 每次执行消耗一个 CPU tick，保存剩余量 |
| `IO 3` | 正整数服务时钟数 | 记录请求时长，进入 BLOCK，返回 IO 事件 |
| `READ 2` | 正整数服务时钟数 | 与 IO 相同，模拟读取请求 |
| `YIELD` | 无 | 进入 READY，返回主动让出事件 |
| `EXIT 0` | 整数退出码 | 保存退出码，进入 END |
| `ACCESS 0` | 共享缓冲区下标 | 读取到当前 PCB 的 `lastReadValue`，消耗一个 CPU tick |
| `WRITE 0 42` | 下标、整数写入值 | 写入共享缓冲区，消耗一个 CPU tick |
| `P 2`、`V 2` | 信号量编号 0、1 或 2 | 申请或释放一个许可，申请不足时阻塞，释放时按等待顺序唤醒 |
| `PUT 11` | 一个整数值 | 写入循环缓冲区的下一空位，写指针前移，消耗一个 CPU tick |
| `GET` | 无 | 取出队首值到 `lastReadValue`，读指针前移，消耗一个 CPU tick |
| `REQUEST 1` | 正整数份数 | 申请资源；可用量不足或银行家试分配不安全时进入 BLOCK |
| `RELEASE 2` | 正整数份数 | 归还持有的资源，重试排队的请求并唤醒获批进程 |
| `SEND 1 42` | 接收 PID、整数消息 | 向 P1 投递消息；若 P1 正在等消息，直接完成它的接收 |
| `RECV` | 无 | 从本进程邮箱取出最早的消息，值存入 `lastReadValue`；空邮箱时进入 BLOCK |

在交互界面的模拟终端用 `demo system` 加载并自动运行 [task_a.txt](../examples/task_a.txt) 和 [task_b.txt](../examples/task_b.txt)。终端逐拍显示指令及实际结果，运行结束后自动停止。
这四条进程指令每次成功执行或进入等待均占 1 个 CPU tick。等待时 PC 已前进，内核交付资源或消息后从下一条继续。`inspect 1` 可查看等待原因和最近读入值。

`REQUEST` 和 `RELEASE` 只支持一种资源。自定义程序应先暂停，创建进程后用 `resource init banker 3` 初始化，再用 `resource register 1 3` 等命令按实际 PID 登记最大需求，随后开始调度。未登记、超出最大需求、归还超量或发送给无效 PID 会导致执行错误并退出。多种资源可用终端的向量命令演示。

`ACCESS` 的参数表示 `Dram::buffer` 的元素下标，不是执行时间。
例如 `ACCESS 0` 和 `ACCESS 9999` 分别表示访问当前缓冲区的首项和末项。
`ACCESS` 约定用于读取；`WRITE` 用于写入，第二操作数保存在 `Instruction::value` 中，
可以是正数、零或负数，例如 `WRITE 0 -7`。
执行时下标须为 `0～9999`。两条指令完成后推进 PC 并返回 CONTINUE，
全局时钟仍由主循环推进。读取结果随 PCB 保留，切换进程不会覆盖另一个进程的读取结果。

此启动演示要求第一条指令为 COMPUTE。其他指令的解析与 CPU 分支已存在，
但设备服务、阻塞唤醒及进程回收不在本次演示中实现。

文件路径相对于运行时工作目录。文件不存在、为空或格式错误时加载失败；
演示会报错返回，失败后的 PCB 回收留待后续实现。


## 循环缓冲区

[生产者和消费者](../examples/README.md#生产者与消费者的循环缓冲区)共用 `Dram::buffer` 的前 4 个槽位。每次读写完成后，对应指针按 `(位置 + 1) % 容量` 更新。UI 和命令行演示都从 `CPU::ringCapacity` 取得容量和 `empty` 的初始值。

- 生产者依次执行 `P 2`、`P 0`、`PUT 11`、`V 0`、`V 1`。
- 消费者依次执行 `P 1`、`P 0`、`GET`、`V 0`、`V 2`。

`P` 和 `V` 各占用 1 tick。缓冲区满时等待空位，空时等待产品。等待发生在 `P` 指令，唤醒后从下一条指令继续。执行 `PUT` 或 `GET` 时，当前线程必须已拿到相应许可和互斥锁，否则报执行错误。

`WRITE` 和 `ACCESS` 仍然直接访问共享区下标，不移动循环缓冲区指针。和生产者消费者一起运行的程序应避免直接改写下标 0～3。

## 线程指令

交互界面的 `run` 为进程建立主线程 TID 1，入口为 PC 0。所有线程共享程序，分别保存 PC、循环次数、剩余计算时间、最近读入值和等待状态。两个逻辑 CPU 在同一拍按编号顺序提交操作。

| 指令 | 效果 | CPU 时间 |
| --- | --- | --- |
| `THREAD_CREATE 6` | 从本程序第 7 条有效指令创建用户线程，空白行不计入地址 | 1 tick |
| `THREAD_JOIN 2` | 等待本进程的 TID 2 结束。若目标已结束，直接继续 | 1 tick |
| `THREAD_EXIT` | 结束当前线程，唤醒等待它的线程。执行到程序末尾效果相同 | 0 tick |
| `EXIT 0` | 结束整个进程，撤销仍在运行或等待的其他线程 | 0 tick |

TID 在进程内递增。创建线程时入口越界、等待自身或等待不存在的 TID 会导致进程执行错误。资源仍按 PID 登记，同一进程同时只能有一笔未决的资源申请。

在 [threads.txt](../examples/threads.txt) 中，主线程连续执行两次 `THREAD_CREATE 6`。两个子线程各从 `COMPUTE 60` 开始，分别执行 60 tick 后退出。主线程计算 30 tick 后，用两次 `THREAD_JOIN` 等待它们，最后执行 `EXIT 0`。三个线程合计消耗 154 个 CPU tick。两个逻辑 CPU 可以在同一个模拟 tick 内各执行 1 个 CPU tick。

控制台的 `thread add <PID> <入口地址>` 也可以创建线程。`thread yield <PID> <TID>` 让正在运行的线程让出执行权，`thread kill <PID> <TID>` 撤销指定线程。最后一个线程结束时回收进程资源，`thread list <PID>` 可在移除进程前回看已结束线程。
