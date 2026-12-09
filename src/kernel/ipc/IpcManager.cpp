#include "kernel/ipc/IpcManager.h"

#include <iterator>
#include <limits>
#include <utility>

bool IpcManager::registerProcess(int pid) {
    return pid > 0 && mailboxes_.try_emplace(pid).second;
}

bool IpcManager::removeProcess(int pid) {
    if (!mailboxes_.erase(pid)) {
        return false;
    }
    for (auto area = shared_.begin(); area != shared_.end();) {
        auto& members = area->second.members;
        members.erase(pid);
        area = members.empty() ? shared_.erase(area) : std::next(area);
    }
    for (auto pipe = pipes_.begin(); pipe != pipes_.end();) {
        pipe->second.readers.erase(pid);
        pipe->second.writers.erase(pid);
        pipe = pipe->second.unused() ? pipes_.erase(pipe) : std::next(pipe);
    }
    return true;
}

bool IpcManager::createShared(int pid, std::string name, int units) {
    if (!mailboxes_.contains(pid) || name.empty() || units <= 0 || shared_.contains(name)) {
        return false;
    }
    shared_.emplace(std::move(name), SharedArea{std::vector<int>(units), {pid}});
    return true;
}

bool IpcManager::attachShared(int pid, std::string_view name) {
    const auto area = shared_.find(name);
    return mailboxes_.contains(pid) && area != shared_.end() &&
           area->second.members.insert(pid).second;
}

bool IpcManager::detachShared(int pid, std::string_view name) {
    const auto area = shared_.find(name);
    if (area == shared_.end() || !area->second.members.erase(pid)) {
        return false;
    }
    if (area->second.members.empty()) {
        shared_.erase(area);
    }
    return true;
}

bool IpcManager::canAccess(const SharedArea& area, int pid, int offset) const {
    return offset >= 0 && static_cast<std::size_t>(offset) < area.data.size() &&
           area.members.contains(pid);
}

std::optional<int> IpcManager::readShared(int pid, std::string_view name, int offset) const {
    const auto area = shared_.find(name);
    if (area == shared_.end() || !canAccess(area->second, pid, offset)) {
        return std::nullopt;
    }
    return area->second.data[offset];
}

bool IpcManager::writeShared(int pid, std::string_view name, int offset, int value) {
    const auto area = shared_.find(name);
    if (area == shared_.end() || !canAccess(area->second, pid, offset)) {
        return false;
    }
    area->second.data[offset] = value;
    return true;
}

bool IpcManager::send(int senderPid, int recipientPid, int value) {
    const auto recipient = mailboxes_.find(recipientPid);
    if (!mailboxes_.contains(senderPid) || recipient == mailboxes_.end()) {
        return false;
    }
    recipient->second.push_back({senderPid, value});
    return true;
}

IpcManager::ReadResult<IpcManager::Message> IpcManager::receive(int pid) {
    const auto mailbox = mailboxes_.find(pid);
    if (mailbox == mailboxes_.end()) {
        return {Status::Invalid, std::nullopt};
    }
    auto& messages = mailbox->second;
    if (messages.empty()) {
        return {Status::WouldBlock, std::nullopt};
    }
    const Message message = messages.front();
    messages.pop_front();
    return {Status::Done, message};
}

std::optional<int> IpcManager::createPipe(int readerPid, int writerPid, int capacity) {
    if (!mailboxes_.contains(readerPid) || !mailboxes_.contains(writerPid) || capacity <= 0 ||
        nextPipeId_ == std::numeric_limits<int>::max()) {
        return std::nullopt;
    }
    const int id = nextPipeId_;
    pipes_.emplace(id, Pipe{static_cast<std::size_t>(capacity), {}, {readerPid}, {writerPid}});
    ++nextPipeId_;
    return id;
}

bool IpcManager::sharePipe(int id, int ownerPid, int targetPid, PipeEnd end) {
    const auto pipe = pipes_.find(id);
    if (pipe == pipes_.end() || !mailboxes_.contains(targetPid)) {
        return false;
    }
    auto& endpoints = pipe->second.endpoints(end);
    return endpoints.contains(ownerPid) && endpoints.insert(targetPid).second;
}

bool IpcManager::closePipe(int id, int pid, PipeEnd end) {
    const auto pipe = pipes_.find(id);
    if (pipe == pipes_.end() || !pipe->second.endpoints(end).erase(pid)) {
        return false;
    }
    if (pipe->second.unused()) {
        pipes_.erase(pipe);
    }
    return true;
}

IpcManager::ReadResult<int> IpcManager::readPipe(int id, int pid) {
    const auto pipe = pipes_.find(id);
    if (pipe == pipes_.end() || !pipe->second.readers.contains(pid)) {
        return {Status::Invalid, std::nullopt};
    }
    auto& channel = pipe->second;
    if (channel.data.empty()) {
        return {channel.writers.empty() ? Status::EndOfFile : Status::WouldBlock, std::nullopt};
    }
    const int value = channel.data.front();
    channel.data.pop_front();
    return {Status::Done, value};
}

IpcManager::Status IpcManager::writePipe(int id, int pid, int value) {
    const auto pipe = pipes_.find(id);
    if (pipe == pipes_.end() || !pipe->second.writers.contains(pid)) {
        return Status::Invalid;
    }
    auto& channel = pipe->second;
    if (channel.readers.empty()) {
        return Status::NoReaders;
    }
    if (channel.data.size() == channel.capacity) {
        return Status::WouldBlock;
    }
    channel.data.push_back(value);
    return Status::Done;
}
