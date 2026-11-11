#pragma once

#include <atomic>
#include <cstdint>

// One atomic word owns the file transport. The low byte is the state. The
// rest is a sequence bumped by every main-thread play, pause, stop, seek, and
// successful load. The audio callback applies end-of-file only with a
// compare-exchange against the word it captured before the read, so a command
// that lands in between always wins. Nothing here allocates or waits.

enum class TransportPhase : uint32_t {
    Stopped = 0,
    Playing = 1,
    Paused = 2
};

inline uint64_t PackTransport(uint32_t sequence, TransportPhase phase) {
    return (static_cast<uint64_t>(sequence) << 8) | static_cast<uint64_t>(phase);
}

inline uint32_t TransportSequenceOf(uint64_t word) {
    return static_cast<uint32_t>(word >> 8);
}

inline TransportPhase TransportPhaseOf(uint64_t word) {
    return static_cast<TransportPhase>(word & 0xffu);
}

inline uint64_t LoadTransportWord(const std::atomic<uint64_t>& word) {
    return word.load(std::memory_order_acquire);
}

// New sequence, new phase. Used by play, pause, and stop.
inline uint64_t PublishTransport(std::atomic<uint64_t>& word, TransportPhase phase) {
    uint64_t current = word.load(std::memory_order_relaxed);
    for (;;) {
        const uint64_t next = PackTransport(TransportSequenceOf(current) + 1u, phase);
        if (word.compare_exchange_weak(current, next, std::memory_order_acq_rel, std::memory_order_relaxed)) {
            return next;
        }
    }
}

// New sequence, same phase. Used by seek and a successful load.
inline uint64_t BumpTransportSequence(std::atomic<uint64_t>& word) {
    uint64_t current = word.load(std::memory_order_relaxed);
    for (;;) {
        const uint64_t next = PackTransport(TransportSequenceOf(current) + 1u, TransportPhaseOf(current));
        if (word.compare_exchange_weak(current, next, std::memory_order_acq_rel, std::memory_order_relaxed)) {
            return next;
        }
    }
}

// End of file. Succeeds only when `captured` is still the word. The sequence
// stays put so this does not look like a newer command; the phase becomes Stopped.
inline bool TryApplyEndOfFile(std::atomic<uint64_t>& word, uint64_t captured) {
    const uint64_t desired = PackTransport(TransportSequenceOf(captured), TransportPhase::Stopped);
    uint64_t expected = captured;
    return word.compare_exchange_strong(expected, desired, std::memory_order_acq_rel, std::memory_order_acquire);
}
