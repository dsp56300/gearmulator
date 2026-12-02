#include "JadeLcd.h"

#include "JadeController.h"

#include "jadeLib/firmwareHacksUi.h"	// fw::kHoverFocusEnabled

#include "juceRmlUi/rmlElemCanvas.h"
#include "juceRmlUi/rmlElement.h"
#include "juceRmlUi/rmlEventListener.h"
#include "juceRmlUi/rmlHelper.h"
#include "juceRmlUi/rmlInplaceEditor.h"

#include "RmlUi/Core/Element.h"
#include "RmlUi/Core/ElementDocument.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>

namespace jadeJucePlugin
{
	namespace
	{
		uint32_t parseColor(Rml::Element& _element, const char* _property, const uint32_t _default)
		{
			const std::string s = juceRmlUi::Element::getProperty(&_element, _property, std::string());
			if (s.size() == 6)
				return static_cast<uint32_t>(strtol(s.c_str(), nullptr, 16)) | 0xff000000;
			return _default;
		}

		bool isFromTextInput(const Rml::Event& _event)
		{
			const auto* target = _event.GetTargetElement();
			return target && target->GetTagName() == "input";
		}
	}

	JadeLcd::JadeLcd(Rml::Element& _element, Controller& _controller)
		: m_element(_element), m_controller(_controller)
	{
		m_bgColor = parseColor(_element, "lcdBackgroundColor", m_bgColor);
		m_fgColor = parseColor(_element, "lcdTextColor", m_fgColor);

		m_canvas = juceRmlUi::ElemCanvas::create(&_element);

		// Draw at a fixed multiple of the panel resolution rather than at whatever size the
		// element happens to have. paint() blits the 320x80 frame nearest-neighbour, so every
		// LCD pixel becomes exactly NxN texels and the dot grid is even; the GPU then scales
		// that to the element. Sizing the texture to the element instead makes the scale
		// non-integer at most window sizes (the stock skin is 9.0625x), which leaves the dots
		// beating between 9 and 10 pixels wide.
		//
		// The +2 is a one texel border on each side. Canvas textures are uploaded with
		// GL_REPEAT (RmlUi_Renderer_GL3.cpp), so a linear sample taken at the very edge of
		// the quad wraps around and mirrors the opposite edge - the dark rows along the
		// bottom of the panel bleed onto the top. paint() fills that border with the unlit
		// background and insets the blit, so the wrapped sample lands on background instead
		// of on content. Fixing the wrap mode globally would break skins whose decorators
		// tile, hence the local border.
		constexpr int scale = 2;
		m_canvas->setFixedTextureSize(320 * scale + 2, 80 * scale + 2);

		m_canvas->setClearEveryFrame(true);
		m_canvas->setRepaintGraphicsCallback([this](const juce::Image& _image, juce::Graphics& _g)
		{
			paint(_image, _g);
		});

		// The device pushes each rasterised framebuffer over the F0 7D transport;
		// the controller routes it here as evLcdChanged (on the message thread, so
		// touching the DOM/canvas is safe). Ask for the current state now so we
		// don't sit blank until the firmware next repaints.
		m_lcdChangedListener.set(m_controller.getSysexRemote().evLcdChanged,
			[this](const uint16_t _w, const uint16_t _h, const std::vector<uint8_t>& _mono)
		{
			onLcdChanged(_w, _h, _mono);
		});

		createOverlays();
		installMouseHandling();

		m_controller.requestPanelState();
	}

	bool JadeLcd::lcdPixelFromEvent(const Rml::Event& _event, int& _px, int& _py) const
	{
		const auto mouse = juceRmlUi::helper::getMousePos(_event);
		const auto off = m_element.GetAbsoluteOffset(Rml::BoxArea::Content);
		const auto size = m_element.GetBox().GetSize(Rml::BoxArea::Content);
		if (size.x <= 0 || size.y <= 0)
			return false;
		_px = static_cast<int>((mouse.x - off.x) * 320.0f / size.x);
		_py = static_cast<int>((mouse.y - off.y) * 80.0f / size.y);
		return _px >= 0 && _px < 320 && _py >= 0 && _py < 80;
	}

	namespace
	{
		// The play screen renders the name as graphics. Its hit area covers grid rows 4–6 and columns 4–44, before the octave indicator.
		constexpr int kNameX0 = 18, kNameX1 = 288;	// of 320
		constexpr int kNameY0 = 28, kNameY1 = 60;	// of 80

		// Patch/Common/General text row 2 is:
		// "    Patch Name  [................]". The editable sixteen-character
		// value therefore occupies columns 17..32 of the 6x8 character grid.
		constexpr int kCommonNameX1 = 33 * 6;
		constexpr int kCommonNameY0 = 2 * 8,  kCommonNameY1 = 3 * 8;
		// The input control has its own left inset, so its visual box starts one
		// cell left of the firmware field while retaining a sixteen-cell width.
		constexpr int kCommonEditorX0 = 16 * 6, kCommonEditorX1 = 32 * 6;
		// Shield the union of the visually aligned editor and the firmware field.
		// In particular, the first visible character belongs to column 16 after
		// the editor offset and must not fall through to firmware character select.
		constexpr int kCommonHitX0 = kCommonEditorX0, kCommonHitX1 = kCommonNameX1;

		// The soft-key labels occupy the bottom character row of the ten the
		// display is tall, and clicking one presses the matching F key.
		constexpr int kFkeyRow = 9;
		constexpr int kFkeyRowY0 = kFkeyRow * 8;	// of 80
	}

	bool JadeLcd::isInPatchNameArea(const int _px, const int _py)
	{
		return _px >= kNameX0 && _px < kNameX1 && _py >= kNameY0 && _py < kNameY1;
	}

	bool JadeLcd::isInCommonPatchNameArea(const int _px, const int _py)
	{
		return _px >= kCommonHitX0 && _px < kCommonHitX1 && _py >= kCommonNameY0 && _py < kCommonNameY1;
	}

	bool JadeLcd::isCommonPatchNameActive() const
	{
		return m_isCommonPatchNameActive && m_isCommonPatchNameActive();
	}

	int JadeLcd::fkeySlotAt(const int _cy, const int _cx)
	{
		// Same split the device applies to a click on that row
		// (fw::UiDriver::click): six 9-character label slots.
		if (_cy < kFkeyRow)
			return -1;
		return std::min(_cx / 9, 5);
	}

	void JadeLcd::setFkeyHover(const int _slot)
	{
		if (_slot == m_hoverFkey)
			return;
		m_hoverFkey = _slot;
		if (m_onFkeyHover)
			m_onFkeyHover(_slot);
	}

	Rml::Element* JadeLcd::createOverlay(const int _x0, const int _y0, const int _x1, const int _y1, const char* _class)
	{
		// An empty div pinned over a box given in LCD pixels, in percent so it
		// tracks the element's box at any skin scale. Carries a class so skins
		// can style what lands on it (fonts, cursor).
		//
		// NOTE: deliberately NOT pointer-events:none — RmlUi registers that
		// property as inherited, so it would also disable the in-place editor's
		// own input. It doesn't need to be click-through anyway: events on these
		// overlays bubble to the LCD element, where all the gesture listeners
		// live, and the drag property is resolved from the ancestors too.
		auto* doc = m_element.GetOwnerDocument();
		if (!doc)
			return nullptr;

		auto area = doc->CreateElement("div");
		area->SetProperty(Rml::PropertyId::Position, Rml::Style::Position::Absolute);
		area->SetProperty(Rml::PropertyId::Left,   Rml::Property(_x0 * 100.0f / 320.0f, Rml::Unit::PERCENT));
		area->SetProperty(Rml::PropertyId::Top,    Rml::Property(_y0 * 100.0f / 80.0f,  Rml::Unit::PERCENT));
		area->SetProperty(Rml::PropertyId::Width,  Rml::Property((_x1 - _x0) * 100.0f / 320.0f, Rml::Unit::PERCENT));
		area->SetProperty(Rml::PropertyId::Height, Rml::Property((_y1 - _y0) * 100.0f / 80.0f,  Rml::Unit::PERCENT));
		area->SetClass(_class, true);

		if (m_element.GetProperty<Rml::Style::Position>("position") == Rml::Style::Position::Static)
			m_element.SetProperty(Rml::PropertyId::Position, Rml::Style::Position::Relative);

		return m_element.AppendChild(std::move(area));
	}

	void JadeLcd::createOverlays()
	{
		// The rename overlay has no text of its own, but the in-place editor is
		// parented to it and inherits its font, so the skin styles the rename
		// through .lcdPatchName. Without a rule the input falls back to the
		// document defaults, which are sized for the panel, not for the LCD.
		m_patchNameArea = createOverlay(kNameX0, kNameY0, kNameX1, kNameY1, "lcdPatchName");
		m_commonPatchNameArea = createOverlay(kCommonEditorX0, kCommonNameY0,
			kCommonEditorX1, kCommonNameY1, "lcdCommonPatchName");

		// The soft-key row is the one part of the display that acts like a
		// button (see the fkeySlotAt path), so the skin gives .lcdFkeyRow a hand
		// cursor. Nothing else needs the element - the click and hover handling
		// works off LCD pixels on the parent.
		createOverlay(0, kFkeyRowY0, 320, 80, "lcdFkeyRow");
	}

	void JadeLcd::installMouseHandling()
	{
		// The LCD is an input surface for the device-side UI driver: field rows
		// focus on PRESS (so press-and-drag edits the field under the pointer
		// without a prior focus click), the soft-key row acts on RELEASE, a
		// vertical drag turns the VALUE encoder, and so does the wheel. Detents
		// sent while the press's deferred focus action is still pending are
		// gated on the device (fw::UiDriver::encoderDrag).
		m_element.SetProperty(Rml::PropertyId::Drag, Rml::Style::Drag::Drag);

		// Consume Common-name gestures in the capture phase. The editor overlay is
		// visually offset one cell from the firmware's field, so coordinate-based
		// capture is the reliable shield: no target or later LCD listener gets a
		// chance to focus, drag, or reset one of the underlying character fields.
		juceRmlUi::EventListener::Add(&m_element, Rml::EventId::Mousedown, [this](Rml::Event& _event)
		{
			if (isFromTextInput(_event) || _event.GetParameter("button", 0) == 1)
				return;
			int px, py;
			if (!lcdPixelFromEvent(_event, px, py) || !isInCommonPatchNameArea(px, py) || !isCommonPatchNameActive())
				return;
			m_mouseDown = true;
			m_downOnCommonPatchName = true;
			m_dragged = false;
			_event.StopImmediatePropagation();
		}, true);

		for (const auto eventId : {Rml::EventId::Dragstart, Rml::EventId::Drag, Rml::EventId::Dragend})
		{
			juceRmlUi::EventListener::Add(&m_element, eventId, [this](Rml::Event& _event)
			{
				if (!m_downOnCommonPatchName || isFromTextInput(_event))
					return;
				m_dragged = true;
				_event.StopImmediatePropagation();
			}, true);
		}

		juceRmlUi::EventListener::Add(&m_element, Rml::EventId::Click, [this](Rml::Event& _event)
		{
			if (!m_downOnCommonPatchName || isFromTextInput(_event))
				return;
			const bool open = !m_dragged && _event.GetParameter("button", 0) == 0;
			m_mouseDown = false;
			m_downOnCommonPatchName = false;
			_event.StopImmediatePropagation();
			if (open && m_onCommonPatchNameClick)
				m_onCommonPatchNameClick();
		}, true);

		juceRmlUi::EventListener::Add(&m_element, Rml::EventId::Dblclick, [this](Rml::Event& _event)
		{
			if (isFromTextInput(_event))
				return;
			int px, py;
			if (lcdPixelFromEvent(_event, px, py) && isInCommonPatchNameArea(px, py) && isCommonPatchNameActive())
				_event.StopImmediatePropagation();
		}, true);

		juceRmlUi::EventListener::Add(&m_element, Rml::EventId::Mousescroll, [this](Rml::Event& _event)
		{
			if (isFromTextInput(_event))
				return;
			int px, py;
			if (lcdPixelFromEvent(_event, px, py) && isInCommonPatchNameArea(px, py) && isCommonPatchNameActive())
				_event.StopImmediatePropagation();
		}, true);

		juceRmlUi::EventListener::Add(&m_element, Rml::EventId::Mousemove, [this](Rml::Event& _event)
		{
			if (isFromTextInput(_event))
				return;
			int px, py;
			if (!lcdPixelFromEvent(_event, px, py))
			{
				setFkeyHover(-1);
				return;
			}
			const int cy = py / 8, cx = px / 6;

			// The soft-key row is clickable but nothing on screen says so, so
			// light up the front-panel F key the label under the pointer would
			// press. Independent of the hover-focus hack below: this one is
			// pure host UI and never touches the firmware.
			setFkeyHover(fkeySlotAt(cy, cx));

			// Highlight-follows-pointer. Filtered twice: nothing is sent unless
			// the character cell changes, and the device ignores it unless the
			// field under that cell differs from the one already highlighted.
			if (!jadeLib::fw::kHoverFocusEnabled)
				return;
			if (m_mouseDown)
				return;	// a press owns the focus until it is released
			if (isInCommonPatchNameArea(px, py) && isCommonPatchNameActive())
			{
				m_hoverCy = cy;
				m_hoverCx = cx;
				return;
			}
			if (cy == m_hoverCy && cx == m_hoverCx)
				return;
			m_hoverCy = cy;
			m_hoverCx = cx;
			if (cy >= 1 && cy <= 8)
				m_controller.sendUiHover(static_cast<uint8_t>(cy), static_cast<uint8_t>(cx));
		});

		juceRmlUi::EventListener::Add(&m_element, Rml::EventId::Mouseout, [this](Rml::Event&)
		{
			m_hoverCy = m_hoverCx = -1;	// re-send on re-entry
			setFkeyHover(-1);
		});

		juceRmlUi::EventListener::Add(&m_element, Rml::EventId::Mousedown, [this](Rml::Event& _event)
		{
			if (isFromTextInput(_event))
				return;
			// right-click is EXIT (wired in the editor), not a focus click
			if (_event.GetParameter("button", 0) == 1)
				return;
			m_mouseDown = true;
			m_downOnFkeyRow = false;
			m_downOnCommonPatchName = false;
			m_dragged = false;
			int px, py;
			if (!lcdPixelFromEvent(_event, px, py))
				return;
			if (isInCommonPatchNameArea(px, py) && isCommonPatchNameActive())
			{
				m_downOnCommonPatchName = true;
				return;
			}
			if (py / 8 >= kFkeyRow)
				m_downOnFkeyRow = true;		// soft keys act on release
			else
				m_controller.sendUiClick(static_cast<uint8_t>(py / 8), static_cast<uint8_t>(px / 6));
		});

		juceRmlUi::EventListener::Add(&m_element, Rml::EventId::Dragstart, [this](Rml::Event& _event)
		{
			if (isFromTextInput(_event))
				return;
			if (m_downOnCommonPatchName)
				return;
			int px, py;
			if (lcdPixelFromEvent(_event, px, py))
			{
				m_dragCy = py / 8;
				m_dragCx = px / 6;
			}
			else
			{
				m_dragCy = m_dragCx = -1;
			}
			m_dragStartY = juceRmlUi::helper::getMousePos(_event).y;
			m_dragLastY = m_dragStartY;
			m_dragPixelAccum = 0.0f;
			m_dragStarted = false;
		});

		juceRmlUi::EventListener::Add(&m_element, Rml::EventId::Drag, [this](Rml::Event& _event)
		{
			if (isFromTextInput(_event))
				return;
			if (m_downOnFkeyRow || m_downOnCommonPatchName)
				return;
			const float y = juceRmlUi::helper::getMousePos(_event).y;
			// Ordinary clicks jitter a few pixels; require deliberate vertical
			// travel before switching to drag-edit mode.
			if (!m_dragged && std::fabs(m_dragStartY - y) < 8.0f)
				return;
			if (!m_dragged)
			{
				// Start counting from here, so the 8px dead zone is not spent as
				// value and the first detent needs a full step of travel.
				m_dragged = true;
				m_dragLastY = y;
			}
			if (!isValueGestureAllowed())
				return;

			const float step = m_dragLastY - y;		// up = increment
			m_dragLastY = y;

			// Same explicit-request modifiers as the wheel (shift = fine 1/4,
			// cmd = coarse 8x), applied to the pixel delta so the wire format
			// stays untouched. One pixel per "detent", and speed 0 keeps the
			// mapping acceleration-free — the fixed-span protocol is
			// deliberately independent of gesture speed.
			const int pixels = toDetents(step, 1.0f, 0.0f,
				juceRmlUi::helper::getKeyModShift(_event), juceRmlUi::helper::getKeyModCommand(_event),
				m_dragPixelAccum);
			if (pixels || !m_dragStarted)
			{
				if (m_dragCy >= 0 && m_dragCx >= 0)
					m_controller.sendUiDragFixedAt(!m_dragStarted, pixels,
						static_cast<uint8_t>(m_dragCy), static_cast<uint8_t>(m_dragCx));
				else
					m_controller.sendUiDragFixed(!m_dragStarted, pixels);
				m_dragStarted = true;
			}
		});

		juceRmlUi::EventListener::Add(&m_element, Rml::EventId::Dragend, [this](Rml::Event&)
		{
			m_mouseDown = false;
			m_downOnCommonPatchName = false;
		});

		juceRmlUi::EventListener::Add(&m_element, Rml::EventId::Click, [this](Rml::Event& _event)
		{
			if (isFromTextInput(_event))
				return;
			if (_event.GetParameter("button", 0) == 1)
				return;
			m_mouseDown = false;
			if (m_downOnCommonPatchName)
			{
				m_downOnCommonPatchName = false;
				if (!m_dragged && m_onCommonPatchNameClick)
					m_onCommonPatchNameClick();
				return;
			}
			// Field rows already focused on press; only the soft-key row acts
			// as a classic button — and never after a drag.
			if (!m_downOnFkeyRow || m_dragged)
				return;
			int px, py;
			if (lcdPixelFromEvent(_event, px, py) && py / 8 >= kFkeyRow)
				m_controller.sendUiClick(static_cast<uint8_t>(py / 8), static_cast<uint8_t>(px / 6));
		});

		juceRmlUi::EventListener::Add(&m_element, Rml::EventId::Dblclick, [this](Rml::Event& _event)
		{
			if (isFromTextInput(_event))
				return;
			// Reset the field under the pointer to a displayed zero. The first
			// click of the pair already focused it; the device re-focuses from
			// the same cell anyway, so a stray double-click on a non-field row
			// is simply ignored there.
			if (_event.GetParameter("button", 0) == 1)
				return;
			if (m_dragged)
				return;
			int px, py;
			if (!lcdPixelFromEvent(_event, px, py))
				return;
			if (isInCommonPatchNameArea(px, py) && isCommonPatchNameActive())
				return;
			// The patch name on the play screen renames in place instead; the
			// handler declines when the firmware is on any other screen.
			if (isInPatchNameArea(px, py) && m_onPatchNameDoubleClick && m_onPatchNameDoubleClick())
				return;
			if (py / 8 >= 1 && py / 8 <= 8)
				m_controller.sendUiDoubleClick(static_cast<uint8_t>(py / 8), static_cast<uint8_t>(px / 6));
		});

		juceRmlUi::EventListener::Add(&m_element, Rml::EventId::Mousescroll, [this](Rml::Event& _event)
		{
			// The display owns the wheel - it must not also scroll whatever
			// container the LCD happens to sit in.
			_event.StopPropagation();
			if (isFromTextInput(_event))
				return;

			const auto wheel = juceRmlUi::helper::getMouseWheelDelta(_event);
			if (wheel.y == 0.0f)
				return;
			int px, py;
			if (lcdPixelFromEvent(_event, px, py) && isInCommonPatchNameArea(px, py) && isCommonPatchNameActive())
				return;
			if (!isValueGestureAllowed())
				return;

			const auto now = juce::Time::getMillisecondCounter();
			const auto dt = std::max<uint32_t>(1, now - m_wheelLastMs);
			m_wheelLastMs = now;

			// wheel_delta_y is in notches, positive = down/decrement; a trackpad
			// delivers fractions of one. Speed is notches per millisecond, so a
			// fast spin can still cross a large range efficiently.
			const auto detents = toDetents(-wheel.y, 1.0f, std::fabs(wheel.y) / static_cast<float>(dt),
				juceRmlUi::helper::getKeyModShift(_event), juceRmlUi::helper::getKeyModCommand(_event), m_wheelAccum);

			if (lcdPixelFromEvent(_event, px, py))
				sendValueSteps(detents, py / 8, px / 6);
			else
				sendValueSteps(detents);
		});
	}

	bool JadeLcd::isValueGestureAllowed() const
	{
		return !m_valueGestureAllowed || m_valueGestureAllowed();
	}

	void JadeLcd::sendValueSteps(const int _detents, const int _cellY, const int _cellX)
	{
		if (!_detents)
			return;
		if (!m_onValueStep || !m_onValueStep(_detents))
		{
			if (_cellY >= 0 && _cellX >= 0)
				m_controller.sendUiDragAt(_detents, static_cast<uint8_t>(_cellY), static_cast<uint8_t>(_cellX));
			else
				m_controller.sendUiDrag(_detents);
		}
	}

	int JadeLcd::toDetents(const float _movement, const float _pixelsPerDetent, const float _speed,
		const bool _fine, const bool _coarse, float& _accumulator)
	{
		// Fine/coarse first: a held modifier is an explicit request, so it wins
		// over how fast the gesture happens to be.
		//   shift = 1/4 speed, for nudging a single unit out of a long field
		//   cmd   = 8x, for crossing a 0..127 range in one flick
		// Otherwise the gain follows the gesture speed, the same way a pointer
		// accelerates: slow and deliberate stays 1:1, a quick sweep multiplies.
		constexpr float kFineGain   = 0.25f;
		constexpr float kCoarseGain = 8.0f;

		// Below this the gesture is "deliberate" and gets no help at all; above
		// it the gain ramps to kMaxGain. Units are pixels (or notches) per ms.
		constexpr float kSpeedThreshold = 0.4f;
		constexpr float kSpeedGain      = 3.0f;
		constexpr float kMaxGain        = 10.0f;

		float gain;
		if (_fine)
			gain = kFineGain;
		else if (_coarse)
			gain = kCoarseGain;
		else
			gain = std::min(kMaxGain, 1.0f + std::max(0.0f, _speed - kSpeedThreshold) * kSpeedGain);

		_accumulator += _movement * gain / _pixelsPerDetent;

		// Truncate towards zero and keep the remainder, so a sub-detent movement
		// is not thrown away and a reversal takes effect immediately.
		const auto detents = static_cast<int>(_accumulator);
		_accumulator -= static_cast<float>(detents);
		return detents;
	}

	JadeLcd::~JadeLcd() = default;

	void JadeLcd::onLcdChanged(const uint16_t _width, const uint16_t _height, const std::vector<uint8_t>& _mono)
	{
		if (_width == 0 || _height == 0)
			return;

		if (!m_srcImage.isValid() || m_srcImage.getWidth() != _width || m_srcImage.getHeight() != _height)
			m_srcImage = juce::Image(juce::Image::ARGB, _width, _height, false);

		const juce::Colour bg(m_bgColor);
		const juce::Colour fg(m_fgColor);

		const juce::Image::BitmapData bd(m_srcImage, juce::Image::BitmapData::writeOnly);
		const size_t count = _mono.size();

		for (int y = 0; y < _height; ++y)
		{
			for (int x = 0; x < _width; ++x)
			{
				const size_t idx = static_cast<size_t>(y) * _width + static_cast<size_t>(x);
				const bool lit = idx < count && _mono[idx] != 0;
				bd.setPixelColour(x, y, lit ? fg : bg);
			}
		}

		m_haveFrame = true;

		if (m_canvas)
			m_canvas->repaint();
	}

	void JadeLcd::paint(const juce::Image& _image, juce::Graphics& _g) const
	{
		// Fill the unlit background first so any rounding at the scaled edges stays
		// on-palette instead of showing the transparent canvas clear.
		_g.fillAll(juce::Colour(m_bgColor));

		if (!m_haveFrame || !m_srcImage.isValid())
			return;

		// Nearest-neighbour so the pixel grid stays crisp when scaled up. Inset by the one
		// texel border the texture carries (see setFixedTextureSize) - fillAll above has
		// already painted it, and leaving it unwritten is what the edge sample wraps onto.
		_g.setImageResamplingQuality(juce::Graphics::lowResamplingQuality);
		_g.drawImageWithin(m_srcImage, 1, 1, _image.getWidth() - 2, _image.getHeight() - 2,
			juce::RectanglePlacement::stretchToFit, false);
	}
}
