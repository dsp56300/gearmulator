#include "rmlElemCanvas.h"

#include "juceRmlComponent.h"
#include "rmlHelper.h"
#include "rmlCanvasFrame.h"
#include "juce_graphics/juce_graphics.h"

#include "RmlUi/Core/ComputedValues.h"
#include "RmlUi/Core/Context.h"
#include "RmlUi/Core/ElementDocument.h"
#include "RmlUi/Core/Geometry.h"
#include "RmlUi/Core/Mesh.h"
#include "RmlUi/Core/MeshUtilities.h"
#include "RmlUi/Core/PropertyIdSet.h"
#include "RmlUi/Core/RenderManager.h"

namespace juceRmlUi
{
	using namespace Rml;

	ElemCanvas::ElemCanvas(Rml::CoreInstance& _coreInstance, const String& _tag): Element(_coreInstance, _tag)
	{
		m_repaintCallback = [this](std::vector<uint8_t>& _buffer)
		{
			updateImage();
			helper::toBuffer(GetCoreInstance(), _buffer, *m_image);
		};

		m_repaintGraphicsCallback = [this](const juce::Image& _image, juce::Graphics& _g)
		{
			_g.setGradientFill(juce::ColourGradient(juce::Colour(0xffff0000), 0, 0, juce::Colour(0xff0000ff), static_cast<float>(_image.getWidth()), static_cast<float>(_image.getHeight()), false));
			_g.fillAll();
			_g.setColour(juce::Colour(0xffffffff));
			_g.drawFittedText("Set Repaint Graphics Callback", 0, 0, _image.getWidth(), _image.getHeight(), juce::Justification::centred, 1);
		};
	}

	void ElemCanvas::repaint()
	{
		if (m_blink)
		{
			m_blink->key.clear();
			for (auto& phase : m_blink->phases) phase.key.clear();
		}
		m_textureDirty = true;
		auto* comp = RmlComponent::fromElement(this);
		if (comp)
			comp->enqueueUpdate();
		else if (auto* context = GetContext())	// none once removed from its document
			context->RequestNextUpdate(0);
	}

	void ElemCanvas::repaint(const std::vector<uint8_t>& _key)
	{
		if (!m_blink || _key.empty())
		{
			repaint();
			return;
		}

		m_blink->key = _key;
		auto* comp = RmlComponent::fromElement(this);
		for (size_t i = 0; i < m_blink->phases.size(); ++i)
		{
			const auto& phase = m_blink->phases[i];
			if (phase.key != _key || phase.size != m_textureSize) continue;
			m_blink->current = i;
			m_textureDirty = false;
			if (!comp->presentCanvasPhase(phase.handle)) comp->enqueueUpdate(0);
			return;
		}
		m_textureDirty = true;
		comp->enqueueUpdate(0);
	}

	void ElemCanvas::setClearEveryFrame(const bool _clearEveryFrame)
	{
		m_clearEveryFrame = _clearEveryFrame;
	}

	void ElemCanvas::setFixedTextureSize(const int _width, const int _height)
	{
		if (m_fixedTextureSize.x == _width && m_fixedTextureSize.y == _height)
			return;

		m_fixedTextureSize.x = _width;
		m_fixedTextureSize.y = _height;

		m_geometryDirty = true;

		repaint();
	}

	ElemCanvas* ElemCanvas::create(Rml::Element* _parent)
	{
		auto canvas = _parent->GetOwnerDocument()->CreateElement("canvas");

		auto c = dynamic_cast<ElemCanvas*>(_parent->AppendChild(std::move(canvas)));

		c->SetProperty(PropertyId::Position, Style::Position::Absolute);
		c->SetProperty(PropertyId::Left, Property(0, Unit::PX));
		c->SetProperty(PropertyId::Top, Property(0, Unit::PX));
		c->SetProperty(PropertyId::Width, Property(100, Unit::PERCENT));
		c->SetProperty(PropertyId::Height, Property(100, Unit::PERCENT));

		c->m_cachePhases = _parent->HasAttribute("cacheBlinkPhases");
		return c;
	}

	void ElemCanvas::generateGeometry()
	{
		// Release the old geometry before specifying the new vertices
		auto mesh = m_geometry.Release(Geometry::ReleaseMode::ClearMesh);

		const auto& computed = GetComputedValues();
		const auto quadColour = computed.image_color().ToPremultiplied(computed.opacity());
		const auto renderBox = GetRenderBox(BoxArea::Content);

		const auto origin = renderBox.GetFillOffset();
		const auto size = renderBox.GetFillSize();

		const auto* comp = RmlComponent::fromElement(this);

		// A fixed texture size decouples the canvas resolution from the element size. The quad
		// below still spans the element with UVs 0..1, so the GPU stretches the texture over it.
		const auto wanted = m_fixedTextureSize.x > 0 && m_fixedTextureSize.y > 0
			? Vector2f(static_cast<float>(m_fixedTextureSize.x), static_cast<float>(m_fixedTextureSize.y))
			: size;

		const auto w = static_cast<int>(comp->getValidTextureSize(static_cast<uint32_t>(wanted.x)));
		const auto h = static_cast<int>(comp->getValidTextureSize(static_cast<uint32_t>(wanted.y)));

		if (w != m_textureSize.x || h != m_textureSize.y)
		{
			m_textureSize.x = w;
			m_textureSize.y = h;

			m_textureDirty = true;
		}

		MeshUtilities::GenerateQuad(mesh, origin, size, quadColour, Vector2f(0,0), Vector2f(1,1));

		if (RenderManager* rm = GetRenderManager())
			m_geometry = rm->MakeGeometry(std::move(mesh));

		m_geometryDirty = false;
	}

	void ElemCanvas::generateTexture()
	{
		m_textureDirty = false;

		RenderManager* rm = GetRenderManager();
		if (!rm)
			return;

		if (m_textureSize.x <= 0 || m_textureSize.y <= 0)
		{
			m_texture.Release();
			return;
		}

		m_imageBuffer.resize(m_textureSize.x * m_textureSize.y * 4); // RGBA format
		m_repaintCallback(m_imageBuffer);

		if (m_blink)
		{
			for (size_t i = 0; i < m_blink->phases.size(); ++i)
			{
				auto& phase = m_blink->phases[i];
				if (phase.size == m_textureSize && phase.pixels && *phase.pixels == m_imageBuffer)
				{
					phase.key = m_blink->key;
					m_blink->current = i;
					return;
				}
			}
			m_blink->current = (m_blink->current + 1) % m_blink->phases.size();
			auto& phase = m_blink->phases[m_blink->current];
			phase.key = m_blink->key;
			phase.handle = 0;
			phase.size = m_textureSize;
			phase.pixels = std::make_shared<const std::vector<uint8_t>>(m_imageBuffer);
			phase.texture = rm->MakeCallbackTexture([pixels = phase.pixels, size = phase.size](const CallbackTextureInterface& cb)
			{
				return cb.GenerateTexture(*pixels, size);
			});
			return;
		}

		// Same size as before: replace the contents of the existing texture instead of creating a new one
		if (m_texture.Update(m_imageBuffer, m_textureSize))
			return;

		m_texture.Release();

		// Also called again after a renderer switch dropped the texture, it then uploads the last painted image
		m_texture = rm->MakeCallbackTexture([this](const CallbackTextureInterface& _callbackTextureInterface)
		{
			return _callbackTextureInterface.GenerateTexture(m_imageBuffer, m_textureSize);
		});
	}

	void ElemCanvas::OnRender()
	{
		Element::OnRender();

		auto* frame = m_cachePhases ? RmlComponent::fromElement(this)->getMetalCanvasFrame() : nullptr;
		if (bool(frame) != bool(m_blink))
		{
			m_blink = frame ? std::make_unique<BlinkCache>() : nullptr;
			m_textureDirty = true;
		}

		if (m_geometryDirty)
			generateGeometry();
		if (m_textureDirty)
			generateTexture();

		if (m_textureSize.x <= 0 || m_textureSize.y <= 0) return;
		const auto offset = GetAbsoluteOffset(BoxArea::Border);
		if (frame && m_blink->phases[m_blink->current].pixels)
		{
			const auto box = GetRenderBox(BoxArea::Content);
			const auto pos = offset + box.GetFillOffset();
			const auto size = box.GetFillSize();
			frame->bounds = juce::Rectangle<float>(pos.x, pos.y, size.x, size.y).getSmallestIntegerContainer().expanded(1);
			frame->insideCanvas = true;
			auto& phase = m_blink->phases[m_blink->current];
			m_geometry.Render(offset, phase.texture);
			frame->insideCanvas = false;
			phase.handle = frame->texture;
			return;
		}
		m_geometry.Render(offset, m_texture);
	}

	void ElemCanvas::OnResize()
	{
		Element::OnResize();
		m_geometryDirty = true;
	}

	void ElemCanvas::OnPropertyChange(const Rml::PropertyIdSet& _changedProperties)
	{
		Element::OnPropertyChange(_changedProperties);

		if (_changedProperties.Contains(PropertyId::ImageColor) || _changedProperties.Contains(PropertyId::Opacity))
			m_geometryDirty = true;
	}

	void ElemCanvas::updateImage()
	{
		if (!m_image || m_image->getWidth() != m_textureSize.x || m_image->getHeight() != m_textureSize.y)
		{
			m_image.reset(new juce::Image(juce::Image::ARGB, m_textureSize.x, m_textureSize.y, false));
			m_graphics.reset(new juce::Graphics(*m_image));
		}

		if (m_clearEveryFrame)
		{
			juce::Image::BitmapData bitmapData(*m_image, juce::Image::BitmapData::writeOnly);
			memset(bitmapData.data, 0, bitmapData.size);
		}

		m_repaintGraphicsCallback(*m_image, *m_graphics);
	}
}
