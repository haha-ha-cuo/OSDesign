#include "scenarios/ModuleDemo.h"
#include "interface/ModuleCommands.h"
#include "interface/TerminalView.h"
#include "interface/Theme.h"

#include <algorithm>
#include <array>
#include <initializer_list>
#include <stdexcept>

namespace interface {
namespace {

using Table = std::vector<std::vector<std::string>>;

// 中文和数字占用的终端列数不同，按实际显示宽度对齐。
void PrintTable(AppState& state, const Table& rows, const std::string& indent = {}) {
    std::vector<int> widths(rows.front().size());
    for (const auto& row : rows)
        for (std::size_t i = 0; i < row.size(); ++i)
            widths[i] = std::max(widths[i], theme::TextWidth(row[i]));

    for (const auto& row : rows) {
        std::string line;
        for (std::size_t i = 0; i < row.size(); ++i) {
            if (i > 0) line += "   ";
            line += i + 1 == row.size() ? row[i] : theme::FitText(row[i], widths[i]);
        }
        AppendTerminal(state, indent + line);
        if (&row == &rows.front()) {
            int width = 3 * (widths.size() - 1);
            for (int column : widths)
                width += column;
            AppendTerminal(state, indent + std::string(width, '-'));
        }
    }
}

std::string Amounts(std::span<const int> values) {
    std::string text;
    for (int value : values) {
        if (!text.empty()) text += " ";
        text += std::to_string(value);
    }
    return text.empty() ? "-" : text;
}

std::string BankState(const ResourceManager& bank) {
    return "Allocation=(" + Amounts(bank.table().at(1).allocation) + "," +
           Amounts(bank.table().at(2).allocation) + ")  Available=" + Amounts(bank.available());
}

void ShowRequest(AppState& state, ResourceManager& bank, int pid) {
    AppendTerminal(state, "P" + std::to_string(pid) + "  REQUEST 1  →  试分配");
    ResourceManager::SafetyTrace trace;
    const auto result = bank.request(pid, std::array{1}, &trace);
    Table rows{{"Process", "Work", "Need", "Allocation", "Work+Alloc", "Finish"}};
    std::string sequence;
    for (const auto& step : trace) {
        std::string after = "-";
        if (step.finished) {
            after = std::to_string(step.work[0] + step.allocation[0]);
            if (!sequence.empty()) sequence += " → ";
            sequence += "P" + std::to_string(step.pid);
        }
        rows.push_back({"P" + std::to_string(step.pid), Amounts(step.work), Amounts(step.need),
                        Amounts(step.allocation), after, step.finished ? "true" : "false"});
    }
    PrintTable(state, rows, "    ");
    // 检查表是试分配副本，结论行只读取请求处理后的真实资源表。
    const auto outcome = result == ResourceManager::RequestResult::Granted
                             ? "批准，安全序列：" + sequence
                             : "撤销试分配，P" + std::to_string(pid) + " 等待";
    AppendTerminal(state, "    " + outcome + "  " + BankState(bank));
}

std::string StepLine(std::string_view tick, std::string_view process, std::string_view action,
                     const std::string& result) {
    return theme::FitText(tick, 7) + theme::FitText(process, 7) + theme::FitText(action, 14) +
           result;
}

// 复用终端的参数解析和内核调用，展示的结果来自本次执行。
void RunExample(AppState& state, const std::string& title,
                std::initializer_list<std::string_view> commands, const std::string& takeaway) {
    AppState local;
    local.running = false;
    std::string error;
    for (const auto* name : {"P1", "P2"}) {
        if (!local.kernel->Create(name, "", "EXIT 0", error, 4,
                                  KernelSession::PageAccess::ExplicitOnly))
            throw std::invalid_argument(error);
    }
    SyncKernelState(local);
    AppendTerminal(state, title);
    for (auto command : commands) {
        local.terminalLines.clear();
        ExecuteModuleCommand(local, command);
        std::string row = std::string(command) + "  →  ";
        for (const auto& line : local.terminalLines) {
            AppendTerminal(state, row + line.text, line.error);
            row = "    ";
        }
    }
    AppendTerminal(state, takeaway);
}

void RunPressureDemo(AppState& state) {
    KernelSession session;
    auto& dram = session.memory();
    const int last = Dram::privateMemoryUnits + 1;
    std::string error;
    for (int i = 1; i <= last; ++i) {
        if (!session.Create("P" + std::to_string(i), "", "EXIT 0", error, 1,
                            KernelSession::PageAccess::ExplicitOnly))
            throw std::invalid_argument(error);
    }
    Table rows{{"操作", "驻留", "P1", "缺页", "置换", "写回"}};
    const auto sample = [&](std::string step) {
        const auto stats = dram.privateMemory().stats();
        rows.push_back({step, std::to_string(session.memoryUsed()),
                        session.memoryUsed(1) ? "在内存" : "未驻留", std::to_string(stats.faults),
                        std::to_string(stats.evictions), std::to_string(stats.writeBacks)});
    };
    sample("创建全部进程");
    dram.writePrivate(1, 0, 42);
    sample("P1 写 42");
    for (int pid = 2; pid < last; ++pid)
        dram.readPrivate(pid, 0);
    sample("其余页帧填满");
    dram.readPrivate(last, 0);
    sample("P" + std::to_string(last) + " 读");
    const auto value = dram.readPrivate(1, 0);
    sample("P1 再读");
    AppendTerminal(state, "主存压力  |  " + std::to_string(last) + " 个进程各申请 1 页");
    PrintTable(state, rows);
    AppendTerminal(state, "P1 读回 " + std::to_string(value.value()) + "，就绪队列仍有 " +
                              std::to_string(session.readyPids().size()) + " 个进程。");
}

} // namespace

void RunModuleDemo(AppState& state, std::string_view name) {
    if (name == "banker") return RunBankerDemo(state);
    if (name == "fifo") return RunFifoDemo(state);
    if (name == "pressure") return RunPressureDemo(state);
    if (name == "ff") {
        RunExample(state, "首次适应  |  16 单元，释放两块后先试申请 7，再申请 4",
                   {"memlab init first 16 0", "memlab alloc 1 6", "memlab alloc 2 2",
                    "memlab alloc 3 4", "memlab alloc 4 4", "memlab free 1", "memlab free 3",
                    "memlab partitions", "memlab alloc 5 7", "memlab alloc 5 4",
                    "memlab translate 5 0", "memlab free 5", "memlab free 2", "memlab free 4",
                    "memlab partitions"},
                   "6 + 4 无法连续分配 7。申请 4 先用低地址的 6，释放后合并。");
    } else if (name == "swap") {
        RunExample(state, "整进程交换  |  主存 8，交换区 4，P2 复用 P1 的原分区",
                   {"memlab init first 8 4", "memlab alloc 1 4", "memlab write 1 3 57",
                    "memlab translate 1 3", "memlab out 1", "memlab alloc 2 4", "memlab read 2 3",
                    "memlab in 1", "memlab translate 1 3", "memlab read 1 3"},
                   "比较两次 translate。换入后物理地址改变，逻辑偏移和原值不变。");
    } else if (name == "paged") {
        RunExample(state, "基本分页  |  页长 4，中间页帧留给 P2，P4 申请 7 单元",
                   {"memlab init paged 12 4", "memlab alloc 1 4", "memlab alloc 2 4",
                    "memlab alloc 3 4", "memlab free 1", "memlab free 3", "memlab alloc 4 7",
                    "memlab partitions", "memlab translate 4 3", "memlab translate 4 4",
                    "memlab translate 4 6", "memlab translate 4 7"},
                   "逻辑地址 3 到 4 跨页。末页只允许访问 3 个单元，偏移 7 越界。");
    } else if (name == "demand") {
        RunExample(state, "请求分页  |  临时内核，P1、P2 各申请 4 单元，每页 1 单元",
                   {"mem partitions", "mem translate 1 2", "mem stats", "mem write 1 2 42",
                    "mem translate 1 2", "mem read 1 2", "mem stats", "mem read 2 2",
                    "mem partitions", "mem stats"},
                   "查地址不调页，首次读写才调入。同一偏移在不同进程中独立映射。");
    } else if (name == "mailbox") {
        RunExample(state, "FIFO 邮箱  |  P1 连发两条消息，P2 尝试接收三次",
                   {"ipc send 1 2 17", "ipc send 1 2 42", "ipc recv 2", "ipc recv 2", "ipc recv 2"},
                   "接收会取走队首消息。空邮箱的手动接收返回 WouldBlock。");
    } else if (name == "shared") {
        RunExample(state, "具名共享内存  |  先验证未关联的访问会被拒绝",
                   {"ipc create 1 data 2", "ipc write 1 data 1 42", "ipc read 2 data 1",
                    "ipc attach 2 data", "ipc read 2 data 1", "ipc read 2 data 1",
                    "ipc write 2 data 1 99", "ipc read 1 data 1", "ipc detach 1 data",
                    "ipc detach 2 data", "ipc create 1 data 2", "ipc read 1 data 1"},
                   "读取不消费数据。最后一个成员分离后回收，同名重建时清零。");
    } else if (name == "pipe") {
        RunExample(state, "有界管道  |  P1 写，P2 读，容量 1",
                   {"pipe create 2 1 1", "pipe read 1 2", "pipe write 1 1 42", "pipe write 1 1 57",
                    "pipe close 1 1 w", "pipe read 1 2", "pipe read 1 2", "pipe create 2 1 1",
                    "pipe close 2 2 r", "pipe write 2 1 99"},
                   "空读或满写需重试。写端关闭后可读完缓存，读端全关则写失败。");
    } else if (name == "ordered") {
        RunExample(state, "死锁预防  |  资源按 A、B 递增编号，对比逆序和顺序申请",
                   {"resource init ordered 1 1", "resource register 1 1 1",
                    "resource request 1 0 1", "resource request 1 1 0", "resource release 1 0 1",
                    "resource request 1 1 0", "resource request 1 0 1", "resource table"},
                   "持有 B 再申请 A 被拒绝。统一递增顺序破坏循环等待条件。");
    } else if (name == "deadlock") {
        RunExample(state, "死锁检测与解除  |  两类资源各 1 份，观察交叉申请前后",
                   {"resource init detection 1 1", "resource register 1 1 1",
                    "resource register 2 1 1", "resource request 1 1 0", "resource request 2 0 1",
                    "resource safe", "resource deadlock", "resource request 1 0 1",
                    "resource request 2 1 0", "resource table", "resource deadlock",
                    "resource recover", "resource deadlock", "resource release 1 1 1",
                    "resource available"},
                   "安全性看最大需求，检测看当前等待。解除后重试幸存进程的申请。");
    } else {
        throw std::invalid_argument("未知演示，请输入 demo list");
    }
}

std::vector<KernelSession::Event> RunSystemMemoryStep(KernelSession& kernel, int pid) {
    const auto& entry = kernel.entries().at(pid);
    const auto& pcb = *entry.process.pcb;
    const bool receiver = pid == 1 && entry.path == "/examples/task_a.txt";
    const bool sender = pid == 2 && entry.path == "/examples/task_b.txt";
    if (pcb.state == PCB::END || (!receiver && !sender)) return {};

    auto& dram = kernel.memory();
    const auto& memory = dram.privateMemory();
    std::vector<KernelSession::Event> events;
    const auto record = [&](std::string action, std::string result) {
        events.push_back({kernel.tick(), pid, std::move(result), std::move(action)});
    };

    // 两个程序首次运行时分别访问接收缓冲区和发送方工作区，批量读取合并为一行。
    if (pcb.CPUTime == 1) {
        const int pages = receiver ? 1 : kSystemSenderPages;
        const auto before = memory.stats();
        for (int page = 0; page < pages; ++page)
            dram.readPrivate(pid, page);
        const auto after = memory.stats();
        record(receiver ? "读页 0" : "读页 0~" + std::to_string(pages - 1),
               "缺页 " + std::to_string(after.faults - before.faults) + " 次，主存 " +
                   std::to_string(kernel.memoryUsed()) + "/" +
                   std::to_string(Dram::privateMemoryUnits));
        return events;
    }

    // 仅在接收后的计算完成时处理消息，提前投递与阻塞唤醒都使用实际收到的值。
    const auto pc = pcb.programCounter;
    const auto& code = entry.process.programs;
    if (!receiver || pcb.instructionRemainingTicks || pc < 2 ||
        code[pc - 2].type != Instruction::RECV || code[pc - 1].type != Instruction::COMPUTE)
        return {};

    const auto access = [&](int page, bool write) {
        const auto before = memory.stats();
        int value = pcb.lastReadValue;
        if (write) dram.writePrivate(pid, page, value);
        else
            value = dram.readPrivate(pid, page).value();
        const auto after = memory.stats();
        std::string result = after.faults == before.faults ? "命中" : "缺页";
        if (after.evictions != before.evictions) {
            const auto victim = *after.lastEvicted;
            result += "，FIFO 换出 P" + std::to_string(victim.pid) + " 第 " +
                      std::to_string(victim.page) + " 页";
            if (after.writeBacks != before.writeBacks) result += "，脏页写回";
        }
        result += write ? "，写入 " : "，读回 ";
        record((write ? "写页 " : "读页 ") + std::to_string(page), result + std::to_string(value));
    };
    // 命中不改变 FIFO 队列。读取新页后再访问消息页，验证写回的数据。
    access(0, true);
    access(1, false);
    access(0, false);
    return events;
}

void PrintSystemStep(AppState& state, const LogEntry& event) {
    AppendTerminal(state, StepLine(std::to_string(event.tick),
                                   event.process.empty() ? "系统" : event.process, event.action,
                                   event.message));
}

void PrintSystemLog(AppState& state) {
    if (state.systemDemo) {
        AppendTerminal(state, "系统演示  |  RR 时间片 1，消息传递，请求分页与 FIFO 置换");
        AppendTerminal(state, "银行家算法  |  资源 3 份，最大需求 P1 为 3、P2 为 2");
    }
    AppendTerminal(state, StepLine("时刻", "进程", "指令或事件", "处理结果"));
    AppendTerminal(state, std::string(56, '-'));
    for (const auto& event : state.logs) {
        if (!event.action.empty()) PrintSystemStep(state, event);
    }
}

void PrintResourceTable(AppState& state, const ResourceManager& resources) {
    AppendTerminal(state,
                   "Available = " + Amounts(resources.available()) + "    Need = Max - Allocation");
    Table rows{{"Process", "Max", "Allocation", "Need", "Pending"}};
    for (const auto& [pid, process] : resources.table()) {
        rows.push_back({"P" + std::to_string(pid), Amounts(process.maximum),
                        Amounts(process.allocation), Amounts(process.need()),
                        Amounts(process.pending)});
    }
    PrintTable(state, rows);
    const auto order = resources.safeSequence();
    if (!order) {
        AppendTerminal(state, "无安全序列");
        return;
    }
    std::string sequence;
    for (int pid : *order) {
        if (!sequence.empty()) sequence += " → ";
        sequence += "P" + std::to_string(pid);
    }
    AppendTerminal(state, sequence.empty() ? "暂无登记进程" : "当前安全序列：" + sequence);
}

void RunBankerDemo(AppState& state) {
    ResourceManager bank({3}, ResourceManager::Policy::Banker);
    bank.registerProcess(1, {3});
    bank.registerProcess(2, {2});
    AppendTerminal(state, "银行家算法  |  资源 3 份，最大需求 P1 为 3、P2 为 2");
    for (int pid : {1, 2, 1, 2})
        ShowRequest(state, bank, pid);

    for (int pid : {2, 1}) {
        const int held = bank.table().at(pid).allocation[0];
        const auto granted = bank.release(pid, std::array{held});
        const auto outcome = granted->empty() ? "全部归还" : "自动批准 P" + Amounts(*granted);
        AppendTerminal(state, "P" + std::to_string(pid) + "  RELEASE " + std::to_string(held) +
                                  "  →  " + outcome + "  " + BankState(bank));
    }
}

std::string MemoryStatsText(const MemoryManager& memory) {
    const auto stats = memory.stats();
    return "缺页=" + std::to_string(stats.faults) + "  置换=" + std::to_string(stats.evictions) +
           "  写回=" + std::to_string(stats.writeBacks);
}

void RunFifoDemo(AppState& state) {
    // 每页一个单元，逻辑地址就是页号，物理地址就是页帧号。
    MemoryManager memory({2, MemoryManager::Layout::DemandPaged});
    memory.allocate(1, 3);
    const std::array pages{0, 1, 0, 2, 0};
    AppendTerminal(state, "先进先出页面置换  |  2 个页帧，先向第 0 页写入 42");
    Table rows{{"访问操作"}, {"页帧 0"}, {"页帧 1"}, {"是否缺页"}, {"淘汰页号"}, {"读出值"}};
    std::array<std::string, 2> frames{"-", "-"};
    for (std::size_t step = 0; step < pages.size(); ++step) {
        const int page = pages[step];
        const bool fault = memory.handleFault(1, page);
        const int frame = *memory.translate(1, page);
        const std::string evicted = fault ? frames[frame] : "-";
        frames[frame] = std::to_string(page);
        if (step == 0) memory.write(1, page, 42);
        rows[0].push_back((step == 0 ? "写 " : "读 ") + std::to_string(page));
        rows[1].push_back(frames[0]);
        rows[2].push_back(frames[1]);
        rows[3].push_back(fault ? "是" : "否");
        rows[4].push_back(evicted);
        rows[5].push_back(step == 0 ? "-" : std::to_string(*memory.read(1, page)));
    }
    PrintTable(state, rows);
    AppendTerminal(state, MemoryStatsText(memory));
    const double rate = 100.0 * memory.stats().faults / pages.size();
    AppendTerminal(state, "访问 " + std::to_string(pages.size()) + " 次，缺页率 " +
                              PercentText(rate, 2) + "；第 0 页写入 42，重新读出 " +
                              rows[5].back());
}

void PrintPartitions(AppState& state, std::span<const MemoryManager::Partition> partitions,
                     bool lab) {
    AppendTerminal(state, lab ? "独立实验分区表" : "进程主存分区表");
    Table rows{{"起址", "长度", "所属进程", "状态"}};
    int total = 0;
    int used = 0;
    for (const auto& part : partitions) {
        total += part.units;
        if (part.pid) used += part.units;
        rows.push_back({std::to_string(part.start), std::to_string(part.units),
                        part.pid ? "P" + std::to_string(part.pid) : "-",
                        part.pid ? "已分配" : "空闲"});
    }
    PrintTable(state, rows);
    AppendTerminal(state, "总量 " + std::to_string(total) + "  已用 " + std::to_string(used) +
                              "  空闲 " + std::to_string(total - used) + "  利用率 " +
                              PercentText(100.0 * used / total, 2));
}

} // namespace interface
