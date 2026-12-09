# 操作系统模拟系统（OSDesign）

> 操作系统课程设计项目：基于 C++20 实现一个允许多进程运行和管理的模拟操作系统。

## 项目简介

本项目围绕操作系统课程设计题目「操作系统模拟系统」展开，目标是在用户态模拟操作系统的核心机制，包括进程控制、进程调度、状态切换、互斥与同步、进程通信、死锁处理、内存分配、外存访问以及线程机制等，并通过 FTXUI 交互界面进行演示与测试。

通过完整实现各功能模块并撰写设计报告，加深对操作系统基本原理与实现方法的理解。

## 功能规划

| 模块 | 主要内容 |
| --- | --- |
| 进程管理 | PCB 设计；进程创建与撤销；就绪、运行、阻塞等状态切换；阻塞/唤醒、挂起/激活原语 |
| 进程调度 | 实现至少两种经典调度算法，如 FCFS、SJF、时间片轮转（RR）、优先级调度等 |
| 互斥与同步 | 互斥锁、信号量、PV 操作；生产者-消费者、读者-写者等经典同步问题 |
| 进程通信 | 共享内存、消息队列、管道等进程间通信方式的模拟 |
| 死锁处理 | 死锁预防、银行家算法（避免）、死锁检测与恢复 |
| 内存管理 | 内存分配与回收；首次适应、最佳适应等分配算法；分页/分段；换入换出 |
| 外存访问 | 模拟磁盘与文件系统；文件创建、读写、删除等操作 |
| 线程机制 | 用户级线程的创建、调度与撤销 |
| 交互界面 | 命令行菜单与命令解析，支持查看进程、内存、调度等系统状态 |

## 通信、死锁与内存模块

接口在 `include/kernel/`，实现在 `src/kernel/`，按职责划分：

| 模块 | 已实现 | 调用方式 |
| --- | --- | --- |
| `ipc/IpcManager` | 共享区关联与回收、FIFO 邮箱、定长管道及端点关闭 | 从 `Core::ipc` 调用；进程创建时登记，退出时清理引用。空邮箱、空管道和满管道返回 `WouldBlock` 供调用方重试 |
| `resource/ResourceManager` | 有序申请、银行家算法、死锁检测，以及选择受害者并回收其资源 | 独立 C++ 接口；回收后返回获批的等待 PID，由上层决定是否终止或唤醒进程 |
| `memory/MemoryManager` | 首次／最佳适应、分页、分段、动态分区换入换出 | 默认运行仍经 `Dram` 使用首次适应；其他内存模式可分别配置并独立运行 |

现有指令程序继续使用 `ACCESS`、`WRITE` 访问原共享缓冲区。具名共享区、邮箱、管道和资源请求
目前通过 C++ 接口调用，尚未扩展指令集或接入调度等待队列。可用
`ctest --test-dir build -R ModuleTests --output-on-failure` 单独验证这些模块。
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

界面的自动运行、单步和终端 `tick` 共用 `KernelSession`，直接调用现有
`CPU::execute()`、`Core::RR()`、`Dispatcher` 和 I/O、信号量逻辑。
进程表中的 PC、CPU 时间、指令剩余时间与状态来自真实 PCB，内存占用来自 `Dram` 分区。
启动时加载仓库的生产者、消费者和 FCFS 示例，CPU 历史从第一个实际 tick 开始采样。
`F2` 可切换 FCFS / RR；SJF、优先级尚未实现，界面会提示而不会应用。

文件浏览器仍是界面内的虚拟文件树；运行程序时将当前编辑内容交给内核指令解析器。
它尚未接入内核文件系统。`--rr` 与 `--producer-consumer` 保留原有演示入口。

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
