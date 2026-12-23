#include "soniqVxSysex.h"

namespace soniqVxLib::sysex
{
    namespace
    {
        void appendNibbledByte(synthLib::SysexBuffer& out, const uint8_t b)
        {
            out.push_back((b >> 4) & 0x0f);
            out.push_back(b & 0x0f);
        }

        synthLib::SysexBuffer encodeDump(const std::vector<uint8_t>& decoded, const size_t expectedSize, const uint8_t messageType, const uint8_t modelId)
        {
            if (decoded.size() != expectedSize)
                return {};

            synthLib::SysexBuffer out;
            out.reserve(kFrameHeaderSize + decoded.size() * 2 + 1);

            out.push_back(synthLib::M_STARTOFSYSEX);
            out.push_back(kManufacturer);
            out.push_back(kFamilyId);
            out.push_back(modelId);
            out.push_back(kBaseMidiChannel);
            out.push_back(messageType);

            for (const auto b : decoded)
                appendNibbledByte(out, b);

            out.push_back(synthLib::M_ENDOFSYSEX);
            return out;
        }
    }

    bool isFrame(const synthLib::SysexBuffer& sysex)
    {
        if (sysex.size() < kMinFrameSize)
            return false;
        if (sysex.front() != synthLib::M_STARTOFSYSEX || sysex.back() != synthLib::M_ENDOFSYSEX)
            return false;
        if (sysex[1] != kManufacturer || sysex[2] != kFamilyId)
            return false;
        if (sysex[3] > kMaxSupportedModelId)
            return false;
        return true;
    }

    bool isSingleProgramDump(const synthLib::SysexBuffer& sysex)
    {
        if (!isFrame(sysex))
            return false;
        if (sysex.size() <= (kFrameHeaderSize + 1))
            return false;
        return sysex[5] == kMessageTypeBulkOneProgram || sysex[5] == kMessageTypeBulkOnePreset;
    }

    bool decodeNibbled(const synthLib::SysexBuffer& sysex, const size_t from, const size_t to, std::vector<uint8_t>& out)
    {
        if (from > to || to > sysex.size())
            return false;

        const auto size = to - from;
        if ((size & 1u) != 0)
            return false;

        out.clear();
        out.reserve(size / 2);

        for (size_t i = from; i < to; i += 2)
        {
            const auto hi = static_cast<uint8_t>(sysex[i + 0] & 0x0f);
            const auto lo = static_cast<uint8_t>(sysex[i + 1] & 0x0f);
            out.push_back(static_cast<uint8_t>((hi << 4) | lo));
        }
        return true;
    }

    bool decodeNibbledPayload(const synthLib::SysexBuffer& sysex, std::vector<uint8_t>& decoded)
    {
        if (sysex.size() <= (kFrameHeaderSize + 1))
            return false;
        return decodeNibbled(sysex, kFrameHeaderSize, sysex.size() - 1, decoded);
    }

    std::string extractProgramName(const synthLib::SysexBuffer& sysex)
    {
        if (!isSingleProgramDump(sysex))
            return {};

        std::vector<uint8_t> decoded;
        if (!decodeNibbledPayload(sysex, decoded))
            return {};
        if (decoded.size() < (kProgramNameOffset + kProgramNameSize))
            return {};

        std::string name;
        name.reserve(kProgramNameSize);

        for (size_t i = 0; i < kProgramNameSize; ++i)
        {
            const auto c = decoded[kProgramNameOffset + i];
            name.push_back((c >= 32 && c <= 126) ? static_cast<char>(c) : ' ');
        }

        while (!name.empty() && name.back() == ' ')
            name.pop_back();
        return name;
    }

    std::string sanitizeProgramName(const std::string_view name)
    {
        // upper case, as the panel enters names
        std::string out(name.substr(0, kProgramNameSize));
        for (auto& c : out)
        {
            const auto uc = static_cast<unsigned char>(c);
            if (uc < 32 || uc > 126)
                c = ' ';
            else if (uc >= 'a' && uc <= 'z')
                c = static_cast<char>(uc - 'a' + 'A');
        }
        return out;
    }

    synthLib::SysexBuffer createCommandRequest(const uint8_t command, const bool nibbleEncoded, const uint8_t modelId)
    {
        synthLib::SysexBuffer out
        {
            synthLib::M_STARTOFSYSEX,
            kManufacturer,
            kFamilyId,
            modelId,
            kBaseMidiChannel,
            kMessageTypeCommand
        };

        if (nibbleEncoded)
            appendNibbledByte(out, command);
        else
            out.push_back(command);

        out.push_back(synthLib::M_ENDOFSYSEX);
        return out;
    }

    synthLib::SysexBuffer createParameterChangeRequest(const uint8_t voice, const uint8_t page, const uint8_t slot, const int16_t value, const bool nibbleEncoded, const uint8_t modelId)
    {
        synthLib::SysexBuffer out
        {
            synthLib::M_STARTOFSYSEX,
            kManufacturer,
            kFamilyId,
            modelId,
            kBaseMidiChannel,
            kMessageTypeCommand
        };

        const auto uv = static_cast<uint16_t>(value);

        if (nibbleEncoded)
        {
            appendNibbledByte(out, kCommandParameterChange);
            appendNibbledByte(out, static_cast<uint8_t>(voice & 0x07));
            appendNibbledByte(out, page);
            appendNibbledByte(out, static_cast<uint8_t>(slot & 0x07));
            appendNibbledByte(out, static_cast<uint8_t>((uv >> 8) & 0xff));
            appendNibbledByte(out, static_cast<uint8_t>(uv & 0xff));
        }
        else
        {
            out.push_back(kCommandParameterChange);
            out.push_back(static_cast<uint8_t>(voice & 0x07));
            out.push_back(page);
            out.push_back(static_cast<uint8_t>(slot & 0x07));
            out.push_back(static_cast<uint8_t>((uv >> 8) & 0xff));
            out.push_back(static_cast<uint8_t>(uv & 0xff));
        }

        out.push_back(synthLib::M_ENDOFSYSEX);
        return out;
    }

    synthLib::SysexBuffer encodeProgramDump(const std::vector<uint8_t>& decoded, const uint8_t modelId)
    {
        return encodeDump(decoded, soniqVxLib::kProgramRawBytes, kMessageTypeBulkOneProgram, modelId);
    }

    synthLib::SysexBuffer encodePresetDump(const std::vector<uint8_t>& decoded, const uint8_t modelId)
    {
        return encodeDump(decoded, soniqVxLib::kPresetRawBytes, kMessageTypeBulkOnePreset, modelId);
    }

    bool splitBulkDump(std::vector<synthLib::SysexBuffer>& results, const synthLib::SysexBuffer& sysex)
    {
        if (!isFrame(sysex))
            return false;

        const auto messageType = sysex[5];

        if (messageType == kMessageTypeBulkOneProgram || messageType == kMessageTypeBulkOnePreset)
        {
            results.push_back(sysex);
            return true;
        }

        if (messageType != kMessageTypeBulkAllPrograms && messageType != kMessageTypeBulkAllPresets)
            return false;

        if (sysex.size() <= (kFrameHeaderSize + 1))
            return false;

        const auto singlePayloadSize = (messageType == kMessageTypeBulkAllPrograms) ? soniqVxLib::kProgramNybbleBytes : soniqVxLib::kPresetNybbleBytes;
        const auto payloadSize = sysex.size() - kFrameHeaderSize - 1;
        if ((payloadSize % singlePayloadSize) != 0)
            return false;

        const auto singleType = (messageType == kMessageTypeBulkAllPrograms) ? kMessageTypeBulkOneProgram : kMessageTypeBulkOnePreset;
        const auto count = payloadSize / singlePayloadSize;

        results.reserve(results.size() + count);

        for (size_t i = 0; i < count; ++i)
        {
            synthLib::SysexBuffer dump;
            dump.reserve(kFrameHeaderSize + singlePayloadSize + 1);
            dump.insert(dump.end(), sysex.begin(), sysex.begin() + static_cast<std::ptrdiff_t>(kFrameHeaderSize));
            dump[5] = singleType;

            const auto payloadStart = sysex.begin() + static_cast<std::ptrdiff_t>(kFrameHeaderSize + i * singlePayloadSize);
            const auto payloadEnd = payloadStart + static_cast<std::ptrdiff_t>(singlePayloadSize);
            dump.insert(dump.end(), payloadStart, payloadEnd);
            dump.push_back(synthLib::M_ENDOFSYSEX);
            results.emplace_back(std::move(dump));
        }

        return count > 0;
    }

    bool appendRawProgramBlocksAsSysex(std::vector<synthLib::SysexBuffer>& results, const synthLib::SysexBuffer& data, const uint8_t modelId)
    {
        if (data.empty())
            return false;

        if ((data.size() % kSingleProgramPayloadSize) != 0)
            return false;

        for (const auto b : data)
        {
            if (b > 0x0f)
                return false;
        }

        const auto count = data.size() / kSingleProgramPayloadSize;
        results.reserve(results.size() + count);

        for (size_t i = 0; i < count; ++i)
        {
            synthLib::SysexBuffer sysex;
            sysex.reserve(kFrameHeaderSize + kSingleProgramPayloadSize + 1);

            sysex.push_back(synthLib::M_STARTOFSYSEX);
            sysex.push_back(kManufacturer);
            sysex.push_back(kFamilyId);
            sysex.push_back(modelId);
            sysex.push_back(kBaseMidiChannel);
            sysex.push_back(kMessageTypeBulkOneProgram);

            const auto payloadStart = data.begin() + static_cast<std::ptrdiff_t>(i * kSingleProgramPayloadSize);
            const auto payloadEnd = payloadStart + static_cast<std::ptrdiff_t>(kSingleProgramPayloadSize);
            sysex.insert(sysex.end(), payloadStart, payloadEnd);
            sysex.push_back(synthLib::M_ENDOFSYSEX);

            results.emplace_back(std::move(sysex));
        }

        return count > 0;
    }
}
