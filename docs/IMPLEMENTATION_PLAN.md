# 实现计划与外存/线程现状

> 教材依据：第 8、9 章文件管理/磁盘管理；第 2 章线程。
> 详细实现：[`EXTERNAL_STORAGE_CODE.md`](EXTERNAL_STORAGE_CODE.md)、[`USER_THREAD_CODE.md`](USER_THREAD_CODE.md)。
> 教材精读：[`CHAPTER8.md`](CHAPTER8.md)、[`CHAPTER9.md`](CHAPTER9.md)。

## 1. 当前完成情况

| 模块 | 状态 | 位置 |
| --- | --- | --- |
| 外存访问 | 已完成紧凑实现 | `include/kernel/fs/FileSystem.h`、`src/kernel/fs/FileSystem.cpp`、`include/kernel/process/FCB.h`、`src/kernel/process/FCB.cpp` |
| 线程机制 | 已完成用户级线程 | `include/kernel/process/UserThread.h`、`src/kernel/process/UserThread.cpp` |
| 交互界面 | TUI 已接入 | `src/interface/`、`include/interface/` |
| 进程/调度/同步 | 保持可用 | `src/kernel/core/`、`src/kernel/process/` |
| 测试 | 10 项 CTest 全通过 | `tests/` |

外存代码规模：`FileSystem.h` 139 行 + `FileSystem.cpp` 405 行 + `FCB.h` 41 行 + `FCB.cpp` 105 行 = **690 行**，没有新增文件。打开表操作放在已有的 `FCB.cpp` 中，避免继续扩大 `FileSystem.cpp`。

## 2. 外存实现范围

已实现：

- 内存模拟 1KB × 64 块磁盘，位图统计空闲块；
- inode、目录项、树形目录、绝对/相对路径、每 PID 当前目录；
- `mkdir/rmdir/list/chdir/getcwd`；
- `create/unlink/open/close/read/write/seek/link/chmod/stat`；
- 连续、链接、索引三种分配方式；
- 硬链接、链接计数、删除打开文件后延迟回收；
- owner/other RWX 权限；
- 磁盘满边界 `NotEnoughContiguous`；
- FCFS/SSTF/SCAN 调度。

为控制行数而简化：

- 文件内容保存在每个 inode 的字符串中，块只用于容量/分配方式模拟；
- 不实现真实块设备、LRU 缓存；
- 不提供 `runConsole/runSelfTest/OSDESIGN_FS`，交互由 TUI 承担；
- 不实现记录文件、空闲区表/链表/成组链接、多级索引。

## 3. 线程实现范围

- 用户级 TCB：TID、程序、PC、剩余 tick、累计 CPU；
- `create`：最多 8 个线程，只允许 `COMPUTE/JUMP/ACCESS/WRITE/YIELD/EXIT`；
- `step`：quantum=2 轮转，保存/恢复 PC 与剩余 tick；
- `yield`、`kill`、`finished`；
- 所有线程结束/撤销后 `PCB` 置 `END`；
- 控制台演示命令和 `UserThreadTests`。

线程不创建宿主 `std::thread`，内核只看到一个进程；线程调度与 `Dispatcher` 不交叉。

## 4. 构建与测试

```bash
cmake -S . -B build
cmake --build build --target format
cmake --build build --target format-check
cmake --build build -j 4
ctest --test-dir build --output-on-failure
```

当前结果：格式检查通过，10/10 CTest 通过（含 `FileSystemTests`、`UserThreadTests`、`RRIntegration`、`ProducerConsumerIntegration`）。

## 5. 后续可做

1. 将文件系统接入 TUI 的文件浏览/编辑操作（目前 TUI 使用独立 `AppState` 文件模型）。
2. 需要恢复缓存/记录文件/空闲区表时，按新文件拆分，不把 `FileSystem.cpp` 重新堆到 2000 行。
3. 线程接入真实 PCB 生命周期和进程结束清理。
4. 报告中说明紧凑实现的边界：块只做容量模拟，文件内容在内存字符串中。
