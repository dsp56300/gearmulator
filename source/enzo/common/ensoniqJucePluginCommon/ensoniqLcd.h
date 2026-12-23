#pragma once

#include "baseLib/event.h"
#include "ensoniqCommon/vfd_segment_masks.h"
#include "soniqVxLib/sysexRemoteControl.h"

#include "juce_graphics/juce_graphics.h"

#include <array>
#include <string>

namespace Rml { class Element; }
namespace jucePluginEditorLib { class Editor; }
namespace juceRmlUi { class ElemCanvas; }

namespace ensoniqJuce
{
class Lcd
{
public:
    Lcd(jucePluginEditorLib::Editor& editor,
        soniqVxLib::SysexRemoteControl& sysexRemote,
        const char* vfdContainerId = "hardwareVfdGrid",
        const char* line1Id = "lcdLine1",
        const char* line2Id = "lcdLine2");
    ~Lcd();

private:
    void initializeVfdCanvas();
    void paintVfd(juce::Image& image, juce::Graphics& g);
    const ensoniq::vfd::SegmentMaskCache& getVfdMasks(float cellW, float cellH, int phaseX, int phaseY);
    void applyVfd(const soniqVxLib::SysexRemoteControl::VfdStateData& vfdState);
    static std::string trimRight(std::string line);
    void applyText(const soniqVxLib::SysexRemoteControl::LcdData& lcdData) const;

    jucePluginEditorLib::Editor& m_editor;
    Rml::Element* m_vfdContainer = nullptr;
    Rml::Element* m_line1 = nullptr;
    Rml::Element* m_line2 = nullptr;
    juceRmlUi::ElemCanvas* m_vfdCanvas = nullptr;
    soniqVxLib::SysexRemoteControl::VfdStateData m_vfdState{};
    // One mask set per quarter pixel cell phase, built when first needed.
    static constexpr int kVfdPhases = 4;
    std::array<ensoniq::vfd::SegmentMaskCache, kVfdPhases * kVfdPhases> m_vfdMasks{};
    float m_cachedCellW = 0.0f;
    float m_cachedCellH = 0.0f;
    baseLib::EventListener<soniqVxLib::SysexRemoteControl::LcdData> m_onLcdDdDataChanged;
    baseLib::EventListener<soniqVxLib::SysexRemoteControl::VfdStateData> m_onVfdStateChanged;
};
}
