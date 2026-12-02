#include "parameterOverlay.h"

#include "parameterOverlays.h"
#include "pluginEditor.h"
#include "pluginProcessor.h"

#include "jucePluginLib/controller.h"
#include "jucePluginLib/parameter.h"
#include "jucePluginLib/midiLearnPreset.h"
#include "jucePluginLib/midiLearnTranslator.h"

#include "juceRmlUi/rmlHelper.h"

#include "RmlUi/Core/ElementDocument.h"
#include "RmlUi/Core/ComputedValues.h"
#include "RmlUi/Core/ElementUtilities.h"

#include <algorithm>

namespace jucePluginEditorLib
{
	namespace
	{
		std::string toString(const ParameterOverlay::Type _type)
		{
			switch(_type)
			{
				case ParameterOverlay::Type::Lock: return "lock";
				case ParameterOverlay::Type::Link: return "link";
				case ParameterOverlay::Type::MidiLearn: return "midilearn";
				default: return {};
			}
		}

		std::string getMappingShortLabel(const pluginLib::MidiLearnMapping& _mapping)
		{
			switch (_mapping.type)
			{
			case pluginLib::MidiLearnMapping::Type::ControlChange:
				return "CC " + std::to_string(_mapping.controller);
			case pluginLib::MidiLearnMapping::Type::PitchBend:
				return "PB";
			case pluginLib::MidiLearnMapping::Type::ChannelPressure:
				return "AT";
			case pluginLib::MidiLearnMapping::Type::PolyPressure:
				return "PP " + std::to_string(_mapping.controller);
			case pluginLib::MidiLearnMapping::Type::NRPN:
				return "NRPN " + std::to_string(_mapping.nrpn);
			default:
				return {};
			}
		}
	}

	ParameterOverlay::ParameterOverlay(ParameterOverlays& _overlays, Rml::Element* _component) : m_overlays(_overlays), m_component(_component)
	{
		m_component->AddEventListener(Rml::EventId::Show, this);
		m_component->AddEventListener(Rml::EventId::Hide, this);
	}

	ParameterOverlay::~ParameterOverlay()
	{
		m_component->RemoveEventListener(Rml::EventId::Show, this);
		m_component->RemoveEventListener(Rml::EventId::Hide, this);

		// the overlay elements are siblings/descendants of the offset parent,
		// not children of the component: if the component goes away they
		// would stay behind as orphaned icons
		removeAllOverlayElements();

		setParameter(nullptr);
	}

	void ParameterOverlay::onBind(pluginLib::Parameter* _parameter, Rml::Element*)
	{
		setParameter(_parameter);
	}

	void ParameterOverlay::onUnbind(pluginLib::Parameter* _parameter, Rml::Element*)
	{
		setParameter(nullptr);
	}

	void ParameterOverlay::onOverlayElementDestroyed(const Rml::Element* _element)
	{
		for (auto it = m_overlayElements.begin(); it != m_overlayElements.end(); ++it)
		{
			if (it->second != _element)
				continue;
			// element is being destroyed by RmlUi, it detaches our listeners itself
			m_overlayElements.erase(it);
			return;
		}
	}

	void ParameterOverlay::toggleOverlay(Type _type, const bool _enable, float _opacity/* = 1.0f*/)
	{
		const auto visible = _enable && m_component->IsVisible(true);

		if(visible)
		{
			if (m_overlayElements.find(_type) != m_overlayElements.end())
				return;

			auto* offsetParent = m_component->GetOffsetParent();

			if(!offsetParent)
				offsetParent = m_component->GetOwnerDocument();

			auto overlay = m_component->GetOwnerDocument()->CreateElement("div");

			overlay->SetAttribute("class", "tus-parameteroverlay tus-parameteroverlaytype-" + toString(_type));

			const auto dpRatio = Rml::ElementUtilities::GetDensityIndependentPixelRatio(m_component);

			// the offset parent is the layout parent, not necessarily positioned: the absolute
			// overlay is placed in the padding box of the nearest positioned ancestor instead
			Rml::Element* containingBlock = offsetParent;
			while (containingBlock->GetParentNode() && containingBlock->GetComputedValues().position() == Rml::Style::Position::Static)
				containingBlock = containingBlock->GetParentNode();

			const auto pos = m_component->GetAbsoluteOffset(Rml::BoxArea::Border)
				- containingBlock->GetAbsoluteOffset(Rml::BoxArea::Padding)
				+ Rml::Vector2f(containingBlock->GetScrollLeft(), containingBlock->GetScrollTop());

			overlay->SetProperty(Rml::PropertyId::Opacity, Rml::Property(_opacity, Rml::Unit::NUMBER));
			overlay->SetProperty(Rml::PropertyId::Left, Rml::Property(pos.x / dpRatio, Rml::Unit::DP));
			overlay->SetProperty(Rml::PropertyId::Top, Rml::Property(pos.y / dpRatio, Rml::Unit::DP));
			overlay->SetProperty(Rml::PropertyId::Width, Rml::Property(m_component->GetOffsetWidth() / dpRatio, Rml::Unit::DP));

			auto* elem = offsetParent->AppendChild(std::move(overlay));

			if (_type == Type::MidiLearn)
			{
				elem->AddEventListener(Rml::EventId::Click, this);
				elem->AddEventListener(Rml::EventId::Mousedown, this);
			}

			m_overlayElements.insert({ _type, elem });
			m_overlays.registerOverlayElement(elem, this);
		}
		else
		{
			removeOverlayElement(_type);
		}
	}

	void ParameterOverlay::removeOverlayElement(const Type _type)
	{
		const auto it = m_overlayElements.find(_type);
		if(it == m_overlayElements.end())
			return;
		auto* overlay = it->second;

		if (_type == Type::MidiLearn)
		{
			overlay->RemoveEventListener(Rml::EventId::Click, this);
			overlay->RemoveEventListener(Rml::EventId::Mousedown, this);
		}

		// unregister first: removing the child destroys the element, which
		// reports back through ParameterOverlays::onElementDestroyed
		m_overlays.unregisterOverlayElement(overlay);
		m_overlayElements.erase(it);

		if (auto* parent = overlay->GetParentNode())
			parent->RemoveChild(overlay);
	}

	void ParameterOverlay::removeAllOverlayElements()
	{
		while (!m_overlayElements.empty())
			removeOverlayElement(m_overlayElements.begin()->first);
	}

	void ParameterOverlay::updateOverlays()
	{
		if(m_component->GetParentNode() == nullptr)
			return;

		const auto isLocked = m_parameter != nullptr && m_parameter->isLocked();
		const auto isLinkSource = m_parameter != nullptr && (m_parameter->getLinkState() & pluginLib::Source);
		const auto isLinkTarget = m_parameter != nullptr && (m_parameter->getLinkState() & pluginLib::Target);

		const auto linkAlpha = isLinkSource ? 1.0f : 0.5f;

		toggleOverlay(Type::Lock, isLocked);
		toggleOverlay(Type::Link, (isLinkSource || isLinkTarget) && m_overlays.getEditor().supportsParameterLinkIcons(), linkAlpha);
	}

	void ParameterOverlay::ProcessEvent(Rml::Event& _event)
	{
		if (_event.GetId() == Rml::EventId::Show)
		{
			m_overlays.refreshAfterLayout(m_component);
			return;
		}

		if (_event.GetId() == Rml::EventId::Hide)
		{
			refresh();
			return;
		}

		if (!m_midiLearnModeActive || !m_parameter)
			return;

		auto& editor = m_overlays.getEditor();

		if (_event.GetId() == Rml::EventId::Mousedown)
		{
			if (juceRmlUi::helper::isContextMenu(_event))
			{
				auto* translator = editor.getProcessor().getMidiLearnTranslator();
				if (!translator)
					return;

				if (m_midiLearnListening)
				{
					// right click while listening: cancel learning and reset overlay
					translator->cancelLearning();
					editor.setMidiLearnSelectedParam(nullptr);

					m_overlays.forEachOverlayForParameter(m_parameter, [](ParameterOverlay& _overlay)
					{
						_overlay.setMidiLearnListening(false);
					});
				}
				else
				{
					// right click: clear mapping for this parameter on this part
					auto preset = translator->getPreset();
					auto& mappings = preset.getMappings();
					const auto paramName = m_parameter->getDescription().name;
					const auto paramPart = m_parameter->getPart();

					mappings.erase(std::remove_if(mappings.begin(), mappings.end(),
						[&paramName, paramPart](const pluginLib::MidiLearnMapping& _m)
						{
							if (_m.paramName != paramName)
								return false;
							// AutoPart or matching specific part → remove
							if (_m.part == pluginLib::MidiLearnMapping::AutoPart)
								return true;
							return _m.part == paramPart;
						}), mappings.end());

					translator->setPreset(preset);

					// update all overlays for this parameter (multiple elements may share it)
					m_overlays.forEachOverlayForParameter(m_parameter, [](ParameterOverlay& _overlay)
					{
						_overlay.updateMidiLearnOverlay();
					});

					editor.getProcessor().saveDefaultMidiLearnPreset();
				}
			}

			// block all mouse-down during MIDI learn mode to prevent parameter changes
			_event.StopImmediatePropagation();
		}
		else if (_event.GetId() == Rml::EventId::Click)
		{
			// left click: start learning for this parameter
			auto* translator = editor.getProcessor().getMidiLearnTranslator();
			if (!translator)
				return;

			// reset previous listening overlays (multiple elements may share the same parameter)
			m_overlays.forEachOverlayForParameter(editor.getMidiLearnSelectedParam(), [](ParameterOverlay& _overlay)
			{
				_overlay.setMidiLearnListening(false);
			});

			editor.setMidiLearnSelectedParam(m_parameter);
			translator->startLearning(m_parameter->getDescription().name);

			// set all overlays for this parameter to listening (multiple elements may share it)
			m_overlays.forEachOverlayForParameter(m_parameter, [](ParameterOverlay& _overlay)
			{
				_overlay.setMidiLearnListening(true);
			});

			_event.StopImmediatePropagation();
		}
	}

	void ParameterOverlay::setParameter(pluginLib::Parameter* _parameter)
	{
		if(m_parameter == _parameter)
			return;

		if(m_midiLearnListening)
		{
			auto& editor = m_overlays.getEditor();
			if (auto* translator = editor.getProcessor().getMidiLearnTranslator())
				translator->cancelLearning();
			editor.setMidiLearnSelectedParam(nullptr);
			m_midiLearnListening = false;
		}

		if(m_parameter)
		{
			m_parameter->onLockedChanged.removeListener(m_parameterLockChangedListener);
			m_parameter->onLinkStateChanged.removeListener(m_parameterLinkChangedListener);
			m_parameterLockChangedListener = InvalidListenerId;
			m_parameterLinkChangedListener = InvalidListenerId;
		}

		m_parameter = _parameter;

		if(m_parameter)
		{
			m_parameterLockChangedListener = m_parameter->onLockedChanged.addListener([this](pluginLib::Parameter*, const bool&)
			{
				updateOverlays();
			});
			m_parameterLinkChangedListener = m_parameter->onLinkStateChanged.addListener([this](pluginLib::Parameter*, const pluginLib::ParameterLinkType&)
			{
				updateOverlays();
			});
		}

		refresh();
	}

	void ParameterOverlay::setMidiLearnMode(const bool _active)
	{
		if (m_midiLearnModeActive == _active)
			return;
		m_midiLearnModeActive = _active;
		m_midiLearnListening = false;
		updateMidiLearnOverlay();
	}

	void ParameterOverlay::setMidiLearnListening(const bool _listening)
	{
		if (m_midiLearnListening == _listening)
			return;
		m_midiLearnListening = _listening;
		updateMidiLearnOverlay();
	}

	void ParameterOverlay::updateMidiLearnOverlay()
	{
		if (!m_midiLearnModeActive || !m_parameter)
		{
			toggleOverlay(Type::MidiLearn, false);
			return;
		}

		toggleOverlay(Type::MidiLearn, true);

		auto it = m_overlayElements.find(Type::MidiLearn);
		if (it == m_overlayElements.end())
			return;

		auto* elem = it->second;

		const auto label = getMidiLearnLabel();
		const bool isBound = !label.empty();

		elem->SetPseudoClass("midi-bound", isBound && !m_midiLearnListening);
		elem->SetPseudoClass("midi-unbound", !isBound && !m_midiLearnListening);
		elem->SetPseudoClass("midi-listening", m_midiLearnListening);

		// update or create label child
		if (elem->GetNumChildren() == 0)
		{
			auto span = m_component->GetOwnerDocument()->CreateElement("span");
			span->SetAttribute("class", "tus-midilearn-label");
			elem->AppendChild(std::move(span));
		}

		if (auto* labelElem = elem->GetChild(0))
			labelElem->SetInnerRML(m_midiLearnListening ? "..." : label);
	}

	std::string ParameterOverlay::getMidiLearnLabel() const
	{
		if (!m_parameter)
			return {};

		auto& processor = m_overlays.getEditor().getProcessor();
		auto* translator = processor.getMidiLearnTranslator();
		if (!translator)
			return {};

		const auto& preset = translator->getPreset();
		const auto mappings = preset.findMappingsByParam(m_parameter->getDescription().name);

		if (mappings.empty())
			return {};

		const auto paramPart = m_parameter->getPart();

		for (const auto* mapping : mappings)
		{
			if (mapping->part != pluginLib::MidiLearnMapping::AutoPart)
			{
				// Specific part: only match if part equals this parameter's part
				if (mapping->part != paramPart)
					continue;
				return getMappingShortLabel(*mapping);
			}

			if (mapping->channel == pluginLib::MidiLearnMapping::AllChannels)
			{
				// All channels + Auto part: applies to all parts
				return getMappingShortLabel(*mapping);
			}

			// Specific channel + Auto part: check if channel resolves to this part
			auto& controller = processor.getController();
			const auto parts = controller.getPartsForMidiChannel(mapping->channel);
			if (std::find(parts.begin(), parts.end(), paramPart) != parts.end())
				return getMappingShortLabel(*mapping);
		}

		return {};
	}
}
