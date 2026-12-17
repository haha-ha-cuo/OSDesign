/**
 * demo list          查看内存、进程通信、资源与死锁的独立实验
 *
 * demo system        重置进程，自动运行资源申请、消息收发和内存回收
 * resource demo      银行家算法：逐次检查申请，查看每步分配和归还结果
 * memlab demo        先进先出页面置换：访问、缺页、淘汰与写回
 *
 * 查询命令：
 * demo log           回看资源申请、消息收发和内存回收
 * resource table     查看当前资源表和安全序列
 * mem partitions     查看进程主存分区
 * memlab partitions  查看 memlab init 创建的实验内存分区
 * memlab stats       查看最近一次 memlab init 以来的缺页、置换和写回次数
 */
#ifndef OSDESIGN_MODULE_DEMO_H
#define OSDESIGN_MODULE_DEMO_H

#include "interface/Model.h"

namespace interface {

void StartSystemDemo(AppState& state);
// 独立实验只向当前终端追加输出，进程、资源和页面均在临时会话中创建。
void RunModuleDemo(AppState& state, std::string_view name);
void PrintSystemStep(AppState& state, const LogEntry& event);
void RunBankerDemo(AppState& state);
void RunFifoDemo(AppState& state);
void PrintSystemLog(AppState& state);
void PrintResourceTable(AppState& state, const ResourceManager& resources);
void PrintMemoryStats(AppState& state, const MemoryManager& memory);
void PrintPartitions(AppState& state, std::span<const MemoryManager::Partition> partitions,
                     bool lab);

} // namespace interface
#endif // OSDESIGN_MODULE_DEMO_H
