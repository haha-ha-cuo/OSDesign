#ifndef OSDESIGN_IPC_MANAGER_H
#define OSDESIGN_IPC_MANAGER_H

#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

class IpcManager {
public:
    enum class Status { Done, WouldBlock, EndOfFile, NoReaders, Invalid };
    enum class PipeEnd { Read, Write };

    struct Message {
        int senderPid;
        int value;
    };

    template <typename T>
    struct ReadResult {
        Status status;
        std::optional<T> value;
    };

    bool registerProcess(int pid);
    // 丢弃退出进程的邮箱，解除它所有的共享区和管道端点引用。
    bool removeProcess(int pid);

    bool createShared(int pid, std::string name, int units);
    bool attachShared(int pid, std::string_view name);
    bool detachShared(int pid, std::string_view name);
    std::optional<int> readShared(int pid, std::string_view name, int offset) const;
    bool writeShared(int pid, std::string_view name, int offset, int value);

    bool send(int senderPid, int recipientPid, int value);
    // WouldBlock 不消费数据，调用方可在有进展时用同一请求重试。
    ReadResult<Message> receive(int pid);

    std::optional<int> createPipe(int readerPid, int writerPid, int capacity);
    bool sharePipe(int id, int ownerPid, int targetPid, PipeEnd end);
    bool closePipe(int id, int pid, PipeEnd end);
    ReadResult<int> readPipe(int id, int pid);
    Status writePipe(int id, int pid, int value);

private:
    struct SharedArea {
        std::vector<int> data;
        std::set<int> members;
    };

    struct Pipe {
        std::size_t capacity;
        std::deque<int> data;
        std::set<int> readers;
        std::set<int> writers;

        std::set<int>& endpoints(PipeEnd end) { return end == PipeEnd::Read ? readers : writers; }
        bool unused() const { return readers.empty() && writers.empty(); }
    };

    bool canAccess(const SharedArea& area, int pid, int offset) const;

    std::map<int, std::deque<Message>> mailboxes_;
    std::map<std::string, SharedArea, std::less<>> shared_;
    std::map<int, Pipe> pipes_;
    int nextPipeId_ = 1;
};

#endif
