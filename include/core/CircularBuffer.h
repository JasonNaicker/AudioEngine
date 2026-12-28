#pragma once

#include <atomic>
#include <memory>
#include <cstdint>
#include <cstring>
#include <algorithm>
#include <stdexcept>
#include <array>
#include <span>

/**
 * @class CircularBuffer
 * @brief A thread-safe circular buffer for reading and writing fixed-size batches.
 *
 * This class implements a circular buffer that stores samples in a fixed-capacity
 * array. Data is written to and read from the buffer in batches of SAMPLE_SIZE
 * elements.
 *
 * The buffer uses atomic read and write pointers to coordinate access between
 * a single producer thread and a single consumer thread without requiring a mutex.
 * The capacity must be a power of two to allow efficient index calculation
 * using a bitmask.
 *
 * @tparam SampleType The data type of each sample stored in the buffer.
 * @tparam SAMPLE_SIZE The number of samples in each read or write batch.
 *
 * @author Jason Naicker
 */
template<typename SampleType, size_t SAMPLE_SIZE>
class CircularBuffer {
public:
    /**
     * @brief Constructs a circular buffer with the specified capacity.
     *
     * Allocates storage for the buffer and initializes the read and write
     * pointers to zero.
     *
     * @param capacity The total number of samples the buffer can hold.
     *
     * @throws std::invalid_argument If capacity is not a power of two.
     * @throws std::invalid_argument If capacity is less than or equal to
     *         SAMPLE_SIZE.
     */
    CircularBuffer(std::size_t capacity);

    /**
     * @brief Reads a batch of samples from the buffer.
     *
     * Copies SAMPLE_SIZE samples from the buffer into the destination array.
     * The operation handles wraparound when the batch crosses the end of
     * the underlying buffer.
     *
     * If fewer than SAMPLE_SIZE samples are available, the operation fails
     * without modifying the read pointer.
     *
     * @param[out] batch Pointer to the destination array, which must have
     *                   space for at least SAMPLE_SIZE elements.
     *
     * @return true If the batch was read successfully.
     * @return false If insufficient samples are available.
     *
     * @note This function is noexcept and is intended for use by a single
     *       consumer thread.
     */
    bool read(std::span<SampleType, SAMPLE_SIZE> batch) noexcept;

    /**
     * @brief Writes a batch of samples to the buffer.
     *
     * Copies SAMPLE_SIZE samples from the source array into the buffer.
     * The operation handles wraparound when the batch crosses the end of
     * the underlying buffer.
     *
     * If insufficient free space is available, the operation fails without
     * modifying the write pointer.
     *
     * @param[in] batch Pointer to the source array containing at least
     *                  SAMPLE_SIZE elements.
     *
     * @return true If the batch was written successfully.
     * @return false If insufficient free space is available.
     *
     * @note This function is noexcept and is intended for use by a single
     *       producer thread.
     */
    bool write(std::span<const SampleType, SAMPLE_SIZE> batch) noexcept;

private:
    /**
     * @brief Total storage capacity of the buffer, measured in samples.
     *
     * Must be a power of two and greater than SAMPLE_SIZE.
     */
    std::size_t capacity;

    /**
     * @brief Bitmask used to calculate buffer indices.
     *
     * Since capacity is a power of two, applying this mask to a pointer
     * produces an index within the buffer.
     */
    std::size_t mask;

    /**
     * @brief Dynamically allocated array containing the samples.
     *
     * Owns the memory used for circular storage.
     */
    std::unique_ptr<SampleType[]> buffer;

    /**
     * @brief Atomic position of the next sample batch to be read.
     *
     * The pointer is advanced by SAMPLE_SIZE after a successful read.
     * Cache-line alignment helps reduce false sharing between threads.
     */
    alignas(64) std::atomic<size_t> readPointer{0};

    /**
     * @brief Atomic position of the next sample batch to be written.
     *
     * The pointer is advanced by SAMPLE_SIZE after a successful write.
     * Cache-line alignment helps reduce false sharing between threads.
     */
    alignas(64) std::atomic<size_t> writePointer{0};
};

template<typename SampleType, size_t SAMPLE_SIZE>
CircularBuffer<SampleType, SAMPLE_SIZE>::CircularBuffer(std::size_t capacity)
    : capacity(capacity),
      mask(capacity - 1),
      buffer(std::make_unique<SampleType[]>(capacity)),
      readPointer(0),
      writePointer(0)
{
    if ((capacity & (capacity - 1)) != 0)
        throw std::invalid_argument("Capacity must be a power of 2");

    if (capacity <= SAMPLE_SIZE)
        throw std::invalid_argument("Capacity must be larger than sample size");
}

template<typename SampleType, size_t SAMPLE_SIZE>
bool CircularBuffer<SampleType, SAMPLE_SIZE>::read(std::span<SampleType, SAMPLE_SIZE> batch) noexcept {
    // Load the consumer's current read position.
    size_t read = readPointer.load(std::memory_order_relaxed);

    // Acquire the latest published write position.
    size_t write = writePointer.load(std::memory_order_acquire);

    // Calculate the number of samples currently available.
    size_t available = write - read;

    // Fail if a complete batch is not available.
    if (available < SAMPLE_SIZE) return false;

    // Calculate the starting index within the circular buffer.
    size_t index = read & mask;

    // Determine how many samples remain before reaching the buffer's end.
    size_t spaceToEnd = capacity - index;

    // Copy the portion that fits before the end of the buffer.
    size_t firstPart = std::min(SAMPLE_SIZE, spaceToEnd);
    std::memcpy(batch.data(), buffer.get() + index,
                firstPart * sizeof(SampleType));

    // Copy any remaining samples from the beginning of the buffer.
    std::memcpy(batch.data() + firstPart, buffer.get(),
                (SAMPLE_SIZE - firstPart) * sizeof(SampleType));

    // Advance the read position and publish the consumed samples.
    size_t nextRead = read + SAMPLE_SIZE;
    readPointer.store(nextRead, std::memory_order_release);

    return true;
}

template<typename SampleType, size_t SAMPLE_SIZE>
bool CircularBuffer<SampleType, SAMPLE_SIZE>::write(std::span<const SampleType, SAMPLE_SIZE> batch) noexcept {

    // Load the producer's current write position.
    size_t write = writePointer.load(std::memory_order_relaxed);

    // Acquire the latest published read position.
    size_t read = readPointer.load(std::memory_order_acquire);

    // Calculate the number of samples currently stored in the buffer.
    size_t available = write - read;

    // Fail if there is not enough free space for the complete batch.
    if (SAMPLE_SIZE + available > capacity) return false;

    // Calculate the starting index within the circular buffer.
    size_t index = write & mask;

    // Determine how many samples remain before reaching the buffer's end.
    size_t spaceToEnd = capacity - index;

    // Copy the portion that fits before the end of the buffer.
    size_t firstPart = std::min(SAMPLE_SIZE, spaceToEnd);
    std::memcpy(buffer.get() + index, batch.data(),
                firstPart * sizeof(SampleType));

    // Copy any remaining samples to the beginning of the buffer.
    std::memcpy(buffer.get(), batch.data() + firstPart,
                (SAMPLE_SIZE - firstPart) * sizeof(SampleType));

    // Advance the write position and publish the newly written samples.
    size_t nextWrite = write + SAMPLE_SIZE;
    writePointer.store(nextWrite, std::memory_order_release);

    return true;
}