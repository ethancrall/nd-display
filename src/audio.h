// audio.h - speaker output (implementation in audio.cpp, a separate file because ESP_I2S.h clashes with LovyanGFX).
#pragma once
namespace audio {
void begin();                    // set up the codec + I2S once at boot
bool play();                     // play the clip once, in the background; false if it is already playing
bool isPlaying();
void stop();                     // stop early
void setVolume(unsigned pct);    // 0-100
const char* status();            // for the log
}
