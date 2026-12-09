# 实现计划：外存访问（教材第 8、9 章）优先，兼顾线程与交互界面

> 教材依据：汤小丹、王红玲、姜华、汤子瀛《计算机操作系统（慕课版）》，第 8 章“文件管理”（第 248–278 页）、第 9 章“磁盘存储器管理”（第 280–308 页）；线程部分参考第 2 章 2.5、2.6 节，调度参考第 3 章 3.2.4 节。
> 配套精读：[CHAPTER8.md](CHAPTER8.md)、[CHAPTER9.md](CHAPTER9.md)。
> 当前代码基线：提交 `807d697`；进程、FIFO/RR、信号量、I/O 阻塞唤醒已完成，线程、交互界面未开始。
> 实现状态：外存核心已落地到 `include/FileSystem.h`、`include/FCB.h`、`src/FileSystem.cpp`、`src/FCB.cpp`、`src/CLOCK.cpp`；线程调度器已落地到 `include/UserThread.h`、`src/UserThread.cpp`；实现说明见 [EXTERNAL_STORAGE_CODE.md](EXTERNAL_STORAGE_CODE.md)、[USER_THREAD_CODE.md](USER_THREAD_CODE.md)。
> 本次修订：外存访问从“第 8 章为主、第 9 章后续”改为“第 8 章逻辑层 + 第 9 章物理层”；新增 9.1/9.2/9.3 的核心任务，9.3.3/9.4/9.5/9.6 作为报告与演示内容，阶段顺序相应重排。

## 0. 结论先行

- **先完成“外存访问”，它同时覆盖第 8 章和第 9 章**：第 8 章负责文件、目录、FCB/索引节点、打开文件表、共享和保护；第 9 章负责连续/链接/索引分配、空闲空间管理、磁盘缓存与调度。
- 现有代码最初只有 `Dram::buffer` 和空壳 `FCB`；现在 `FCB` 已扩展为文件控制块，`Inode` 保存磁盘元数据，外存核心已落地。
- 仍然遵守“只新增/修改 `src/` 文件”的约束：新模块写成 `src/*.h` + 追加到已编译的 `src/*.cpp`，不新增独立 `.cpp`；界面用 `CLOCK::reset()` 引导，`OSDESIGN_UI=1` 启用。
- `include/FCB.h` 定义文件控制块字段；按教材 8.3.1 的“FCB 与索引节点分离”思想，`include/FileSystem.h` 的 `Inode` 保存磁盘元数据，`open` 时复制到 `FCB`，`PCB::fcb` 指向打开后的 FCB。
- 第 9 章按“核心实现 + 报告型内容”拆分：连续/链接/索引分配、位示图/空闲区表、缓存/调度做代码；RAID、SFT、集群、事务/检查点主要写报告与演示，不把项目拖成真实磁盘驱动。
- 现在允许新增/修改 `include/`、`src/`、`tests/`，但不删除已有文件/类/测试；include 放类声明，src 放实现，tests 放测试。
- 验收靠新加的 `FileSystemTests`、`UserThreadTests` + 原有 5 项 `ctest` + 界面内置 `selftest`。

### 0.1 本次交付与工作约束

| 项目 | 说明 |
| --- | --- |
| 文档 | 本文件 + `docs/CHAPTER8.md` + `docs/CHAPTER9.md` + `docs/EXTERNAL_STORAGE_CODE.md` + `docs/USER_THREAD_CODE.md` |
| 代码范围 | 允许新增/修改 `include/`、`src/`、`tests/`；不删除已有文件；`main.cpp`、`examples/`、`README.md` 不改；`CMakeLists.txt` 只追加测试目标 |
| 头文件/实现/测试 | 类声明放 `include/`，方法实现放 `src/`，测试放 `tests/`；`FileSystem.cpp` 已加入 `OSDESIGN_SOURCES`，`FCB.cpp` 只放 FCB 方法 |
| 不落新文件 | 运行时不写磁盘镜像、日志、脚本、示例数据；模拟磁盘全部在内存 |
| 测试 | 新增 `tests/FileSystemTests.cpp`、`tests/UserThreadTests.cpp`，并加入 CTest；原有测试必须保持通过 |
| 第一优先级 | 外存访问（第 8、9 章）已完成；线程机制已有核心；完整交互界面后续补齐 |

### 0.2 新的工程组织

1. **类声明与实现分离**：
   - `include/FileSystem.h`：文件系统类、inode、打开表、分配方式、缓存/调度接口；
   - `include/UserThread.h`：TCB/用户级线程调度器；
   - `src/FileSystem.cpp`：文件系统实现（已加入 `OSDESIGN_SOURCES`）；
   - `src/FCB.cpp`：`FCB::reset()`/`isOpen()`；
   - `src/UserThread.cpp`：线程调度器实现；
   - `tests/FileSystemTests.cpp`、`tests/UserThreadTests.cpp`：直接调用公开接口。
2. **`FCB` 与 `Inode` 分工**：`FCB` 是打开后的文件控制块（复制 inode 元数据 + 偏移/读写标志），`Inode` 是磁盘/目录中的持久元数据；`PCB` 没有目录/线程字段，当前目录和线程分别用旁表保存。
3. **界面入口仍借 `CLOCK::reset()`**：`main.cpp` 不改，`OSDESIGN_FS=test/demo` 控制自检或命令行；默认演示不变。
4. **测试编译**：`CMakeLists.txt` 的 `OSDESIGN_SOURCES` 增加了 `src/FileSystem.cpp`、`src/UserThread.cpp`；`FCB.cpp` 也保留在源列表中。
5. **`Console` 不能引用 `OSDESIGN_EXAMPLES_DIR`**：测试目标没有该宏；示例路径用相对字符串。

## 1. 教材对齐与本期范围

### 1.1 第 8、9 章到项目的映射

| 教材内容 | 教材节 | 本项目要做的事 | 优先级 |
| --- | --- | --- | --- |
| 文件、记录、数据项；文件属性 | 8.1.1 | `Inode` 保存类型、长度、物理位置、时间；区分流式/记录式 | P0 |
| 文件名、扩展名、文件类型 | 8.1.2 | 名称校验、文件类型（普通/目录/符号链接）、权限分类 | P0 |
| 文件系统层次结构 | 8.1.3 | `Console`（接口）→ `FileSystem`（逻辑/组织）→ `BlockDevice`（I/O 控制） | P0 |
| 文件操作、打开/关闭 | 8.1.4 | create/delete/open/close/read/write/seek；打开文件表 | P0 |
| 逻辑结构、顺序文件、寻址 | 8.2 | 流式文件 + 定长记录文件；顺序/按记录号访问 | P1 |
| 索引/索引顺序/哈希文件 | 8.2.4–8.2.6 | 只做设计说明或最小索引表，不要求全部实现 | P2 |
| FCB、索引节点 | 8.3.1 | 目录项只存 `name + ino`；`Inode` 存持久元数据；`FCB` 是打开后的控制块 | P0 |
| 单级/两级/树形/无环图目录 | 8.3.2–8.3.4 | 树形目录；根目录、子目录、路径、当前目录 | P0 |
| 目录查询 | 8.3.5 | 线性路径解析；Hash 只作为说明 | P0 |
| 文件共享 | 8.4 | 硬链接 + 链接计数；符号链接选做 | P1 |
| 文件保护 | 8.5 | 简化 ACL/权限位：拥有者 PID + owner/other RWX | P1 |
| Linux VFS、ext2 | 8.6 | 作为结构参照，不实现完整 VFS/块组 | 参考 |
| 连续组织 | 9.1.1 | 文件可选连续分配：起始块 + 块数；演示外部碎片 | P0 |
| 链接组织（显式 FAT 为主） | 9.1.2 | 文件可选链接分配：FAT 表、首块、链式查找；隐式链接选做 | P0 |
| 显式链接/FAT | 9.1.2 | FAT 表、首块、链式查找；演示随机访问 | P1 |
| 索引组织（单级） | 9.1.3 | inode 索引块；直接访问 | P0 |
| 多级/混合索引 | 9.1.3 | 10 直接 + 单/双/三间接；大文件 | P2 |
| 位示图 | 9.2.2 | 默认空闲空间管理；分配/回收；统计 | P0 |
| 空闲区表 | 9.2.1 | 连续分配用首次适应；回收合并；空闲段统计 | P0 |
| 空闲链表 | 9.2.1 | 空闲盘块链/盘区链（选一）；回收合并 | P1 |
| 成组链接 | 9.2.3 | 设计说明/演示，不要求完整实现 | P2/报告 |
| 磁盘高速缓存 | 9.3.1 | 简单 LRU 块缓存；命中率；`sync` | P1 |
| 提前读/延迟写 | 9.3.2 | 可选；至少设计说明 | P2 |
| 磁盘调度 | 7.8（9.3 相关） | FCFS/SSTF/SCAN 队列演示 | P1 |
| RAID | 9.3.3 | 报告/演示，不实现硬件 | 报告 |
| 磁盘可靠性 | 9.4 | SFT-I/II、镜像/双工、集群、备份：报告与对比 | 报告 |
| 存储新技术 | 9.5 | DAS/NAS/SAN、分布式/云、HDD/SSD：报告 | 报告 |
| 数据一致性 | 9.6 | 事务/检查点/锁：报告；可选最小日志 | P2/报告 |

### 1.2 外存访问最小闭环（本期必须完成）

1. 模拟磁盘：超级块、inode 位图、数据块位图、inode 表、数据块。
2. `Inode` 与目录项分离；根目录；目录文件；路径解析；当前目录。
3. 打开文件表；打开、关闭、读、写、定位。
4. 文件/目录的创建、删除、列目录、切换目录。
5. 权限检查（拥有者/其他用户的读、写、执行）。
6. 硬链接与链接计数；删除打开文件的延迟回收。
7. 定长记录文件：顺序访问 + 按记录号访问。
8. 三种物理组织方式：连续、链接（FAT）、索引（单级）可选，能对比块布局和访问路径。
9. 空闲空间管理：位示图分配/回收 + 连续分配的空闲区表（首次适应、合并）。
10. 外存统计：已用/空闲块、空闲段、碎片率、不同分配方式下的最大文件/访问次数。
11. 命令行入口 + `selftest` 验收。

### 1.3 明确不做（只写报告/演示）

- RAID 各级的硬件实现、SFT-I/II、磁盘镜像/双工、集群、后备系统：写设计报告与对比，不写真实硬件模拟。
- DAS/NAS/SAN、分布式/云存储、HDD/SSD/XPoint：报告与概念演示。
- 完整事务日志、检查点恢复、并发锁：报告；可选最小写前日志。
- 完整的 VFS 多文件系统挂载、ext2 块组、日志、崩溃一致性。
- 成组链接、完整多级索引的工程实现：留接口/报告。
- 用户/用户组、完整访问矩阵、能力表撤销；用 PID + 权限位简化。
- 真实磁盘持久化；全部内存模拟。

## 2. 现有基线审计

### 2.1 已完成、可复用

| 模块 | 现状 | 文件 |
| --- | --- | --- |
| PCB/进程 | 16 个固定槽；创建/子进程；READY/BLOCK/END；`PCB::process` 双向绑定 | [`src/Core.cpp`](../src/Core.cpp)、[`include/PCB.h`](../include/PCB.h) |
| 程序装载 | `Core::loadfile` 逐行解析；空行跳过；格式错误返回 `FAILURE` | [`src/Core.cpp`](../src/Core.cpp#L33-L65) |
| 调度 | FIFO 就绪队列；`Core::RR` 时间片 5 | [`src/Dispatcher.cpp`](../src/Dispatcher.cpp)、[`src/Core.cpp`](../src/Core.cpp#L88-L96) |
| CPU | 一个 tick 执行一条 COMPUTE/ACCESS/WRITE/JUMP/P/V；IO/READ 阻塞；YIELD/EXIT 事件 | [`src/CPU.cpp`](../src/CPU.cpp#L16-L90) |
| I/O | 单设备 FIFO；`CLOCK::advanceClock` 每 tick 服务队首 | [`src/IO.cpp`](../src/IO.cpp)、[`src/CLOCK.cpp`](../src/CLOCK.cpp#L15-L28) |
| 同步 | mutex/full/empty；P/V；生产者—消费者 | [`src/Core.cpp`](../src/Core.cpp#L67-L86)、[`main.cpp`](../main.cpp) |
| 时钟 | 100 ms/tick；全局 `CLOCK::t` | [`include/CLOCK.h`](../include/CLOCK.h)、[`src/CLOCK.cpp`](../src/CLOCK.cpp) |

### 2.2 与第 8、9 章的差距

| 概念 | 现有代码 | 差距 |
| --- | --- | --- |
| 文件 | 只有 `examples/*.txt` 作为程序输入 | 没有文件系统、没有 inode/目录/打开文件表 |
| FCB | [`include/FCB.h`](../include/FCB.h) 已定义控制块字段 | 打开时复制 inode 元数据；偏移/读写标志在 FCB 中 |
| 目录 | 无 | 需要根目录、目录项、路径解析、当前目录 |
| 文件操作 | 无 | 需要 create/delete/open/close/read/write/seek |
| 共享/保护 | 无 | 需要 link/linkCount、权限检查 |
| 逻辑结构 | 无 | 需要流式 + 定长记录 |
| 外存组织 | 无 | 需要连续/链接/索引三种物理结构 |
| 空闲空间 | 无 | 需要位图 + 空闲区表/链 |
| 磁盘 I/O | 无 | 需要块缓存、请求队列/调度、统计 |
| 可靠性/一致性 | 无 | 报告型：RAID/SFT/事务/检查点 |
| 界面 | `main` 固定脚本 | 需要菜单/命令解析/状态视图 |

### 2.3 必须保留的现有行为

1. `Dispatcher` 存 `Process` 拷贝，但 `pcb` 指针指向原 `Process`；`Console` 必须用 `std::deque<Process>` 保存本体。
2. `CPU::execute` 的 `JUMP` 用 `pcb->process->programs.size()` 校验；线程切换必须保证程序一致（见第 6 节）。
3. P 操作可能置 BLOCK 并挂信号量队列；调用方必须清 `cpu.pcb`，顺序与 [`main.cpp`](../main.cpp#L138-L186) 一致。
4. `CLOCK::advanceClock` 每 tick 只服务一个 I/O；进程步进必须走它。
5. 不设置 `OSDESIGN_UI` 时，现有输出与 5 项 ctest 必须不变。

## 3. 总体设计

### 3.1 分层（对应教材 8.1.3 的四层）

```text
┌───────────────────────────────────────────────┐
│ Console（命令接口，src/IO.cpp）                │
│  pwd cd ls mkdir create open read write ...    │
├───────────────────────────────────────────────┤
│ FileSystem（逻辑文件系统 + 文件组织模块）       │
│  Inode / 目录项 / 路径解析 / 打开文件表 / 权限  │
├───────────────────────────────────────────────┤
│ BlockDevice（第 9 章：物理组织与 I/O）          │
│  连续/链接/索引分配、位图/空闲区、缓存/调度      │
├───────────────────────────────────────────────┤
│ 现有 Core / CPU / Dispatcher / CLOCK            │
└───────────────────────────────────────────────┘
```

- `Console` 是“用户接口”，负责命令解析、展示、驱动进程。
- `FileSystem` 实现第 8 章 8.1–8.5 的逻辑：按名存取、目录、打开表、共享、保护。
- `BlockDevice` 实现第 9 章 9.1–9.2 的核心：连续/链接/索引分配、位图/空闲区；9.3 的缓存/调度作为可插拔层。
- 进程/线程/调度复用现有代码。

### 3.2 文件清单

| 文件 | 操作 | 内容 |
| --- | --- | --- |
| `include/FileSystem.h` | 新增 | `Inode`、目录项、打开文件表、`FileSystem` API、常量、缓存/调度声明 |
| `include/UserThread.h` | 新增 | TCB、`UserThreadScheduler` |
| `include/Console.h` | 后续 | 独立交互界面类；当前命令行演示暂在 `FileSystem::runConsole` |
| `src/FileSystem.cpp` | 新增 | 文件系统全部实现 + 当前命令行演示 |
| `src/FCB.cpp` | 修改 | `FCB::reset()`、`FCB::isOpen()` |
| `src/UserThread.cpp` | 新增 | `UserThreadScheduler` 实现 |
| `src/CLOCK.cpp` | 修改 | `#include "Console.h"`/`FileSystem.h` + `reset()` 中的 `OSDESIGN_FS` 引导 |
| `tests/FileSystemTests.cpp` | 新增 | 文件系统/分配/权限/缓存/调度测试 |
| `tests/UserThreadTests.cpp` | 新增 | 用户级线程创建/轮转/撤销测试 |
| `CMakeLists.txt` | 追加 | 把两个新测试加入 CTest，不删除现有目标 |

### 3.3 数据所有权

- `Console` 持有 `Core`、`CPU`、`std::deque<Process>`、`FileSystem`、线程调度器表。
- `FileSystem` 持有超级块、inode 数组、数据块、位图、打开文件表、每 PID 的当前目录。
- `FCB` 句柄由 `FileSystem` 在 `open` 时 `new FCB{}`，`close` 时 `delete`；`PCB::fcb` 只是引用，不拥有。
- 进程结束/撤销时，`Console` 负责关闭该进程的打开文件（遍历打开表按 PID 清理）。

### 3.4 编码约定

- 4 空格、100 列、`OSDESIGN_*_H` 头文件保护、中文注释说明“为什么”。
- 新增头文件只放声明和 `constexpr`；实现放 `.cpp`。
- 命令/路径/输出关键字用 ASCII，提示语可中文。
- 不引用 `OSDESIGN_EXAMPLES_DIR`，不写运行期文件。
- 改完执行 `cmake --build build --target format` 和 `format-check`，再跑 `ctest`。

## 4. 外存访问设计（第 8 章逻辑层 + 第 9 章物理层）

### 4.1 模拟磁盘布局

为了贴近教材 8.3.1、8.6.2 的量化例子，并让第 9 章的三种分配方式都能演示，采用 1KB 块、16B 目录项、128B 索引节点的简化布局：

| 项 | 取值 | 依据/说明 |
| --- | --- | --- |
| 块大小 | 1024 B | 教材 UNIX/ext2 例子均以 1KB 盘块讲解 |
| 块数 | 64 块（64KB） | 课程演示足够；固定大小，便于位图/空闲区管理 |
| 索引节点数 | 32 个，每个概念上 128B | ext2 的 128B inode；其中 inode 0 保留，inode 1 为根 |
| 目录项 | 16B（14B 文件名 + 2B inode 号） | 教材 UNIX 目录项 16B（14+2） |
| 文件名上限 | 14 字符 | 与 16B 目录项一致；教材 UNIX 14 字符 |
| 块 0 | 超级块 | 魔数、块大小/数量、inode 数量、空闲计数、根 inode |
| 块 1 | 数据块位图 | 1 位表示一个数据块是否空闲 |
| 块 2 | inode 位图 | 1 位表示一个 inode 是否使用 |
| 块 3–6 | inode 表（概念） | 32×128B = 4KB；实现用内存数组模拟，不逐字节序列化 |
| 块 7–63 | 数据块（57 块） | 文件内容、目录项、索引块、FAT 以外的数据都放这里 |
| inode 地址 | 10 个直接 + 1 个一次间接 + 1 个二次间接 + 1 个三次间接 | 对应教材 UNIX 13 个地址项；本期先做直接 + 一次间接，二次/三次留接口 |
| 分配方式 | 连续、链接（FAT 显式）、索引（单级/混合）三种可选 | 第 9 章 9.1 的三种物理结构；默认索引 |
| 空闲空间 | 位图 + 空闲区表（连续分配用） | 第 9 章 9.2；成组链接留报告/接口 |
| 单文件上限 | 连续/链接最多 57 块；索引按直接+间接计算 | 数据块总数 57；超过返回 `NoSpace` |
| 块缓存 | 简单 LRU，按盘块缓存 | 第 9 章 9.3.1 |

> 说明：真正的 ext2 块组、引导块、组描述符、inode 表持久化不实现；本项目用内存数组模拟“磁盘”，但**布局、字段和分配方式按教材讲解**，便于在报告中画图说明。

### 4.2 核心数据结构

```cpp
// include/FileSystem.h（只列关键字段，不是最终完整代码）
#include "../include/FCB.h"
#include "../include/PCB.h"

#include <array>
#include <bitset>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

class FileSystem {
public:
    static constexpr int BLOCK_SIZE = 1024;
    static constexpr int BLOCK_COUNT = 64;
    static constexpr int INODE_COUNT = 32;
    static constexpr int INODE_SIZE = 128;
    static constexpr int MAX_NAME_LENGTH = 14;
    static constexpr int DIRECT_BLOCKS = 10;
    static constexpr int DIR_ENTRY_SIZE = 16;
    static constexpr int INDEX_POINTERS = BLOCK_SIZE / sizeof(int);
    static constexpr int ROOT_INO = 1;

    enum class NodeType { Free, File, Directory, Symlink };
    enum class Access { Read, Write, Execute };
    enum class AllocMethod { Contiguous, Linked, Indexed };

    enum class Status {
        Ok, NotFound, Exists, NotDirectory, IsDirectory, NotEmpty, NoSpace,
        NotEnoughContiguous, NameTooLong, InvalidName, PermissionDenied,
        TooManyOpen, NotOpen, BadHandle, NotSupported, IsOpen, LinkLoop
    };

    // 教材 9.1：同一 inode 按分配方式解释不同字段。
    struct BlockMap {
        AllocMethod method = AllocMethod::Indexed;
        int start = -1;          // 连续起始块 / 链接首块
        int blockCount = 0;      // 连续块数
        int last = -1;           // 链接末块
        int indexBlock = -1;     // 单级索引块
        int direct[DIRECT_BLOCKS]{};  // 混合索引：10 个直接块
        int singleIndirect = -1;
        int doubleIndirect = -1;
        int tripleIndirect = -1;
        bool mixedIndex = true;  // true=直接+间接；false=单级 indexBlock
    };

    struct Inode {
        NodeType type = NodeType::Free;
        int ownerPid = 0;
        unsigned ownerMode = 7;   // rwx 三位
        unsigned otherMode = 5;   // r-x
        int size = 0;
        int linkCount = 0;
        int openCount = 0;
        bool unlinked = false;    // 目录项已删但仍有进程打开
        BlockMap map;             // 第 9 章物理组织
        int recordLength = 0;     // 0 = 流式文件；>0 = 定长记录
        std::int64_t ctime = 0;
        std::int64_t mtime = 0;
    };

    struct DirEntry {
        std::string name;
        int ino = 0;
    };

    // 打开表直接保存 FCB*；FCB 字段见 include/FCB.h（ino/ownerPid/path/offset/readable/...）。

    struct Stat {
        int ino = 0;
        NodeType type = NodeType::Free;
        int size = 0;
        int linkCount = 0;
        int ownerPid = 0;
        unsigned ownerMode = 0;
        unsigned otherMode = 0;
        int recordLength = 0;
        std::int64_t ctime = 0;
        std::int64_t mtime = 0;
    };

    struct SuperBlock {
        std::uint32_t magic = 0x4F534446;  // "OSDF"
        int blockSize = BLOCK_SIZE;
        int blockCount = BLOCK_COUNT;
        int inodeCount = INODE_COUNT;
        int freeBlocks = 0;
        int freeInodes = 0;
        int rootIno = ROOT_INO;
    };

    enum class DiskAlgorithm { FCFS, SSTF, SCAN };
    struct Extent {
        int start = -1;
        int count = 0;
    };
    struct CacheStats {
        int hits = 0;
        int misses = 0;
        int evictions = 0;
        int dirtyWrites = 0;
    };
    struct DiskStats {
        int reads = 0;
        int writes = 0;
        int headMoves = 0;
        int seekDistance = 0;
    };

    // private 成员（实现时放这里）：
    //   blockBitmap_、inodeBitmap_、freeExtents_、fat_、cached_、diskQueue_、
    //   defaultAlloc_、cacheStats_、diskStats_、cwd_、openFiles_
    // 具体 API 见 4.5～4.9
};
```

> 实现版本把上面的 `BlockMap` 语义平铺为 `Inode` 的 `method/start/blockCount/last/indexBlock` 字段，接口与算法不变；实际头文件见 [`include/FileSystem.h`](../include/FileSystem.h)。

#### 4.2.1 FCB 与 inode 的关系（必须讲清楚）

教材 8.3.1 的核心是“把文件名与文件描述信息分开”：

- **目录项**：只有 `name + ino`，查找时只读目录块，不读 inode。
- **磁盘索引节点**：类型、权限、块地址、长度、链接数、时间等。
- **内存打开文件表**：`open` 时把 inode 信息调入，记录打开者、偏移、读写模式。

本项目的 [`include/FCB.h`](../include/FCB.h) 已定义文件控制块字段：

- `Inode` 是磁盘/目录中的持久元数据；
- `FCB` 是 `open` 时复制出来的内存控制块，保存 ino、路径、类型、分配方式、大小、块位置、权限、偏移和读写标志；
- `openFiles_` 是 `std::vector<FCB*>`，`PCB::fcb` 指向当前打开的 FCB；`FCB.cpp` 提供 `reset()`/`isOpen()`。

### 4.3 目录与路径

#### 4.3.1 目录文件

- 目录是一种特殊文件，内容是按 16B 排列的目录项；每个目录项：14B 文件名 + 2B inode 号；inode 号为 0 表示空项。
- 根目录 inode 1，由 `format()` 创建。
- 每个目录创建时写入 `.`（指向自身）和 `..`（指向父目录）；根目录的 `..` 指向自己。
- 目录文件按需分配数据块；目录项删除后置 0，后续创建可复用空项。

#### 4.3.2 路径解析

```text
resolve(path, pid, followLast):
    cur = path 以 '/' 开头 ? ROOT_INO : cwd[pid] 对应的 inode
    按 '/' 拆分 path
    对每个分量 comp:
        comp 为空或 "."  -> 继续
        comp == ".."     -> cur = parent(cur)（通过目录项 ".."）
        cur 必须是目录，且 pid 对 cur 有 Execute 权限
        在 cur 的目录项中线性查找 comp
        找不到 -> NotFound
        cur = entry.ino
        若 cur 是符号链接且 followLast/非最后分量 -> 读取目标路径，递归解析，深度上限 8
    返回 cur
```

要点：

- 路径分量逐级查找，对应教材 8.3.5 的线性检索；`/usr/ast/mbox` 的例子可写进报告。
- 当前目录按 PID 保存：`std::unordered_map<int, std::string> cwd_`，默认 `/`。
- 目录的 `Execute` 权限表示“可进入/可穿过”，`Read` 表示“可列目录”，`Write` 表示“可在其中增删目录项”。
- 符号链接深度上限 8，超过返回 `LinkLoop`。

#### 4.3.3 目录操作

| 操作 | 规则 |
| --- | --- |
| `mkdir(path)` | 父目录存在且可写；名称合法且不重名；分配 inode + 数据块；写 `.`/`..`；父目录加目录项 |
| `rmdir(path)` | 必须是目录；只能删除空目录（除 `.`/`..` 外无项）；父目录可写；不能删根 |
| `ls(path)` | 需要目录 Read；列出名称、类型、inode 号；可隐藏 `.`/`..` |
| `cd(path)` | 解析为目录且有 Execute；更新 `cwd_[pid]` |
| `pwd()` | 返回 `cwd_[pid]` 字符串 |
| `unlink(path)` | 删除文件目录项；目录用 `rmdir`；父目录可写 |

### 4.4 打开文件表与文件操作

#### 4.4.1 打开/关闭

- `open(path, PCB* owner, read, write, FCB*& handle)`：
  1. 解析路径，得到 inode（`pid` 取 `owner->pid`，无进程时为 0）；
  2. 检查类型不是目录（目录用 `ls`/`cd`，不允许 `read/write`）；
  3. 检查权限（读/写）；
  4. 分配 `FCB{}`，把 inode 元数据复制进去，加入 `openFiles_`，`openCount++`；
  5. 返回 FCB 指针；若 `owner` 非空，把 `owner->fcb` 指向它。
- `close(handle, PCB* owner)`：
  1. 校验句柄属于该 PID；
  2. `openCount--`；
  3. 若 `unlinked && linkCount == 0 && openCount == 0`，回收 inode 和数据块；
  4. 删除 FCB 和表项，若 `owner->fcb` 指向它则置空。
- 教材的“打开表索引”对应这里的 `FCB*`；后续读写不再解析路径。
- `closeAll(pid)`：进程结束/`proc kill`/`quit` 前由 `Console` 调用，关闭该 PID 的所有 FCB；`FCB` 保存 `PCB*`，因此可以回写 `PCB::fcb = nullptr`。`format` 要求打开表为空，否则返回 `IsOpen`，避免 `PCB::fcb` 悬空。

#### 4.4.2 读/写/定位

| 操作 | 说明 |
| --- | --- |
| `read(handle, count, out)` | 从 `offset` 读最多 `count` 字节；到文件尾返回实际字节数；`offset` 前进 |
| `write(handle, data)` | 从 `offset` 写；必要时分配数据块；扩展 `size`；`offset` 前进；更新 `mtime` |
| `seek(handle, offset)` | 设置 `offset`；允许 `0..size`；越界返回错误 |
| `truncate`（可选） | 清空内容、释放块；P2 |

**三种物理组织对读写的影响（教材 9.1）**：

| 方式 | 块号映射 | 随机访问 | 增长/插入 | 失败情况 |
| --- | --- | --- | --- | --- |
| 连续 | `block(i) = map.start + i`；`map.blockCount` 记录长度 | 直接计算，最快 | 需连续空闲区；增长可能整体搬迁 | `NotEnoughContiguous` |
| 链接（FAT） | 从 `map.start` 沿 `fat_` 查下一块 | FAT 在内存，随机访问较好 | 任意空闲块，改 FAT 链 | `NoSpace` |
| 索引（单级） | `block(i) = indexBlock[i]` | 直接访问 | 分配新数据块，写索引项 | 索引项满 → 多级/`NoSpace` |
| 索引（混合） | 前 10 块用 direct，之后 single/double/triple indirect | 直接/一次/二次/三次间接 | 逐级分配索引块 | 间接块满/`NoSpace` |

- 目录文件固定使用索引方式，保证路径查找稳定。
- 普通文件创建时指定方式；界面 `alloc` 可改默认方式，`create -a contig|linked|indexed` 可覆盖。
- 读写前按 `map.method` 把逻辑块号换算为物理块号；具体函数在 4.9 统一描述。

#### 4.4.3 创建/删除

- `create(path, ownerPid, type, method, recordLength)`：父目录可写、名称合法且不重名；分配 inode 和 `BlockMap`；`linkCount=1`；如果是目录则写 `.`/`..`。
- `unlink(path, pid)`：
  - 父目录可写；找到目录项；
  - 移除目录项，`linkCount--`；
  - 若 `linkCount == 0 && openCount == 0` 立即回收；否则标记 `unlinked`，等最后一个 `close` 回收。
- 教材 8.4.1 的链接计数和“删除打开文件”的语义在这里落地。

### 4.5 逻辑结构：流式文件 + 定长记录文件

教材 8.2 的重点是逻辑结构，不是把所有结构都写成数据库。本期：

| 类型 | inode 字段 | 操作 | 说明 |
| --- | --- | --- | --- |
| 流式文件 | `recordLength = 0` | `read/write/seek` 按字节 | 默认；对应教材“无结构文件” |
| 定长记录文件 | `recordLength = L > 0` | 增加 `readRecord(index)` / `writeRecord(index, data)`；`data.size() == L` | 对应教材“定长记录顺序文件”；可按记录号随机访问 |

规则：

- `create` 时可选 `-r <L>` 建记录文件；写入必须正好 L 字节。
- `readRecord(index)` 的偏移 = `index * L`，对应教材 `A_i = i × L`。
- 记录文件仍可按字节 `read/write`，但界面优先用记录命令，避免语义混乱。
- 变长记录、索引文件、索引顺序文件、哈希文件不要求实现；在报告里说明“若扩展，可用索引表/溢出区/Hash 表”，代码留接口即可。

### 4.6 文件共享：硬链接与符号链接

#### 4.6.1 硬链接（必做）

- `link(oldPath, newPath, pid)`：
  1. 解析 `oldPath`（跟随符号链接），得到 inode；
  2. 不允许目录硬链接（避免环）；
  3. 解析 `newPath` 的父目录，要求可写且名称不重名；
  4. 在父目录增加 `name + ino`；
  5. `linkCount++`。
- 删除：`unlink` 只删目录项并递减 `linkCount`；为 0 且无打开者才回收。
- 这与教材 8.4.1 的索引节点共享一致；报告里画“两个目录项指向同一 inode，count=2”的图。

#### 4.6.2 符号链接（选做）

- `symlink(target, linkPath, pid)`：创建 `NodeType::Symlink` 的 inode，内容为 `target` 路径；父目录加目录项。
- `resolve` 遇到 Symlink 时读取内容并递归解析；深度上限 8。
- 优点/缺点按教材 8.4.2 写进报告：删除目标后链接悬空、访问开销大、可跨文件系统；本期只做同文件系统。

### 4.7 文件保护（简化访问矩阵）

教材 8.5 的访问矩阵是概念模型；实际系统用 ACL 或能力表。本项目做**最小可用保护**：

- 每个 inode 记录 `ownerPid`、`ownerMode`、`otherMode`（各 3 位 RWX）。
- 访问检查：
  - `pid == ownerPid` 用 `ownerMode`；
  - 否则用 `otherMode`；
  - `pid == 0` 视为系统控制台，拥有全部权限（仅用于界面演示和 `format`）。
- 目录：`Execute` 用于穿过，`Read` 用于 `ls`，`Write` 用于增删目录项。
- `chmod(path, ownerMode, otherMode)`：只有 owner 或 pid 0 可改。
- `stat` 输出 inode、类型、大小、链接数、拥有者、权限、记录长度、时间。
- 这是教材“访问矩阵按列实现为 ACL”的简化版；报告里说明完整 ACL/能力表的差异。

### 4.8 错误码与边界

| 场景 | 返回/行为 |
| --- | --- |
| 路径不存在 | `NotFound` |
| 父目录不存在/不是目录 | `NotFound` / `NotDirectory` |
| 名称超 14 字符、空名、含 `/` | `InvalidName` / `NameTooLong` |
| 重名创建 | `Exists` |
| 删除非空目录 | `NotEmpty` |
| 对目录 read/write | `IsDirectory` |
| 权限不足 | `PermissionDenied` |
| 数据块/inode 用尽 | `NoSpace` |
| 连续分配找不到足够长的空闲段 | `NotEnoughContiguous` |
| 打开文件数超限（每进程 8 个） | `TooManyOpen` |
| 关闭不属于自己的句柄 | `BadHandle`/`PermissionDenied` |
| 有打开句柄时格式化 | `IsOpen`（界面先 `closeAll`） |
| 名称含空格、`/`、非 ASCII 字符 | `InvalidName` |
| 符号链接循环 | `LinkLoop` |

### 4.9 磁盘存储管理（第 9 章）

#### 4.9.1 三种外存组织方式

| 方式 | inode 记录 | 块号换算 | 分配/增长 | 主要优缺点 |
| --- | --- | --- | --- | --- |
| 连续 | `map.start`、`map.blockCount` | `start + i` | 找连续空闲段；增长需相邻空闲或整体搬迁 | 顺序/随机都快；外部碎片、增长难 |
| 链接（FAT） | `map.start` | 沿 `fat_[block]` 查下一块 | 任意空闲块；改 FAT 链 | 无外部碎片、易增长；随机访问沿链、FAT 占内存 |
| 索引（单级） | `map.indexBlock` | 索引块第 i 项 | 分配数据块 + 写索引项 | 随机快、无外部碎片；索引块开销、大文件需多级 |
| 索引（混合） | `map.direct[10]`、单/双/三间接 | 直接/一次/二次/三次间接 | 按级分配索引块 | 兼顾小/中/大文件；实现复杂 |

实现要点：

- `AllocMethod` 存在 `Inode` 的 `method/start/blockCount/last/indexBlock` 字段中；`create` 时指定，默认由 `defaultAlloc_` 决定。
- `fat_` 是整盘一张表（`std::array<int, BLOCK_COUNT>`），`-1` 表示 EOF；链接文件只记录首块。
- 连续分配用 `freeExtents_` 首次适应；找不到足够长的连续段返回 `NotEnoughContiguous`。
- 索引方式先做单级索引（一个 1KB 索引块最多 256 个块号，足够 57 个数据块），再做 UNIX 混合索引（10 直接 + 单/双/三间接）；多级索引留接口。
- 隐式链接（next 指针放数据块头部）只用于对比演示/报告，不作为默认；FAT 显式链接是必做。
- 目录文件固定用索引方式，避免目录增长影响路径解析。
- `stat/df` 输出文件的分配方式、起始块/索引块/块数，便于对比。

#### 4.9.2 空闲空间管理

| 方法 | 本期 | 说明 |
| --- | --- | --- |
| 位示图 | P0 | `blockBitmap_`；分配找第一个 0，回收置 0；连续分配可找连续 0 段 |
| 空闲区表 | P0 | `freeExtents_` 按起始块排序；首次适应分配；回收时与前后空闲区合并 |
| 空闲链表 | P1/报告 | 空闲盘块链/盘区链；实现其一或只写设计 |
| 成组链接 | P2/报告 | UNIX 空闲块栈；100 块一组；只做演示/报告 |

位示图细节（教材 9.2.2）：

- 分配：扫描位图找 0；盘块号 `b = n × (i−1) + j`（行/列从 1 开始，n 为每行位数）；置 1。
- 回收：`i = (b−1) DIV n + 1`，`j = (b−1) MOD n + 1`；置 0。
- 位图与空闲区表由同一个 `allocBlock/freeBlock` 入口维护：位图负责单块/连续扫描，`freeExtents_` 负责连续分配的首次适应与合并；每次分配/回收后同步更新，避免两套结构不一致。
- `df` 输出：总块数、已用/空闲块、空闲段数、最大连续空闲段、碎片率。
- 连续分配必须用 `freeExtents_` 或位图连续扫描；链接/索引分配可用任意空闲块。

#### 4.9.3 磁盘 I/O 速度（9.3）

- **块缓存（P1）**：`std::unordered_map<int, CacheEntry>` + LRU 链表；`readBlock/writeBlock` 先查缓存；写命中标脏；`sync()` 写回；统计 hits/misses/evictions。
- **提前读/延迟写（P2）**：可在缓存层加简单预读；延迟写与 `sync` 配合；报告说明一致性风险。
- **磁盘调度（P1，教材 7.8 配合 9.3）**：`diskQueue_` 保存 `(block, arrival, seq)`；实现 FCFS、SSTF、SCAN；`disk sched <algo>`、`disk run` 输出服务顺序和移动距离；不要求与文件读写强耦合，可作为独立演示。
- **RAID（报告）**：RAID0/1/3/5 的条带、镜像、校验、容量利用率、可靠性对比；不实现硬件阵列。

#### 4.9.4 可靠性与数据一致性（9.4、9.6，报告/演示）

- SFT-I：双份目录/FAT、热修复重定向、写后读校验。
- SFT-II：磁盘镜像（同控制器）、磁盘双工（不同控制器/通道）。
- 集群：双机热备、互为备份、公用磁盘；后备系统：磁带/硬盘/光盘。
- 事务：`<T开始> <T托付> <T天折>`、旧值/新值、undo/redo；检查点；共享锁/互斥锁。
- 重复数据一致性：目录项索引节点计数与 inode `linkCount` 对比；计数器表。
- 可选 P2：给元数据操作加一个最简单的写前日志（只记录 `ino/旧值/新值`），演示 undo；不要求完整恢复算法。

#### 4.9.5 第 9 章验收

- [ ] 同一文件分别用连续、链接、索引创建，`stat` 显示不同物理结构；三种方式都能读写。
- [ ] 连续分配制造外部碎片后，新文件因无连续段返回 `NotEnoughContiguous`。
- [ ] 链接文件通过 FAT 链找到所有块；删除后 FAT 项清空。
- [ ] 索引文件通过索引块直接访问第 i 块；索引块满时返回明确错误。
- [ ] 位图分配/回收正确；`df` 的空闲段/碎片统计随操作变化。
- [ ] 空闲区表首次适应与合并正确（P1）。
- [ ] 缓存命中率、`sync` 写回统计正确（P1）。
- [ ] FCFS/SSTF/SCAN 的服务顺序与移动距离计算正确（P1）。
- [ ] 报告包含 RAID/SFT/事务/检查点的对比，不要求代码实现。

### 4.10 与“只写报告”的边界

- 第 9 章的 9.3.3 RAID、9.4 可靠性、9.5 存储新技术、9.6 事务/检查点/并发控制的完整实现不进入代码；报告里要有机制、图和优缺点对比。
- 成组链接、多级索引、隐式链接只做设计说明或最小演示，不作为 P0。
- 不实现真实磁盘、磁头/柱面/扇区几何、RAID 控制器、集群和后备系统。
- 报告里明确“本项目实现的是磁盘存储管理的模拟核心：分配、空闲空间、缓存、调度；可靠性部分是设计分析”。

### 4.11 外存访问总验收

- [ ] `format` 后根目录存在，`pwd` 为 `/`，`ls /` 正常。
- [ ] `mkdir /a`、`cd /a`、`pwd` 为 `/a`、`mkdir b`、`ls` 正确。
- [ ] `create /a/f`、`write`、`seek`、`read` 内容一致；文件跨多个数据块也正确。
- [ ] `open` 后 `PCB::fcb` 有句柄，`close` 后清空。
- [ ] 删除打开的文件：目录项消失，但句柄仍可读写；`close` 后资源回收。
- [ ] `link` 后 `stat` 的 `linkCount=2`；删除一个目录项后仍可访问；两个都删后回收。
- [ ] `chmod` 后其他 PID 读写被拒绝；owner 仍可访问。
- [ ] 定长记录文件按记录号读写正确；长度不符被拒绝。
- [ ] 三种分配方式均可创建/读写/删除，`stat` 能看到物理结构差异。
- [ ] 连续分配的碎片、链接分配的 FAT 链、索引分配的索引块均可观察。
- [ ] 位图/空闲区表、缓存、调度统计正确；边界错误码正确。
- [ ] `selftest` 外存部分全过。

## 5. 交互界面

教材依据：1.7 节“系统调用”的命令接口/程序接口，以及 8.1.4 节的文件操作；界面把课本中的 `open/read/write/close` 等系统调用映射为可视化命令。

### 5.1 启动路径

在 [`src/CLOCK.cpp`](../src/CLOCK.cpp#L10-L13) 的 `reset()` 末尾：

```cpp
#include "Console.h"
// ...
void CLOCK::reset() {
    t = 0;
    nextTick = std::chrono::steady_clock::now();
    // 仅当 OSDESIGN_UI 非空且不为 "0" 时由交互界面接管；默认演示与测试不进入。
    Console::maybeRun();
}
```

`Console::maybeRun()`（实现放 `src/IO.cpp`）：

```cpp
void Console::maybeRun() {
    const char* enabled = std::getenv("OSDESIGN_UI");
    if (enabled == nullptr || std::string_view{enabled} == "0") {
        return;
    }
    static bool entered = false;
    if (entered) {
        return;
    }
    entered = true;

    // 丢弃 main 脚本演示已排入的进程，避免界面调度到 main 的 Process 本体。
    Dispatcher::processes = {};
    Core::blockedProcesses = {};

    Console console;
    const bool ok = console.run();
    std::cout.flush();
    std::exit(ok ? 0 : 1);
}
```

注意：

- 测试环境不要设置 `OSDESIGN_UI`；默认 5 项 ctest 行为不变。
- `entered` 用函数内 `static`，`CLOCK::reset()` 可能被 `CLOCK` 构造函数调用，必须幂等。
- 退出码 0/1 用于管道冒烟判断 `selftest`。

### 5.2 菜单与命令

主菜单：

```text
1 外存访问   2 进程管理   3 线程机制   4 系统状态   5 帮助   0 退出
```

命令既可在主提示符直接输入，也可在子菜单选择；内部走同一张命令表。

#### 文件/外存命令（第 8、9 章）

| 命令 | 参数 | 行为 |
| --- | --- | --- |
| `format` | — | 格式化模拟磁盘，建根目录 |
| `pwd` | — | 打印当前目录 |
| `cd` | `<路径>` | 切换当前目录 |
| `ls` | `[路径]` | 列目录项（名称、类型、inode） |
| `mkdir` | `<路径>` | 建目录（含 `.`/`..`） |
| `rmdir` | `<路径>` | 删空目录 |
| `create` | `<路径> [-a contig\|linked\|indexed] [-r <L>]` | 建文件；`-a` 选分配方式；`-r` 建定长记录文件 |
| `rm` | `<路径>` | 删除文件/符号链接 |
| `open` | `<路径> [r\|w\|rw]` | 打开文件，成为当前句柄；有 PCB 时设置 `PCB::fcb` |
| `close` | — | 关闭当前句柄 |
| `read` | `[字节数]` | 从当前句柄读，打印内容 |
| `write` | `<文本>` | 向当前句柄写 |
| `seek` | `<偏移>` | 设置当前句柄偏移 |
| `readrec` | `<记录号>` | 读记录文件的第 i 条记录 |
| `writerec` | `<记录号> <文本>` | 写记录文件的第 i 条记录 |
| `ln` | `<源> <新路径>` | 硬链接 |
| `ln -s` | `<目标> <链接路径>` | 符号链接（选做） |
| `chmod` | `<路径> <ownerMode> <otherMode>` | 如 `rw- r--` |
| `stat` | `<路径>` | 文件状态，含分配方式/起始块/索引块 |
| `alloc` | `[contig\|linked\|indexed]` | 查看/设置默认分配方式 |
| `df` | — | 块/inode 使用、空闲段、最大连续段、碎片率 |
| `disk sched` | `<fcfs\|sstf\|scan>` | 设置磁盘调度算法 |
| `disk run` | `<起始磁道> <请求...>` | 演示调度顺序与移动距离 |
| `cache` | — | 块缓存命中/未命中/脏块统计 |
| `sync` | — | 把脏缓存写回“磁盘” |
| `fs use` | `<pid>` | 切换当前操作主体（默认 0 系统控制台） |
| `fs whoami` | — | 显示当前主体和 cwd |

> 名称规则：1–14 个 ASCII 字符，允许 `[A-Za-z0-9._-]`，不允许空格和 `/`。这样目录项正好 16B，与教材 UNIX 例子一致；中文文件名留到后续扩展。

#### 进程/线程/系统命令

| 命令 | 参数 | 行为 |
| --- | --- | --- |
| `proc create` | `<文件> [名称]` | 创建进程并载入指令 |
| `proc list` | — | PCB 表、就绪/阻塞队列 |
| `proc run` | `<n>` | 推进 n 个逻辑 tick |
| `proc step` | — | 单步 |
| `proc kill` | `<pid>` | 撤销进程 |
| `proc sem` | — | 信号量状态 |
| `mem` | — | 16 个 PCB 槽 + `Dram::buffer` 样例 |
| `thread demo` | `<n> <tick>` | 用户级线程演示 |
| `thread create/list/run/kill` | 见第 6 节 | 线程管理 |
| `status` | — | 系统快照 |
| `selftest` | — | 独立临时实例自检 |
| `help` | — | 命令表 |
| `quit` / `exit` | — | 退出 |

### 5.3 状态视图

`status` 至少包含：

```text
===== 系统状态 =====
t=12  CPU=PID 3  cwd=/a (pid=0)  ready=[...] blocked=[...]
文件系统: blocks=7/57 inodes=4/31 defaultAlloc=indexed
PID NAME STATE PC CPU IO FCB
...
当前句柄: ino=5 offset=12 mode=rw file=/a/f
物理结构: /a/f method=linked start=12 FAT=12→18→EOF
磁盘: used=7 free=50 freeRuns=3 maxFreeRun=20 frag=...
缓存: hits=12 misses=4 dirty=1
调度: algo=sstf queue=0 seekDistance=...
线程: ...
信号量: ...
```

数据来源：`CLOCK::t`、`cpu.pcb`、`Dispatcher::processes`、`Core::blockedProcesses`、`Dram::getPCBList()`、`FileSystem` 的统计/打开表/`cwd_`。

### 5.4 进程步进引擎

`Console::runTicks(n)` 必须复刻 [`main.cpp`](../main.cpp#L73-L187) 的顺序：

1. 若 `cpu.pcb == nullptr`：`cpu.contextShifter()`；取到进程则 `core.sliceUsed = 0`，打印 `READY → RUNNING`。
2. 若仍为空：本轮无进程可运行。
3. 取指令（PC 越界按 `EXIT 0`），循环执行零耗时指令 `IO/READ/YIELD/EXIT`，直到遇到 `COMPUTE/ACCESS/WRITE/JUMP/P/V`。
4. 若 `cpu.pcb == nullptr`，打印 `[t=...] IDLE`（仍要推进时钟）。
5. 记录本轮定时指令；`CLOCK::advanceClock(core)`：等待 100 ms、`t+1`、服务一次 I/O。
6. 节拍后仍空闲则下一轮。
7. 执行定时指令；处理 `IO/YIELDED/END/BLOCKED/CONTINUE`。
8. 打印 P/V 信号量与唤醒。
9. 非阻塞/非结束调用 `core.RR(&cpu)`。
10. `n` 递减，直到 0 或全部 END。

注意：`CLOCK::advanceClock` 内部会打印 `IO_SERVICE`，这是现有行为；`proc run` 的输出格式与 `main` 一致，避免破坏集成测试。

### 5.5 输入与异常

- 逐行读取，上限 256 字符；EOF 视同 `quit`。
- 数字用 `std::from_chars` 或 `try/catch` 包 `std::stoi`，失败不改状态。
- `write` 内容取命令名后的整段原文，保留空格；不支持引号转义。
- 命令处理函数不抛异常到主循环；统一捕获 `std::exception` 并打印。
- 文件命令默认以 pid 0 执行；需要演示权限时 `fs use <pid>`。

## 6. 线程机制（第 2 章 2.5、2.6）

### 6.1 教材依据与边界

- 教材 2.5 讲线程的引入、与进程的比较、线程状态和 TCB；2.6 讲线程的实现方式（用户级/内核级/混合）、创建与终止。
- 本项目实现**用户级线程**：内核（`Dispatcher`/`PCB`）只看到一个进程，线程由用户态调度器创建、切换、撤销。
- 不使用宿主 `std::thread`；不实现线程级信号量/I/O/阻塞（留到后续）。
- 线程程序允许 `COMPUTE`、`JUMP`、`ACCESS`、`WRITE`、`YIELD`，以及由调度器解释为“结束当前线程”的 `EXIT`。

### 6.2 TCB 与调度器

```cpp
class UserThreadScheduler {
public:
    enum class State { Ready, Running, Finished, Killed };

    struct Thread {
        int tid = 0;
        std::string name;
        State state = State::Ready;
        std::vector<Instruction> program;
        std::size_t pc = 0;
        int remainingTicks = 0;  // COMPUTE 被抢占时的剩余量
        int cpuTicks = 0;
    };

    explicit UserThreadScheduler(PCB* pcb, int quantum = 2);
    int create(const std::string& name, std::vector<Instruction> program);  // 失败 -1
    bool kill(int tid);
    void yield();
    bool step(CPU& cpu);
    bool finished() const;
    int currentTid() const;
    const std::vector<Thread>& threads() const;

private:
    void switchNext();
    PCB* pcb_ = nullptr;
    std::vector<Thread> threads_;
    std::deque<int> ready_;
    int current_ = -1;
    int quantum_ = 2;
    int used_ = 0;
    int nextTid_ = 1;
};
```

### 6.3 上下文切换（与现有 CPU 兼容）

```cpp
bool UserThreadScheduler::step(CPU& cpu) {
    if (current_ < 0) {
        switchNext();
        if (current_ < 0) return true;
    }
    Thread& t = threads_[current_];
    if (t.pc >= t.program.size()) { t.state = State::Finished; switchNext(); return true; }

    const Instruction instruction = t.program[t.pc];
    if (instruction.type == Instruction::Yield) { ++t.pc; switchNext(); return true; }
    if (instruction.type == Instruction::Exit) { t.state = State::Finished; switchNext(); return true; }

    // CPU::execute 的 JUMP 用 pcb->process->programs.size() 校验，必须临时换成当前线程的程序。
    std::swap(pcb_->process->programs, t.program);
    pcb_->programCounter = t.pc;
    pcb_->instructionRemainingTicks = t.remainingTicks;
    pcb_->state = PCB::RUNNING;
    cpu.pcb = pcb_;

    const CPU::State result = cpu.execute(instruction);

    t.pc = pcb_->programCounter;
    t.remainingTicks = pcb_->instructionRemainingTicks;
    t.cpuTicks += 1;
    std::swap(pcb_->process->programs, t.program);

    if (result == CPU::ERROR) { t.state = State::Killed; switchNext(); return false; }
    ++used_;
    if (t.pc >= t.program.size()) { t.state = State::Finished; switchNext(); }
    else if (used_ >= quantum_) { switchNext(); }
    return true;
}
```

- `switchNext`：把当前线程从 Running 改回 Ready（若仍可运行），取下一个 Ready 置 Running；空队列时 `current_=-1`。
- 线程结束/撤销后，若没有 Ready 线程，`finished()` 为真。
- 界面层：`thread run` 结束后 `cpu_.pcb=nullptr`，`pcb->state=PCB::READY`（还有线程）或 `END`（全部结束）；线程接管的进程从 `Dispatcher` 移除，避免和内核调度交叉。

### 6.4 线程命令

| 命令 | 行为 |
| --- | --- |
| `thread new <name> <ticks>` | 在当前线程会话中创建一个 `COMPUTE` 线程 |
| `thread run <n>` | 执行 n 个线程 tick |
| `thread list` | TCB 表：TID/名称/状态/PC/剩余/累计 CPU |
| `thread kill <tid>` | 撤销线程；当前线程则立即切换 |
| `thread demo <n> <ticks>` | 新建会话 + n 个线程，跑到结束 |
| `thread reset` | 清空线程会话 |

### 6.5 线程验收

- 3 个 `COMPUTE 5` 线程、quantum=2：每个 `cpuTicks==5`，切换顺序 1,2,3 轮转，全部 Finished。
- 单线程 `COMPUTE 5` 执行 2 tick 后 `remaining=3`、PC=0；再 3 tick 完成、PC=1。
- `kill` 当前线程后其余线程继续完成；最后一个线程结束/撤销后 `PCB` 置 END。
- 含 `IO/P/V` 的程序在 `create` 时被拒绝。
- `FileSystemTests`/`UserThreadTests` 与 `selftest` 全部通过。

## 7. 实施顺序与具体任务

### 7.1 里程碑

| 阶段 | 内容 | 退出条件 | 预估 |
| --- | --- | --- | --- |
| 0 基线 | 构建 + 5 项 ctest；确认工作区只多文档 | `ctest` 全过 | 0.5 h |
| 1 外存核心 A（第 8 章） | 块设备、inode、根目录、目录项、路径、cwd、create/open/close/read/write、最小 UI | 能 `mkdir/cd/create/write/cat`；`selftest` 核心用例过 | 2–3 天 |
| 2 外存核心 B（9.1/9.2） | 连续/链接（FAT）/索引分配；位图 + 空闲区表；`stat/df` | 三种方式均可创建/读写/删除；`df` 正确 | 2–3 天 |
| 3 外存提升（9.2/9.3） | 空闲链表/成组链接（选做）、块缓存、FCFS/SSTF/SCAN、可靠性/一致性报告 | 缓存/调度演示正确；报告章节完成 | 1.5–2 天 |
| 4 文件完善 | 删除延迟回收、硬链接、权限、定长记录、边界 | 4.11 验收清单过 | 1.5–2 天 |
| 5 界面完善 | 主菜单、状态视图、错误提示、管道冒烟、进程命令 | 默认模式回归 + 界面可演示 | 1 天 |
| 6 线程 | TCB、调度器、命令、selftest | 6.5 全过 | 1.5–2 天 |
| 7 收尾 | 回归、格式化、清理、检查清单 | 第 9 节全勾 | 0.5–1 天 |

### 7.2 第 1～3 阶段的具体任务（按顺序做）

1. **`include/FileSystem.h`**：写常量、`NodeType`、`AllocMethod`、`Status`、`Inode`、`DirEntry`、`Stat`、`FileSystem` 声明；头文件只声明，不实现。
2. **`src/FileSystem.cpp` 块设备层**：
   - `format()`：清零、标记元数据块、建根 inode 1、根目录 `.`/`..`；
   - `allocBlock/freeBlock`、`allocInode/freeInode`、`fat_` 初始化；
   - `readBlock/writeBlock`（先直接内存数组，后续加缓存）；
   - 提供 `usedBlocks/freeBlocks/usedInodes`。
3. **目录与路径**：
   - 目录项编解码（14B 名称 + 2B ino；用 `memcpy` 避免对齐问题）；
   - `readDir/addEntry/removeEntry`；
   - `resolve`、`chdir/getcwd`、`mkdir/rmdir/ls`；
   - 路径分割与 `.`/`..` 处理，深度/长度限制。
4. **打开文件表与基础文件操作**：
   - `create/unlink`；`open/close`、句柄映射、`openCount`、`PCB::fcb` 绑定；
   - `read/write/seek`；逻辑块号到物理块号的映射按 `map.method` 分派；
   - 错误码统一由 `statusText` 转中文。
5. **最小界面**：
   - `include/Console.h` + `src/IO.cpp`（后续）：`format/pwd/cd/ls/mkdir/create/write/cat/stat/df/help/quit`；当前演示入口在 `FileSystem::runConsole`；
   - `src/CLOCK.cpp` 引导钩子；
   - `selftest` 文件核心用例。
6. **9.1 分配方式**：
   - 连续：`freeExtents_` 首次适应；`start/blockCount`；碎片统计；
   - 链接：`fat_` 表、`start`、EOF；读写沿链；
   - 索引：单级索引块；混合索引（10 直接 + 单/双/三间接）至少做单级 + 一次间接；
   - `alloc`/`create -a` 切换，`stat` 显示方式。
7. **9.2 空闲空间**：
   - 位图分配/回收；`df` 的空闲段/最大连续段；
   - 空闲区表首次适应 + 回收合并（P1）；
   - 成组链接只写设计/演示（P2）。
8. **9.3 缓存/调度**：
   - LRU 块缓存、`sync`、命中率；
   - FCFS/SSTF/SCAN 请求队列与移动距离；
   - 提前读/延迟写/RAID 作为报告或 P2。
9. **第 4 阶段**：删除打开文件、硬链接、`chmod`、`stat`、定长记录、边界用例、`fs use`。
10. **第 5 阶段**：进程命令、状态视图、菜单、管道冒烟、错误处理。
11. **第 6 阶段**：线程实现与命令。
12. **第 7 阶段**：全量回归、`format`/`format-check`、清理临时输出。

### 7.3 每一步的完成定义

- 编译通过，不新增 `.cpp`，链接能找到新符号。
- 新功能有 `selftest` 断言或界面可复现命令。
- 现有 5 项 ctest 仍全过（尤其 `RRIntegration`、`ProducerConsumerIntegration`）。
- 不设置 `OSDESIGN_UI` 时输出不变。

## 8. 验证方案

### 8.1 构建与现有测试

```bash
cmake -S . -B build
cmake --build build -j
ctest --test-dir build --output-on-failure
```

### 8.2 `selftest` 外存用例

| 类别 | 断言 |
| --- | --- |
| 格式化/根目录 | 根 inode 存在；`pwd=/`；根目录可列 |
| 目录 | `mkdir`、`cd`、`pwd`、`rmdir`；非空目录拒绝删除；根不能删 |
| 路径 | 绝对/相对路径；`.`/`..`；不存在/非目录/超长名称 |
| 文件 | create/write/read/seek；跨块；空文件；覆盖写；文件尾读 |
| 打开表 | open 返回句柄；offset 正确；close 后再用报错；多进程句柄隔离 |
| 删除打开文件 | 目录项消失，句柄仍可读；close 后回收 |
| 硬链接 | linkCount 2；删一个仍可访问；全删回收 |
| 权限 | owner/other 的 rwx；目录 execute 才能 cd；chmod 后其他 PID 被拒 |
| 记录文件 | 记录号寻址；长度不符拒绝；越界 |
| 连续分配 | `create -a contig`；块地址连续；碎片导致 `NotEnoughContiguous` |
| 链接分配 | `create -a linked`；FAT 链完整；删除后 FAT 项清空 |
| 索引分配 | `create -a indexed`；索引块可定位第 i 块；索引满报错 |
| 位图/空闲区 | 分配/回收计数正确；空闲区表首次适应与合并；`df` 碎片统计 |
| 缓存/调度 | 缓存命中/未命中、`sync`；FCFS/SSTF/SCAN 服务顺序与移动距离 |
| 资源 | 磁盘满、inode 满、重复名、名称超长 |
| 符号链接（选做） | 解析、悬空、循环上限 |

`selftest` 使用独立 `FileSystem` 临时实例，不污染当前会话；失败打印 `[FAIL]`，退出码 1。

### 8.3 管道冒烟（不新增脚本）

```powershell
$env:OSDESIGN_UI = "1"
@(
  "format",
  "mkdir /home",
  "cd /home",
  "create a.txt",
  "open a.txt rw",
  "write hello",
  "seek 0",
  "read 5",
  "close",
  "cat a.txt",
  "mkdir d1",
  "ln /home/a.txt /home/d1/hard.txt",
  "stat /home/a.txt",
  "chmod /home/a.txt r-- r--",
  "alloc linked",
  "create /home/l.txt",
  "open /home/l.txt rw",
  "write abc",
  "seek 0",
  "read 3",
  "close",
  "stat /home/l.txt",
  "df",
  "disk run 50 10 30 20",
  "cache",
  "sync",
  "selftest",
  "quit"
) | .\build\OSDesign.exe
$LASTEXITCODE
```

Linux/macOS 把最后一行换成 `./build/OSDesign`。`write/read/seek` 只操作当前打开句柄，所以冒烟里先 `open`；`create` 只创建文件，不自动打开。

### 8.4 手工演示

1. `format` → `mkdir /home` → `cd /home` → `create a.txt` → `open a.txt rw` → `write` → `seek 0` → `read` → `close`。
2. `ln /home/a.txt /home/a2.txt` → `stat` 看 linkCount=2 → `rm /home/a.txt` → `cat /home/a2.txt` 仍可读。
3. `chmod /home/a.txt r-- r--` → `fs use 1` → `open /home/a.txt w` 被拒。
4. 三种分配方式对比：`alloc contig` → `create c.bin` → 写多块 → 删掉中间文件制造碎片 → 再建连续文件失败；`alloc linked` → `create l.bin` → `stat` 看 FAT 链；`alloc indexed` → `create i.bin` → `stat` 看索引块。
5. `df`、`cache`、`sync`、`disk run` 观察空闲空间、缓存和调度。
6. `thread demo 3 6`。
7. `status` 查看全部状态。

### 8.5 格式化

```bash
cmake --build build --target format
cmake --build build --target format-check
```

新增 `src/*.h` 已被 `format` 的 glob 覆盖（[CMakeLists.txt](../CMakeLists.txt#L62-L68)），不需要改 CMake。

## 9. 风险与对策

| 风险 | 影响 | 对策 |
| --- | --- | --- |
| 第 9 章范围过大（RAID/可靠性/事务） | 代码做不完、偏离文件系统主线 | 核心只做 9.1/9.2/9.3；9.3.3/9.4/9.5/9.6 写报告与演示 |
| 三种分配策略互相干扰 | 读写/删除逻辑分叉、bug 多 | 统一 `blockAt`/`ensureBlocks` 抽象；每种策略单独 selftest |
| 连续分配外部碎片 | 文件增长失败、演示卡住 | 预留空闲区表；明确 `NotEnoughContiguous`；报告分析碎片 |
| FAT 表/索引块与数据块混淆 | 数据被覆盖、文件损坏 | FAT/索引块由位图单独分配；块内容有类型标记；selftest 校验 |
| 树形目录/路径解析 bug | 找不到文件、死循环、越界 | 逐分量解析；`.`/`..` 特殊处理；符号链接深度上限；selftest 覆盖 |
| 打开表泄漏 | 删除文件不回收、句柄指向已释放 inode | `openCount` + `unlinked`；close 统一回收；进程结束按 PID 清理 |
| FCB 字段/生命周期错误 | 句柄悬空、偏移错乱 | 打开时复制元数据；close 释放 FCB；`FileSystemTests` 校验 `reset/isOpen` |
| 权限模型被批“太简单” | 与教材访问矩阵有差距 | 报告说明 ACL 简化；保留 `chmod/stat`；可扩展 ACL 表 |
| 新增 `.cpp` 不编译 | 功能“写完不生效” | 所有实现追加到已编译 `.cpp`；链接错误优先检查源列表 |
| 引导钩子被测试触发 | ctest 卡在交互界面 | 只在 `OSDESIGN_UI` 设置时进入；函数内 static 防重入 |
| 100 ms/tick 使演示慢 | 体验差 | `proc run` 用小步数；文件命令不推进时钟 |
| 中文输出乱码 | 演示效果差 | 源码 UTF-8；命令名 ASCII；必要时控制台 `chcp 65001` |
| 时间不够 | 记录/链接/保护做不完 | 先保证 4.11 的外存 P0；P1/P2 可留接口并在报告写明 |

## 10. 提交前检查清单

- [ ] `git status --short` 只包含：本文件、`docs/CHAPTER8.md`、`docs/CHAPTER9.md`、`docs/EXTERNAL_STORAGE_CODE.md`、`include/FileSystem.h`、`include/UserThread.h`、`include/FCB.h`、`src/FileSystem.cpp`、`src/FCB.cpp`、`src/UserThread.cpp`、`src/CLOCK.cpp`、`tests/FileSystemTests.cpp`、`tests/UserThreadTests.cpp`、`CMakeLists.txt`；没有 `main.cpp`、`examples/`、`README.md` 的改动。
- [ ] 没有新增 `.cpp`；`OSDESIGN_SOURCES` 未改，只追加了测试目标。
- [ ] 不设置 `OSDESIGN_FS` 时默认演示输出不变，原有 5 项 ctest 全过。
- [ ] 设置 `OSDESIGN_FS=test` 后 `selftest` 全过；`OSDESIGN_FS=demo` 可进入命令行。
- [ ] 新增 `FileSystemTests`、`UserThreadTests` 加入 CTest 并通过。
- [ ] 外存 P0（第 8 章 + 9.1/9.2）全部完成；P1 至少完成空闲链表/缓存/调度/混合索引中的两项。
- [ ] `format` + `format-check` 通过；格式化后重新构建、重跑测试。
- [ ] 报告中写明第 8、9 章的分工、三种分配方式对比、`FCB`/`Inode` 分工、简化 ACL、RAID/可靠性的边界。
- [ ] 没有临时调试输出、临时文件或未实现的 TODO 承诺。

## 附录 A：`FileSystem` 接口骨架（声明级）

```cpp
class FileSystem {
public:
    // 常量与类型见 4.2
    Status format();

    Status create(const std::string& path, int ownerPid, NodeType type,
                  AllocMethod method, int recordLength = 0);
    Status unlink(const std::string& path, int pid);
    Status mkdir(const std::string& path, int ownerPid);
    Status rmdir(const std::string& path, int pid);
    Status list(const std::string& path, int pid, std::vector<DirEntry>& out);

    Status open(const std::string& path, PCB* owner, bool read, bool write, FCB*& handle);
    Status close(FCB* handle, PCB* owner);
    Status closeAll(int pid);
    Status read(FCB* handle, int pid, std::size_t count, std::string& out);
    Status write(FCB* handle, int pid, std::string_view data);
    Status seek(FCB* handle, int pid, std::size_t offset);
    Status readRecord(FCB* handle, int pid, int index, std::string& out);
    Status writeRecord(FCB* handle, int pid, int index, std::string_view data);

    Status link(const std::string& oldPath, const std::string& newPath, int pid);
    Status symlink(const std::string& target, const std::string& linkPath, int pid);
    Status chmod(const std::string& path, int pid, unsigned ownerMode, unsigned otherMode);
    Status stat(const std::string& path, int pid, Stat& out);

    Status chdir(const std::string& path, int pid);
    Status getcwd(int pid, std::string& out) const;
    Status resolve(const std::string& path, int pid, int& ino, bool followLast = true);

    AllocMethod defaultAlloc() const;
    void setDefaultAlloc(AllocMethod method);
    int usedBlocks() const;
    int freeBlocks() const;
    int usedInodes() const;
    int freeRuns() const;
    int largestFreeRun() const;
    const std::vector<FCB*>& openFiles() const;
    CacheStats cacheStats() const;
    DiskStats diskStats() const;
    void sync();
    static const char* statusText(Status status);

private:
    // 超级块、inode 数组、数据块、blockBitmap_、inodeBitmap_、freeExtents_、
    // fat_、cached_、diskQueue_、defaultAlloc_、cwd_、打开表...
    int allocBlock();
    int allocContiguous(int count);
    int allocIndexBlock();
    int mapBlock(const Inode& inode, int logicalBlock) const;
    Status freeInodeBlocks(Inode& inode);
    Status readBlock(int block, std::array<char, BLOCK_SIZE>& out);
    Status writeBlock(int block, const std::array<char, BLOCK_SIZE>& data);
};
```

## 附录 B：第 9 章“只写报告/演示”的清单

以下内容不进入外存核心代码，但必须在报告中有机制、图和优缺点对比：

1. RAID 0/1/3/5 的条带、镜像、校验、容量利用率与可靠性（9.3.3）。
2. SFT-I 的双份目录/FAT、热修复、写后读校验；SFT-II 的磁盘镜像/双工（9.4.1–9.4.2）。
3. 集群容错三种模式与后备系统（9.4.3–9.4.4）。
4. DAS/NAS/SAN、分布式/云存储、HDD/SSD/XPoint（9.5）。
5. 事务日志/undo/redo、检查点、共享锁/互斥锁、重复数据一致性（9.6）。
6. 成组链接、隐式链接、多级索引的完整实现可作为选做；至少写清设计思路。

这些内容与代码核心的边界在 4.10 已经写明：**外存核心做分配、空闲空间、缓存、调度；可靠性/一致性部分是设计分析。**
