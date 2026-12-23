#include "sysexRemoteControl.h"

namespace
{
    constexpr uint8_t g_manufacturerId = 0x7d;
    constexpr size_t g_headerSize = 3;
    constexpr size_t g_footerSize = 1;
}

namespace soniqVxLib
{
    SysexRemoteControl::SysexRemoteControl(std::function<void(VFXPanelDevice::Key, bool)> panelKeyHandler,
                                           std::function<void(int, uint16_t)> panelAnalogHandler)
        : m_panelKeyHandler(std::move(panelKeyHandler))
        , m_panelAnalogHandler(std::move(panelAnalogHandler))
    {
    }

    void SysexRemoteControl::createSysexHeader(synthLib::SysexBuffer& dst, const CommandType cmd)
    {
        dst.assign({0xf0, g_manufacturerId, static_cast<uint8_t>(cmd)});
    }

    void SysexRemoteControl::sendSysexLcdDdRam(std::vector<synthLib::SMidiEvent>& dst, const VFXPanelDevice::Snapshot& snapshot)
    {
        auto& ev = dst.emplace_back(synthLib::MidiEventSource::Internal);

        createSysexHeader(ev.sysex, CommandType::LcdDdRam);

        for (const uint8_t c : snapshot.chars)
        {
            const uint8_t ascii = static_cast<uint8_t>(c + ' ');
            ev.sysex.push_back((ascii >= 32 && ascii <= 126) ? ascii : static_cast<uint8_t>(' '));
        }

        ev.sysex.push_back(0xf7);
    }

    void SysexRemoteControl::sendSysexVfdState(std::vector<synthLib::SMidiEvent>& dst, const VFXPanelDevice::Snapshot& snapshot)
    {
        auto& ev = dst.emplace_back(synthLib::MidiEventSource::Internal);
        createSysexHeader(ev.sysex, CommandType::VfdState);

        ev.sysex.push_back(static_cast<uint8_t>(snapshot.blink_on ? 1 : 0));
        ev.sysex.insert(ev.sysex.end(), snapshot.chars.begin(), snapshot.chars.end());
        ev.sysex.insert(ev.sysex.end(), snapshot.attrs.begin(), snapshot.attrs.end());

        ev.sysex.push_back(0xf7);
    }

    bool SysexRemoteControl::isPanelInput(const synthLib::SysexBuffer& sysex)
    {
        if (sysex.size() < g_headerSize + g_footerSize || sysex[0] != 0xf0 || sysex[1] != g_manufacturerId)
            return false;
        const auto cmd = static_cast<CommandType>(sysex[2]);
        return cmd == CommandType::PanelKey || cmd == CommandType::PanelAnalog;
    }

    synthLib::SysexBuffer SysexRemoteControl::createPanelKeySysex(const VFXPanelDevice::Key key, const bool pressed)
    {
        synthLib::SysexBuffer sysex;
        createSysexHeader(sysex, CommandType::PanelKey);
        sysex.push_back(static_cast<uint8_t>(key));
        sysex.push_back(static_cast<uint8_t>(pressed ? 1 : 0));
        sysex.push_back(0xf7);
        return sysex;
    }

    synthLib::SysexBuffer SysexRemoteControl::createPanelAnalogSysex(const int channel, const uint16_t value)
    {
        synthLib::SysexBuffer sysex;
        createSysexHeader(sysex, CommandType::PanelAnalog);
        sysex.push_back(static_cast<uint8_t>(channel & 0x7f));
        sysex.push_back(static_cast<uint8_t>((value >> 7) & 0x7f));
        sysex.push_back(static_cast<uint8_t>(value & 0x7f));
        sysex.push_back(0xf7);
        return sysex;
    }

    void SysexRemoteControl::sendSysexParameter(std::vector<synthLib::SMidiEvent>& dst, const uint8_t page, const uint8_t index, const int32_t value)
    {
        auto& ev = dst.emplace_back(synthLib::MidiEventSource::Internal);
        createSysexHeader(ev.sysex, CommandType::SetParam);

        ev.sysex.push_back((page >> 4) & 0xf);
        ev.sysex.push_back(page & 0xf);
        ev.sysex.push_back((index >> 4) & 0xf);
        ev.sysex.push_back(index & 0xf);

        ev.sysex.push_back((value >> 28) & 0xf);
        ev.sysex.push_back((value >> 24) & 0xf);
        ev.sysex.push_back((value >> 20) & 0xf);
        ev.sysex.push_back((value >> 16) & 0xf);
        ev.sysex.push_back((value >> 12) & 0xf);
        ev.sysex.push_back((value >> 8) & 0xf);
        ev.sysex.push_back((value >> 4) & 0xf);
        ev.sysex.push_back(value & 0xf);

        ev.sysex.push_back(0xf7);
    }

    bool SysexRemoteControl::receive(std::vector<synthLib::SMidiEvent>& output, const synthLib::SysexBuffer& input)
    {
        (void)output;
        return receive(input);
    }

    bool SysexRemoteControl::receive(const synthLib::SMidiEvent& input)
    {
        if (input.sysex.empty())
            return false;

        return receive(input.sysex);
    }

    bool SysexRemoteControl::receive(const synthLib::SysexBuffer& input)
    {
        constexpr auto kPayloadSize = VFXPanelDevice::kRows * VFXPanelDevice::kCols;

        if (input.size() < g_headerSize + g_footerSize)
            return false;

        size_t i = 1;

        if (input[i++] != g_manufacturerId)
            return false;

        const auto cmd = static_cast<CommandType>(input[i++]);

        switch (cmd)
        {
        case CommandType::LcdDdRam:
        {
            if (input.size() != g_headerSize + g_footerSize + kPayloadSize)
                return false;

            LcdData data{};
            for (char& c : data)
                c = static_cast<char>(input[i++]);

            evLcdDdDataChanged.retain(data);
            return true;
        }
        case CommandType::PanelKey:
        {
            if (input.size() != (g_headerSize + g_footerSize + 2) || !m_panelKeyHandler)
                return false;

            const auto keyRaw = input[i++];
            const auto pressedRaw = input[i++];
            if (keyRaw >= static_cast<uint8_t>(VFXPanelDevice::Key::_Count))
                return false;

            m_panelKeyHandler(static_cast<VFXPanelDevice::Key>(keyRaw), pressedRaw != 0);
            return true;
        }
        case CommandType::VfdState:
        {
            if (input.size() != g_headerSize + g_footerSize + 1 + (kPayloadSize * 2))
                return false;

            VfdStateData data{};
            data.blinkOn = input[i++] != 0;

            for (uint8_t& c : data.chars)
                c = static_cast<uint8_t>(input[i++]);
            for (uint8_t& a : data.attrs)
                a = static_cast<uint8_t>(input[i++]);

            evVfdStateChanged.retain(data);
            return true;
        }
        case CommandType::PanelAnalog:
        {
            if (input.size() != (g_headerSize + g_footerSize + 3) || !m_panelAnalogHandler)
                return false;

            const auto channel = static_cast<int>(input[i++] & 0x7f);
            const auto msb = static_cast<uint16_t>(input[i++] & 0x7f);
            const auto lsb = static_cast<uint16_t>(input[i++] & 0x7f);
            const auto value = static_cast<uint16_t>((msb << 7) | lsb);

            m_panelAnalogHandler(channel, value);
            return true;
        }
        case CommandType::SetParam:
        {
            if (input.size() != (g_headerSize + g_footerSize + 12))
                return false;

            uint8_t paramPage = 0;
            for (uint32_t b = 0; b < 2; ++b)
                paramPage = static_cast<uint8_t>((paramPage << 4) | (input[i++] & 0xf));

            uint8_t paramIndex = 0;
            for (uint32_t b = 0; b < 2; ++b)
                paramIndex = static_cast<uint8_t>((paramIndex << 4) | (input[i++] & 0xf));

            int32_t paramValue = 0;
            for (uint32_t b = 0; b < 8; ++b)
                paramValue = (paramValue << 4) | (input[i++] & 0xf);

            evParamChanged(paramPage, paramIndex, paramValue);
            return true;
        }
        default:
            return false;
        }
    }
}
