#pragma once

#include <memory>

namespace Rml
{
	class Element;
	class Event;
}

namespace pluginLib
{
	class Parameter;
}

namespace sxxJucePlugin
{
	class Controller;

	// On the play screen the display's second line shows one parameter of the program, the one its [PRM] slot names,
	// and the firmware keeps its value up to date. A vertical drag or the wheel over that line edits it. The name on
	// the display does not say which parameter it is, the X-330 calls four of them Mode; the controller loads the
	// patch again when [PRM] changes, the firmware draws a new one only then
	class LcdMainParam
	{
	public:
		LcdMainParam(Rml::Element* _lcd, Controller& _controller);

		LcdMainParam(LcdMainParam&&) = delete;
		LcdMainParam(const LcdMainParam&) = delete;
		LcdMainParam& operator = (LcdMainParam&&) = delete;
		LcdMainParam& operator = (const LcdMainParam&) = delete;

		~LcdMainParam();

	private:
		pluginLib::Parameter* getShownParameter() const;
		void step(pluginLib::Parameter& _param, int _steps, bool _fine) const;
		void endDrag();

		Controller& m_controller;

		Rml::Element* m_area = nullptr;		// over the second line, takes the drag and the wheel

		// expires with this, for the listeners on the document, which it may outlive or not
		std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);

		pluginLib::Parameter* m_prm = nullptr;
		pluginLib::Parameter* m_dragParam = nullptr;
		float m_dragY = 0.0f;
	};
}
