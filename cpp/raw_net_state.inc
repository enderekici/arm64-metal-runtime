struct GuestHostPollResult {
    std::uint64_t x0 = 0;
    bool carry = false;
    std::uint32_t error = 0;
    bool namedLibcResult = false;
};
// Darwin's kevent_qos event includes four 64-bit extension words.
constexpr std::size_t netKeventQosStride = 72;
using GuestHostPollFn = std::function<std::optional<GuestHostPollResult>(std::uint64_t now)>;
struct GuestDynamicWorkloopKnote {
    std::uint64_t ident = 0;
    std::int16_t filter = 0;
    std::uint16_t flags = 0;
    std::int32_t qos = 0;
    std::uint64_t udata = 0;
    std::uint32_t fflags = 0;
    std::uint32_t xflags = 0;
    std::int64_t data = 0;
    std::array<std::uint64_t, 4> ext{};
    bool active = false;
};
struct GuestDynamicWorkloop {
    std::map<std::pair<std::uint64_t, std::int16_t>, GuestDynamicWorkloopKnote> knotes;
    std::uint64_t ownerThread = 0;
};
std::map<std::uint64_t, GuestDynamicWorkloop> guestDynamicWorkloops;
std::map<std::uint64_t, GuestHostPollFn> guestHostPollers;
std::set<std::uint64_t> guestHostSignalInterruptible;
const auto pollGuestHostWaiters = [&](std::uint64_t now) {
    for (auto poller = guestHostPollers.begin(); poller != guestHostPollers.end();) {
        const auto id = poller->first;
        auto* thread = guestScheduler.find(id);
        auto* wait = thread != nullptr && thread->wait.has_value()
            ? std::get_if<GuestHostPollWait>(&*thread->wait) : nullptr;
        if (wait == nullptr) {
            guestHostSignalInterruptible.erase(id);
            poller = guestHostPollers.erase(poller);
            continue;
        }
        if (now < wait->nextPoll) {
            ++poller;
            continue;
        }
        std::uint32_t interruptingSignals = guestHostSignalInterruptible.count(id) != 0
            ? thread->pendingSignals & ~thread->signalMask : 0;
        for (std::int32_t signal = 1; signal <= 31 && interruptingSignals != 0; ++signal) {
            const auto bit = GuestSignals::bit(signal);
            if ((interruptingSignals & bit) == 0) continue;
            const auto action = hostServiceState.signals.action(signal);
            if (action.handler <= 1 || (action.flags & SA_RESTART) != 0) {
                interruptingSignals &= ~bit;
            }
        }
        auto result = poller->second(now);
        if (!result && interruptingSignals != 0) {
            result = GuestHostPollResult{static_cast<std::uint64_t>(-1), false,
                                         EINTR, true};
        }
        if (!result) {
            wait->nextPoll = now + 500'000ULL;
            ++poller;
            continue;
        }
        poller = guestHostPollers.erase(poller);
        guestScheduler.wake(id, 0);
        thread->registers[0] = result->x0;
        if (result->namedLibcResult) {
            thread->registers[32] &= ~std::uint64_t{8};
        } else if (result->carry) {
            thread->registers[32] |= 8U;
        } else {
            thread->registers[32] &= ~std::uint64_t{8};
        }
        if (result->carry || (result->namedLibcResult && result->error != 0)) {
            const auto error = result->error != 0 ? result->error
                : static_cast<std::uint32_t>(result->x0);
            std::memcpy(guestMemory.buffer(static_cast<std::uint64_t>(thread->errnoAddress),
                                           sizeof(error), true), &error, sizeof(error));
        }
        guestHostSignalInterruptible.erase(id);
    }
};
const auto netFdUsable = [&](std::int32_t descriptor) {
    if (descriptor == STDIN_FILENO)
        return hostServiceState.closedStreams.count(bootstrap.stdinSlot) == 0;
    if (descriptor == STDOUT_FILENO)
        return hostServiceState.closedStreams.count(bootstrap.stdoutSlot) == 0;
    if (descriptor == STDERR_FILENO)
        return hostServiceState.closedStreams.count(bootstrap.stderrSlot) == 0;
    return hostServiceState.openDescriptors.count(descriptor) != 0 ||
           hostServiceState.guestDirectoryDescriptors.count(descriptor) != 0;
};
// Readiness of a pollfd set against host descriptors, with guest-modeled AF_UNIX
// datagram sockets answered from their guest receive queues. Returns the number
// of entries with revents set.
const auto netPollDescriptors = [&](std::vector<pollfd>& entries) {
    std::vector<pollfd> hostEntries;
    std::vector<std::size_t> hostIndex;
    int ready = 0;
    for (std::size_t index = 0; index < entries.size(); ++index) {
        auto& entry = entries[index];
        entry.revents = 0;
        if (entry.fd < 0) continue;
        if (!netFdUsable(entry.fd)) {
            entry.revents = POLLNVAL;
            ++ready;
            continue;
        }
        const auto modeled = hostServiceState.guestUnixSockets.find(entry.fd);
        if (modeled != hostServiceState.guestUnixSockets.end() &&
            modeled->second.type == SOCK_DGRAM) {
            if (!modeled->second.receiveQueue.empty())
                entry.revents |= entry.events & (POLLIN | POLLRDNORM);
            entry.revents |= entry.events & (POLLOUT | POLLWRNORM);
            if (entry.revents != 0) ++ready;
            continue;
        }
        hostEntries.push_back(entry);
        hostIndex.push_back(index);
    }
    if (!hostEntries.empty()) {
        const auto result = ::poll(hostEntries.data(),
                                   static_cast<nfds_t>(hostEntries.size()), 0);
        if (result > 0) {
            for (std::size_t item = 0; item < hostEntries.size(); ++item) {
                entries[hostIndex[item]].revents = hostEntries[item].revents;
                if (hostEntries[item].revents != 0) ++ready;
            }
        }
    }
    return ready;
};
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
// Zero-timeout host kevent on a guest kqueue; kind 0 = kevent, 1 = kevent64,
// 2 = kevent_qos. Never blocks the host thread: waiting is done by the scheduler.
const auto netHostKevent = [](int kind, int kq, const std::vector<std::uint8_t>& changes,
                              int changeCount, std::vector<std::uint8_t>& events,
                              int eventCount, std::uint32_t flags) -> int {
    const timespec zero{0, 0};
    if (kind == 0) {
        return ::kevent(kq, reinterpret_cast<const struct kevent*>(changes.data()), changeCount,
                        reinterpret_cast<struct kevent*>(events.data()), eventCount, &zero);
    }
    if (kind == 1) {
        return ::kevent64(kq, reinterpret_cast<const struct kevent64_s*>(changes.data()),
                          changeCount, reinterpret_cast<struct kevent64_s*>(events.data()),
                          eventCount, flags, &zero);
    }
    constexpr std::uint32_t immediate = 0x1U;
    return ::kevent_qos(kq,
                        reinterpret_cast<const struct kevent_qos_s*>(changes.data()),
                        changeCount, reinterpret_cast<struct kevent_qos_s*>(events.data()),
                        eventCount, nullptr, nullptr, flags | immediate);
};
#pragma clang diagnostic pop
