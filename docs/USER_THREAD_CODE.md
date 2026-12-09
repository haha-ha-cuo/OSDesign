# 线程机制代码实现说明

> 教材依据：第 2 章 2.5“线程的概念”、2.6“线程的实现”；对应“用户级线程的创建、调度与撤销”。
> 相关文件：[`include/kernel/process/UserThread.h`](../include/kernel/process/UserThread.h)、[`src/kernel/process/UserThread.cpp`](../src/kernel/process/UserThread.cpp)、[`tests/UserThreadTests.cpp`](../tests/UserThreadTests.cpp)。
> 外存访问部分见 [`EXTERNAL_STORAGE_CODE.md`](EXTERNAL_STORAGE_CODE.md)。

## 1. 实现目标与边界

本项目实现的是**用户级线程**，不是宿主操作系统的真实线程：

- 内核（`PCB`/`Dispatcher`）只看到一个进程；
- 线程的 TCB、程序、PC、剩余 tick 由用户态 `UserThreadScheduler` 保存；
- 线程切换通过保存/恢复上下文完成，不调用 `std::thread`；
- 线程调度与内核 `Core::RR` 不交叉：一个进程要么由 `Dispatcher` 调度，要么由线程调度器接管。

已实现：

| 能力 | 入口 |
| --- | --- |
| 线程创建、TID 分配 | `UserThreadScheduler::create` |
| 轮转调度、时间片 | `step`、`switchNext`、`quantum` |
| 主动让出 | `yield` |
| 撤销当前/非当前线程 | `kill` |
| 线程状态查询 | `threads`、`finished`、`currentTid` |
| 进程结束回写 | `finishProcessIfDone` |
| 测试/API | `UserThreadScheduler`、`UserThreadTests` |
| 测试 | `tests/UserThreadTests.cpp` |

不实现：

- 线程级阻塞/唤醒、线程 join、线程信号量；
- 线程 I/O、线程 `P/V`；
- 每个线程独立栈空间（只保存 PC、剩余 tick 和程序）；
- 内核级线程/多核并行；
- 与 `Dispatcher` 的真实混合调度。

## 2. 为什么用“TCB + 旁表”而不是改进程结构

`PCB` 属于已有的进程模块，`PCB.h` 没有线程数组，也不应该为了线程模块改坏进程状态机。因此：

- `UserThreadScheduler` 持有一个 `PCB*`，代表“线程所属进程”；
- `Thread` 是用户级 TCB，保存在调度器自己的 `threads_` 中；
- 线程结束时通过 `pcb_->state = PCB::END` 回写进程状态；
- 线程模块只依赖 `PCB`、`Process`、`CPU`、`Instruction` 的公开接口，不改已有类布局。

这对应教材“用户级线程由用户态线程库管理，内核只看到进程”的思想。

## 3. 数据结构

### 3.1 TCB

```cpp
struct Thread {
    int tid = 0;
    std::string name;
    State state = State::Ready;
    std::vector<Instruction> program;
    std::size_t pc = 0;
    int remainingTicks = 0;
    int cpuTicks = 0;
};
```

字段含义：

| 字段 | 作用 | 原因 |
| --- | --- | --- |
| `tid` | 线程标识 | 与进程 PID 区分；命令行按 TID 撤销 |
| `name` | 显示名 | 便于界面/日志 |
| `state` | Ready/Running/Finished/Killed | 用户级线程状态机 |
| `program` | 线程自己的指令序列 | 每个线程有独立 PC，不能共用进程程序 |
| `pc` | 当前执行到第几条指令 | 切换时保存/恢复 |
| `remainingTicks` | 正在执行的 COMPUTE 剩余量 | 被抢占时 COMPUTE 未完成，必须保留 |
| `cpuTicks` | 累计执行 tick | 统计/验收 |

### 3.2 调度器

```cpp
PCB* pcb_;
std::vector<Thread> threads_;
std::deque<int> ready_;
int current_ = -1;
int quantum_ = 2;
int used_ = 0;
int nextTid_ = 1;
```

- `threads_` 用 `std::vector` 保存 TCB；`ready_` 存**下标**而不是指针，避免 vector 扩容导致指针失效。
- `current_` 是当前运行线程的下标，`-1` 表示没有运行线程。
- `quantum_` 是用户级线程时间片，默认 2 tick，与 `Core::timeQuantum` 无关。
- `used_` 是当前线程已用 tick；切换时清零。
- `nextTid_` 单调递增。

## 4. 线程创建

```cpp
int create(const std::string& name, std::vector<Instruction> program)
```

创建步骤：

1. 检查 `pcb_ != nullptr`、`pcb_->process != nullptr`；
2. 进程不能已经是 `PCB::END`；
3. 程序不能为空；
4. 线程数最多 8；
5. 逐条检查指令类型；
6. 分配 TID，保存程序，加入 `threads_` 和 `ready_`；
7. 返回 TID；失败返回 `-1`。

允许的指令：

- `COMPUTE`：消耗 CPU tick；
- `JUMP`：线程内跳转；
- `ACCESS` / `WRITE`：共享缓冲区；
- `YIELD`：主动让出；
- `EXIT`：结束当前线程。

拒绝的指令：

- `IO` / `READ`：会进入内核 I/O 阻塞，线程级语义无法独立处理；
- `P` / `V`：会阻塞整个进程，容易与线程调度交叉。

为什么限制指令：当前实现是**用户级线程 + 单进程内核对象**，线程级 I/O/信号量需要额外的线程阻塞和唤醒机制；先把边界收紧，保证调度器可验证。

## 5. 调度与上下文切换

### 5.1 一次 `step`

```text
if 没有当前线程: switchNext()
if 仍然没有: 结束/置 END; return
if PC 越过程序末尾: Finished, switchNext
if 指令是 YIELD: PC++, switchNext
if 指令是 EXIT: Finished, switchNext
if 指令不允许: Killed, switchNext, return false

交换：pcb->process->programs <-> thread.program
pcb->programCounter = thread.pc
pcb->instructionRemainingTicks = thread.remainingTicks
pcb->state = RUNNING; cpu.pcb = pcb
cpu.execute(instruction)
恢复 thread.pc / remainingTicks / 程序
cpuTicks++
if used >= quantum: switchNext
if PC 越界: Finished, switchNext
finishProcessIfDone()
```

### 5.2 为什么交换程序

`CPU::execute` 内部：

- `COMPUTE` 用 `pcb->programCounter` 推进；
- `JUMP` 用 `pcb->process->programs.size()` 做边界检查。

线程有各自的程序，不能直接共用 `Process::programs`。切换前把当前线程程序临时换到 `Process::programs`，执行完再换回：

```cpp
std::swap(pcb_->process->programs, thread.program);
// CPU::execute 看到当前线程的程序
std::swap(pcb_->process->programs, thread.program);
```

这样不用复制整个 `vector`，也保持 `CPU` 的 JUMP 校验正确。

### 5.3 为什么保存 `remainingTicks`

`COMPUTE 5` 执行 2 tick 后被时间片抢占：

- `pcb->instructionRemainingTicks` 是 3；
- 下一个线程的剩余量可能是 0；
- 所以必须把当前线程的 `remainingTicks` 存回 TCB，切回来时再写回 PCB。

### 5.4 时间片

默认 quantum = 2：

- 每执行一个 CPU tick，`used_++`；
- `used_ >= quantum_` 时 `switchNext`，当前线程回 `Ready` 队尾；
- `yield` 不消耗 tick，直接切换；
- 切换后 `used_ = 0`。

这和教材的轮转调度一致，只是调度对象从进程换成线程。

## 6. 撤销与结束

```cpp
bool kill(int tid)
```

步骤：

1. 按 TID 找线程；
2. 已结束/已撤销的线程忽略；
3. 标记 `Killed`；
4. 从 `ready_` 中移除；
5. 如果撤销的是当前线程，立即 `switchNext`；
6. 如果所有线程都结束/撤销，`finishProcessIfDone` 把 `PCB` 置 `END`。

返回 `true` 表示找到并撤销；`false` 表示 TID 不存在/已结束。

自然结束：

- `PC` 越过程序末尾；
- 执行到 `EXIT`；
- 线程状态改为 `Finished`，选下一个线程；
- 所有线程结束后进程 `END`。

保留 `Killed`/`Finished` 记录是为了 `thread list` 查看最终状态，不立即从 `threads_` 删除。

## 7. 与进程/CPU 的关系

- 构造 `UserThreadScheduler(&pcb, quantum)` 时绑定进程；
- `create` 要求 `pcb->process` 已设置，并检查进程不是 END；
- `step` 临时把 `CPU::pcb` 指向该进程，执行线程指令；
- 线程全部结束/撤销后回写 `PCB::END`；
- 不移动 PCB、不修改 PCB 布局、不把线程放进 `Dispatcher`。

线程调度和进程调度是两个层次：

```text
Dispatcher / Core::RR  → 选择进程
UserThreadScheduler    → 选择该进程内的线程
CPU::execute           → 执行一条指令
```

线程调度使用独立的 `PCB`/`Process` 承载，不参与 `Dispatcher`，避免两套调度同时推进同一个 PCB。

## 8. 使用方式

当前没有单独的线程命令行；通过 `UserThreadScheduler` API 或 `UserThreadTests` 验证：

```cpp
PCB pcb{};
Process process;
process.pcb = &pcb;
pcb.process = &process;
pcb.state = PCB::RUNNING;
CPU cpu;
cpu.pcb = &pcb;

UserThreadScheduler scheduler(&pcb, 2);
int tid = scheduler.create("worker", {Instruction{Instruction::COMPUTE, 5}});
while (!scheduler.finished()) {
    scheduler.step(cpu);
}
scheduler.kill(tid); // 也可在运行中撤销
```


## 9. 测试

`tests/UserThreadTests.cpp` 覆盖：

1. 3 个 `COMPUTE 5` 线程、quantum=2：轮转、每个 `cpuTicks=5`、全部 Finished；
2. 抢占后 `remainingTicks=1`、状态 Ready；
3. 撤销当前线程后其余线程继续；
4. `YIELD` 主动让出；
5. 线程上限 8，第 9 个返回 -1；
6. 撤销非当前线程、撤销不存在 TID；
7. `IO` 程序与空程序被拒绝；
8. 所有线程结束后 `PCB::END`。

验证命令：

```bash
cmake -S . -B build
cmake --build build -j
ctest --test-dir build --output-on-failure
```

`UserThreadTests` 通过；`ctest` 当前 10/10 通过。CMake 已把 `src/kernel/process/UserThread.cpp` 和 `tests/UserThreadTests.cpp` 加入构建。

## 10. 复杂度与限制

- `create`：O(1) 追加；检查程序 O(指令数)。
- `switchNext`：O(1) 出队/入队。
- `step`：O(1) 取线程；`CPU::execute` 一条指令。
- `kill`：O(线程数 + 就绪队列长度)，最多 8 个线程。
- `finished`：O(线程数)。

限制：

- 最多 8 个线程；
- 不支持线程级阻塞/join/信号量/I/O；
- 不模拟每线程栈；
- 线程调度依赖命令行手动 `step`，没有真实定时器抢占；
- 命令行会话使用假 PCB，不参与 `Dispatcher`；真实进程接入是下一步。

## 11. 后续扩展

1. 线程 join：增加 `Blocked` 状态和等待目标 TID；
2. 线程级 `YIELD`/`SLEEP` 与唤醒；
3. 把线程会话绑定到真实 `PCB`，在外存/进程界面中显示线程；
4. 线程局部存储/独立栈；
5. 与内核 RR 的时间片对比实验。
