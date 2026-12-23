#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "baseLib/event.h"

#include "synthLib/midiTypes.h"
#include "synthLib/sysexRemoteControl.h"
#include "vfxpanel_device.hpp"

#include <functional>

namespace soniqVxLib
{
    class SysexRemoteControl : public synthLib::SysexRemoteControl
    {
    public:
        using LcdData = std::array<char, VFXPanelDevice::kRows * VFXPanelDevice::kCols>;
        struct VfdStateData
        {
            std::array<uint8_t, VFXPanelDevice::kRows * VFXPanelDevice::kCols> chars{};
            std::array<uint8_t, VFXPanelDevice::kRows * VFXPanelDevice::kCols> attrs{};
            bool blinkOn = false;
        };

        enum class CommandType : uint8_t
        {
            LcdDdRam = 0,
            PanelKey = 1,
            VfdState = 2,
            PanelAnalog = 3,
            SetParam = 4
        };

        explicit SysexRemoteControl(std::function<void(VFXPanelDevice::Key, bool)> panelKeyHandler = {},
                                    std::function<void(int, uint16_t)> panelAnalogHandler = {});

        baseLib::Event<LcdData> evLcdDdDataChanged;
        baseLib::Event<VfdStateData> evVfdStateChanged;
        baseLib::Event<uint8_t, uint8_t, int32_t> evParamChanged;

        static void createSysexHeader(synthLib::SysexBuffer& dst, CommandType cmd);
        static void sendSysexLcdDdRam(std::vector<synthLib::SMidiEvent>& dst, const VFXPanelDevice::Snapshot& snapshot);
        static void sendSysexVfdState(std::vector<synthLib::SMidiEvent>& dst, const VFXPanelDevice::Snapshot& snapshot);
        static synthLib::SysexBuffer createPanelKeySysex(VFXPanelDevice::Key key, bool pressed);
        static synthLib::SysexBuffer createPanelAnalogSysex(int channel, uint16_t value);
        // panel keys and analog controls change emulator state, they are applied where the emulation runs
        static bool isPanelInput(const synthLib::SysexBuffer& sysex);
        static void sendSysexParameter(std::vector<synthLib::SMidiEvent>& dst, uint8_t page, uint8_t index, int32_t value);

        bool receive(std::vector<synthLib::SMidiEvent>& output, const synthLib::SysexBuffer& input) override;

        bool receive(const synthLib::SMidiEvent& input) override;
        bool receive(const synthLib::SysexBuffer& input) override;

    private:
        std::function<void(VFXPanelDevice::Key, bool)> m_panelKeyHandler;
        std::function<void(int, uint16_t)> m_panelAnalogHandler;
    };
}
