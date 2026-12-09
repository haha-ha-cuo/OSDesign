# 后续任务清单（外存访问 / 线程机制 / 交互界面）

> 依据：`README.md` 功能规划；当前已完成进程管理、FIFO/RR、PV/信号量、I/O 阻塞唤醒。
> 本次代码按新约定组织：**`include/` 放类声明，`src/` 放方法实现，`tests/` 放测试**；不删除已有文件。

## 1. 当前完成情况

| 模块 | 状态 | 位置 |
| --- | --- | --- |
| 外存访问（教材第 8、9 章） | 已完成核心 | `include/FileSystem.h`、`src/FileSystem.cpp`、`include/FCB.h`、`src/FCB.cpp`、`tests/FileSystemTests.cpp` |
| 线程机制（教材 2.5/2.6） | 已完成创建、RR 调度、撤销与控制台命令 | `include/UserThread.h`、`src/UserThread.cpp`、`tests/UserThreadTests.cpp` |
| 交互界面 | 有文件系统命令行 + `thread demo`，尚未整合进程/内存/完整菜单 | `FileSystem::runConsole`（`src/FileSystem.cpp`） |
| 原有进程/调度/同步 | 保持 | `include/PCB.h`、`src/Core.cpp`、`src/CPU.cpp` 等 |

外存访问已实现：1KB×64 块模拟磁盘、inode、目录/路径、打开文件表、连续/链接（FAT）/索引三种分配、位图/空闲区表、硬链接、权限、定长记录、LRU 块缓存、FCFS/SSTF/SCAN 调度。

线程机制已实现：TCB 旁表、用户级 RR 调度、时间片抢占、`YIELD`/`EXIT`/撤销、剩余 tick 保存。

## 2. 代码组织约定

```text
include/   类、结构体、常量、接口声明
src/       方法实现（`FileSystem.cpp`/`UserThread.cpp` 已加入源列表；FCB.cpp 放 FCB 方法）
tests/     直接调用公开接口的 CTest 用例
docs/      设计/教材说明，不作为构建输入
```

- 不删除已有文件；新增头文件放 `include/`。
- 新增测试后，在 `CMakeLists.txt` 的测试列表里追加，不删除已有目标。
- 修改 C++ 后执行 `cmake --build build --target format` 和 `format-check`。

## 3. 你现在需要做的事

### 第一阶段：收尾外存访问

1. 运行 `FileSystemTests` 和 `OSDESIGN_FS=test`，确认目录、三种分配、硬链接、权限、缓存、调度都通过。
2. 用 `OSDESIGN_FS=demo` 做一次完整演示：`format → mkdir → create -a contig/linked/indexed → write → stat → df → disk run`。
3. 把 `FileSystem::runConsole` 从文件系统类中迁到独立的 `include/Console.h` + `src/IO.cpp`（下一阶段界面的一部分）。
4. 根据演示结果补边界：空目录、删除打开文件、磁盘满、权限拒绝、记录文件越界。

### 第二阶段：线程机制接入

1. 线程已绑定 `PCB`/`Process`；线程全部结束/撤销后 `PCB` 置 `END`，下一步接进程结束清理。
2. 已有 `thread new/run/list/kill/demo/reset` 命令，输出 TID、状态、PC、剩余 tick、累计 CPU。
3. 边界：线程只允许 `COMPUTE/JUMP/ACCESS/WRITE/YIELD/EXIT`，`IO/P/V` 拒绝；线程调度与 `Dispatcher` 不交叉（`UserThreadTests` 覆盖）。
4. 已有轮转/抢占/撤销/线程上限测试；下一步补真实进程结束的集成测试。

### 第三阶段：交互界面

1. 建 `include/Console.h`，把菜单、命令解析、状态快照从 `FileSystem.cpp` 移出。
2. 主菜单：外存访问 / 进程管理 / 线程机制 / 系统状态 / 帮助 / 退出。
3. 文件命令沿用现有 `format/pwd/cd/ls/mkdir/create/open/read/write/stat/df/disk`。
4. 进程命令至少 `proc create/list/run/step/kill`；线程命令至少 `thread demo/create/run/list/kill`。
5. `status` 汇总：`CLOCK::t`、CPU、就绪/阻塞队列、PCB 表、信号量、文件系统、缓存、线程。
6. 入口仍用 `CLOCK::reset()` + 环境变量，默认演示不变。

### 第四阶段：回归与报告

1. 跑原有 `InstructionTests/CPUTests/CoreTests/RRIntegration/ProducerConsumerIntegration` + 新增 `FileSystemTests/UserThreadTests`。
2. 报告写清：`FCB` 与 `Inode` 的分工、三种分配方式对比、位图/空闲区、硬链接与删除打开文件、线程上下文切换、界面命令表。
3. 第 9 章 RAID/SFT/事务只写报告，不写硬件模拟。

## 4. 运行方式

```powershell
# 外存自检
$env:OSDESIGN_FS = "test"
.\build\OSDesign.exe

# 外存命令行演示
$env:OSDESIGN_FS = "demo"
.\build\OSDesign.exe
```

不设置 `OSDESIGN_FS` 时，默认进程演示行为不变。

## 5. 注意

- 当前 CMake 通过 `FetchContent` 拉取 FTXUI；离线环境配置会失败，这是构建环境问题。
- MinGW 手工编译建议用 `-iquote include` 而不是 `-Iinclude`，避免 `include/Process.h` 抢占系统 `<process.h>`。
- 新 `.cpp` 需要加入 `OSDESIGN_SOURCES` 才会编译；`src/FileSystem.cpp`、`src/UserThread.cpp` 已加入，`FCB.cpp` 仍是独立实现单元。
