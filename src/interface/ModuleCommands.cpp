#include "interface/ModuleCommands.h"
#include "interface/TerminalView.h"
#include <algorithm>
#include <charconv>
#include <sstream>
#include <stdexcept>

namespace interface {
namespace {
using FS = FileSystem;

class Arguments {
public:
    explicit Arguments(std::string_view text) : input_(std::string(text)) {}
    std::string word() {
        std::string result;
        if (!(input_ >> result)) throw std::invalid_argument("参数不足；输入 help 查看语法");
        return result;
    }
    bool hasMore() { return input_ >> std::ws && input_.peek() != EOF; }
    int number() {
        const auto text = word();
        int value;
        const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
        if (result.ec != std::errc{} || result.ptr != text.data() + text.size())
            throw std::invalid_argument("需要整数：" + text);
        return value;
    }
    std::vector<int> numbers() {
        std::vector<int> result;
        while (hasMore())
            result.push_back(number());
        return result;
    }
    std::string rest() {
        std::string result;
        std::getline(input_ >> std::ws, result);
        return result;
    }
    void end() {
        if (hasMore()) throw std::invalid_argument("多余参数；输入 help 查看语法");
    }

private:
    std::istringstream input_;
};

std::string Numbers(std::span<const int> values) {
    std::string result = "[";
    for (const int value : values) {
        if (result.size() > 1) result += ", ";
        result += std::to_string(value);
    }
    return result + "]";
}

void Result(AppState& state, bool success) {
    AppendTerminal(state, success ? "Done" : "操作失败：参数、状态或权限不符合内核要求", !success);
}
void Status(AppState& state, FS::Status status) {
    AppendTerminal(state, FileStatusText(status), status != FS::Status::Ok);
}
const char* IpcStatus(IpcManager::Status status) {
    switch (status) {
        case IpcManager::Status::Done: return "Done";
        case IpcManager::Status::WouldBlock: return "WouldBlock（本次未完成；未改变 PCB 调度状态）";
        case IpcManager::Status::EndOfFile: return "EndOfFile";
        case IpcManager::Status::NoReaders: return "NoReaders";
        case IpcManager::Status::Invalid: return "Invalid";
    }
    return "Invalid";
}
FileAllocation Allocation(const std::string& name) {
    if (name == "contiguous") return FileAllocation::Contiguous;
    if (name == "linked") return FileAllocation::Linked;
    if (name == "indexed") return FileAllocation::Indexed;
    throw std::invalid_argument("分配方式：contiguous / linked / indexed");
}
std::string Path(AppState& state, Arguments& args) {
    return NormalizePath(state.terminalPwd, args.word());
}
void LivePid(AppState& state, int pid) {
    const auto* process = FindProcess(state, pid);
    if (!process || process->state == "结束") throw std::invalid_argument("进程不存在或已结束");
}

void FileCommand(AppState& state, Arguments& args) {
    auto& fs = *state.files;
    const auto op = args.word();
    FS::Status status;
    if (op == "df") {
        args.end();
        AppendTerminal(state, "blocks=" + std::to_string((FS::BLOCK_COUNT - fs.freeBlocks())) +
                                  "/" + std::to_string(FS::BLOCK_COUNT) +
                                  " blockSize=" + std::to_string(FS::BLOCK_SIZE) +
                                  " free=" + std::to_string(fs.freeBlocks()));
        return;
    }
    if (op == "cache" || op == "sync" || op == "readrec" || op == "writerec") {
        throw std::invalid_argument("当前内核不支持缓存统计、缓存同步和定长记录读写");
    }
    if (op == "alloc") {
        const auto method = Allocation(args.word());
        args.end();
        state.defaultFileAllocation = method;
        Result(state, true);
        return;
    }
    if (op == "access") {
        const int pid = args.number();
        const auto path = Path(state, args);
        const auto mode = args.word();
        args.end();
        LivePid(state, pid);
        if (mode != "r" && mode != "w" && mode != "rw")
            throw std::invalid_argument("访问模式：r / w / rw");
        FCB* handle = nullptr;
        auto* pcb = state.kernel->entries().at(pid).process.pcb;
        status = fs.open(path, pcb, mode.find('r') != std::string::npos,
                         mode.find('w') != std::string::npos, handle);
        if (status == FS::Status::Ok) fs.close(handle, pcb);
        Status(state, status);
        return;
    }
    const auto path = Path(state, args);
    if (op == "cat") {
        args.end();
        std::string content;
        status = ReadFileContent(state, path, content);
        if (status == FS::Status::Ok) {
            std::istringstream lines(content);
            std::string line;
            while (std::getline(lines, line))
                AppendTerminal(state, line);
        } else
            Status(state, status);
        return;
    }
    if (op == "stat") {
        args.end();
        FS::Stat info;
        status = fs.stat(path, 0, info);
        if (status != FS::Status::Ok) {
            Status(state, status);
            return;
        }
        AppendTerminal(state,
                       "inode=" + std::to_string(info.ino) + " size=" + std::to_string(info.size) +
                           " method=" + FileAllocationText(info.method) +
                           " links=" + std::to_string(info.linkCount) +
                           " mode=" + std::to_string(info.ownerMode) + "/" +
                           std::to_string(info.otherMode) + " start=" + std::to_string(info.start) +
                           " index=" + std::to_string(info.indexBlock));
        return;
    }
    if (op == "create") {
        const auto method = args.hasMore() ? Allocation(args.word()) : state.defaultFileAllocation;
        args.end();
        status = fs.create(path, 0, method);
    } else if (op == "mkdir" || op == "rm" || op == "rmdir") {
        args.end();
        status = op == "mkdir" ? fs.mkdir(path, 0)
                 : op == "rm"  ? fs.unlink(path, 0)
                               : fs.rmdir(path, 0);
    } else if (op == "link") {
        const auto target = Path(state, args);
        args.end();
        status = fs.link(path, target, 0);
    } else if (op == "chmod") {
        const int owner = args.number();
        const int other = args.number();
        args.end();
        status = fs.chmod(path, 0, owner, other);
    } else if (op == "write") {
        const int offset = args.number();
        const auto content = args.rest();
        if (offset < 0) throw std::invalid_argument("偏移不能为负数");
        status = WriteFileContent(state, path, content, offset);
    } else if (op == "truncate") {
        args.end();
        status = WriteFileContent(state, path, "", 0, true);
    } else
        throw std::invalid_argument("未知 fs 操作；输入 help 查看语法");
    Status(state, status);
    RefreshFileState(state);
}

void ThreadCommand(AppState& state, Arguments& args) {
    const auto op = args.word();
    if (op == "start" || op == "add") {
        const int pid = op == "add" ? args.number() : 0;
        const auto path = Path(state, args);
        args.end();
        std::string source, error;
        const auto status = ReadFileContent(state, path, source);
        if (status != FS::Status::Ok) {
            Status(state, status);
            return;
        }
        const int id = op == "start"
                           ? state.kernel->CreateThreadProcess(BaseName(path), path, source, error)
                           : state.kernel->AddThread(pid, BaseName(path), source, error);
        SyncKernelState(state);
        if ((op == "start" && id == 0) || id < 0) AppendTerminal(state, error, true);
        else {
            if (op == "start") state.selectedPid = id;
            AppendTerminal(state,
                           std::string(op == "start" ? "PID=" : "TID=") + std::to_string(id));
        }
        return;
    }
    const int pid = args.number();
    if (op == "kill") {
        const int tid = args.number();
        args.end();
        Result(state, state.kernel->KillThread(pid, tid));
    } else if (op == "yield") {
        args.end();
        Result(state, state.kernel->YieldThread(pid));
    } else if (op == "list") {
        args.end();
        const auto it = state.kernel->entries().find(pid);
        if (it == state.kernel->entries().end() || !it->second.threads)
            throw std::invalid_argument("不是线程进程");
        for (const auto& thread : it->second.threads->threads())
            AppendTerminal(state, "TID=" + std::to_string(thread.tid) +
                                      " PC=" + std::to_string(thread.pc) +
                                      " CPU=" + std::to_string(thread.cpuTicks) +
                                      " remaining=" + std::to_string(thread.remainingTicks));
    } else
        throw std::invalid_argument("未知 thread 操作");
    SyncKernelState(state);
}

void IpcCommand(AppState& state, Arguments& args) {
    auto& ipc = state.kernel->ipc();
    const auto op = args.word();
    const int pid = args.number();
    if (op == "send") {
        const int target = args.number();
        const int value = args.number();
        args.end();
        Result(state, ipc.send(pid, target, value));
    } else if (op == "recv") {
        args.end();
        const auto result = ipc.receive(pid);
        AppendTerminal(state, IpcStatus(result.status));
        if (result.value)
            AppendTerminal(state, "sender=" + std::to_string(result.value->senderPid) +
                                      " value=" + std::to_string(result.value->value));
    } else if (op == "create" || op == "attach" || op == "detach" || op == "read" ||
               op == "write") {
        const auto name = args.word();
        if (op == "create") {
            const int units = args.number();
            args.end();
            Result(state, ipc.createShared(pid, name, units));
        } else if (op == "attach" || op == "detach") {
            args.end();
            Result(state,
                   op == "attach" ? ipc.attachShared(pid, name) : ipc.detachShared(pid, name));
        } else {
            const int offset = args.number();
            if (op == "write") {
                const int value = args.number();
                args.end();
                Result(state, ipc.writeShared(pid, name, offset, value));
            } else {
                args.end();
                const auto value = ipc.readShared(pid, name, offset);
                if (value) AppendTerminal(state, std::to_string(*value));
                else
                    Result(state, false);
            }
        }
    } else
        throw std::invalid_argument("未知 ipc 操作");
}

void PipeCommand(AppState& state, Arguments& args) {
    auto& ipc = state.kernel->ipc();
    const auto op = args.word();
    const int id = args.number();
    const int pid = args.number();
    if (op == "create") {
        const int capacity = args.number();
        args.end();
        const auto pipe = ipc.createPipe(id, pid, capacity);
        if (pipe) AppendTerminal(state, "pipe=" + std::to_string(*pipe));
        else
            Result(state, false);
    } else if (op == "read") {
        args.end();
        const auto result = ipc.readPipe(id, pid);
        AppendTerminal(state, IpcStatus(result.status));
        if (result.value) AppendTerminal(state, std::to_string(*result.value));
    } else if (op == "write") {
        const int value = args.number();
        args.end();
        AppendTerminal(state, IpcStatus(ipc.writePipe(id, pid, value)));
    } else if (op == "close" || op == "share") {
        const int target = op == "share" ? args.number() : 0;
        const auto end = args.word();
        args.end();
        if (end != "r" && end != "w") throw std::invalid_argument("管道端点：r / w");
        const auto endpoint = end == "r" ? IpcManager::PipeEnd::Read : IpcManager::PipeEnd::Write;
        Result(state, op == "share" ? ipc.sharePipe(id, pid, target, endpoint)
                                    : ipc.closePipe(id, pid, endpoint));
    } else
        throw std::invalid_argument("未知 pipe 操作");
}

void ResourceCommand(AppState& state, Arguments& args) {
    const auto op = args.word();
    if (op == "init") {
        const auto name = args.word();
        if (name != "ordered" && name != "banker" && name != "detection")
            throw std::invalid_argument("策略：ordered / banker / detection");
        const auto policy = name == "ordered"  ? ResourceManager::Policy::Ordered
                            : name == "banker" ? ResourceManager::Policy::Banker
                                               : ResourceManager::Policy::Detection;
        state.resources = std::make_unique<ResourceManager>(args.numbers(), policy);
        Result(state, true);
        return;
    }
    if (!state.resources) throw std::invalid_argument("请先 resource init <策略> <各资源总量...>");
    auto& resources = *state.resources;
    if (op == "available" || op == "safe" || op == "deadlock" || op == "recover") {
        args.end();
        if (op == "available") AppendTerminal(state, Numbers(resources.available()));
        if (op == "safe") {
            const auto order = resources.safeSequence();
            AppendTerminal(state, order ? Numbers(*order) : "无安全序列");
        }
        if (op == "deadlock") AppendTerminal(state, Numbers(resources.detectDeadlock()));
        if (op == "recover") {
            const auto result = resources.recoverOne();
            if (result) {
                RemoveProcess(state, result->victim);
                AppendTerminal(state, "已终止 victim=" + std::to_string(result->victim) +
                                          " granted=" + Numbers(result->granted));
            } else
                AppendTerminal(state, "没有可恢复的死锁");
        }
        return;
    }
    const int pid = args.number();
    LivePid(state, pid);
    const auto amounts = args.numbers();
    if (op == "register") Result(state, resources.registerProcess(pid, amounts));
    else if (op == "request") {
        const auto result = resources.request(pid, amounts);
        AppendTerminal(state, result == ResourceManager::RequestResult::Granted ? "Granted"
                              : result == ResourceManager::RequestResult::Waiting
                                  ? "Waiting（资源申请排队；未改变 PCB 调度状态）"
                                  : "Rejected");
    } else if (op == "release") {
        const auto granted = resources.release(pid, amounts);
        if (granted) AppendTerminal(state, "granted=" + Numbers(*granted));
        else
            Result(state, false);
    } else if (op == "remove") {
        if (!amounts.empty()) throw std::invalid_argument("resource remove 只接受 PID");
        const auto granted = resources.removeProcess(pid);
        if (granted) AppendTerminal(state, "granted=" + Numbers(*granted));
        else
            Result(state, false);
    } else
        throw std::invalid_argument("未知 resource 操作");
}

void MemoryCommand(AppState& state, Arguments& args, bool lab) {
    const auto op = args.word();
    if (lab && op == "init") {
        const auto layout = args.word();
        const int units = args.number();
        MemoryManager::Config config{units};
        if (layout == "paged") {
            config.layout = MemoryManager::Layout::Paged;
            config.pageSize = args.number();
        } else if (layout == "segmented")
            config.layout = MemoryManager::Layout::Segmented;
        else if (layout == "first" || layout == "best") {
            config.placement = layout == "first" ? MemoryManager::Placement::FirstFit
                                                 : MemoryManager::Placement::BestFit;
            config.swapUnits = args.number();
        } else
            throw std::invalid_argument("布局：first / best / paged / segmented");
        args.end();
        state.memoryLab = std::make_unique<MemoryManager>(config);
        AppendTerminal(state, "内存模块实验已初始化（独立于进程主存）");
        return;
    }
    if (lab && !state.memoryLab) throw std::invalid_argument("请先 memlab init");
    auto& dram = state.kernel->memory();
    if (op == "partitions") {
        args.end();
        const auto partitions = lab ? state.memoryLab->partitions() : dram.memoryPartitions();
        for (const auto& part : partitions)
            AppendTerminal(state, "start=" + std::to_string(part.start) +
                                      " units=" + std::to_string(part.units) +
                                      " PID=" + std::to_string(part.pid));
        return;
    }
    const int pid = args.number();
    if (op == "read" || op == "write" || (lab && op == "translate")) {
        const int offset = args.number();
        const int value = op == "write" ? args.number() : 0;
        const int segment = lab && args.hasMore() ? args.number() : 0;
        args.end();
        if (op == "write")
            Result(state, lab ? state.memoryLab->write(pid, offset, value, segment)
                              : dram.writePrivate(pid, offset, value));
        else {
            const auto result = op == "translate" ? state.memoryLab->translate(pid, offset, segment)
                                : lab             ? state.memoryLab->read(pid, offset, segment)
                                                  : dram.readPrivate(pid, offset);
            if (result) AppendTerminal(state, std::to_string(*result));
            else
                Result(state, false);
        }
        return;
    }
    if (!lab)
        throw std::invalid_argument("进程主存支持 partitions / read / write；分配由进程创建管理");
    if (op == "alloc") {
        const int units = args.number();
        args.end();
        Result(state, state.memoryLab->allocate(pid, units));
    } else if (op == "segments")
        Result(state, state.memoryLab->allocateSegments(pid, args.numbers()));
    else {
        args.end();
        if (op == "free") Result(state, state.memoryLab->release(pid));
        else if (op == "out")
            Result(state, state.memoryLab->swapOut(pid));
        else if (op == "in")
            Result(state, state.memoryLab->swapIn(pid));
        else
            throw std::invalid_argument("未知 memlab 操作");
    }
}
} // namespace

bool ExecuteModuleCommand(AppState& state, std::string_view command) {
    Arguments args(command);
    const auto module = args.word();
    if (module != "fs" && module != "thread" && module != "ipc" && module != "pipe" &&
        module != "resource" && module != "mem" && module != "memlab" && module != "disk")
        return false;
    try {
        if (module == "fs") FileCommand(state, args);
        else if (module == "thread")
            ThreadCommand(state, args);
        else if (module == "ipc")
            IpcCommand(state, args);
        else if (module == "pipe")
            PipeCommand(state, args);
        else if (module == "resource")
            ResourceCommand(state, args);
        else if (module == "mem" || module == "memlab")
            MemoryCommand(state, args, module == "memlab");
        else {
            const auto algorithm = args.word();
            const int head = args.number();
            if (algorithm != "fcfs" && algorithm != "sstf" && algorithm != "scan")
                throw std::invalid_argument("磁盘策略：fcfs / sstf / scan");
            const auto requests = args.numbers();
            if (head < 0 || std::ranges::any_of(requests, [](int n) { return n < 0; }))
                throw std::invalid_argument("磁道不能为负数");
            const auto plan = FS::schedule(requests, head,
                                           algorithm == "fcfs"   ? FS::DiskAlgorithm::FCFS
                                           : algorithm == "sstf" ? FS::DiskAlgorithm::SSTF
                                                                 : FS::DiskAlgorithm::SCAN);
            AppendTerminal(state, "order=" + Numbers(plan.order) +
                                      " distance=" + std::to_string(plan.distance));
        }
    } catch (const std::exception& error) {
        AppendTerminal(state, error.what(), true);
    }
    return true;
}

void PrintModuleHelp(AppState& state, std::string_view module) {
    if (module.empty()) {
        for (const auto* line :
             {"help fs       文件、目录、权限、记录、磁盘统计和缓存",
              "help thread   用户线程的创建、列表、让出和撤销", "help ipc      具名共享区与邮箱",
              "help pipe     管道读写和端点管理", "help resource 资源申请、银行家算法和死锁恢复",
              "help mem      当前进程的真实主存", "help memlab   独立的分区、分页、分段、交换实验",
              "help disk     FCFS / SSTF / SCAN 磁盘调度"})
            AppendTerminal(state, line);
        return;
    }
    if (module != "fs" && module != "thread" && module != "ipc" && module != "pipe" &&
        module != "resource" && module != "mem" && module != "memlab" && module != "disk") {
        AppendTerminal(state, "未知帮助主题", true);
        return;
    }
    for (const auto* line :
         {"fs df | alloc <contiguous|linked|indexed>",
          "fs mkdir|rmdir|rm|cat|stat|truncate <路径>；fs create <路径> [分配方式]",
          "fs write <路径> <偏移> <文本>；当前内核不支持缓存统计、缓存同步和定长记录读写",
          "fs link <源路径> <新路径>；fs chmod <路径> <所有者权限0-7> <其他权限0-7>",
          "fs access <PID> <路径> <r|w|rw>；文件操作默认使用内核系统控制台 PID 0",
          "thread start <程序>；thread add <PID> <程序>；thread list|yield <PID>；thread kill "
          "<PID> <TID>",
          "线程随 tick 和自动运行推进；现有线程调度器不支持 I/O、P/V 指令",
          "ipc send <发送PID> <接收PID> <值>；ipc recv <PID>",
          "ipc create <PID> <名称> <大小>；ipc attach|detach <PID> <名称>",
          "ipc read <PID> <名称> <偏移>；ipc write <PID> <名称> <偏移> <值>",
          "pipe create <读PID> <写PID> <容量>；pipe read <ID> <PID>；pipe write <ID> <PID> <值>",
          "pipe close <ID> <PID> <r|w>；pipe share <ID> <所有者PID> <目标PID> <r|w>",
          "resource init <ordered|banker|detection> <总量...>；resource register <PID> "
          "<最大需求...>",
          "resource request|release <PID> <数量...>；resource remove <PID>",
          "resource available|safe|deadlock|recover（recover 会终止内核选出的受害进程）",
          "IPC WouldBlock、资源 Waiting 尚无 CPU 指令/PCB 阻塞接入，终端只返回模块结果",
          "mem partitions；mem read <PID> <偏移>；mem write <PID> <偏移> <值>（真实进程主存）",
          "memlab init <first|best> <容量> <交换容量> | init paged <容量> <页大小> | init "
          "segmented <容量>",
          "memlab alloc <ID> <大小>；segments <ID> <各段大小...>；free|out|in <ID>；partitions",
          "memlab read|translate <ID> <偏移> [段号]；write <ID> <偏移> <值> [段号]（独立内存实验）",
          "disk <fcfs|sstf|scan> <起始磁道> <请求...>（现有磁盘调度算法）"})
        if (std::string_view(line).starts_with(std::string(module) + " "))
            AppendTerminal(state, line);
    if (module == "thread")
        AppendTerminal(state, "线程随 tick 和自动运行推进；现有线程调度器不支持 I/O、P/V 指令");
    if (module == "ipc" || module == "pipe" || module == "resource")
        AppendTerminal(state,
                       "WouldBlock / Waiting 只表示模块返回结果；尚未接入 CPU 指令和 PCB 阻塞调度");
}
} // namespace interface
