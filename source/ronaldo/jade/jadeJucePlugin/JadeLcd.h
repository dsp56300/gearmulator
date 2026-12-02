#pragma once

#include <cstdint>
#include <functional>
#include <vector>

#include "baseLib/event.h"

#include "juce_graphics/juce_graphics.h"

namespace Rml
{
	class Element;
	class Event;
}

namespace juceRmlUi
{
	class ElemCanvas;
}

namespace jadeJucePlugin
{
	class Controller;

	// Editor-side widget for Jade's SED1335 graphical LCD (320x80, 1bpp).
	//
	// Unlike the JE-8086 character LCD (which extend
	// jucePluginEditorLib::Lcd and map DD/CG-RAM to a font), this display is a
	// bitmap: the device rasterises its framebuffer and pushes it over the F0 7D
	// transport (SysexRemoteControl::CommandType::LcdVram). This widget receives
	// each frame via the controller's remote-control events (on the message
	// thread) and blits it — colourised by the element's lcdBackgroundColor /
	// lcdTextColor — into an RmlUi canvas scaled to the LCD element's box.
	//
	// The display is also an input surface (fw::UiDriver on the device):
	//   * moving the pointer over a field highlights it (only sent when the
	//     character cell changes, and only while no button is held),
	//   * press on a field row focuses the field under the pointer,
	//   * a vertical drag turns the VALUE encoder (up = increment; the device
	//     gates the detents until the press's focus action has run),
	//   * a double-click on a field restores its initialized-patch value,
	//   * the bottom soft-key row acts on release, like a real button,
	//   * the mouse wheel turns the VALUE encoder as well.
	class JadeLcd
	{
	public:
		JadeLcd(Rml::Element& _element, Controller& _controller);
		~JadeLcd();

		JadeLcd(const JadeLcd&) = delete;
		JadeLcd& operator=(const JadeLcd&) = delete;

		// Invoked when the patch name shown on the play screen is double-
		// clicked. Return true if the click was consumed (e.g. an in-place
		// rename was opened); false lets it fall through to the device as an
		// ordinary field double-click. Only the caller knows whether the
		// firmware is actually on the play screen, hence the callback.
		void setPatchNameDoubleClickHandler(std::function<bool()> _handler) { m_onPatchNameDoubleClick = std::move(_handler); }

		// Patch/Common/General exposes the name as sixteen separate firmware
		// character fields. While that page is active, a click on their shared
		// rectangle is consumed and opens one host-side text editor instead.
		void setCommonPatchNameHandler(std::function<bool()> _isActive, std::function<void()> _handler)
		{
			m_isCommonPatchNameActive = std::move(_isActive);
			m_onCommonPatchNameClick = std::move(_handler);
		}

		// Invoked for every value-encoder step produced by dragging the display
		// or by the mouse wheel, with the number of detents (signed). Return
		// true if the step was consumed (e.g. routed to the patch browser while
		// the play screen selects a patch); false sends it on to the device as
		// an ordinary encoder drag. Same reasoning as the double-click handler:
		// only the caller knows which screen the firmware is showing.
		void setValueStepHandler(std::function<bool(int)> _handler) { m_onValueStep = std::move(_handler); }

		// Asked before a drag or a wheel spin is turned into value steps. Return
		// false to swallow the gesture entirely. The play screen uses this: there
		// the value encoder selects a PATCH, and a continuous gesture would fire
		// dozens of patch loads (each a full dump, sometimes a card refit) in a
		// second. Buttons still step it one patch at a time.
		void setValueGestureFilter(std::function<bool()> _filter) { m_valueGestureAllowed = std::move(_filter); }

		// Invisible element covering the patch name as the play screen draws
		// it — an in-place editor parented here lands exactly on the name.
		Rml::Element* getPatchNameArea() const { return m_patchNameArea; }
		Rml::Element* getCommonPatchNameArea() const { return m_commonPatchNameArea; }

		// Invoked when the pointer enters or leaves one of the six soft-key
		// label slots on the LCD's bottom row, with the slot index (0..5) or -1
		// when it is over anything else. Clicking that row presses the matching
		// F key, so the editor mirrors the hover onto the front-panel button to
		// advertise it. Called only on change.
		void setFkeyHoverHandler(std::function<void(int)> _handler) { m_onFkeyHover = std::move(_handler); }

	private:
		void onLcdChanged(uint16_t _width, uint16_t _height, const std::vector<uint8_t>& _mono);
		void paint(const juce::Image& _image, juce::Graphics& _g) const;

		void installMouseHandling();
		// invisible hit/style overlays pinned over parts of the display
		void createOverlays();
		Rml::Element* createOverlay(int _x0, int _y0, int _x1, int _y1, const char* _class);
		static bool isInPatchNameArea(int _px, int _py);
		static bool isInCommonPatchNameArea(int _px, int _py);
		bool isCommonPatchNameActive() const;
		// soft-key slot (0..5) under an LCD pixel column, -1 outside that row
		static int fkeySlotAt(int _cy, int _cx);
		void setFkeyHover(int _slot);
		// window coords -> LCD pixel coords (320x80); false when outside
		bool lcdPixelFromEvent(const Rml::Event& _event, int& _px, int& _py) const;

		Rml::Element& m_element;
		Controller&   m_controller;

		juceRmlUi::ElemCanvas* m_canvas = nullptr;

		// Native-resolution source frame (rebuilt whenever a new framebuffer
		// arrives); scaled to the canvas in paint().
		juce::Image m_srcImage;
		bool        m_haveFrame = false;

		uint32_t m_bgColor = 0xff26332a;	// unlit LCD (matches the RML default)
		uint32_t m_fgColor = 0xffb7e070;	// lit pixel

		// Overlay matching the play screen's big patch name (see the box in
		// createPatchNameArea); parent for the in-place rename editor.
		Rml::Element* m_patchNameArea = nullptr;
		Rml::Element* m_commonPatchNameArea = nullptr;
		std::function<bool()> m_onPatchNameDoubleClick;
		std::function<bool()> m_isCommonPatchNameActive;
		std::function<void()> m_onCommonPatchNameClick;
		std::function<bool(int)> m_onValueStep;
		std::function<void(int)> m_onFkeyHover;
		std::function<bool()> m_valueGestureAllowed;
		int m_hoverFkey = -1;	// last slot reported to m_onFkeyHover

		// Turn signed wheel motion into encoder detents, applying fine/coarse
		// modifiers and speed acceleration. LCD pointer drags use the fixed-range
		// pixel protocol directly instead.
		static int toDetents(float _movement, float _pixelsPerDetent, float _speed, bool _fine, bool _coarse, float& _accumulator);

		bool isValueGestureAllowed() const;
		void sendValueSteps(int _detents, int _cellY = -1, int _cellX = -1);

		// mouse gesture state (see installMouseHandling)
		bool  m_mouseDown = false;
		int   m_hoverCy = -1, m_hoverCx = -1;	// last cell sent as a hover
		bool  m_downOnFkeyRow = false;
		bool  m_downOnCommonPatchName = false;
		bool  m_dragged = false;
		float m_dragStartY = 0;
		int   m_dragCy = -1, m_dragCx = -1;

		// Incremental pointer-pixel and wheel-detent accumulators.
		float    m_dragLastY = 0;
		float    m_dragPixelAccum = 0;
		bool     m_dragStarted = false;
		uint32_t m_wheelLastMs = 0;
		float    m_wheelAccum = 0;

		baseLib::EventListener<uint16_t, uint16_t, const std::vector<uint8_t>&> m_lcdChangedListener;
	};
}
