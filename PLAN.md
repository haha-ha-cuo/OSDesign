# 后续任务清单

> 依据 `README.md` 功能规划；当前外存与线程已实现，界面使用 TUI。
> `include/` 放声明，`src/` 放实现，`tests/` 放测试。

## 1. 当前状态

| 模块 | 状态 | 位置 |
| --- | --- | --- |
| 外存访问 | 已完成（紧凑实现，690 行） | `include/kernel/fs/FileSystem.h`、`src/kernel/fs/FileSystem.cpp`、`include/kernel/process/FCB.h`、`src/kernel/process/FCB.cpp` |
| 线程机制 | 已完成创建/调度/撤销 | `include/kernel/process/UserThread.h`、`src/kernel/process/UserThread.cpp` |
| 交互界面 | TUI 已接入 | `src/interface/`、`include/interface/` |
| 进程/调度/同步 | 保持可用 | `src/kernel/core/`、`src/kernel/process/` |
| 测试 | 10/10 通过 | `tests/` |

## 2. 外存实现内容

- 模拟 1KB × 64 块磁盘、位图、inode、目录、打开文件表；
- 目录：`mkdir/rmdir/list/chdir/getcwd`；
- 文件：`create/unlink/open/close/read/write/seek/link/chmod/stat`；
- 连续/链接/索引三种分配；
- 硬链接、权限、磁盘满边界；
- FCFS/SSTF/SCAN 调度。

文件内容保存在内存字符串中，块位图只用于容量和分配方式模拟；不实现真实块设备、LRU 缓存和文件系统命令行。

## 3. 线程实现内容

- TCB、用户级 RR、quantum=2；
- `create`、`step`、`yield`、`kill`；
- 线程结束后回写 `PCB::END`；
- 只允许 `COMPUTE/JUMP/ACCESS/WRITE/YIELD/EXIT`。

## 4. 构建与测试

```bash
cmake -S . -B build
cmake --build build --target format
cmake --build build --target format-check
cmake --build build -j 4
ctest --test-dir build --output-on-failure
```

## 5. 后续

1. 将 `FileSystem` 接入 TUI 的文件浏览/编辑（当前 TUI 使用独立 `AppState` 文件模型）。
2. 若恢复缓存/记录文件，按新文件拆分，避免 `FileSystem.cpp` 重新膨胀。
3. 线程接入真实进程结束清理。
4. 报告中说明块容量模拟和 700 行预算的取舍。
