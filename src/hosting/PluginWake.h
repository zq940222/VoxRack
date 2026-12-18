#pragma once

#include <juce_core/juce_core.h>
#include <atomic>
#if JUCE_MAC
 #include <cerrno>
 #include <fcntl.h>
 #include <spawn.h>
 #include <sys/select.h>
 #include <sys/socket.h>
 #include <unistd.h>
 #if __has_include(<os/os_sync_wait_on_address.h>)
  #include <os/os_sync_wait_on_address.h>
 #endif
#endif

namespace voxrack::bridge {

// One reader per socket. The low bit means that a successful write is
// still readable; the upper bits advance on every drain. A sender that
// resumes after its byte has been read cannot put the low bit back.
struct SocketNotice
{
    std::atomic<uint64_t> state {};

    void drained() noexcept
    {
        // Writers can only set the low bit. The reader owns the sequence.
        state.store ((state.load() | 1u) + 1u);
    }
};

// Process-local handle. Never store a host descriptor in shared memory.
struct WakeEndpoint
{
    int fd = -1;

    static bool supportsAddressWait() noexcept
    {
       #if JUCE_MAC && __has_include(<os/os_sync_wait_on_address.h>)
        if (__builtin_available (macOS 14.4, *)) return true;
       #endif
        return false;
    }

    bool signal (std::atomic<int>& slot, SocketNotice& notice) const noexcept
    {
       #if JUCE_MAC
        if (fd >= 0)
        {
            auto before = notice.state.load();
            if ((before & 1u) != 0) return true;
            // A full socket already contains a readable notification. Bound
            // the producer's work even if the child is stuck or has exited.
            const char byte = 1;
            auto n = send (fd, &byte, 1, MSG_DONTWAIT);
            if (n < 0 && (errno == EINTR || errno == ENOBUFS))
                n = send (fd, &byte, 1, MSG_DONTWAIT);
            if (n != 1 && ! (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))) return false;
            notice.state.compare_exchange_strong (before, before | 1u);
            return true;
        }
        #if __has_include(<os/os_sync_wait_on_address.h>)
        if (__builtin_available (macOS 14.4, *))
        {
            os_sync_wake_by_address_any (&slot, sizeof (slot), OS_SYNC_WAKE_BY_ADDRESS_SHARED);
            return true;
        }
        #endif
       #endif
        juce::ignoreUnused (slot, notice);
        return false;
    }

    bool wait (std::atomic<int>& slot, int index, int64_t deadline, SocketNotice& notice) const noexcept
    {
       #if JUCE_MAC
        if (fd >= 0)
        {
            if (fd >= FD_SETSIZE) return false;
            const auto frequency = juce::Time::getHighResolutionTicksPerSecond();
            const auto end = deadline > 0 ? deadline : juce::Time::getHighResolutionTicks() + frequency / 100;
            while (slot.load() == index)
            {
                const auto left = end - juce::Time::getHighResolutionTicks();
                if (left <= 0) break;
                const timespec timeout { static_cast<time_t> (left / frequency), static_cast<long> ((left % frequency) * 1000000000LL / frequency) };
                fd_set readable;
                FD_ZERO (&readable);
                FD_SET (fd, &readable);
                const int result = pselect (fd + 1, &readable, nullptr, nullptr, &timeout, nullptr);
                if (result == 0) break;
                if (result < 0)
                {
                    if (errno == EINTR) continue;
                    return false;
                }
                // A late byte from an earlier registration is only a hint.
                // Check the slot again without restarting the deadline.
                char bytes[64];
                const auto n = recv (fd, bytes, sizeof (bytes), MSG_DONTWAIT);
                if (n == 0 || (n < 0 && errno != EINTR && errno != EAGAIN)) return false;
                // A producer may coalesce against this byte until we
                // acknowledge it. Recheck the slot after acknowledging.
                if (n > 0) notice.drained();
            }
            return true;
        }
        #if __has_include(<os/os_sync_wait_on_address.h>)
        if (__builtin_available (macOS 14.4, *))
        {
            const auto value = static_cast<uint64_t> (index);
            const auto result = deadline > 0
                ? os_sync_wait_on_address_with_deadline (&slot, value, sizeof (slot), OS_SYNC_WAIT_ON_ADDRESS_SHARED,
                                                        OS_CLOCK_MACH_ABSOLUTE_TIME, static_cast<uint64_t> (deadline))
                : os_sync_wait_on_address_with_timeout (&slot, value, sizeof (slot), OS_SYNC_WAIT_ON_ADDRESS_SHARED,
                                                       OS_CLOCK_MACH_ABSOLUTE_TIME, 10'000'000);
            return result >= 0 || errno == ETIMEDOUT || errno == EINTR;
        }
        #endif
       #endif
        juce::ignoreUnused (slot, index, deadline, notice);
        return false;
    }
};

#if JUCE_MAC
// One socket pair per generation on systems without shared address waits.
// Keep the writer alive until the last render callback retires, even on crash.
class MacWakePair
{
public:
    static constexpr int childFd = 3;
    MacWakePair() = default;
    ~MacWakePair()
    {
        closeReader();
        if (fds[0] >= 0) close (fds[0]);
    }
    bool openPair()
    {
        if (socketpair (AF_UNIX, SOCK_STREAM, 0, fds) != 0) return false;
        const int yes = 1;
        if (setsockopt (fds[0], SOL_SOCKET, SO_NOSIGPIPE, &yes, sizeof (yes)) != 0) return false;
        for (const int fd : fds)
            if (fcntl (fd, F_SETFD, FD_CLOEXEC) == -1) return false;
        if (fds[1] <= childFd)
        {
            const int copy = fcntl (fds[1], F_DUPFD_CLOEXEC, childFd + 1);
            if (copy < 0) return false;
            closeReader();
            fds[1] = copy;
        }
        return true;
    }
    WakeEndpoint writer() const noexcept { return { fds[0] }; }
    WakeEndpoint reader() const noexcept { return { fds[1] }; }
    bool addTo (posix_spawn_file_actions_t& actions) const
    {
        return fds[1] < 0 || posix_spawn_file_actions_adddup2 (&actions, fds[1], childFd) == 0;
    }
    void closeReader()
    {
        if (fds[1] >= 0) close (fds[1]);
        fds[1] = -1;
    }
private:
    int fds[2] { -1, -1 };
    JUCE_DECLARE_NON_COPYABLE (MacWakePair)
};
#endif
} // namespace voxrack::bridge
