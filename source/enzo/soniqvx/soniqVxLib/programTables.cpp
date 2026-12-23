#include "programTables.h"
#include "soniqVxMidiTypes.h"

#include <algorithm>
#include <cmath>

namespace soniqVxLib::tables
{
    namespace
    {
        constexpr auto flag = static_cast<size_t>(ProgramGlobalParam::PitchTableSwitch);
        constexpr auto start = 4 * kVoiceSize;
        static_assert(start + (21 * DrumMap{}.size() + 7) / 8 == kVoiceBlockEnd);
        static_assert(14 * PitchTable{}.size() <= 16 * kVoiceSize);

        // These are continuous MSB-first bit streams, not individually padded records.
        // SD-1/32 4.10, C04F74..C050A0. Preserve the final unused bits on edits.
        int readBits(const Program& p, size_t index, size_t width)
        {
            int value = 0;
            for (size_t bit = index * width; bit < (index + 1) * width; ++bit)
                value = (value << 1) | ((p[start + bit / 8] >> (7 - bit % 8)) & 1);
            return value;
        }

        void writeBits(Program& p, size_t index, size_t width, int value)
        {
            for (size_t i = 0; i < width; ++i)
            {
                const auto bit = index * width + i;
                auto& b = p[start + bit / 8];
                const int mask = 128 >> (bit % 8);
                b = static_cast<uint8_t>((value & (1 << (width - 1 - i))) ? b | mask : b & ~mask);
            }
        }
    }

    PitchTable preset(Tuning tuning, int root)
    {
        // Chromatic deviations in cents from 12-TET. Anchor the chosen tonic.
        static constexpr double just[] = {0,11.73,3.91,15.64,-13.69,-1.96,-9.78,1.96,13.69,-15.64,17.60,-11.73};
        static constexpr double pythagorean[] = {0,13.69,3.91,-5.87,7.82,-1.96,11.73,1.96,-7.82,5.87,-3.91,9.78};
        static constexpr double meantone[] = {0,-23.95,-6.84,10.26,-13.69,3.42,-20.53,-3.42,-27.37,-10.26,6.84,-17.11};
        static constexpr double werckmeister[] = {0,-9.78,-7.82,-5.87,-9.78,-1.96,-11.73,-3.91,-7.82,-11.73,-3.91,-7.82};
        PitchTable result{};
        for (size_t i = 0; i < result.size(); ++i)
        {
            const int key = firstPitch + static_cast<int>(i);
            const int degree = (key - std::clamp(root, 0, 11)) % 12;
            double cents = 0;
            switch (tuning)
            {
            case Tuning::Just: cents = just[degree]; break;
            case Tuning::Pythagorean: cents = pythagorean[degree]; break;
            case Tuning::Meantone: cents = meantone[degree]; break;
            case Tuning::Werckmeister: cents = werckmeister[degree]; break;
            default: break;
            }
            result[i] = tuning == Tuning::AllC4 ? 60 * units : key * units + static_cast<int>(std::lround(cents * units / 100));
        }
        return result;
    }

    DrumMap factoryMap()
    {
        // Firmware initialization at C050A2 assigns the 63 sounds in order.
        DrumMap result{};
        for (size_t i = 0; i < result.size(); ++i)
            result[i].sound = static_cast<int>(i) + 1;
        return result;
    }

    Mode mode(const Program& p)
    {
        if (p.size() != kProgramRawBytes || (p[flag] & 15) > 2)
            return Mode::Off;
        return static_cast<Mode>(p[flag] & 15);
    }

    PitchTable pitches(const Program& p)
    {
        PitchTable result{};
        if (mode(p) == Mode::Pitch)
            for (size_t i = 0; i < result.size(); ++i)
                result[i] = readBits(p, i, 14);
        return result;
    }

    DrumMap drums(const Program& p)
    {
        DrumMap result{};
        if (mode(p) == Mode::Drums)
        {
            for (size_t i = 0; i < result.size(); ++i)
            {
                const int v = readBits(p, i, 21);
                result[i] = {v >> 15, (v >> 12) & 7, (v >> 8) & 15, ((v >> 3) & 31) - ((v & 128) ? 32 : 0), v & 7};
            }
        }
        return result;
    }

    bool write(Program& p, const PitchTable& table)
    {
        if (mode(p) != Mode::Pitch)
            return false;
        for (size_t i = 0; i < table.size(); ++i)
            writeBits(p, i, 14, std::clamp(table[i], 0, maxPitch));
        return true;
    }

    bool write(Program& p, const DrumMap& map)
    {
        if (mode(p) != Mode::Drums)
            return false;
        for (size_t i = 0; i < map.size(); ++i)
        {
            const auto& d = map[i];
            writeBits(p, i, 21, (std::clamp(d.sound, 0, 63) << 15) | (std::clamp(d.route, 0, 7) << 12) |
                (std::clamp(d.volume, 0, 15) << 8) | ((std::clamp(d.pitch, -16, 15) & 31) << 3) | std::clamp(d.pan, 0, 7));
        }
        return true;
    }

    bool switchMode(Program& p, Mode next, bool confirmed)
    {
        const auto old = mode(p);
        if (!confirmed || p.size() != kProgramRawBytes || old == next || next < Mode::Off || next > Mode::Drums)
            return false;

        p[flag] = static_cast<uint8_t>((p[flag] & 0xf0) | static_cast<int>(next));
        std::fill(p.begin() + start, p.begin() + kVoiceBlockEnd, 0);
        for (size_t v = 0; v < 4; ++v)
        {
            auto* voice = p.data() + kVoiceSize * v;
            auto& mask = p[kPatchSelectVoicesOffset + v];
            mask &= 0xcf;
            auto& pitchType = voice[static_cast<size_t>(VoiceParam::PitchTable)];
            if (next != Mode::Pitch && (pitchType & 15) == 2)
                pitchType &= 0xf0;
            if (next == Mode::Drums)
                mask = static_cast<uint8_t>((mask & 0xc0) | (1 << v));
            if (next == Mode::Drums || old == Mode::Drums)
            {
                voice[static_cast<size_t>(VoiceParam::Waveform)] = next == Mode::Drums ? drumWave : 0;
                voice[static_cast<size_t>(VoiceParam::WaveClassAndModSource)] = next == Mode::Drums ? drumClass << 4 : 0;
                voice[static_cast<size_t>(VoiceParam::WaveModAmount)] = 0;
                voice[static_cast<size_t>(VoiceParam::WaveStartIndex)] = 0;
            }
        }
        if (next == Mode::Pitch)
            return write(p, preset(Tuning::Equal));
        if (next == Mode::Drums)
            return write(p, factoryMap());
        return true;
    }
}
