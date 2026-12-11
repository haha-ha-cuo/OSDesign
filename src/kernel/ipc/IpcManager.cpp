#include "kernel/ipc/IpcManager.h"

#include <utility>

bool IpcManager::registerProcess(int pid) {
    if (pid <= 0) {
        return false;
    }
    return registeredPids_.insert(pid).second;
}

bool IpcManager::removeProcess(int pid) {
    if (registeredPids_.erase(pid) == 0) {
        return false;
    }
    mailboxes_.erase(pid);
    for (auto area = sharedAreas_.begin(); area != sharedAreas_.end();) {
        area->second.members.erase(pid);
        if (area->second.members.empty()) {
            area = sharedAreas_.erase(area);
        } else {
            ++area;
        }
    }
    for (auto pipe = pipes_.begin(); pipe != pipes_.end();) {
        pipe->second.readers.erase(pid);
        pipe->second.writers.erase(pid);
        if (pipe->second.unused()) {
            pipe = pipes_.erase(pipe);
        } else {
            ++pipe;
        }
    }
    return true;
}

bool IpcManager::createShared(int pid, std::string name, int units) {
    if (!registeredPids_.contains(pid) || name.empty() || units <= 0 ||
        sharedAreas_.contains(name)) {
        return false;
    }
    SharedArea area;
    area.values.resize(units);
    area.members.insert(pid);
    sharedAreas_.emplace(std::move(name), std::move(area));
    return true;
}

bool IpcManager::attachShared(int pid, std::string_view name) {
    const auto area = sharedAreas_.find(name);
    if (area == sharedAreas_.end() || !registeredPids_.contains(pid)) {
        return false;
    }
    return area->second.members.insert(pid).second;
}

bool IpcManager::detachShared(int pid, std::string_view name) {
    const auto area = sharedAreas_.find(name);
    if (area == sharedAreas_.end()) {
        return false;
    }
    auto& members = area->second.members;
    if (members.erase(pid) == 0) {
        return false;
    }
    if (members.empty()) {
        sharedAreas_.erase(area);
    }
    return true;
}

std::optional<int> IpcManager::readShared(int pid, std::string_view name, int offset) const {
    const auto area = sharedAreas_.find(name);
    if (area == sharedAreas_.end() || !area->second.canAccess(pid, offset)) {
        return std::nullopt;
    }
    return area->second.values[offset];
}

bool IpcManager::writeShared(int pid, std::string_view name, int offset, int value) {
    const auto area = sharedAreas_.find(name);
    if (area == sharedAreas_.end() || !area->second.canAccess(pid, offset)) {
        return false;
    }
    area->second.values[offset] = value;
    return true;
}

std::optional<int> IpcManager::createPipe(int readerPid, int writerPid, int capacity) {
    if (capacity <= 0 || !registeredPids_.contains(readerPid) ||
        !registeredPids_.contains(writerPid)) {
        return std::nullopt;
    }
    Pipe pipe{};
    pipe.capacity = capacity;
    pipe.readers.insert(readerPid);
    pipe.writers.insert(writerPid);

    const int id = nextPipeId_;
    pipes_.emplace(id, std::move(pipe));
    ++nextPipeId_;
    return id;
}

bool IpcManager::sharePipe(int id, int ownerPid, int targetPid, PipeEnd end) {
    const auto pipe = pipes_.find(id);
    if (pipe == pipes_.end() || !registeredPids_.contains(targetPid)) {
        return false;
    }
    auto& endpoints = pipe->second.endpoints(end);
    if (!endpoints.contains(ownerPid)) {
        return false;
    }
    return endpoints.insert(targetPid).second;
}

bool IpcManager::closePipe(int id, int pid, PipeEnd end) {
    const auto pipe = pipes_.find(id);
    if (pipe == pipes_.end()) {
        return false;
    }
    auto& channel = pipe->second;
    if (channel.endpoints(end).erase(pid) == 0) {
        return false;
    }
    if (channel.unused()) {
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
    if (channel.values.empty()) {
        if (channel.writers.empty()) {
            return {Status::EndOfFile, std::nullopt};
        }
        return {Status::WouldBlock, std::nullopt};
    }
    const int value = channel.values.front();
    channel.values.pop_front();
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
    if (channel.values.size() == static_cast<std::size_t>(channel.capacity)) {
        return Status::WouldBlock;
    }
    channel.values.push_back(value);
    return Status::Done;
}

bool IpcManager::send(int senderPid, int recipientPid, int value) {
    if (!registeredPids_.contains(senderPid) || !registeredPids_.contains(recipientPid)) {
        return false;
    }
    mailboxes_[recipientPid].push_back({senderPid, value});
    return true;
}

IpcManager::ReadResult<IpcManager::Message> IpcManager::receive(int pid) {
    if (!registeredPids_.contains(pid)) {
        return {Status::Invalid, std::nullopt};
    }
    const auto mailbox = mailboxes_.find(pid);
    if (mailbox == mailboxes_.end() || mailbox->second.empty()) {
        return {Status::WouldBlock, std::nullopt};
    }
    auto& messages = mailbox->second;
    const Message message = messages.front();
    messages.pop_front();
    return {Status::Done, message};
}

bool IpcManager::SharedArea::canAccess(int pid, int offset) const {
    return offset >= 0 && static_cast<std::size_t>(offset) < values.size() && members.contains(pid);
}

std::set<int>& IpcManager::Pipe::endpoints(PipeEnd end) {
    return end == PipeEnd::Read ? readers : writers;
}

bool IpcManager::Pipe::unused() const {
    return readers.empty() && writers.empty();
}
