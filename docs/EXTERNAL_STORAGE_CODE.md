# 外存访问代码实现说明

> 教材依据：第 8 章“文件管理”（文件、目录、FCB/索引节点、打开文件表、共享、保护）和第 9 章“磁盘存储器管理”（连续/链接/索引组织、位图、磁盘调度）。
> 代码位置：
> - [`include/kernel/fs/FileSystem.h`](../include/kernel/fs/FileSystem.h)
> - [`src/kernel/fs/FileSystem.cpp`](../src/kernel/fs/FileSystem.cpp)
> - [`include/kernel/process/FCB.h`](../include/kernel/process/FCB.h)
> - [`src/kernel/process/FCB.cpp`](../src/kernel/process/FCB.cpp)
> - [`tests/FileSystemTests.cpp`](../tests/FileSystemTests.cpp)
>
> 配套文档：[`CHAPTER8.md`](CHAPTER8.md)、[`CHAPTER9.md`](CHAPTER9.md)、[`IMPLEMENTATION_PLAN.md`](IMPLEMENTATION_PLAN.md)、[`USER_THREAD_CODE.md`](USER_THREAD_CODE.md)。

## 1. 代码规模

文件系统相关实现控制在 **690 行**以内，没有新增文件：

| 文件 | 行数 | 内容 |
| --- | ---: | --- |
| `include/kernel/fs/FileSystem.h` | 139 | 文件系统类、Inode、Stat、目录项、磁盘调度声明 |
| `src/kernel/fs/FileSystem.cpp` | 405 | 格式化、目录/路径、分配、文件创建/删除/链接、权限、调度 |
| `include/kernel/process/FCB.h` | 41 | 文件控制块字段 |
| `src/kernel/process/FCB.cpp` | 105 | `FCB::reset/isOpen` + 打开表操作（open/close/read/write/seek） |
| **合计** | **690** | |

拆分原则：`FileSystem.h` 只放声明和轻量数据结构；`FileSystem.cpp` 放文件系统主体；打开文件表这一类“围绕 FCB 的操作”放 `FCB.cpp`，避免继续扩大 `FileSystem.cpp`。

## 2. 总体结构

```text
FileSystem（逻辑文件系统）
    ├── Inode[]：类型、权限、大小、链接数、分配方式、块计数
    ├── dirs_[]：每个目录的 name -> ino 映射
    ├── data_[]：每个文件的内容（std::string）
    ├── blocksOf_[]：每个 inode 占用的模拟盘块
    ├── blockUsed_：位图，统计空闲块/连续区
    ├── openFiles_：FCB* 打开表
    └── cwdIno_：PID -> 当前目录 inode

FCB（打开文件控制块）：ino、路径、权限、偏移、读写标志、块摘要
```

为控制代码量，数据块只做**容量和分配方式模拟**：文件内容直接放在 `data_[ino]` 中，块位图负责 `freeBlocks()`、连续分配和磁盘满判定。这样仍能覆盖教材第 9 章的分配策略和容量边界，而不需要实现真实的块读写驱动。

## 3. 关键设计

### 3.1 Inode 与 FCB

- `Inode` 是持久元数据：`type`、`ownerPid`、`ownerMode/otherMode`、`size`、`linkCount`、`openCount`、`method`、`start`、`blockCount`、`indexBlock`、`recordLength`、`parent`。
- `FCB` 是 `open` 时复制出来的打开文件控制块，额外保存 `path`、`offset`、`readable`、`writable`、`open` 和打开者 `PCB*`。
- 目录项只保存 `name + ino`，不复制 inode；`open` 后读写不再解析路径。

### 3.2 目录与路径

- `dirs_[dirIno]` 是 `std::map<std::string, int>`，提供稳定查找和按名删除。
- `resolveInode` 从“绝对路径根 `/` 或当前目录”开始，逐段处理 `.`、`..` 和普通目录项。
- `resolveParent` 拆出父路径和叶子名，供 `create`、`mkdir`、`unlink`、`link` 使用。
- 每个 PID 的当前目录保存在 `cwdIno_`，`getcwd` 沿 `parent` 反向拼接。

### 3.3 三种分配方式

- **连续分配**：`allocRun(needed)` 从 `DATA_FIRST` 找一段连续空闲块；没有连续区返回 `NotEnoughContiguous`。
- **链接分配**：`allocOne()` 逐块分配，`blocksOf_` 记录链上的块。
- **索引分配**：数据块之外额外分配一个索引块，记录在 `indexBlock`。
- 分配前先检查 `freeBlocks()`，失败时不改变文件大小；磁盘满测试验证连续分配返回 `NotEnoughContiguous`。

`format` 预留 0..8 共 9 个块（超级块/位图/inode 表/根目录），数据区从块 9 开始，因此可用数据块为 55 个，和测试的 55KB 填满边界一致。

### 3.4 打开表与打开文件操作

- `openFiles_` 是 `std::vector<FCB*>`，最多 8 个句柄。
- `open` 检查文件类型、读写权限、句柄上限，填充 FCB，增加 `openCount`，并回写 `PCB::fcb`。
- `close` 通过句柄和 `ownerPid` 找到表项；最后一个 close 后，如果文件已 `unlink` 且 `linkCount==0`，才真正回收 inode 和块。
- `read/write/seek` 使用 FCB 中的 `offset`；`write` 先 `ensureBlocks`，再写 `data_`。

### 3.5 硬链接与删除打开文件

- `link` 只增加目录项和 `linkCount`，不复制数据。
- `unlink` 删除目录项并减少 `linkCount`；如果还有打开句柄，标记 `unlinked`，等最后一个 `close` 回收。
- `stat` 在目录项删除后返回 `NotFound`，但已打开的 FCB 仍能读取。

### 3.6 权限

- `ownerMode/otherMode` 使用三位 RWX。
- `canAccess` 根据 `ownerPid == pid` 选择 owner/other 位；PID 0 作为控制台/超级用户，拥有全部权限。
- `chmod` 只允许 PID 0 或文件拥有者修改。

### 3.7 磁盘调度

`FileSystem::schedule` 提供：

- `FCFS`：按请求顺序；
- `SSTF`：每次选离当前磁头最近的请求；
- `SCAN`：排序后从磁头位置向一个方向走，再反向。

返回 `DiskPlan{order, distance}`，测试固定了 FCFS 和 SCAN 的顺序/距离。

## 4. 测试覆盖

`tests/FileSystemTests.cpp` 覆盖：

- 根目录、`mkdir`、`chdir`、`getcwd`、`list`；
- 创建/打开/写入/seek/读取/关闭/`stat`；
- 硬链接、链接计数、删除打开文件后继续读；
- 权限：其他用户写拒绝、读允许；
- 连续/链接/索引三种分配方式与 `stat.method`；
- 55 块写满后 `freeBlocks()==0`，再写返回 `NotEnoughContiguous`；
- `FCB::reset/isOpen`；
- FCFS/SCAN 磁盘调度。

## 5. 验证结果

```bash
cmake --build build --target format
cmake --build build --target format-check
cmake --build build -j 4
ctest --test-dir build --output-on-failure
```

当前结果：

- `format-check` 通过；
- CMake 全量构建通过；
- CTest **10/10 通过**，包括 `FileSystemTests`、`UserThreadTests`、`RRIntegration`、`ProducerConsumerIntegration`。

## 6. 边界

为压缩到 700 行以内，以下能力被简化为“设计说明”或移除：

- 真实块内容读写、LRU 缓存、提前读/延迟写；
- 命令行 `runConsole`/`runSelfTest` 与 `OSDESIGN_FS` 入口（界面已由 TUI 承担）；
- 定长记录文件 API、空闲区表/空闲链表/成组链接；
- 多级索引、符号链接、RAID/SFT/事务。

保留的是文件系统 P0 能力：目录/路径、inode/FCB、打开表、三种分配、位图、权限、硬链接、磁盘满边界和磁盘调度。
