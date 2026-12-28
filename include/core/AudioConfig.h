#pragma once

#include <cstddef>

namespace AudioConfig {

constexpr std::size_t CHANNELS = 2;
constexpr std::size_t FRAME_SIZE = 1024;
constexpr std::size_t SAMPLE_SIZE = FRAME_SIZE * CHANNELS;

constexpr std::size_t BUFFER_SIZE = 8192;
constexpr std::size_t SAMPLE_RATE = 48000;

static_assert(CHANNELS > 0);
static_assert(FRAME_SIZE > 0);
static_assert(SAMPLE_SIZE == FRAME_SIZE * CHANNELS);
static_assert(BUFFER_SIZE > SAMPLE_SIZE);
static_assert((BUFFER_SIZE & (BUFFER_SIZE - 1)) == 0,
              "BUFFER_SIZE must be a power of two");

}