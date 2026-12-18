/**
 * 演示入口
 * demo list          查看全部演示命令
 * demo system        重置进程，演示银行家算法、消息传递、请求分页与 FIFO 置换
 * demo log           回看综合演示日志
 *
 * 内存管理
 * demo ff            首次适应、外部碎片与分区合并
 * demo swap          整进程换入换出与地址重定位
 * demo paged         基本分页与逻辑地址转换
 * demo demand        请求分页与缺页处理
 * demo fifo          FIFO 页面置换与脏页写回
 * demo pressure      17 个进程共用 16 个页帧
 *
 * 进程通信
 * demo mailbox       消息传递与 FIFO 邮箱
 * demo shared        共享内存的创建、关联与分离
 * demo pipe          有界管道与端点管理
 *
 * 死锁处理
 * demo ordered       有序资源申请与死锁预防
 * demo banker        银行家算法与死锁避免
 * demo deadlock      死锁检测与解除
 *
 * 状态查询
 * resource table     查看资源分配表与安全序列
 * mem partitions     查看当前进程主存分区
 * mem stats          查看主存缺页、置换与写回次数
 * memlab partitions  查看独立实验内存分区
 * memlab stats       查看独立实验内存统计
 *
 * 兼容命令
 * resource demo      等同于 demo banker
 * memlab demo        等同于 demo fifo
 */
#ifndef OSDESIGN_MODULE_DEMO_H
#define OSDESIGN_MODULE_DEMO_H

#include "interface/Model.h"

namespace interface {

// 接收方先调入一页，发送方工作区占满其余页帧。
inline constexpr int kSystemSenderPages = Dram::privateMemoryUnits - 1;

void StartSystemDemo(AppState& state);
// 演示进程本拍的私有访存使用当前内核主存，不额外推进时钟。
std::vector<KernelSession::Event> RunSystemMemoryStep(KernelSession& kernel, int pid);
// 独立实验只向当前终端追加输出，进程、资源和页面均在临时会话中创建。
void RunModuleDemo(AppState& state, std::string_view name);
void PrintSystemStep(AppState& state, const LogEntry& event);
void RunBankerDemo(AppState& state);
void RunFifoDemo(AppState& state);
void PrintSystemLog(AppState& state);
void PrintResourceTable(AppState& state, const ResourceManager& resources);
std::string MemoryStatsText(const MemoryManager& memory);
void PrintPartitions(AppState& state, std::span<const MemoryManager::Partition> partitions,
                     bool lab);

} // namespace interface
#endif // OSDESIGN_MODULE_DEMO_H
