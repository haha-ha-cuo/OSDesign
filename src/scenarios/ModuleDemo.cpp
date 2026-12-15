#include "scenarios/ModuleDemo.h"
#include "interface/TerminalView.h"
#include "interface/Theme.h"

#include <algorithm>
#include <array>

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

} // namespace

void PrintSystemStep(AppState& state, const LogEntry& event) {
    AppendTerminal(state, StepLine(std::to_string(event.tick),
                                   event.process.empty() ? "系统" : event.process, event.action,
                                   event.message));
}

void PrintSystemLog(AppState& state) {
    if (state.systemDemo)
        AppendTerminal(state, "系统运行  |  时间片 1，资源 3 份，最大需求 P1 为 3、P2 为 2");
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

void PrintMemoryStats(AppState& state, const MemoryManager& memory) {
    const auto stats = memory.stats();
    AppendTerminal(state, "缺页=" + std::to_string(stats.faults) +
                              "  置换=" + std::to_string(stats.evictions) +
                              "  写回=" + std::to_string(stats.writeBacks));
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
    PrintMemoryStats(state, memory);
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
