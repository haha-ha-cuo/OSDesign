# 全局时钟与实时节拍

`CLOCK::t` 保存全局逻辑 tick 数，`CLOCK::tick(1)` 将其增加一次。
真实时间等待和 I/O 服务封装在 `src/CLOCK.cpp` 的静态方法 `CLOCK::advanceClock(Core&)` 中。
`main` 在加载完成后调用 `CLOCK::reset()`，每轮统一调用 `CLOCK::advanceClock(core)`，
节拍到达后才执行 CPU 的一个 tick。

## 真实时间驱动

- 使用 `std::chrono::steady_clock`，不受系统日期调整影响。
- 默认 `CLOCK::tickInterval` 为 100 ms；调整 `include/CLOCK.h` 中的这个常量即可改变模拟速度。
- 启动前完成程序加载，然后设置首个节拍的计时基准。
- 每次调用累加下一次截止时刻，通过 `std::this_thread::sleep_until()` 等待。
- 按固定截止时刻等待，避免每轮计算和日志耗时不断累积到节拍间隔中。
- 日志即时刷新，执行结果在对应节拍到达后输出。

这是由宿主系统真实时间驱动的单线程模拟，不是硬件中断。
宿主调度可能使唤醒晚于截止时刻；落后时，已经到期的等待会立即返回，
模拟仍逐 tick 处理，不跳过 I/O 服务或 RR 检查。

## 与 CPU、I/O 和 RR 配合

1. 在当前逻辑时刻处理调度和零耗时指令，直到选好 COMPUTE、ACCESS、WRITE 或确认 CPU 空闲。
2. 统一调用 `CLOCK::advanceClock(core)`，等待真实节拍并推进全局时间、服务一次队首 I/O。
3. 节拍到达后，选好的进程执行一个 CPU tick；本轮空闲则跳过 CPU 执行。
4. 输出执行结果，调用 `Core::RR()` 检查时间片，耗尽时加入就绪队尾。
5. 回到下一轮处理即时事件和调度；重新调度成功后重置 `sliceUsed`。

CPU 空闲时仍通过同一个 `CLOCK::advanceClock(core)` 等待和推进时钟，使 I/O 可以完成。
空闲 tick 不计入任何进程的时间片。IO/READ 提交、YIELD、EXIT 不单独推进时钟。
空闲 tick 内刚被唤醒的进程从下一轮调度开始运行，不追溯消耗刚结束的空闲 tick。
所有进程结束后立即退出，不再等待一个多余节拍。

默认时间片为 2 tick，对应约 200 ms 的 CPU 执行时间。
现有五个示例共执行 17 tick，真实运行耗时约 1.7 秒，另加启动和加载开销。

```bash
cmake -S . -B build
cmake --build build -j
./build/OSDesign
ctest --test-dir build --output-on-failure
```
