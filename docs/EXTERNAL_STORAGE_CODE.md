# 外存访问代码实现说明

> 教材依据：第 8 章“文件管理”（文件、目录、FCB/索引节点、打开文件表、共享、保护）和第 9 章“磁盘存储器管理”（连续/链接/索引组织、位图/空闲区、磁盘缓存、磁盘调度）。
> 代码位置：[`include/FileSystem.h`](../include/FileSystem.h)、[`include/FCB.h`](../include/FCB.h)、[`src/FileSystem.cpp`](../src/FileSystem.cpp)、[`src/FCB.cpp`](../src/FCB.cpp)、[`src/CLOCK.cpp`](../src/CLOCK.cpp)、[`tests/FileSystemTests.cpp`](../tests/FileSystemTests.cpp)。
> 配套文档：[`CHAPTER8.md`](CHAPTER8.md)、[`CHAPTER9.md`](CHAPTER9.md)、[`IMPLEMENTATION_PLAN.md`](IMPLEMENTATION_PLAN.md)、[`USER_THREAD_CODE.md`](USER_THREAD_CODE.md)。

## 1. 本次实现了什么

| 能力 | 对应教材 | 代码入口 |
| --- | --- | --- |
| 1KB × 64 块模拟磁盘、超级块、位图、inode 表 | 8.3.1、9.1 | `FileSystem::format` |
| 索引节点、目录项、根目录、`.`/`..` | 8.3.1–8.3.3 | `Inode`、`dirInit`、`dirFind` |
| 树形目录、绝对/相对路径、每 PID 当前目录 | 8.3.3、8.3.5 | `resolveInode`、`chdir`、`getcwd` |
| 文件创建/删除/打开/关闭/读写/定位 | 8.1.4 | `create`、`unlink`、`open`、`close`、`read`、`write`、`seek` |
| 打开文件表、`PCB::fcb` 句柄 | 8.1.4 | `FCB`、`open`、`closeAll` |
| 连续分配、链接分配（FAT）、索引分配 | 9.1.1–9.1.3 | `AllocMethod`、`ensureBlocks`、`blockAt` |
| 位图、空闲区表（由位图派生）、首次适应 | 9.2.1–9.2.2 | `allocBlock`、`allocRun`、`freeExtents` |
| 硬链接、链接计数、删除打开文件 | 8.4.1 | `link`、`unlink`、`releaseHandle` |
| 拥有者/其他用户 RWX 保护 | 8.5（ACL 简化） | `canAccess`、`chmod` |
| 定长记录文件 | 8.2.3 | `recordLength`、`readRecord`、`writeRecord` |
| LRU 块缓存、写回、`sync` | 9.3.1 | `readBlock`、`writeBlock`、`sync` |
| FCFS/SSTF/SCAN 调度 | 7.8（配合 9.3） | `FileSystem::schedule` |
| 命令行演示与内置自检 | — | `runConsole`、`runSelfTest` |
| 独立 CTest 用例 | — | `tests/FileSystemTests.cpp` |

没有实现（原因见第 12 节）：符号链接、多级/混合索引、空闲链表、成组链接、RAID、SFT、事务/检查点。

## 2. 为什么采用这个结构

新约束允许新增/修改 `include/`、`src/`、`tests/`，但不删除已有文件；约定 **include 放类头文件、src 放方法实现、tests 放测试**。因此：

1. **类声明放 `include/FileSystem.h`**：`Inode`、`FCB` 接口、打开表、`FileSystem` API、缓存/调度声明都在这里；`include/FCB.h` 放文件控制块字段。
2. **实现放 `src/FileSystem.cpp`**：`OSDESIGN_SOURCES` 已加入 `src/FileSystem.cpp`；`src/FCB.cpp` 只实现 `FCB::reset()`/`isOpen()`，符合“src 放方法实现”。
3. **`FCB` 现在有实际字段**：[`include/FCB.h`](../include/FCB.h) 定义文件控制块（ino、名称/路径、类型、分配方式、大小、起始块/索引块、权限、偏移、读写标志、open 状态）；`FileSystem::Inode` 保存持久元数据，`open` 时把它们复制到 `FCB`，对应教材 8.1.4 的“打开文件表项”。
4. **不能改 `main.cpp`**：`main` 只跑进程演示；为了让外存代码可运行，在 [`src/CLOCK.cpp`](../src/CLOCK.cpp) 的 `CLOCK::reset()` 里检查环境变量 `OSDESIGN_FS`。`test` 跑内置自检，`demo` 进命令行；不设置时完全不影响原演示与测试。
5. **测试放 `tests/`**：新增 `tests/FileSystemTests.cpp`，并在 `CMakeLists.txt` 的测试列表里追加 `FileSystemTests`；原有测试目标不删除。

分层对应教材 8.1.3：

```text
Console（命令/演示）
    ↓
FileSystem（逻辑文件系统 + 文件组织）
    ↓
BlockDevice（块分配、位图、FAT、缓存、调度；本实现合并在 FileSystem 内）
    ↓
内存数组模拟的磁盘
```

把“逻辑文件系统”和“物理组织”放在同一个 `FileSystem` 里，是因为课程规模下 64 块盘很小；但函数边界按教材层次拆开：`resolve`/`dirFind` 是逻辑层，`blockAt`/`ensureBlocks`/`allocRun` 是物理层。

## 3. 磁盘布局与数据结构

### 3.1 为什么是 1KB × 64 块

```cpp
BLOCK_SIZE = 1024;
BLOCK_COUNT = 64;
INODE_COUNT = 32;
MAX_NAME_LENGTH = 14;
DATA_FIRST = 7;
```

- 1KB 盘块与教材第 8、9 章的 UNIX/ext2 例子一致；目录项 16B、inode 128B 也能直接套教材的“1KB 块存 64 个目录项”计算。
- 64 块 = 64KB，数据块 57 块；足够演示三种分配方式和碎片，又不至于日志刷屏。
- inode 0 保留，inode 1 是根；32 个 inode 足够“多文件 + 目录 + 链接”的演示。
- 目录项固定 16B：14B 文件名 + 2B inode 号，正好对应教材 UNIX 目录项（16B）。文件名限制为 1–14 个 ASCII 字符，是为了让“目录项定长”这个教材模型成立。

块 0–6 是元数据（超级块、块位图、inode 位图、inode 表），块 7–63 是数据块。`format()` 把 0–6 标为已用，其余交给 `allocBlock/allocRun`。

### 3.2 Inode 字段为什么这样设计

| 字段 | 作用 | 教材依据 |
| --- | --- | --- |
| `type` | 空闲/普通文件/目录 | 8.1.2 文件类型 |
| `ownerPid` | 文件拥有者 | 8.5 保护域 |
| `ownerMode/otherMode` | 拥有者/其他用户 RWX | 8.5 访问矩阵的 ACL 简化 |
| `size` | 字节长度；目录是目录项字节数 | 8.1.1 文件长度 |
| `linkCount` | 硬链接计数 | 8.4.1 |
| `openCount` | 当前打开数，支持“删除打开文件” | 8.1.4、8.4.1 |
| `method` | 连续/链接/索引 | 9.1 |
| `start` | 连续起始块 / 链接首块 | 9.1.1、9.1.2 |
| `blockCount` | 连续分配块数 | 9.1.1 |
| `last` | 链接分配末块，便于追加 | 9.1.2 |
| `indexBlock` | 单级索引块 | 9.1.3 |
| `recordLength` | 0 = 流式；>0 = 定长记录 | 8.2.2 |
| `ctime/mtime` | 创建/修改时间 | 8.3.1 FCB 使用信息 |

`unlinked` 是“目录项已删除但仍有进程打开”的标记：删除时不能立刻释放 inode 和数据块，否则打开句柄会悬空；等最后一个 `close` 再回收。这对应教材 8.4.1 对“拥有者删除、其他用户还在使用”的讨论。

**FCB 与 Inode 的分工**：`Inode` 是磁盘上的持久元数据；`FCB` 是 `open` 时复制出来的内存文件控制块，额外保存 `path`、`offset`、`readable`、`writable`、`open` 和打开者 `PCB*`。因此 `include/FCB.h` 不是空类，`src/FCB.cpp` 也不再是空实现：它提供 `FCB::reset()` 和 `FCB::isOpen()`，真正打开表项就是 `FCB` 本身。

### 3.3 为什么 FAT 是整盘一张表

链接分配需要“从当前块找到下一块”。代码用 `std::array<int, BLOCK_COUNT> fat_`：

- 下标是物理块号，值是下一块号，`-1` 表示 EOF；
- 所有链接文件共用这张表，这正是教材 9.1.2 的**显式链接/FAT**；
- 目录项/`Inode` 只需记录首块 `start`；
- 读写时 `blockAt` 沿 FAT 走，随机访问比隐式链接快，因为链在内存中。

连续分配不用 FAT；索引分配把块号集中在 `indexBlock`，也不用 FAT。

### 3.4 位图与空闲区表

- `blockUsed_` 的每一位对应一个物理块；0–6 固定占用。
- `allocBlock()` 找第一个 0；`allocRun(count)` 找第一段连续 0；`freeBlock()` 清位并清块内容。
- `freeExtents()` 不另外维护一份容易不一致的表，而是从位图**派生**空闲区列表；`df` 用它显示空闲段、最大连续段和碎片。
- 连续分配用 `allocRun`（首次适应）；链接/索引分配用 `allocBlock`（任意空闲块）。

这样只维护一份“真相”（位图），`df` 的空闲区表不会和分配结果对不上。

## 4. `format()`：从空盘到根目录

每一步和原因：

1. 清空 `blocks_`、`fat_`、位图、inode、缓存、打开表、cwd。
   - 保证 `format` 可以在同一对象上重复调用（自检和演示都会用）。
2. 把 0–6 号块标记为已用。
   - 这些是元数据；数据块分配绝不能覆盖它们。
3. 创建根 inode 1：目录、owner 0、权限 7/5、链接数 1、方法 Indexed。
   - 根目录必须有稳定 inode 号，路径解析才能从 1 开始。
4. 调用 `dirInit(1, 1)`：
   - `ensureBlocks` 给根目录分配索引块 + 第一个数据块；
   - 写入 `.`（指向自己）和 `..`（根的父亲还是根）。
5. 失败时回滚根 inode。
   - 课程规模下失败概率低，但保持“失败不留下半个根目录”的一致性。

根目录也用索引方式，是为了让目录项超过一个数据块时还能通过索引块扩展；这和普通文件共用 `blockAt/ensureBlocks`，减少一套目录专用逻辑。

## 5. 三种物理组织

### 5.1 连续分配

- `start + blockCount` 记录位置；第 i 块 = `start + i`。
- `allocRun(count)` 用位图找连续 0 段，找到就整段标记。
- 文件增长时：
  1. `ensureBlocks` 申请更大的连续段；
  2. 把旧块内容复制到新段；
  3. 释放旧块；
  4. 更新 `start/blockCount`。
- 找不到连续段返回 `NotEnoughContiguous`。

为什么这样做：连续分配的顺序访问最快，但**外部碎片**和**文件增长**是教材指出的两个硬伤。代码用“整体搬迁”模拟这两种代价，自检里先把 55 个数据块占满，再写一个新文件，验证返回 `NotEnoughContiguous`。

### 5.2 链接分配（FAT）

- 第一个数据块记在 `start`；`fat_[block]` 指向下一块，`-1` 结束。
- 追加时 `ensureBlock` 分配任意空闲块，把 `fat_[last]` 指向它，再更新 `last`。
- 读第 i 块时从 `start` 沿 FAT 走 i 次。
- 删除时沿 FAT 走完整条链，逐块 `freeBlock`。

为什么用 FAT 而不是隐式链接：隐式链接要把 next 指针塞进每个数据块，随机访问仍要逐块读盘；FAT 把链放在内存，能直接查下一块，正好对应教材 9.1.2 的“显式链接”。

### 5.3 索引分配

- `indexBlock` 是一个 1KB 索引块，里面存 `BLOCK_COUNT` 范围内的块号，`-1` 为空。
- 读取时 `blockAt` 直接读索引块第 i 项，所以是直接访问。
- 写入时 `ensureBlock` 分配数据块并回填索引项。
- 单级索引足够 57 个数据块（索引块可存 256 个块号）。

没有实现多级/混合索引的原因：课程演示只有 57 个数据块，单级索引已经能覆盖；多级索引会在报告中说明“索引块满 → 二级索引”的思路，代码留了 `IndexFull` 错误码的概念位置。

### 5.4 统一入口 `blockAt` / `ensureBlocks`

这是整个文件系统最重要的抽象：

```text
readAt(offset)  →  对每个逻辑块调用 blockAt
writeAt(offset) →  先 ensureBlocks(需要的块数)，再逐块写
```

- `blockAt` 按 `method` 分派：连续算地址、链接查 FAT、索引查索引块。
- `ensureBlocks` 按 `method` 扩展：连续整体搬迁、链接追加、索引填索引项。
- 文件读写、目录读写、记录读写都复用这两个函数，所以三种分配方式不需要各写一套 `read/write`。

## 6. 目录、路径与当前目录

### 6.1 目录项

`dirAdd` 写 16B：14B 名称 + 2B inode 号；`dirFind` 线性扫描目录块。为什么线性：目录小，教材 8.3.5 的线性检索法就是按名逐项比较；Hash 检索只作为报告里的扩展。

### 6.2 `.` 和 `..`

- `dirInit` 写入 `.` → 自己，`..` → 父目录。
- `resolveInode` 遇到 `..` 时查当前目录的 `..` 项；根目录的 `..` 仍指向根。
- `rmdir` 用 `dirEmpty` 判断除 `.`/`..` 外是否还有项，非空拒绝。

为什么存 `.`/`..`：这样 `..` 不需要额外维护父指针；也符合教材 UNIX 目录模型。

### 6.3 路径解析

`resolveInode` 从根或 `cwdIno_[pid]` 开始，按 `/` 拆分逐分量：

1. 当前 inode 必须是目录；
2. 检查 `Execute` 权限（目录的“穿过”权限）；
3. `.` 跳过；`..` 回父目录；普通分量查目录项；
4. 找不到返回 `NotFound`。

`cwd` 用 `std::unordered_map<int, int>` 保存“PID → 目录 inode”，不改 `PCB`；`getcwd` 从当前 inode 沿 `..` 往上，再反向拼路径。这样相对路径、`pwd`、`cd` 都能工作。

## 7. 打开文件表与文件读写

### 7.1 打开表

- `open` 解析路径、检查权限，然后 `new FCB{}`，把 inode 元数据复制进 FCB（ino、路径、类型、分配方式、大小、块位置、权限），再设置 `offset/readable/writable/open`。
- `openFiles_` 是 `std::vector<FCB*>`；`handleIndex` 在表中查找句柄并校验 `ownerPid`。`close` 释放 FCB、减少 `openCount`，必要时回收被删除文件。
- `openCount` 增加；`close` 减少；最后一个 close 后才可能回收被删除的文件。
- `PCB::fcb` 指向最近打开的 FCB，便于与进程模块对接。

为什么这样：教材 8.1.4 的“打开”就是把 FCB/属性复制到内存打开文件表并返回索引；`Inode` 是磁盘上的持久描述，`FCB` 是这次打开的运行时副本/句柄。`FCB.cpp` 提供 `FCB::reset()`/`isOpen()`，`FCB.h` 只放字段和接口。

### 7.2 读写与偏移

- `read` 从 `file.offset` 开始，读完把 offset 前移；到文件尾返回实际字节数。
- `write` 从 offset 写，`writeAt` 负责扩展文件；成功后 offset 前移。
- `seek` 限制在 `0..size`，避免写出“中间大洞”的未定义语义。
- 记录文件用 `recordLength` 把“第 i 条记录”换算成 `i × recordLength`，对应教材 `A_i = i × L`。

`writeAt` 先算需要的块数，再一次性 `ensureBlocks`，最后逐块读改写。为什么先算块数：连续分配扩容要整体搬迁，如果边写边扩容，可能写到一半才发现空间不足，文件处于半新半旧状态；先预分配可以让失败发生在写入前。

## 8. 共享与保护

### 8.1 硬链接

`link` 只做两件事：在目标目录加一个目录项；`linkCount++`。数据块不复制。删除时：

- 先删目录项、`linkCount--`；
- `linkCount == 0 && openCount == 0` 才 `releaseInode`；
- 若还有进程打开，标 `unlinked`，等 `close` 回收。

自检覆盖：链接后 `stat.linkCount == 2`，删原名字后新名字仍可读。

### 8.2 保护

- `pid == 0` 是系统控制台，拥有全部权限（用于 `format` 和演示）。
- 否则：`ownerPid == pid` 用 `ownerMode`，其他用户用 `otherMode`。
- 目录的权限含义：`r` 可列目录，`w` 可增删目录项，`x` 可穿过/进入。
- `chmod` 只允许 owner 或 pid 0。

这是教材访问矩阵的 ACL 化简：没有用户/组，直接用 PID 作为保护域；报告里说明完整 ACL/能力表的差异。自检里创建 PID 1 的假 PCB，验证“其他用户可读、不可写”。

## 9. 块缓存与磁盘调度

### 9.1 LRU 块缓存

`readBlock/writeBlock` 不直接访问 `blocks_`，而是经过 8 个缓存槽：

- 读命中：`hits++`，返回缓存副本；
- 读未命中：`misses++`，淘汰最久未用的槽；
- 淘汰脏块：先写回 `blocks_`，`dirtyWrites++`；
- 写：写缓存并标脏；`sync` 把所有脏块写回。

为什么做缓存：教材 9.3.1 的磁盘高速缓存就是“内存中保存盘块副本”；文件系统的目录/inode 读取频繁，缓存能减少“启动磁盘”的次数。代码用计数器把命中率直观展示出来。

### 9.2 磁盘调度

`FileSystem::schedule` 实现三种：

- **FCFS**：按请求顺序服务；
- **SSTF**：每次选离当前磁头最近的请求；
- **SCAN**：请求排序后先向一个方向服务，再反向。

返回服务顺序和总移动距离。它不是文件读写的必经路径（文件读写直接走缓存/块数组），作为第 9 章/第 7 章的独立演示，避免把调度延迟引入文件系统逻辑。

## 10. 自检与命令行入口

### 10.1 环境变量入口

[`src/CLOCK.cpp`](../src/CLOCK.cpp) 的 `reset()`：

```cpp
const int filesystemResult = runFileSystemFromEnvironment();
if (filesystemResult >= 0) {
    std::exit(filesystemResult);
}
```

- 不设置 `OSDESIGN_FS`：返回 -1，原进程演示完全不变；
- `OSDESIGN_FS=test`：跑 `runSelfTest()`，退出码即测试结果；
- `OSDESIGN_FS=demo`：进入命令行，`quit` 返回。

为什么挂在 `CLOCK::reset()`：`main` 在创建进程后调用它，此时全局对象已构造；不改 `main` 又能让外存模块运行。

### 10.2 自检覆盖

`runSelfTest` 使用独立 `FileSystem` 实例，打印 `[PASS]`/`[FAIL]`，覆盖：

1. `format` 后 55 个数据块空闲、只有根 inode；
2. `mkdir/cd/pwd/ls/rmdir`；
3. `create/open/write/seek/read/close/stat`；
4. 删除打开文件后目录项消失但句柄可读；
5. 硬链接 `linkCount=2`、删除一个名字后仍可读；
6. 其他 PID 的写权限被拒、读权限允许；
7. 定长记录读写和长度不匹配；
8. 连续/链接/索引三种方式写入 3000 字节并读回；
9. 占满 55 个数据块后连续分配返回 `NotEnoughContiguous`；
10. 非空目录拒绝删除；
11. 缓存命中/未命中统计；
12. FCFS/SSTF/SCAN 的服务顺序和移动距离。

### 10.3 命令行命令

```text
format pwd cd ls [path] mkdir path rmdir path
create path [-a contig|linked|indexed] [-r len] rm path
open path [r|w|rw] close read [n] write text seek n
readrec i writerec i text cat path ln old new
chmod path ownerMode otherMode stat path df alloc [method]
cache sync use pid disk sched <fcfs|sstf|scan> disk run head track...
selftest quit
```

示例（PowerShell）：

```powershell
$env:OSDESIGN_FS = "demo"
@(
  "format",
  "mkdir /a",
  "cd /a",
  "create c -a contig",
  "open c rw",
  "write hello",
  "seek 0",
  "read 5",
  "close",
  "create l -a linked",
  "create i -a indexed",
  "stat c",
  "stat l",
  "stat i",
  "df",
  "disk sched sstf",
  "disk run 50 10 30 20",
  "quit"
) | .\build\OSDesign.exe
```

## 11. 验证结果与构建说明

本次已完成：

- 内置自检：`SELFTEST PASS failures=0`。
- `tests/FileSystemTests.cpp`：`FileSystemTests PASS`。
- `tests/UserThreadTests.cpp`：`UserThreadTests PASS`。
- 原有单元测试（手工编译）：`InstructionTests`、`CPUTests`、`CoreTests` 全部退出码 0。
- 默认进程演示：`--rr` 和生产者—消费者模式均通过。
- `clang-format --dry-run --Werror` 对新增/修改的 C++ 文件通过。

构建说明：

- 当前 CMake 会通过 `FetchContent` 从 GitHub 拉取 FTXUI；离线环境会配置失败，这不属于外存代码的问题。
- MinGW 下如果使用 `-Iinclude`，Windows 的大小写不敏感会让 `include/Process.h` 抢占系统 `<process.h>`；手工验证时使用 `-iquote include` 可避开这个既有问题。
- `CMakeLists.txt` 的测试列表已追加 `FileSystemTests`、`UserThreadTests`；没有删除原有目标。外存回归仍可用 `OSDESIGN_FS=test` 单独运行。

## 12. 边界与后续

### 12.1 已明确不做的内容

- **符号链接**：`NodeType` 没有 Symlink；硬链接已实现，符号链接留到后续。
- **多级/混合索引**：只做单级索引块；`IndexFull` 是后续扩展的提示。
- **空闲链表、成组链接**：只做位图和派生空闲区表；成组链接写报告/设计。
- **RAID、SFT、集群、后备系统**：报告与演示，不写硬件模拟。
- **事务、检查点、并发锁**：报告；没有日志恢复。
- **真实磁盘持久化**：全部内存，`format` 即重置。

### 12.2 下一步建议

1. 把 `PCB::fcb` 的关闭与 `Console` 的进程结束路径接起来（`closeAll(pid)` 已在 FileSystem 中提供）。
2. 增加符号链接（`NodeType::Symlink` + 路径解析跟随）。
3. 增加混合索引（10 直接 + 单/双/三间接），替换单级索引。
4. 用空闲链表/成组链接替换位图，做第 9 章的性能对比。
5. 把 `runConsole` 的逻辑迁到交互界面模块，外存模块只保留库接口。

## 13. 答辩时可能的追问

| 问题 | 回答要点 |
| --- | --- |
| 为什么 `FCB` 能工作？ | `FCB.h` 定义文件控制块字段；`Inode` 保存磁盘元数据，`open` 把元数据复制到 `FCB`，偏移/读写权限也放 `FCB`。 |
| 为什么不再有 `OpenFile` 旁表？ | `FCB` 已经承载打开表项的全部字段，`openFiles_` 只保存 `FCB*` 指针；打开表就是 FCB 的集合。 |
| 为什么不用 `std::filesystem`？ | 课程要求模拟文件系统内部结构；`std::filesystem` 是宿主 API，不能展示 FCB/inode/分配方式。 |
| 为什么 64 块、1KB？ | 与教材 UNIX/ext2 例子同量级，目录项 16B/inode 128B 的计算能直接对应；57 个数据块足够演示碎片。 |
| 连续分配怎么处理文件增长？ | 重新申请更大的连续段、复制旧块、释放旧块；找不到连续段返回 `NotEnoughContiguous`，这是教材指出的外部碎片代价。 |
| 链接分配为什么用 FAT？ | 显式链接把链放在内存，随机访问比隐式链接快；目录项只存首块。 |
| 索引分配为什么只有单级？ | 57 个数据块一个索引块足够；多级索引留作报告/扩展。 |
| 删除打开文件怎么不悬空？ | `openCount` + `unlinked`；目录项先删，最后一个 close 才回收 inode 和数据块。 |
| 权限为什么只有 owner/other？ | 教材访问矩阵的 PID 版 ACL 化简；完整用户/组/能力表留在报告。 |
| 缓存和调度为什么不参与文件读写？ | 课程演示中块数组是内存，缓存/调度用于展示第 9 章算法；避免把延迟引入文件系统逻辑。 |
