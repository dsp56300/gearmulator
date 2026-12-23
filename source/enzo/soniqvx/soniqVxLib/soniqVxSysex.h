#pragma once

#include "soniqVxMidiTypes.h"
#include "synthLib/midiTypes.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace soniqVxLib::sysex
{
    // Protocol constants — canonical definitions in soniqVxMidiTypes.h
    constexpr uint8_t kManufacturer            = soniqVxLib::kManufacturerEnsoniq;
    constexpr uint8_t kFamilyId                = soniqVxLib::kFamilyVfx;
    constexpr uint8_t kDefaultModelId          = static_cast<uint8_t>(soniqVxLib::ModelId::VFX);
    constexpr uint8_t kMaxSupportedModelId     = static_cast<uint8_t>(soniqVxLib::ModelId::MaxSupported);
    constexpr uint8_t kBaseMidiChannel         = 0x00;

    constexpr uint8_t kMessageTypeCommand         = static_cast<uint8_t>(soniqVxLib::MessageType::Command);
    constexpr uint8_t kMessageTypeError           = static_cast<uint8_t>(soniqVxLib::MessageType::Error);
    constexpr uint8_t kMessageTypeBulkOneProgram  = static_cast<uint8_t>(soniqVxLib::MessageType::OneProgram);
    constexpr uint8_t kMessageTypeBulkAllPrograms = static_cast<uint8_t>(soniqVxLib::MessageType::AllPrograms);
    constexpr uint8_t kMessageTypeBulkOnePreset   = static_cast<uint8_t>(soniqVxLib::MessageType::OnePreset);
    constexpr uint8_t kMessageTypeBulkAllPresets  = static_cast<uint8_t>(soniqVxLib::MessageType::AllPresets);

    constexpr uint8_t kCommandVirtualButtons           = static_cast<uint8_t>(soniqVxLib::CommandType::VirtualButtons);
    constexpr uint8_t kCommandParameterChange          = static_cast<uint8_t>(soniqVxLib::CommandType::ParameterChange);
    constexpr uint8_t kCommandSingleProgramDumpRequest = static_cast<uint8_t>(soniqVxLib::CommandType::SingleProgramDumpRequest);

    constexpr size_t kMinFrameSize             = soniqVxLib::kMinFrameSize;
    constexpr size_t kFrameHeaderSize          = soniqVxLib::kFrameHeaderSize;
    constexpr size_t kSingleProgramPayloadSize = soniqVxLib::kProgramNybbleBytes;
    constexpr size_t kProgramNameOffset        = soniqVxLib::kProgramNameOffset;
    constexpr size_t kProgramNameSize          = soniqVxLib::kProgramNameSize;

    bool isFrame(const synthLib::SysexBuffer& sysex);
    bool isSingleProgramDump(const synthLib::SysexBuffer& sysex);
    bool decodeNibbled(const synthLib::SysexBuffer& sysex, size_t from, size_t to, std::vector<uint8_t>& out);
    bool decodeNibbledPayload(const synthLib::SysexBuffer& sysex, std::vector<uint8_t>& decoded);
    std::string extractProgramName(const synthLib::SysexBuffer& sysex);
    std::string sanitizeProgramName(std::string_view name);
    synthLib::SysexBuffer createCommandRequest(uint8_t command, bool nibbleEncoded, uint8_t modelId = kDefaultModelId);
    synthLib::SysexBuffer createParameterChangeRequest(uint8_t voice, uint8_t page, uint8_t slot, int16_t value, bool nibbleEncoded, uint8_t modelId = kDefaultModelId);
    synthLib::SysexBuffer encodeProgramDump(const std::vector<uint8_t>& decoded, uint8_t modelId = kDefaultModelId);
    synthLib::SysexBuffer encodePresetDump(const std::vector<uint8_t>& decoded, uint8_t modelId = kDefaultModelId);
    bool splitBulkDump(std::vector<synthLib::SysexBuffer>& results, const synthLib::SysexBuffer& sysex);
    bool appendRawProgramBlocksAsSysex(std::vector<synthLib::SysexBuffer>& results, const synthLib::SysexBuffer& data, uint8_t modelId = kMaxSupportedModelId);
}
