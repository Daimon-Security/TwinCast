#pragma once

#include <atomic>
#include <cstddef>
#include <cstring>
#include <vector>

namespace twincast::core {

// Lock-free Single-Producer Single-Consumer (SPSC) Ring Buffer for interleaved float32 PCM.
template <typename T>
class LockFreeRingBuffer {
public:
    explicit LockFreeRingBuffer(size_t capacity_pow2)
        : capacity_(next_pow2(capacity_pow2)), mask_(capacity_ - 1), buffer_(capacity_) {}

    size_t capacity() const noexcept { return capacity_; }

    size_t available_read() const noexcept {
        const size_t w = write_pos_.load(std::memory_order_acquire);
        const size_t r = read_pos_.load(std::memory_order_relaxed);
        return w - r;
    }

    size_t available_write() const noexcept {
        return capacity_ - available_read();
    }

    size_t write(const T* data, size_t count) noexcept {
        const size_t w = write_pos_.load(std::memory_order_relaxed);
        const size_t r = read_pos_.load(std::memory_order_acquire);
        const size_t free_space = capacity_ - (w - r);
        const size_t to_write = count < free_space ? count : free_space;
        if (to_write == 0) return 0;

        const size_t idx = w & mask_;
        const size_t first = std::min(to_write, capacity_ - idx);
        std::memcpy(&buffer_[idx], data, first * sizeof(T));
        if (to_write > first) {
            std::memcpy(&buffer_[0], data + first, (to_write - first) * sizeof(T));
        }
        write_pos_.store(w + to_write, std::memory_order_release);
        return to_write;
    }

    size_t read(T* dest, size_t count) noexcept {
        const size_t r = read_pos_.load(std::memory_order_relaxed);
        const size_t w = write_pos_.load(std::memory_order_acquire);
        const size_t avail = w - r;
        const size_t to_read = count < avail ? count : avail;
        if (to_read == 0) return 0;

        const size_t idx = r & mask_;
        const size_t first = std::min(to_read, capacity_ - idx);
        std::memcpy(dest, &buffer_[idx], first * sizeof(T));
        if (to_read > first) {
            std::memcpy(dest + first, &buffer_[0], (to_read - first) * sizeof(T));
        }
        read_pos_.store(r + to_read, std::memory_order_release);
        return to_read;
    }

    void clear() noexcept {
        read_pos_.store(write_pos_.load(std::memory_order_acquire), std::memory_order_release);
    }

private:
    static size_t next_pow2(size_t n) {
        size_t p = 1;
        while (p < n) p <<= 1;
        return p;
    }

    const size_t capacity_;
    const size_t mask_;
    std::vector<T> buffer_;
    alignas(64) std::atomic<size_t> write_pos_{0};
    alignas(64) std::atomic<size_t> read_pos_{0};
};

} // namespace twincast::core
