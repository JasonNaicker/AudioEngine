#include "AudioFile.h"
#include "AudioTypes.h"
#include "AudioConfig.h"
#include "Consumer.h"
#include "Wav.h"
#include <array>
#include <chrono>
#include <atomic>
#include <fstream>
#include <iostream>

Consumer::Consumer(AudioBuffer& saveBuffer, AudioFile& audioFile, std::atomic<bool>& playbackEnded) : 
playbackEnded(playbackEnded), audioFile(audioFile), saveBuffer(saveBuffer) {};

void Consumer::worker() {
    alignas(32) std::array<Sample, AudioConfig::SAMPLE_SIZE> data;

    while (running) {
        bool success = saveBuffer.read(data);
        if (success) {
            audioFile.writeBatch(data.data());
            continue;
        } else {
            if(playbackEnded) {
                while (saveBuffer.read(data)) {
                    audioFile.writeBatch(data.data());
                }
                audioFile.flush();
                audioFile.finalWrite();
                running = false;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
}

void Consumer::start() {
    running = true;
    thread = std::thread(&Consumer::worker, this);
}

void Consumer::stop() {
    audioFile.finalWrite();
    //running = false; (Won't save because it will not final write before execution immediately finishes)
    if (thread.joinable()) thread.join();
}
