# 操作系统模拟系统（OSDesign）

> 操作系统课程设计项目：基于 C++20 实现一个允许多进程运行和管理的模拟操作系统。

## 项目简介

本项目围绕操作系统课程设计题目「操作系统模拟系统」展开，目标是在用户态模拟操作系统的核心机制，包括进程控制、进程调度、状态切换、互斥与同步、进程通信、死锁处理、内存分配和外存访问等，并通过 FTXUI 交互界面进行演示与测试。

通过完整实现各功能模块并撰写设计报告，加深对操作系统基本原理与实现方法的理解。

## 功能规划

| 模块 | 主要内容 |
| --- | --- |
| 进程管理 | PCB 设计；进程创建与撤销；就绪、运行、阻塞等状态切换；阻塞/唤醒、挂起/激活原语 |
| 进程调度 | 实现至少两种经典调度算法，如 FCFS、SJF、时间片轮转（RR）、优先级调度等 |
| 互斥与同步 | 互斥锁、信号量、PV 操作；生产者-消费者、读者-写者等经典同步问题 |
| 进程通信 | 共享内存、消息队列、管道等进程间通信方式的模拟 |
| 死锁处理 | 死锁预防、银行家算法（避免）、死锁检测与恢复 |
| 内存管理 | 动态分区分配与回收；首次适应；整进程换入换出；常规分页与请求分页 |
| 外存访问 | 模拟磁盘与文件系统；文件创建、读写、删除等操作 |
| 交互界面 | 命令行菜单与命令解析，支持查看进程、内存、调度等系统状态 |

## 线程与逻辑 CPU

进程拥有程序和内存，启动时只有一个主线程。活动监视器的“线程数”和终端 `ps` 都统计存活的用户线程，包括阻塞和挂起中的线程。进程结束后显示 0。

每个进程有 1 个用户线程时分配 1 个内核线程，有 2 个及以上时分配 2 个。进程内每 2 个执行 tick 轮转一次用户线程，阻塞时让出映射。全系统的内核线程再按 FCFS 或 RR 竞争两个逻辑 CPU。默认 RR 时间片为 6 tick，每个内核线程独立计时。连续运行时，一个内核时间片可容纳三个完整的用户时间片。活动监视器顶部按 CPU 1、CPU 2、内存等宽排列。每个 CPU 面板显示各自的占用率和近 60 tick 的曲线，终端 `status` 显示两个逻辑 CPU 的平均占用率。

在刚启动的活动监视器按 `r` 暂停，再按 `Alt+3`，逐行输入以下命令。若创建时返回其他 PID，请相应替换 5。

```text
run /examples/threads.txt
tick 10
thread list 5
```

[示例程序](examples/threads.txt)用同一段代码创建两个子线程。这时可看到 3 个用户线程和 2 个内核线程。用 `thread add 5 6` 可再创建一个入口为 6 的线程。用 `help thread` 查看让出和撤销命令。线程指令与退出规则见[指令说明](docs/INSTRUCTIONS.md#线程指令)。

## 通信、死锁与内存模块

按 `Alt+3` 打开模拟终端，输入 `demo list` 查看 12 个独立实验。用 `demo ff`、`demo paged`、`demo demand` 对比三种内存布局，用 `demo pressure` 看 17 个进程共用 16 个页帧。通信与死锁也可以单独演示，详见[演示步骤](操作系统模拟系统课程设计方案.md#答辩演示)和[答辩问答](docs/个人答辩问答.md)。

输入 `demo system` 即可看完整流程。命令重置进程、资源表和时钟，自动运行两个示例程序，按实际执行顺序显示指令及处理结果。两个进程退出后时钟自动停止，`demo log` 可回看过程。

第 3 拍 P1 因试分配不安全而阻塞，第 5 拍 P2 归还资源后 P1 获批，第 6 拍 P1 等待消息，第 7 拍收到 42。最后一行显示可用资源和空闲主存。

`resource demo` 依次展示申请、试分配、批准或等待、归还和自动重试；`memlab demo` 按读写顺序横向显示 FIFO 页帧、缺页和淘汰页。两次局部演示使用独立数据，可随时重复。
逐步操作和讲解见[个人部分演示](操作系统模拟系统课程设计方案.md#答辩演示)。

| 模块 | 实现内容 | 调用方式 |
| --- | --- | --- |
| `ipc/IpcManager` | FIFO 邮箱、具名共享内存、有界管道与端点管理 | 直接调用 `Core::ipc`，或使用终端 `ipc`、`pipe` 命令。进程创建时登记，退出时清理引用。 |
| `resource/ResourceManager` | 有序申请、银行家算法、死锁检测和资源回收 | 通过 C++ 接口或终端 `resource` 命令操作。终端 `recover` 会终止选出的受害进程，进程结束时清理其资源记录。 |
| `memory/MemoryManager` | 动态分区（首次适应、整进程交换）、常规分页、请求分页（FIFO） | `Dram` 默认使用请求分页。`memlab` 可独立实验三种布局，`memlab stats` 查看缺页、置换和写回次数。 |

进程指令 `REQUEST`、`RELEASE` 操作一种资源，`SEND`、`RECV` 操作邮箱，`ACCESS`、`WRITE` 访问共享缓冲区。程序中的 `REQUEST` 和 `RECV` 可以阻塞调用线程；在终端手动申请或接收不会阻塞进程。详见[指令说明](docs/INSTRUCTIONS.md#当前指令格式)。
使用 `ctest --test-dir build -R ModuleTests --output-on-failure` 可单独验证三个模块。
教材章节、地址转换和缺页处理示例见[课程设计方案](操作系统模拟系统课程设计方案.md#三内存管理)。
`docs/` 中的旧设计文档与流程图保留作参考。

## 技术栈

- **语言**：C++20
- **构建工具**：CMake 3.20+
- **代码格式化**：clang-format
- **编译器**：GCC 11+、Clang 14+ 或 MSVC 19.30+

## 目录结构

```text
OSDesign/
├── CMakeLists.txt     # CMake 构建配置
├── README.md          # 项目说明
├── main.cpp           # 默认启动界面，也支持命令行演示参数
├── include/           # 模块头文件，与 src/ 的子目录对应
│   └── interface/     # 活动监视器、文件资源管理器、终端的界面声明
├── src/
│   ├── kernel/
│   │   ├── core/      # Core、CPU、时钟和 I/O 服务
│   │   ├── ipc/       # 进程通信
│   │   ├── memory/    # 主存与内存分配
│   │   ├── process/   # 进程和就绪队列调度
│   │   ├── program/   # 指令定义与解析
│   │   └── resource/  # 资源管理与死锁处理
│   ├── interface/     # FTXUI 界面实现
│   └── scenarios/     # RR 调度与生产者—消费者演示
├── examples/          # 演示用的指令文件
├── tests/             # 单元测试与集成测试
└── docs/              # 设计文档与流程图
```

## 项目配置

### 环境准备

- 安装 CMake 3.20 及以上版本，并确保 `cmake` 已加入 `PATH`。
- 安装支持 C++20 的编译器：
  - **Windows**：Visual Studio 2022（安装「使用 C++ 的桌面开发」工作负载）
  - **macOS**：Xcode Command Line Tools（`xcode-select --install`）
  - **Linux**：GCC 11+ 或 Clang 14+（如 `build-essential`）

### 使用命令行

在项目根目录执行以下命令构建并运行主程序。
当前项目构建目标为 `OSDesign`、`format` 和 `format-check`。

```bash
cmake -S . -B build
cmake --build build -j
./build/OSDesign
```

直接启动进入 FTXUI 交互界面：默认显示活动监视器，`Alt+1/2/3` 在活动监视器、
文件资源管理器和终端之间切换，`F1` 查看快捷键，`F2` 打开调度设置。

保留原有命令行演示入口：

```bash
./build/OSDesign --rr                 # RR 调度演示
./build/OSDesign --producer-consumer  # 生产者—消费者演示
```

界面的自动运行、单步和终端 `tick` 共用 `KernelSession`，由 `ThreadScheduler` 调度、`CPU::executeThread()` 执行普通指令。
进程表中的 PC 优先显示运行线程的进度，内存占用来自 `Dram` 分区。进程结束后，`CPU %` 立即归零，`CPU(t)` 保留各线程累计执行时间。已采集的 CPU 历史仍保留在曲线上。
`demo system` 期间仅向 CPU 1 派发，便于逐拍讲解银行家算法，演示结束后恢复双 CPU。原有命令行演示保留单执行流。
启动时加载仓库的生产者、消费者和 FCFS 示例，CPU 历史从第一个实际 tick 开始采样。
`F2` 可切换 FCFS / RR；SJF、优先级尚未实现，界面会提示而不会应用。

文件浏览器、编辑器、目录操作和磁盘统计使用同一个 `FileSystem`，运行程序读取内核文件内容。
文件系统本身是内存中的模拟磁盘（64 × 1024 B），文件采用单级索引：每个文件一个索引块，索引块记录数据块号；尚无宿主文件持久化。操作默认以系统控制台 PID 0 执行。

终端输入 `help` 查看入口，`help thread/demo/fs/ipc/pipe/resource/mem/memlab/disk`（选一个主题）查看参数。
默认私有主存采用请求分页，共 16 个单元，每页 1 个单元，PCB 表有 32 个槽位。
创建进程时只建立逻辑映射。活动监视器按实际驻留量统计，尚未读写私有页时可以显示 0。
`mem translate <PID> <偏移>` 只查映射，`mem read`、`mem write` 在缺页时调入页面。
`mem partitions` 显示驻留分区，`mem stats` 显示当前内核累计缺页、置换和写回次数。
第 17 个进程可以在不挂起旧进程的情况下创建。主存已满且需要新页时，按全局 FIFO 换出最早调入的页，脏页写入模拟后备存储。

`memlab` 运行独立实验，不改变进程主存布局。`memlab init first 16 16` 使用首次适应和 16 单元的整进程交换区，
可用 `out`、`in` 对实验分区做换出、换入。整进程自动挂起仅适用于显式配置连续分区的内核会话。
该模式保留就绪挂起和阻塞挂起处理，尚未实现自动换入。两种后备数据均由内存容器模拟，独立于文件系统磁盘。
I/O、P/V 等待由现有内核自动唤醒。
完整接入范围和未实现项见 [UI 接入核查](docs/UI_INTEGRATION.md)。
`--rr` 与 `--producer-consumer` 保留原有演示入口。

### 使用 CLion

选择 `OSDesign` 运行配置，将程序参数留空，点击运行即可从 `main.cpp` 进入界面。
FTXUI 使用终端显示界面，请在运行配置中启用 `Emulate terminal in the output console`
（在输出控制台中模拟终端）。`Ctrl+Q` 退出界面。

### 常见问题

| 问题 | 解决方法 |
| --- | --- |
| 找不到 `cmake` 命令 | 安装 CMake 并配置环境变量，或直接使用 CLion 内置的 CMake |
| CMake 版本过低 | 升级到 3.20 及以上版本 |
| 编译器不支持 C++20 | 升级 GCC/Clang/MSVC，或在 IDE 中切换工具链 |
| macOS 提示缺少编译工具 | 执行 `xcode-select --install` 安装命令行工具 |

### 代码格式化

项目使用 [clang-format](https://clang.llvm.org/docs/ClangFormat.html) 统一 C++ 代码风格，
规则定义在根目录的 `.clang-format` 中。格式化通过 CMake 目标执行：

```bash
cmake --build build --target format

cmake --build build --target format-check
```

CMake 会优先使用 `-DCLANG_FORMAT_EXECUTABLE=<path>` 指定的版本，未指定时在 `PATH` 中查找；
macOS 上若找不到，会自动回退到 Xcode 自带的 clang-format。也可以手动安装：

- **macOS**：`brew install clang-format`
- **Ubuntu / Debian**：`sudo apt install clang-format`
- **Windows**：安装 LLVM，并确保 `clang-format.exe` 位于 `PATH` 中

## 组队与分工

- 每 1~4 人一组，自由组队。
- 每组提交一份课程设计报告，并在报告中明确每位成员的分工与职责。
- 建议按「进程与调度」「同步与通信」「内存与外存」「界面与测试」等模块分工，最终统一集成。

## 提交要求

- **截止时间**：第 18 周周五晚上 22:00 前。
- **提交内容**：电子版课程设计报告 + 实现代码。
- 报告应包含需求分析、系统设计、关键数据结构与算法、功能实现与测试、成员分工、总结等内容。

## 开发约定

- 提交前确保项目可以正常构建和运行。
- 提交信息应简洁描述改动内容，例如 `feat: 实现时间片轮转调度`。
- 不提交 IDE 配置和构建产物（已在 `.gitignore` 中忽略 `.idea/`、`cmake-build-*/` 和 `build/`）。
