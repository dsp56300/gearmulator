#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace soniqVxLib::tables
{
    enum class Mode { Off, Pitch, Drums };
    constexpr int firstPitch = 21, firstDrum = 35;
    constexpr int units = 128, maxPitch = 127 * units + 127;
    constexpr int drumClass = 15, drumWave = 167;

    using PitchTable = std::array<int, 88>;
    struct Drum
    {
        int sound = 0;
        int route = 4;  // 0..3 use program voices via patch-select masks, 4..7 use fixed ROM voices
        int volume = 15;
        int pitch = 0;
        int pan = 0;    // 0 follows the voice
        bool operator==(const Drum& other) const
        {
            return sound == other.sound && route == other.route && volume == other.volume &&
                pitch == other.pitch && pan == other.pan;
        }
    };
    using DrumMap = std::array<Drum, 63>;
    using Program = std::vector<uint8_t>;

    // Drum id -> WaveName index (SD-1 OS 4.10, table at C14662). Zero is mute.
    constexpr std::array<int, 64> drumWaves = {
        -1,61,109,110,152,62,111,112,150,153,158,113,114,154,115,46,
        116,117,118,119,120,121,122,123,124,155,125,151,157,156,159,47,
        48,49,50,51,52,53,54,55,56,57,58,59,60,34,35,36,
        37,38,39,40,41,42,43,44,45,162,103,104,105,106,107,149
    };

    enum class Tuning { Equal, Just, Pythagorean, Meantone, Werckmeister, AllC4 };
    PitchTable preset(Tuning tuning, int root = 0);
    DrumMap factoryMap();
    Mode mode(const Program& program);
    PitchTable pitches(const Program& program);
    DrumMap drums(const Program& program);
    bool write(Program& program, const PitchTable& pitches);
    bool write(Program& program, const DrumMap& drums);
    bool switchMode(Program& program, Mode next, bool confirmed);
}
