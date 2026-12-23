#include "ensoniqLcd.h"

#include "ensoniqCommon/vfd_state.h"
#include "ensoniqCommon/vfd_style.h"
#include "jucePluginEditorLib/pluginEditor.h"
#include "juceRmlUi/rmlElemCanvas.h"

#include "RmlUi/Core/Element.h"
#include "RmlUi/Core/Property.h"
#include "RmlUi/Core/StringUtilities.h"
#include "RmlUi/Core/StyleTypes.h"

#include "juce_graphics/juce_graphics.h"

#include <cmath>

namespace
{
constexpr auto kVfdStyle = ensoniq::vfd::kPluginStyle;

void addPixel(juce::PixelARGB& dst, const ensoniq::vfd::Rgb src, const uint8_t alpha)
{
    if (alpha == 0)
        return;

    const auto addR = static_cast<uint8_t>((static_cast<uint16_t>(src.r) * alpha) / 255);
    const auto addG = static_cast<uint8_t>((static_cast<uint16_t>(src.g) * alpha) / 255);
    const auto addB = static_cast<uint8_t>((static_cast<uint16_t>(src.b) * alpha) / 255);

    const auto outR = static_cast<uint8_t>(juce::jmin<int>(255, static_cast<int>(dst.getRed()) + static_cast<int>(addR)));
    const auto outG = static_cast<uint8_t>(juce::jmin<int>(255, static_cast<int>(dst.getGreen()) + static_cast<int>(addG)));
    const auto outB = static_cast<uint8_t>(juce::jmin<int>(255, static_cast<int>(dst.getBlue()) + static_cast<int>(addB)));
    dst.setARGB(0xff, outR, outG, outB);
}

void blendPixel(juce::PixelARGB& dst, const ensoniq::vfd::Rgb src, const uint8_t alpha)
{
    if (alpha == 0)
        return;

    const auto inv = static_cast<uint8_t>(255 - alpha);
    const auto outR = static_cast<uint8_t>((static_cast<uint16_t>(src.r) * alpha + static_cast<uint16_t>(dst.getRed()) * inv) / 255);
    const auto outG = static_cast<uint8_t>((static_cast<uint16_t>(src.g) * alpha + static_cast<uint16_t>(dst.getGreen()) * inv) / 255);
    const auto outB = static_cast<uint8_t>((static_cast<uint16_t>(src.b) * alpha + static_cast<uint16_t>(dst.getBlue()) * inv) / 255);
    dst.setARGB(0xff, outR, outG, outB);
}

void fillBackground(juce::Image::BitmapData& data, const ensoniq::vfd::Rgb bg)
{
    for (int y = 0; y < data.height; ++y)
    {
        auto* row = data.getLinePointer(y);
        for (int x = 0; x < data.width; ++x)
        {
            auto* px = reinterpret_cast<juce::PixelARGB*>(row + x * data.pixelStride);
            px->setARGB(0xff, bg.r, bg.g, bg.b);
        }
    }
}
}

namespace ensoniqJuce
{
Lcd::Lcd(jucePluginEditorLib::Editor& editor,
         soniqVxLib::SysexRemoteControl& sysexRemote,
         const char* vfdContainerId,
         const char* line1Id,
         const char* line2Id)
    : m_editor(editor)
{
    m_vfdContainer = m_editor.findChild(vfdContainerId, false);
    m_line1 = m_editor.findChild(line1Id, false);
    m_line2 = m_editor.findChild(line2Id, false);

    initializeVfdCanvas();

    m_onLcdDdDataChanged.set(sysexRemote.evLcdDdDataChanged, [this](const soniqVxLib::SysexRemoteControl::LcdData& lcdData)
    {
        applyText(lcdData);
    });

    m_onVfdStateChanged.set(sysexRemote.evVfdStateChanged, [this](const soniqVxLib::SysexRemoteControl::VfdStateData& vfdState)
    {
        applyVfd(vfdState);
    });
}

Lcd::~Lcd() = default;

void Lcd::initializeVfdCanvas()
{
    if (!m_vfdContainer)
        return;

    m_vfdCanvas = juceRmlUi::ElemCanvas::create(m_vfdContainer);
    if (!m_vfdCanvas)
        return;

    m_vfdCanvas->SetId("hardwareVfdCanvas");
    m_vfdCanvas->SetProperty(Rml::PropertyId::Position, Rml::Property(Rml::Style::Position::Absolute));
    m_vfdCanvas->SetProperty(Rml::PropertyId::Left, Rml::Property(0.0f, Rml::Unit::PX));
    m_vfdCanvas->SetProperty(Rml::PropertyId::Top, Rml::Property(0.0f, Rml::Unit::PX));
    m_vfdCanvas->SetProperty(Rml::PropertyId::Width, Rml::Property(100.0f, Rml::Unit::PERCENT));
    m_vfdCanvas->SetProperty(Rml::PropertyId::Height, Rml::Property(100.0f, Rml::Unit::PERCENT));

    m_vfdCanvas->setClearEveryFrame(true);
    m_vfdCanvas->setRepaintGraphicsCallback([this](juce::Image& image, juce::Graphics& g)
    {
        paintVfd(image, g);
    });

    m_vfdCanvas->repaint();
}

const ensoniq::vfd::SegmentMaskCache& Lcd::getVfdMasks(const float cellW, const float cellH, const int phaseX, const int phaseY)
{
    if (m_cachedCellW != cellW || m_cachedCellH != cellH)
    {
        m_cachedCellW = cellW;
        m_cachedCellH = cellH;
        for (auto& masks : m_vfdMasks)
            masks = {};
    }

    auto& masks = m_vfdMasks[static_cast<size_t>(phaseY * kVfdPhases + phaseX)];
    if (masks.spriteW <= 0)
    {
        masks = ensoniq::vfd::buildSegmentMaskCache(cellW, cellH,
                                                    kVfdStyle.mask.pad,
                                                    kVfdStyle.mask.blurRadius,
                                                    kVfdStyle.mask.coreSubtractDivisor,
                                                    static_cast<float>(phaseX) / kVfdPhases,
                                                    static_cast<float>(phaseY) / kVfdPhases);
    }
    return masks;
}

void Lcd::paintVfd(juce::Image& image, juce::Graphics& g)
{
    (void)g;
    const auto width = static_cast<float>(image.getWidth());
    const auto height = static_cast<float>(image.getHeight());

    if (width <= 0.0f || height <= 0.0f)
        return;

    const float cellW = width / static_cast<float>(VFXPanelDevice::kCols);
    const float cellH = height / static_cast<float>(VFXPanelDevice::kRows);

    // Split a cell position into whole pixels and a quarter pixel phase.
    const auto place = [](const float _pos, int& _pixel, int& _phase)
    {
        _pixel = static_cast<int>(std::floor(_pos));
        _phase = static_cast<int>(std::lround((_pos - static_cast<float>(_pixel)) * kVfdPhases));
        if (_phase == kVfdPhases)
        {
            ++_pixel;
            _phase = 0;
        }
    };

    juce::Image::BitmapData data(image, juce::Image::BitmapData::readWrite);
    fillBackground(data, kVfdStyle.background);

    for (int row = 0; row < VFXPanelDevice::kRows; ++row)
    {
        for (int col = 0; col < VFXPanelDevice::kCols; ++col)
        {
            const auto idx = static_cast<size_t>(row * VFXPanelDevice::kCols + col);
            const auto segs = ensoniq::vfd::segmentsFromState(m_vfdState.chars[idx], m_vfdState.attrs[idx], m_vfdState.blinkOn);
            int cellX, cellY, phaseX, phaseY;
            place(static_cast<float>(col) * cellW, cellX, phaseX);
            place(static_cast<float>(row) * cellH, cellY, phaseY);
            const auto& masks = getVfdMasks(cellW, cellH, phaseX, phaseY);
            if (masks.spriteW <= 0 || masks.spriteH <= 0)
                continue;
            const int drawX = cellX - masks.pad;
            const int drawY = cellY - masks.pad;

            // Pass 1: render all unlit segments as dim core only.
            for (size_t seg = 0; seg < ensoniq::vfd::kSegmentBits.size(); ++seg)
            {
                if ((segs & ensoniq::vfd::kSegmentBits[seg]) != 0)
                    continue;

                const auto& core = masks.coreAlpha[seg];

                for (int sy = 0; sy < masks.spriteH; ++sy)
                {
                    const int py = drawY + sy;
                    if (py < 0 || py >= data.height)
                        continue;

                    auto* line = data.getLinePointer(py);
                    for (int sx = 0; sx < masks.spriteW; ++sx)
                    {
                        const int px = drawX + sx;
                        if (px < 0 || px >= data.width)
                            continue;

                        const size_t maskIndex = static_cast<size_t>(sy) * static_cast<size_t>(masks.spriteW) + static_cast<size_t>(sx);
                        auto* pixel = reinterpret_cast<juce::PixelARGB*>(line + px * data.pixelStride);
                        const uint8_t offAlpha = static_cast<uint8_t>((static_cast<uint16_t>(core[maskIndex]) * kVfdStyle.offCoreScale) / 255);
                        blendPixel(*pixel, kVfdStyle.segmentOff, offAlpha);
                    }
                }
            }

            // Pass 2: render lit segments with glow then core.
            for (size_t seg = 0; seg < ensoniq::vfd::kSegmentBits.size(); ++seg)
            {
                if ((segs & ensoniq::vfd::kSegmentBits[seg]) == 0)
                    continue;

                const auto& core = masks.coreAlpha[seg];
                const auto& glow = masks.glowAlpha[seg];

                for (int sy = 0; sy < masks.spriteH; ++sy)
                {
                    const int py = drawY + sy;
                    if (py < 0 || py >= data.height)
                        continue;

                    auto* line = data.getLinePointer(py);
                    for (int sx = 0; sx < masks.spriteW; ++sx)
                    {
                        const int px = drawX + sx;
                        if (px < 0 || px >= data.width)
                            continue;

                        const size_t maskIndex = static_cast<size_t>(sy) * static_cast<size_t>(masks.spriteW) + static_cast<size_t>(sx);
                        const uint8_t glowAlpha = static_cast<uint8_t>((static_cast<uint16_t>(glow[maskIndex]) * kVfdStyle.glowScale) / 255);
                        const uint8_t coreAlpha = static_cast<uint8_t>((static_cast<uint16_t>(core[maskIndex]) * kVfdStyle.coreScale) / 255);
                        auto* pixel = reinterpret_cast<juce::PixelARGB*>(line + px * data.pixelStride);
                        addPixel(*pixel, kVfdStyle.segmentOn, glowAlpha);
                        blendPixel(*pixel, kVfdStyle.segmentOn, coreAlpha);
                    }
                }
            }
        }
    }
}

void Lcd::applyVfd(const soniqVxLib::SysexRemoteControl::VfdStateData& vfdState)
{
    m_vfdState = vfdState;
    if (m_vfdCanvas)
        m_vfdCanvas->repaint();
}

std::string Lcd::trimRight(std::string line)
{
    while (!line.empty() && line.back() == ' ')
        line.pop_back();
    return line;
}

void Lcd::applyText(const soniqVxLib::SysexRemoteControl::LcdData& lcdData) const
{
    std::string line1;
    line1.reserve(VFXPanelDevice::kCols);
    std::string line2;
    line2.reserve(VFXPanelDevice::kCols);

    for (size_t i = 0; i < VFXPanelDevice::kCols; ++i)
        line1.push_back(lcdData[i]);
    for (size_t i = 0; i < VFXPanelDevice::kCols; ++i)
        line2.push_back(lcdData[i + VFXPanelDevice::kCols]);

    const auto safeLine1 = Rml::StringUtilities::EncodeRml(trimRight(std::move(line1)));
    const auto safeLine2 = Rml::StringUtilities::EncodeRml(trimRight(std::move(line2)));

    if (m_line1)
        m_line1->SetInnerRML(safeLine1);
    if (m_line2)
        m_line2->SetInnerRML(safeLine2);
}
}
