#include "kernel/ipc/IpcManager.h"
#include "kernel/memory/MemoryManager.h"
#include "kernel/resource/ResourceManager.h"

#include <array>
#include <iostream>
#include <stdexcept>

namespace {
void require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void testPartitionPlacement() {
    using enum MemoryManager::Placement;
    for (const auto placement : {FirstFit, BestFit}) {
        MemoryManager memory({64, MemoryManager::Layout::Partitioned, placement});
        require(memory.allocate(1, 12) && memory.allocate(2, 10) && memory.allocate(3, 8) &&
                    memory.allocate(4, 6) && memory.allocate(5, 10) && memory.release(2) &&
                    memory.release(4) && memory.allocate(6, 5),
                "动态分区分配失败");
        require(memory.translate(6, 0) == (placement == FirstFit ? 12 : 30),
                "首次适应与最佳适应的选址错误");
        for (int pid : {1, 3, 5, 6}) {
            require(memory.release(pid), "分区没有被回收");
        }
        require(memory.partitions().size() == 1 && memory.partitions().front().units == 64,
                "连续空洞没有合并");
    }
}

void testPaging() {
    using enum MemoryManager::Layout;
    MemoryManager pages({12, Paged, MemoryManager::Placement::FirstFit, 4});
    require(pages.allocate(1, 4) && pages.allocate(2, 4) && pages.allocate(3, 4) &&
                pages.write(2, 0, 17) && pages.release(1) && pages.release(3) &&
                pages.allocate(4, 7),
            "分页应能选用不相邻的物理页帧");
    require(pages.translate(4, 3) == 3 && pages.translate(4, 4) == 8 && pages.write(4, 6, 42) &&
                pages.read(4, 6) == 42 && !pages.write(4, 7, 99) && pages.read(2, 0) == 17,
            "页边界、末页越界或页帧隔离错误");
    require(pages.release(4) && pages.release(2) && pages.partitions().size() == 1,
            "分页进程退出应释放所有页帧");

    require(pages.allocate(1, 5) && !pages.allocate(2, 5) && pages.allocate(2, 4) &&
                pages.translate(2, 0) == 8,
            "末页应占整帧，分配失败时应归还试分配的页帧");
}

void testDemandPaging() {
    using enum MemoryManager::AccessStatus;
    MemoryManager memory(
        {8, MemoryManager::Layout::DemandPaged, MemoryManager::Placement::FirstFit, 4});
    require(memory.allocate(1, 11) && memory.partitions().size() == 1 &&
                memory.partitions().front().pid == 0 && memory.inspect(1, 1).status == PageFault &&
                memory.inspect(1, 11).status == Invalid && !memory.handleFault(1, 11),
            "请求分页应先保留逻辑地址，并区分缺页与末页越界");
    require(memory.handleFault(1, 1) && memory.read(1, 1) == 0 && memory.write(1, 1, 42) &&
                memory.inspect(1, 1).status == Resident && !memory.handleFault(1, 1) &&
                memory.handleFault(1, 4) && memory.read(1, 1) == 42,
            "首次访问应调入页帧，驻留访问应直接命中");
    require(memory.handleFault(1, 8) && memory.read(1, 8) == 0 &&
                memory.inspect(1, 1).status == PageFault && memory.handleFault(1, 1) &&
                memory.translate(1, 1) == 5 && memory.read(1, 1) == 42,
            "FIFO 置换后应从后备存储恢复修改过的页面");
    const auto stats = memory.stats();
    require(stats.faults == 4 && stats.evictions == 2 && stats.writeBacks == 1,
            "命中和越界不计缺页，只有修改过的页面才需写回");
    require(memory.release(1) && memory.partitions().size() == 1 &&
                memory.partitions().front().units == 8 && memory.allocate(2, 4) &&
                memory.handleFault(2, 1) && memory.read(2, 1) == 0,
            "退出后应回收页帧、后备数据与 FIFO 记录");
}

void testSharedFrames() {
    MemoryManager memory({2, MemoryManager::Layout::DemandPaged});
    require(memory.allocate(1, 1) && memory.allocate(2, 3) && memory.handleFault(1, 0) &&
                memory.handleFault(2, 0) && memory.write(2, 0, 57),
            "两个进程应能分别占用一个页帧");
    require(memory.release(1) && memory.handleFault(2, 1) && memory.stats().evictions == 0,
            "进程退出后应优先使用空闲页帧");
    require(memory.handleFault(2, 2) && !memory.read(2, 0) && memory.read(2, 1) == 0 &&
                memory.stats().evictions == 1 && memory.handleFault(2, 0) &&
                memory.read(2, 0) == 57,
            "FIFO 应跳过已退出进程，一次只淘汰一页并保留脏页数据");
}

void testSwap() {
    MemoryManager memory(
        {12, MemoryManager::Layout::Partitioned, MemoryManager::Placement::FirstFit, 1, 6});
    require(memory.allocate(1, 4) && memory.allocate(2, 4) && memory.write(1, 3, 57) &&
                memory.swapOut(1) && !memory.read(1, 3) && !memory.swapOut(2) &&
                memory.allocate(3, 4) && memory.read(3, 3) == 0 && memory.allocate(4, 4),
            "换出应保留数据、限制交换区容量，并清零重新分配的内存");
    require(!memory.swapIn(1) && memory.release(4) && memory.swapIn(1) &&
                memory.translate(1, 3) == 11 && memory.read(1, 3) == 57,
            "换入失败后应可重试，并在新地址恢复原数据");
    require(memory.swapOut(1) && memory.release(1) && memory.swapOut(2) && memory.release(2) &&
                memory.release(3) && memory.partitions().size() == 1,
            "退出时应释放交换记录或驻留内存");
}

void testSharedMemory() {
    IpcManager ipc;
    require(ipc.registerProcess(1) && ipc.registerProcess(2) && ipc.registerProcess(3) &&
                ipc.createShared(1, "shared", 2) && !ipc.createShared(2, "shared", 1) &&
                !ipc.writeShared(2, "shared", 0, 77) && ipc.attachShared(2, "shared") &&
                ipc.writeShared(1, "shared", 1, 42) && ipc.readShared(2, "shared", 1) == 42 &&
                ipc.readShared(2, "shared", 1) == 42 && ipc.writeShared(2, "shared", 0, 17) &&
                ipc.readShared(1, "shared", 0) == 17 && !ipc.readShared(2, "shared", -1) &&
                !ipc.readShared(2, "shared", 2),
            "共享区关联、读写或越界检查错误");
    require(ipc.removeProcess(1) && ipc.readShared(2, "shared", 1) == 42 &&
                !ipc.attachShared(1, "shared") && ipc.detachShared(2, "shared") &&
                !ipc.attachShared(3, "shared") && ipc.createShared(3, "shared", 1) &&
                ipc.readShared(3, "shared", 0) == 0,
            "共享区应在最后一个引用解除时回收");
}

void testMailbox() {
    using enum IpcManager::Status;
    IpcManager ipc;
    require(ipc.registerProcess(1) && ipc.registerProcess(2) && ipc.registerProcess(3) &&
                ipc.removeProcess(1),
            "没有接收过消息的进程也应能登记和注销");
    require(ipc.receive(2).status == WouldBlock && ipc.send(2, 2, 11) && ipc.send(3, 2, 22) &&
                !ipc.send(1, 2, 33) && !ipc.send(2, 1, 44),
            "邮箱应报告空队列并拒绝向已退出 PID 发送或由其发送");
    const auto first = ipc.receive(2);
    const auto second = ipc.receive(2);
    require(first.status == Done && first.value && first.value->senderPid == 2 &&
                first.value->value == 11 && second.status == Done && second.value &&
                second.value->senderPid == 3 && second.value->value == 22 &&
                ipc.receive(2).status == WouldBlock && ipc.receive(1).status == Invalid,
            "邮箱应按 FIFO 顺序恰好交付一次");
    require(ipc.send(3, 2, 99) && ipc.removeProcess(2) && ipc.receive(2).status == Invalid &&
                ipc.registerProcess(2) && ipc.receive(2).status == WouldBlock,
            "重新登记同一个 PID 后应从空邮箱开始");
}

void testPipes() {
    using enum IpcManager::PipeEnd;
    using enum IpcManager::Status;
    IpcManager ipc;
    for (int pid : {1, 2, 3}) {
        ipc.registerProcess(pid);
    }
    const int pipe = ipc.createPipe(1, 2, 1).value();
    require(ipc.readPipe(pipe, 1).status == WouldBlock && ipc.readPipe(pipe, 2).status == Invalid &&
                ipc.writePipe(pipe, 2, 1) == Done && ipc.writePipe(pipe, 2, 2) == WouldBlock &&
                ipc.sharePipe(pipe, 2, 3, Write) && ipc.closePipe(pipe, 2, Write) &&
                ipc.readPipe(pipe, 1).value == 1 && ipc.readPipe(pipe, 1).status == WouldBlock,
            "有写者时空管应等待，满管应拒绝本次写入");
    require(ipc.writePipe(pipe, 3, 2) == Done && ipc.removeProcess(3) &&
                !ipc.sharePipe(pipe, 1, 3, Read) && ipc.readPipe(pipe, 1).value == 2 &&
                ipc.readPipe(pipe, 1).status == EndOfFile && ipc.closePipe(pipe, 1, Read) &&
                ipc.readPipe(pipe, 1).status == Invalid,
            "最后一个写端关闭后应先读尽缓冲区再返回 EOF");
    const int another = ipc.createPipe(1, 2, 1).value();
    require(ipc.closePipe(another, 1, Read) && ipc.writePipe(another, 2, 7) == NoReaders,
            "最后一个读端关闭后写入应返回错误");
}

void testOrderedAndBanker() {
    using enum ResourceManager::Policy;
    using enum ResourceManager::RequestResult;
    ResourceManager ordered({1, 1}, Ordered);
    require(ordered.registerProcess(1, {1, 1}) && ordered.request(1, std::array{0, 1}) == Granted &&
                ordered.request(1, std::array{1, 0}) == Rejected && ordered.available()[0] == 1,
            "有序申请应拒绝逆序请求，且不改变资源台账");

    ResourceManager banker({3}, Banker);
    require(banker.registerProcess(1, {3}) && banker.registerProcess(2, {2}) &&
                banker.request(1, std::array{1}) == Granted &&
                banker.request(2, std::array{1}) == Granted &&
                banker.request(1, std::array{1}) == Waiting && banker.available()[0] == 1 &&
                banker.detectDeadlock().empty(),
            "不安全试分配应回滚，且不能当作已死锁");
    const auto& p1 = banker.table().at(1);
    require(p1.allocation == std::vector{1} && p1.need() == std::vector{2} &&
                p1.pending == std::vector{1} && banker.safeSequence() == std::vector{2, 1},
            "待批准的请求不能扣减尚需量，原安全序列应保留");
    require(banker.request(2, std::array{1}) == Granted &&
                banker.safeSequence() == std::vector{2, 1} &&
                banker.removeProcess(2) == std::vector{1} && banker.available()[0] == 1 &&
                banker.release(1, std::array{2}).has_value() && banker.available()[0] == 3,
            "安全序列、等待者重试或资源释放错误");
    require(banker.request(1, banker.available()) == Granted &&
                banker.release(1, std::array{3}).has_value() && banker.available()[0] == 3,
            "用可用量视图申请资源时也应保留分配账目");
}

void testDeadlockRecovery() {
    using enum ResourceManager::RequestResult;
    ResourceManager resources({1, 1}, ResourceManager::Policy::Detection);
    require(resources.registerProcess(1, {1, 1}) && resources.registerProcess(2, {1, 1}) &&
                resources.registerProcess(3, {1, 0}) &&
                resources.request(1, std::array{1, 0}) == Granted &&
                resources.request(2, std::array{0, 1}) == Granted &&
                resources.request(1, std::array{0, 1}) == Waiting &&
                resources.request(2, std::array{1, 0}) == Waiting &&
                resources.request(3, std::array{1, 0}) == Waiting &&
                resources.detectDeadlock() == std::vector{1, 2},
            "检测应找到持有资源的死锁进程，但排除只等待的进程");
    const auto recovery = resources.recoverOne();
    require(recovery && recovery->victim == 2 && recovery->granted == std::vector{1} &&
                resources.detectDeadlock().empty() && !resources.removeProcess(2) &&
                resources.removeProcess(1) == std::vector{3} &&
                resources.removeProcess(3).has_value() && resources.available()[0] == 1 &&
                resources.available()[1] == 1,
            "资源回收应解除待处理请求、唤醒幸存者并保持总量");
}
} // namespace

int main() {
    try {
        testPartitionPlacement();
        testPaging();
        testDemandPaging();
        testSharedFrames();
        testSwap();
        testSharedMemory();
        testMailbox();
        testPipes();
        testOrderedAndBanker();
        testDeadlockRecovery();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
