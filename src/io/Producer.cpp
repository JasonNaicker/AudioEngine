#include "AudioFile.h"
#include "AudioTypes.h"
#include "AudioConfig.h"
#include "Producer.h"
#include "Wav.h"
#include <chrono>
#include <atomic>
#include <iostream>

Producer::Producer(AudioBuffer& audioBuffer, 
    std::span<const Sample> input, 
    std::atomic<bool>& producerEnded,  
    std::atomic<bool>& paused) : producerEnded(producerEnded), audioBuffer(audioBuffer), paused(paused), input(input), sampleIndex(0){
        if (input.size() % AudioConfig::SAMPLE_SIZE != 0) {throw std::invalid_argument("Buffer size must be a multiple of 2048");}
    };

void Producer::worker() {
    if (input.empty()) {
        running = false;
        producerEnded = true;
        return;
    }
    const size_t inputSize = input.size();
    //sampleIndex = 0;
    while (running) {
        if (paused) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            continue;
        }
        //Fixed input only, otherwise dynamic input never ends
        if(sampleIndex == inputSize) {
            running = false;
            producerEnded = true;
            break;
        }
        
        auto dataToWrite = input.subspan(sampleIndex).first<AudioConfig::SAMPLE_SIZE>(); //Not overwriting, check for over-read

        bool success_play = audioBuffer.write(dataToWrite);

        if(success_play) {
            sampleIndex += AudioConfig::SAMPLE_SIZE;
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
}

void Producer::start() {
    running = true;
    thread = std::thread(&Producer::worker, this);
}

void Producer::stop() {
    running = false;
    if (thread.joinable()) thread.join();
}