#pragma once
#include <Arduino.h>

struct __attribute__((packed)) WavHeader {
    char riff_tag[4];         // "RIFF"
    uint32_t riff_size;       // 36 + data_size
    char wave_tag[4];         // "WAVE"
    char fmt_tag[4];          // "fmt "
    uint32_t fmt_size;        // 16 for PCM
    uint16_t audio_format;    // 1 = PCM
    uint16_t num_channels;    // 1 = Mono
    uint32_t sample_rate;     // 16000
    uint32_t byte_rate;       // 32000 (16000 * 1 * 2)
    uint16_t block_align;     // 2 (1 * 2)
    uint16_t bits_per_sample; // 16
    char data_tag[4];         // "data"
    uint32_t data_size;       // PCM payload byte count
};

inline void initWavHeader(WavHeader& header, uint32_t dataBytes) {
    memcpy(header.riff_tag, "RIFF", 4);
    header.riff_size = dataBytes + 36;
    memcpy(header.wave_tag, "WAVE", 4);
    memcpy(header.fmt_tag, "fmt ", 4);
    header.fmt_size = 16;
    header.audio_format = 1;
    header.num_channels = AUDIO_CHANNELS;
    header.sample_rate = AUDIO_SAMPLE_RATE;
    header.byte_rate = BYTES_PER_SECOND;
    header.block_align = AUDIO_CHANNELS * BYTES_PER_SAMPLE;
    header.bits_per_sample = AUDIO_BITS_PER_SAMPLE;
    memcpy(header.data_tag, "data", 4);
    header.data_size = dataBytes;
}
