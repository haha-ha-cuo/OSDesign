#ifndef OSDESIGN_IPC_MANAGER_H
#define OSDESIGN_IPC_MANAGER_H

#include <deque>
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

    // 登记正 PID，重复登记返回 false。
    bool registerProcess(int pid);
    // 注销 PID，并清理它的邮箱、共享区引用和管道端点。
    bool removeProcess(int pid);

    //shared area
    bool createShared(int pid, std::string name, int units);
    bool attachShared(int pid, std::string_view name);
    bool detachShared(int pid, std::string_view name);
    std::optional<int> readShared(int pid, std::string_view name, int offset) const;
    bool writeShared(int pid, std::string_view name, int offset, int value);

    //pipe
    std::optional<int> createPipe(int readerPid, int writerPid, int capacity);
    bool sharePipe(int id, int ownerPid, int targetPid, PipeEnd end);
    bool closePipe(int id, int pid, PipeEnd end);
    ReadResult<int> readPipe(int id, int pid);
    Status writePipe(int id, int pid, int value);

    //message passing
    bool send(int senderPid, int recipientPid, int value);
    // WouldBlock 不消费数据，调用方可在有进展时用同一请求重试。
    ReadResult<Message> receive(int pid);

private:
    struct SharedArea {
        std::vector<int> values;
        std::set<int> members;

        bool canAccess(int pid, int offset) const;
    };

    struct Pipe {
        int capacity;
        std::deque<int> values;
        std::set<int> readers;
        std::set<int> writers;

        std::set<int>& endpoints(PipeEnd end);
        bool unused() const;
    };

    std::set<int> registeredPids_;
    std::map<int, std::deque<Message>> mailboxes_;
    std::map<std::string, SharedArea, std::less<>> sharedAreas_;
    std::map<int, Pipe> pipes_;
    int nextPipeId_ = 1;
};

#endif
