# UI 与已有内核的接入核查

依据根目录 AGENTS.md，界面仅调用已经实现的功能，不用展示状态替代内核结果。

| UI 入口 | 实际实现 | 数据和行为 |
| --- | --- | --- |
| 自动运行、单步、`tick` | CPU、Core::RR、Dispatcher、Core::processBlocked | PC、CPU 时间、剩余指令、I/O、P/V、退出状态来自 PCB |
| 创建、结束进程 | Core::createProcess、loadProgram、releaseProcessMemory | 创建失败显示原因；退出回收内存、IPC、资源记录 |
| CPU 曲线、内存百分比 | PCB::CPUTime、Dram::memoryPartitions | 采样从实际 tick 开始，内存按实际分配单元计算 |
| 文件浏览器、创建、删除、编辑、预览、运行 | FileSystem 的 list/stat/open/read/write/mkdir/rmdir/unlink | 目录快照仅供渲染，修改经内核执行后刷新；程序标签由已有指令解析器判定 |
| 文件大小、权限、数据位置、磁盘容量 | FileSystem::Stat、freeBlocks、BLOCK_SIZE/BLOCK_COUNT | 删除写死的块号、128 B 块大小、24 块占用和示例日志；文件采用单级索引，每个文件一个索引块 |
| `fs` | 文件系统的索引结构、硬链接、权限与空闲块数接口 | 默认 PID 0；`fs access PID path r/w/rw` 使用真实 PCB 检查权限 |
| 缩短保存、`fs truncate` | FileSystem::truncate(FCB*, int)、freeInodeBlocks | 可写 FCB 入口适配上游块回收实现；同 inode 的句柄偏移随清空重置 |
| `thread start/add/list/yield/kill`、进程详情 | UserThreadScheduler | TCB、线程 PC/CPU 时间为真实值；线程进程参加现有进程调度；最后一个线程退出/撤销后回收内存 |
| `demo system`、`demo log` | KernelSession、CPU、Core | 重置进程后按 RR 时间片 1 自动运行两个程序，逐拍显示指令和处理结果，结束后停钟；日志可回看 |
| `ipc`、`pipe` | 当前 Core::ipc | 与 `SEND`、`RECV` 共用邮箱；程序等待消息时，指令和终端投递均可唤醒接收者。进程退出清理引用 |
| `resource` | 当前 Core::resources | `demo` 独立演示银行家算法；`table` 显示与 `REQUEST`、`RELEASE` 共用的资源表和安全序列。释放或退出时唤醒获批进程；恢复终止选定的受害 PID |
| `mem` | 当前 Dram | 查看分区、读写真实进程私有内存 |
| `memlab` | MemoryManager | 独立实例，支持动态分区（首次/最佳适应、整进程交换）、常规分页和请求分页；`demo` 演示 FIFO，`stats` 统计当前实验 |
| `disk` | FileSystem::schedule | FCFS/SSTF/SCAN 的实际服务顺序和距离，不伪造文件 I/O 调度队列 |

## 未实现或未贯通的部分

- **缓存、定长记录读写和空闲区明细**：上游精简已移除相关接口，UI 不再展示这些能力；旧命令明确报错。`fs df` 仅展示总块数、已用块数、空闲块数和块大小。

- **SJF、优先级调度**：内核无实现，设置窗口明确标注并拒绝应用。
- **进程自动挂起**：`Core::createProcess()` 申请主存不足时调用 `Core::suspendProcess()`，优先按就绪队列顺序换出，没有就绪进程时选择阻塞进程。支持 `READY → READY_SUSPENDED` 和 `BLOCK → BLOCK_SUSPENDED`，私有内存换出到 `MemoryManager` 模拟交换区。阻塞挂起保留等待队列位置，I/O 完成或信号量唤醒后仅转为 `READY_SUSPENDED`。PCB 容量为 32，主存和交换区各 16 单元；自动换出后界面同步状态、挂起数量和日志。界面不提供手动挂起或激活入口，保留暂停整个模拟和单步推进。自动换入尚未实现，挂起进程不会自动恢复运行。
- **用户线程限制**：线程调度器拒绝 I/O、P/V、资源和邮箱指令。
- **手动命令与进程指令**：手动接收返回 `WouldBlock` 时需重试，手动申请返回 `Waiting` 时已排队，两者均不阻塞 PCB。进程执行 `RECV` 或 `REQUEST` 时会阻塞等待，已换出的进程获批或收到消息后转为就绪挂起。资源指令仅支持一种资源。
- **进程主存的分页切换**：`Dram` 使用首次适应分配。常规分页与请求分页通过独立的 `memlab` 实例操作。
- **子进程完整运行链**：Core::createChildProcess 目前只分配 PCB 并关联父子关系，未包含程序载入和就绪调度，UI 没有据此提供虚假的 fork 操作。
- **持久化与用户登录**：FileSystem 是内存模拟磁盘，不保存到宿主磁盘，也没有用户登录系统。终端身份显示系统控制台，不再声称以 student 身份执行权限检查。

## 运行示例

先暂停自动运行，以免操作对象在输入命令时已经退出。以下命令可在新启动的界面终端逐行执行：

```text
fs df
fs stat /examples/fcfs_cpu.txt
thread start /examples/fcfs_cpu.txt
thread add 5 /examples/fcfs_cpu.txt
thread list 5
tick 20
inspect 5
ipc send 1 2 42
ipc recv 2
mem partitions
memlab init paged 16 4
memlab alloc 1 6
memlab write 1 5 99
memlab read 1 5
disk sstf 50 10 60 20
```

程序与线程 PID 由内核分配，以命令返回值为准。`help <主题>` 提供完整参数。

验证覆盖 UI 点击与渲染、真实文件写入/缩短/磁盘满/权限/硬链接及已移除命令的报错、线程调度和退出回收、
IPC/管道状态、资源等待/死锁恢复、独立内存实验及其与主存的隔离。
