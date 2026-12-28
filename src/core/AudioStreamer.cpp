#define MINIAUDIO_IMPLEMENTATION
#include <array>
#include "AudioStreamer.h"
#include "AudioFile.h"
#include "AudioTypes.h"
#include "MixConfig.h"
#include "AudioMixer.h"
#include "Wav.h"
#include <iostream>
#include <fstream>
#include <stdexcept>
#include <immintrin.h>
#include <xsimd/xsimd.hpp>

AudioStreamer::AudioStreamer(const std::span<const Sample> input, bool useMic, const std::string& outputPath) : audioBuffer(AudioConfig::BUFFER_SIZE), saveBuffer(AudioConfig::BUFFER_SIZE), inputBuffer(AudioConfig::BUFFER_SIZE), producer(audioBuffer, input, producerEnded, paused), consumer(saveBuffer, audioFile, playbackEnded), useMic(useMic){
    audioFile.openOutputFile(outputPath);
    ma_device_type deviceType = useMic ? ma_device_type_duplex : ma_device_type_playback;
    ma_device_config config = ma_device_config_init(deviceType);
    config.playback.format = ma_format_f32;
    config.playback.channels = AudioConfig::CHANNELS;
    //config.noPreSilencedOutputBuffer = MA_FALSE;
    //config.noClip = MA_FALSE;
    if(useMic) {
        config.capture.format = ma_format_f32;
        config.capture.channels = AudioConfig::CHANNELS;
    }

    config.sampleRate = AudioConfig::SAMPLE_RATE;
    config.periodSizeInFrames = AudioConfig::FRAME_SIZE;
    config.dataCallback = AudioStreamer::audioCallback;
    config.pUserData = this;

    if(ma_device_init(NULL, &config, &device) != MA_SUCCESS) {
        throw std::runtime_error("Failed to initialize audio device");
    }
    _MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_ON);
    _MM_SET_DENORMALS_ZERO_MODE(_MM_DENORMALS_ZERO_ON);
};

void AudioStreamer::Start() {
    producer.start();
    if(audioFile.isOpen()) {
        consumer.start();
    }
    ma_device_start(&device);
}

void AudioStreamer::Stop() {
    producer.stop();
    ma_device_stop(&device);
    playbackEnded = true;
    if(audioFile.isOpen()) consumer.stop();
    ma_device_uninit(&device);
}

void AudioStreamer::Pause() {
    paused = true;
}

void AudioStreamer::Resume() {
    paused = false;
}

void AudioStreamer::audioCallback(ma_device* pDevice, void* pOutput, const void* pInput, ma_uint32 frameCount) {
    AudioStreamer* streamer = (AudioStreamer*) pDevice->pUserData;

    const size_t sampleCount = frameCount * AudioConfig::CHANNELS;

    std::span<Sample> output(static_cast<Sample*>(pOutput),sampleCount);

    if (streamer->paused) {
        std::fill(output.begin(), output.end(), 0.0f);
        return;
    }

    std::span<const Sample> input;
    if (pInput) {
        input = {
            static_cast<const Sample*>(pInput),
            sampleCount
        };
    }

    alignas(32) std::array<Sample, AudioConfig::SAMPLE_SIZE> playbackAudio{};

    if (!streamer->audioBuffer.read(playbackAudio)) {playbackAudio.fill(0.0f);}

    xsimd::batch<float> playbackGain(MixConfig::PLAYBACK_GAIN * MixConfig::MASTER_GAIN);
    xsimd::batch<float> micGain(MixConfig::MIC_GAIN * MixConfig::MASTER_GAIN);
   
    for(size_t i = 0; i + SimdBatch::size <= AudioConfig::SAMPLE_SIZE; i += SimdBatch::size) {
        _mm_prefetch((const char*) &playbackAudio[i + 4 * SimdBatch::size], _MM_HINT_T0); //Prefetch into L1 cache
        SimdBatch playbackBatch = xsimd::load_aligned(&playbackAudio[i]);
        SimdBatch micBatch = input.data() ? xsimd::load_unaligned(input.data() + i) : SimdBatch(0.0f);
        SimdBatch sum = xsimd::fma(playbackBatch, playbackGain, micBatch * micGain);
        sum = AudioMixer::softClip(sum);
        sum.store_unaligned(output.data() + i);
    }

    if(streamer->audioFile.isOpen()) {
        streamer->saveBuffer.write(std::span<const Sample, AudioConfig::SAMPLE_SIZE>(output.data(), AudioConfig::SAMPLE_SIZE));
    }
}