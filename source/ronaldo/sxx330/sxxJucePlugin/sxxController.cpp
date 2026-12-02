#include "sxxController.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>

#include "sxxLcd.h"
#include "sxxPluginProcessor.h"
#include "sxxLib/srv330patch.h"
#include "sxxLib/srv330sysex.h"
#include "sxxLib/frontPanel.h"

#include "jucePluginLib/parameter.h"

namespace sxxJucePlugin
{
	namespace
	{
		// Resolve outside Controller: MSVC otherwise checks its privately inherited Timer base.
		const auto g_callAfterDelay = &juce::Timer::callAfterDelay;

		// Page 0 params are real device params whose index == device-specific
		// ParamNumber. Page 1 params are plugin-only (Balance, Volume, etc.) that
		// do not exist in firmware and are front panel Param frames.
		// A device parameter is addressed on the wire by a single number 0..254, but
		// ParameterDescriptions::loadJson splits any index >= 128 into (page + 1,
		// index - 128). The SDE-330 and SDX-330 have parameters past 127, so their
		// descriptions land on page 1 and the number has to be put back together from
		// both fields. Plugin-only parameters therefore need a page the split can never
		// reach - with 255 the highest device number, that is anything above 1.
		constexpr uint8_t g_paramPagePatch      = 0;
		constexpr uint8_t g_paramPagePluginOnly = 8;

		bool isDeviceParam(const pluginLib::Description& _desc)
		{
			return _desc.page < g_paramPagePluginOnly;
		}

		uint8_t wireParamNumber(const pluginLib::Description& _desc)
		{
			return static_cast<uint8_t>(_desc.page * 128 + _desc.index);
		}

		// The device ID is the receive MIDI channel minus one. The editor uses channel 1.
		constexpr uint8_t g_deviceId = 0;

		const char* getParameterDescriptionsJson(sxxLib::DeviceType _model)
		{
			switch (_model)
			{
			case sxxLib::DeviceType::Srv: return "parameterDescriptions_srv330.json";
			case sxxLib::DeviceType::Sde: return "parameterDescriptions_sde330.json";
			case sxxLib::DeviceType::Sdx: return "parameterDescriptions_sdx330.json";
			default:                      return "";
			}
		}

		// Can the parameter represent this program slot's value at all? Handing it one it cannot hold clamps it, and
		// writing the clamped value back would rewrite the patch, so such a slot is left exactly as the device stored
		// it, in both directions. The D-330's notes are the exception, see parameterValueFor
		bool fitsParameter(const pluginLib::Parameter& _param, const int _value)
		{
			const auto& range = _param.getDescription().range;
			return _value >= range.getStart() && _value <= range.getEnd();
		}

		// The D-330's tap notes (Note, Note1..8, NoteF, NoteL, NoteR): 1..7 set the tap's delay time from the tempo.
		// A note that is not in force, because the time was turned by hand with the tempo off, is stored as the last
		// note with 0x40 set; the parameter shows it as 0, "—". The unit takes no edit to "—": picking a note puts
		// it back in force.
		constexpr int g_noteNotInForce = 0x40;

		bool isNoteParam(const std::string& _name)
		{
			return _name.rfind("Note", 0) == 0;
		}

		// what a parameter shows for a program slot, none if it cannot show it (see fitsParameter)
		std::optional<int> parameterValueFor(const pluginLib::Parameter& _param, const int _value)
		{
			if (isNoteParam(_param.getDescription().name) && (_value & g_noteNotInForce))
				return 0;
			if (fitsParameter(_param, _value))
				return _value;
			return {};
		}

		// what a program slot gets from a parameter: the value, a note "—" keeps the note it had
		std::optional<int16_t> slotValueFor(const pluginLib::Parameter& _param, const int16_t _slot)
		{
			const auto value = static_cast<int16_t>(_param.getUnnormalizedValue());
			if (isNoteParam(_param.getDescription().name))
				return value ? value : static_cast<int16_t>(_slot | g_noteNotInForce);
			if (fitsParameter(_param, _slot))
				return value;
			return {};
		}


		// The SDE-330's Precision Delay counts its delay times in 0.01 ms, every other algorithm in 0.1 ms
		constexpr uint8_t g_sdeAlgorithmPrecisionDelay = 18;

		class SdeDelayTimeFormatter final : public pluginLib::ValueFormatter
		{
		public:
			explicit SdeDelayTimeFormatter(std::shared_ptr<TextState> _text) : m_text(std::move(_text)) {}

			std::string toText(const int _value) const override
			{
				char text[32];
				if (isPrecision())
					std::snprintf(text, sizeof(text), "%.2f ms", _value * 0.01);
				else
					std::snprintf(text, sizeof(text), "%.1f ms", _value * 0.1);
				return text;
			}

			int toValue(const std::string& _text) const override
			{
				const auto ms = std::strtod(_text.c_str(), nullptr);
				return static_cast<int>(std::lround(ms * (isPrecision() ? 100.0 : 10.0)));
			}

		private:
			bool isPrecision() const { return m_text->algorithm.load() == g_sdeAlgorithmPrecisionDelay; }

			std::shared_ptr<TextState> m_text;
		};

		pluginLib::ParameterDescriptions::FormatterFactory createFormatterFactory(const std::shared_ptr<TextState>& _text)
		{
			return [_text](const juce::var& _toText, int, int) -> std::shared_ptr<const pluginLib::ValueFormatter>
			{
				if (_toText["formatter"].toString() == "sdeDelayTime")
					return std::make_shared<SdeDelayTimeFormatter>(_text);
				return {};
			};
		}

		// Copy a srv330::Buffer (default allocator) into a pluginLib::SysEx
		// (polymorphic allocator when SYNTHLIB_USE_PMR_SYSEX is defined).
		pluginLib::SysEx toSysEx(const sxxLib::srv330::Buffer& _src)
		{
			pluginLib::SysEx out;
			out.assign(_src.begin(), _src.end());
			return out;
		}

		// An algorithm switch posted to the message thread can outlive the controller - closing
		// the project while automation plays does exactly that. The callback checks that the
		// controller is still alive before touching it.
		std::mutex& getInstancesMutex()
		{
			static std::mutex m;
			return m;
		}

		std::set<Controller*>& getInstances()
		{
			static std::set<Controller*> instances;
			return instances;
		}
	}

	Controller::Controller(Processor& _p, const sxxLib::DeviceType _model)
		: Controller(_p, _model, std::make_shared<TextState>())
	{
	}

	Controller::Controller(Processor& _p, const sxxLib::DeviceType _model, std::shared_ptr<TextState> _text)
		: pluginLib::Controller(_p, getParameterDescriptionsJson(_model), createFormatterFactory(_text))
		, m_model(_model)
		, m_text(std::move(_text))
	{
		m_pendingProgram.fill(0xFF);

		{
			std::lock_guard lock(getInstancesMutex());
			getInstances().insert(this);
		}

	    registerParams(_p, [](const uint8_t _part, const bool _isNonPartExclusive)
	    {
			if(_isNonPartExclusive)
				return juce::String();
			char temp[2] = {static_cast<char>('A' + _part),0};
		    return juce::String(temp);
	    });

		// value texts that depend on the algorithm follow it, whoever changes it
		if (auto* algorithm = getParameter("AlgorithmNumber", 0))
		{
			m_text->algorithm = static_cast<uint8_t>(algorithm->getUnnormalizedValue());
			m_algorithmListener.set(algorithm, [this](pluginLib::Parameter* _p)
			{
				m_text->algorithm = static_cast<uint8_t>(_p->getUnnormalizedValue());
			});
		}

		// Roland sysex bandwidth is limited and rapid knob movements (e.g. dragging in
		// the editor) can flood the firmware's MIDI input buffer — the SRV-330 then
		// shows "SysEx overflow" on the LCD. Cap each parameter to ~25 changes/sec
		// (same rate je8086 uses for the same reason).
		auto& params = getExposedParameters();
		for (const auto& it : params)
		{
			for (auto* p : it.second)
				p->setRateLimitMilliseconds(1000 / 25);
		}

		// Mirror plugin-only parameter changes the device emits (Balance / Volume /
		// AlgorithmNumber / etc.) into the matching JUCE parameter. The device pushes
		// these on construction and after setState so the host learns its mixer state.
		m_paramChangedListener.set(getFrontPanel().evParam,
			[this](const uint8_t& _page, const uint8_t& _index, const int32_t& _value)
		{
			const auto& params = findSynthParam(0, _page, _index);
			for (auto* p : params)
				p->setValueFromSynth(_value, pluginLib::Parameter::Origin::PresetChange);
		});

		// Re-fire the device's per-block peak amplitudes and its MIDI activity
		// pulses as controller-level events, so editor classes (MeterLeds, MidiLed)
		// don't have to know about the transport.
		m_productListener.set(getFrontPanel().evProduct, [this](const uint8_t& _type, const synthLib::SysexBuffer& _frame)
		{
			using sxxLib::frontPanel::Type;
			float l, r;
			if (_type == static_cast<uint8_t>(Type::MeterGain) && sxxLib::frontPanel::readMeterGain(l, r, _frame))
				onMeterGainChanged(l, r);
			else if (_type == static_cast<uint8_t>(Type::MidiActivity))
				onMidiActivity();
		});
	}

	Controller::~Controller()
	{
		std::lock_guard lock(getInstancesMutex());
		getInstances().erase(this);
	}

	void Controller::sendButton(const sxxLib::ButtonType _button, const bool _pressed) const
	{
		// a button's index is its bit
		uint32_t index = 0;
		while (!((static_cast<uint32_t>(_button) >> index) & 1))
			++index;
		std::vector<synthLib::SMidiEvent> midi;
		synthLib::fp::sendButton(midi, index, _pressed);
		sendFrontPanel(std::move(midi));
	}

	void Controller::RefreshTimer::timerCallback()
	{
		stopTimer();

		m_owner.sendSysEx(toSysEx(sxxLib::srv330::requestActiveEditBuffer(g_deviceId)));
	}

	void Controller::onStateLoaded()
	{
		requestEditBuffer();
	}

	void Controller::requestEditBuffer()
	{
		// The device wrapper answers this private RQ1 address with a DT1 stream from the live edit buffer.
		sendSysEx(toSysEx(sxxLib::srv330::requestActiveEditBuffer(g_deviceId)));
	}

	void Controller::requestEditBufferDelayed(const int _delayMs)
	{
		// startTimer restarts if already running, so a burst of front-panel button
		// presses collapses into a single refresh _delayMs after the last press.
		m_refreshTimer.startTimer(_delayMs);
	}

	void Controller::setProgramParameters(const sxxLib::srv330::ProgramBlock& _block)
	{
		std::array<bool, 256> has{};
		for (const auto& slot : _block.slots)
			has[static_cast<uint16_t>(slot.number) & 0xff] = true;
		for (size_t i = 0; i < has.size(); ++i)
			m_inProgram[i].store(has[i], std::memory_order_relaxed);
		m_programKnown = true;
	}

	namespace
	{
		// EnT1A..EnL3B (R-330 3D Non-linear), EnvT1..EnvL3 and EnT1L..EnL3R (D-330 Non-linear)
		bool isEnvelopeParam(const std::string& _name)
		{
			if (_name.size() != 5)
				return false;
			return _name.rfind("EnT", 0) == 0 || _name.rfind("EnL", 0) == 0 || _name.rfind("EnvT", 0) == 0 ||
				_name.rfind("EnvL", 0) == 0;
		}
	}

	void Controller::sendParameterChange(const pluginLib::Parameter& _parameter, pluginLib::ParamValue _value, pluginLib::Parameter::Origin _origin)
	{
		const auto& desc = _parameter.getDescription();

		if (isDeviceParam(desc))
		{
			const bool isEdit = _origin != pluginLib::Parameter::Origin::PresetChange &&
				_origin != pluginLib::Parameter::Origin::Derived;

			// turned by hand or automated, a time that followed the host's tempo runs free again
			if (_origin == pluginLib::Parameter::Origin::Ui || _origin == pluginLib::Parameter::Origin::HostAutomation)
				static_cast<Processor&>(getProcessor()).tempoSync().select(wireParamNumber(desc), 0);

			// an edit of the patch, not of how the unit is set up around it
			if (isEdit && desc.name != "BYPAS")
				static_cast<Processor&>(getProcessor()).setProgramModified(true);

			// The temporary-buffer write is the same message on all three devices - only the
			// Model ID differs - so one path serves SRV, SDE and SDX. Host ranges in each
			// parameterDescriptions_*.json are the device's own native ranges (Table-2.2.3),
			// so no scaling is needed; the int16 cast just packs the value for the DT1 payload.
			sendSysEx(toSysEx(sxxLib::srv330::setTemporaryParameter(
				g_deviceId,
				wireParamNumber(desc),
				static_cast<int16_t>(_value),
				sxxLib::srv330::modelIdFor(m_model))));

			// the play screen shows the parameter [PRM] names, but the firmware takes a new one only from a patch load
			if (desc.name == "[PRM]" && _origin != pluginLib::Parameter::Origin::PresetChange &&
				_origin != pluginLib::Parameter::Origin::Derived)
				postPatchReload();

			if (m_model == sxxLib::DeviceType::Sde && desc.name == "PrDly" &&
				_origin != pluginLib::Parameter::Origin::PresetChange && _origin != pluginLib::Parameter::Origin::Derived)
			{
				std::lock_guard lock(m_liveOnlyMutex);
				m_liveOnlyEdits[wireParamNumber(desc)] = static_cast<int16_t>(_value);
			}

			// Neither does the envelope of the non-linear algorithms change before a patch load (EnT1A, EnL2B on the
			// R-330, EnvT1 and EnT1L on the D-330): the new value is stored, the sound stays as it was
			if (isEnvelopeParam(desc.name) && _origin != pluginLib::Parameter::Origin::PresetChange &&
				_origin != pluginLib::Parameter::Origin::Derived)
				postPatchReloadDebounced();
			return;
		}

		if (desc.page == g_paramPagePluginOnly)
		{
			// The firmware changes algorithm only when it loads a program.
			if (desc.name == "AlgorithmNumber")
			{
				if (juce::MessageManager::existsAndIsCurrentThread())
					switchAlgorithm(static_cast<uint8_t>(_value));
				else
					postAlgorithmSwitch(static_cast<uint8_t>(_value));
				return;
			}

			std::vector<synthLib::SMidiEvent> events;
			synthLib::fp::sendParam(events, static_cast<uint8_t>(desc.page), static_cast<uint8_t>(desc.index),
				static_cast<uint8_t>(_value));
			sendFrontPanel(std::move(events));
			return;
		}
	}

	const pluginLib::Controller::ParameterList& Controller::findDeviceParam(const uint8_t _paramNumber) const
	{
		return findSynthParam(0, static_cast<uint8_t>(_paramNumber >> 7), static_cast<uint8_t>(_paramNumber & 0x7f));
	}

	void Controller::applyProgramBlock(const sxxLib::srv330::ProgramBlock& _block)
	{
		// Reset every patch param to its JSON default before applying — slots not present
		// in this program's slot list (algorithm-dependent) would otherwise keep stale
		// values from whatever was loaded before.
		for (uint8_t pn = 0; pn < static_cast<uint8_t>(sxxLib::srv330::ParamNumber::EndOfParameterList); ++pn)
		{
			const auto& params = findDeviceParam(pn);
			for (auto* p : params)
				p->setValueFromSynth(p->getDescription().defaultValue, pluginLib::Parameter::Origin::PresetChange);
		}

		for (const auto& slot : _block.slots)
		{
			const auto paramIndex = static_cast<uint8_t>(static_cast<uint16_t>(slot.number) & 0xFF);
			const auto& params = findDeviceParam(paramIndex);
			for (auto* p : params)
			{
				// See fitsParameter - a clamped value would be shown as a setting the
				// patch does not have, so leave the control at its default instead.
				if (const auto value = parameterValueFor(*p, slot.value))
					p->setValueFromSynth(*value, pluginLib::Parameter::Origin::PresetChange);
			}
		}

		const auto algoIdx = getParameterIndexByName("AlgorithmNumber");
		if (algoIdx != InvalidParameterIndex)
		{
			if (auto* p = getParameter(algoIdx, 0))
				p->setValueFromSynth(static_cast<int>(_block.algorithm), pluginLib::Parameter::Origin::PresetChange);
		}

		{
			std::lock_guard lock(m_lastLoadedBlockMutex);
			m_lastLoadedBlock = _block;
		}
		setProgramParameters(_block);

		getProcessor().updateHostDisplay(juce::AudioProcessorListener::ChangeDetails().withProgramChanged(true));
	}

	std::string Controller::getPatchName() const
	{
		std::lock_guard lock(m_lastLoadedBlockMutex);
		return m_lastLoadedBlock ? m_lastLoadedBlock->name : std::string();
	}

	void Controller::setPatchName(const std::string& _name)
	{
		std::string name;
		for (const auto c : _name)
		{
			if (name.size() >= sxxLib::srv330::kProgramNameMaxChars)
				break;
			// the unit's character set, as its own name editor offers it
			name.push_back(c >= 0x20 && c < 0x7f ? c : ' ');
		}
		while (!name.empty() && name.back() == ' ')
			name.pop_back();

		{
			std::lock_guard lock(m_lastLoadedBlockMutex);
			if (!m_lastLoadedBlock)
				return;
			m_lastLoadedBlock->name = name;
		}

		sendSysEx(toSysEx(sxxLib::srv330::writeActiveEditBufferName(g_deviceId, name)));
		static_cast<Processor&>(getProcessor()).setProgramModified(true);
	}

	bool Controller::buildCurrentPatchSysex(std::vector<uint8_t>& _out) const
	{
		// Start from the last-loaded block so the slot list reflects the active
		// algorithm's parameter set. Override each slot's value from the live JUCE
		// parameter so unsaved knob movements get captured.
		std::optional<sxxLib::srv330::ProgramBlock> lastLoaded;
		{
			std::lock_guard lock(m_lastLoadedBlockMutex);
			lastLoaded = m_lastLoadedBlock;
		}

		if (!lastLoaded)
			return false;

		auto& block = *lastLoaded;

		for (auto& slot : block.slots)
		{
			const auto paramIndex = static_cast<uint8_t>(static_cast<uint16_t>(slot.number) & 0xFF);
			const auto& params = findDeviceParam(paramIndex);

			// slot.value is still what the device stored, because block is a copy of the
			// last loaded one. Only take the live parameter over it when the parameter
			// could represent that value in the first place.
			if (!params.empty() && params.front())
			{
				if (const auto value = slotValueFor(*params.front(), slot.value))
					slot.value = *value;
			}
		}

		// Algorithm sits on the plugin-only page (no Roland ParamNumber slot for it),
		// so update it from the AlgorithmNumber JUCE param directly.
		const auto algoIdx = getParameterIndexByName("AlgorithmNumber");
		if (algoIdx != InvalidParameterIndex)
		{
			if (const auto* p = getParameter(algoIdx, 0))
				block.algorithm = static_cast<sxxLib::srv330::Algorithm>(p->getUnnormalizedValue());
		}

		_out = sxxLib::srv330::encodeRomPatch(block);
		return true;
	}

	void Controller::loadUserPatch(const std::vector<uint8_t>& _romPatch)
	{
		// _romPatch is the device's own patch length, which is what tells decodeRomPatch
		// how many slots to read - see srv330::romPatchSize.
		const auto block = sxxLib::srv330::decodeRomPatch(_romPatch.data(), _romPatch.size());
		if (!block)
			return;

		// The device loads the edit buffer through User Program 100.
		for (const auto& seg : sxxLib::srv330::writeActiveEditBuffer(g_deviceId, *block))
			sendSysEx(toSysEx(seg));

		// Mirror the loaded patch locally. Reading back during the firmware copy can return the previous program.
		applyProgramBlock(*block);
	}

	void Controller::postAlgorithmSwitch(const uint8_t _algorithm)
	{
		m_pendingAlgorithm = _algorithm;

		if (m_algorithmSwitchPosted.exchange(true))
			return;

		auto* self = this;

		juce::MessageManager::callAsync([self]
		{
			std::lock_guard lock(getInstancesMutex());

			if (getInstances().find(self) == getInstances().end())
				return;

			// clear first, a value arriving while this one is applied posts again
			self->m_algorithmSwitchPosted = false;
			self->switchAlgorithm(self->m_pendingAlgorithm);
		});
	}

	void Controller::postPatchReloadDebounced()
	{
		constexpr double kPauseMs = 150.0;
		m_patchReloadDue = juce::Time::getMillisecondCounterHiRes() + kPauseMs;

		if (m_patchReloadWaiting.exchange(true))
			return;

		auto* self = this;
		juce::MessageManager::callAsync([self] { waitPatchReload(self); });
	}

	void Controller::waitPatchReload(Controller* _controller)
	{
		std::lock_guard lock(getInstancesMutex());

		if (getInstances().find(_controller) == getInstances().end())
			return;

		const auto left = _controller->m_patchReloadDue - juce::Time::getMillisecondCounterHiRes();
		if (left > 0.0)
		{
			g_callAfterDelay(static_cast<int>(left) + 1, [_controller] { waitPatchReload(_controller); });
			return;
		}

		_controller->m_patchReloadWaiting = false;
		_controller->postPatchReload();
	}

	void Controller::postPatchReload()
	{
		if (m_patchReloadPosted.exchange(true))
			return;

		auto* self = this;

		juce::MessageManager::callAsync([self]
		{
			std::lock_guard lock(getInstancesMutex());

			if (getInstances().find(self) == getInstances().end())
				return;

			self->m_patchReloadPosted = false;

			std::vector<uint8_t> patch;
			if (!self->buildCurrentPatchSysex(patch))
				return;
			self->loadUserPatch(patch);

			// once the firmware has loaded it
			g_callAfterDelay(300, [self]
			{
				std::lock_guard l(getInstancesMutex());
				if (getInstances().find(self) != getInstances().end())
					self->resendLiveOnlyEdits();
			});
		});
	}

	void Controller::forgetLiveOnlyEdits()
	{
		std::lock_guard lock(m_liveOnlyMutex);
		m_liveOnlyEdits.clear();
	}

	void Controller::resendLiveOnlyEdits()
	{
		std::map<uint8_t, int16_t> edits;
		{
			std::lock_guard lock(m_liveOnlyMutex);
			edits = m_liveOnlyEdits;
		}
		for (const auto& [wire, value] : edits)
			sendSysEx(toSysEx(sxxLib::srv330::setTemporaryParameter(g_deviceId, wire, value, sxxLib::srv330::modelIdFor(m_model))));
	}

	void Controller::switchAlgorithm(uint8_t _algorithm)
	{
		std::optional<uint8_t> loadedAlgorithm;
		{
			std::lock_guard lock(m_lastLoadedBlockMutex);
			if (m_lastLoadedBlock)
				loadedAlgorithm = static_cast<uint8_t>(m_lastLoadedBlock->algorithm);
		}

		// Already on this algorithm? Nothing to do — avoid swapping in a different preset.
		if (loadedAlgorithm == _algorithm)
			return;

		// Switch algorithms by loading a complete factory preset. Incomplete or mismatched parameter slots can halt the CSP.
		auto* proc = dynamic_cast<Processor*>(&getProcessor());
		if (!proc)
			return;

		const int programIndex = proc->findFirstProgramByAlgorithm(_algorithm);
		if (programIndex >= 0)
		{
			// loadFactoryProgram routes through loadUserPatch (the reliable edit-buffer
			// load) and updates the JUCE parameters — including the algorithm, so the
			// dropdown lands on the requested value.
			proc->loadFactoryProgram(programIndex);
			return;
		}

		// Without a matching factory preset, keep the current algorithm and restore the dropdown.
		const auto algoIdx = getParameterIndexByName("AlgorithmNumber");
		if (algoIdx != InvalidParameterIndex)
		{
			if (auto* p = getParameter(algoIdx, 0))
				p->setValueFromSynth(loadedAlgorithm ? static_cast<int>(*loadedAlgorithm) : 0,
					pluginLib::Parameter::Origin::PresetChange);
		}
	}

	bool Controller::parseSysexMessage(const pluginLib::SysEx& _sysex, synthLib::MidiEventSource _source)
	{
		{
			// F0 41 .. 59 — native Roland RQ1/DT1. The device's synthesised edit-buffer
			// reply always uses the SRV-330 model id, which is what srv330::parse accepts,
			// so this path serves all three devices.
			if (const auto parsed = sxxLib::srv330::parse(_sysex.data(), _sysex.size()))
			{
				if (parsed->kind == sxxLib::srv330::ParsedMessage::Kind::DataSet1)
				{
					// Temp-buffer broadcast: one parameter (8-bit number + signed 16-bit value).
					if (parsed->address == sxxLib::srv330::kAddrTemporaryBuffer &&
						parsed->dataSize >= sxxLib::srv330::kTempBufferSize)
					{
						const auto paramNumber = sxxLib::srv330::unpackNibble8(parsed->data + sxxLib::srv330::kTempBufferParamNumber);
						const auto paramValue  = sxxLib::srv330::unpackNibble16(parsed->data + sxxLib::srv330::kTempBufferParamValue);

						// The device tells what the firmware changed on its own (sxxLib::Device::watchEditBuffer): a D-330
						// delay time from a note, the tempo of the MIDI clock, a value it took otherwise than it was sent
						const auto& params = findDeviceParam(paramNumber);
						for (auto* param : params)
						{
							if (const auto value = parameterValueFor(*param, paramValue))
								param->setValueFromSynth(*value, pluginLib::Parameter::Origin::PresetChange);
						}

						// and the program a patch is saved from, which keeps what a parameter cannot show
						{
							std::lock_guard lock(m_lastLoadedBlockMutex);
							if (m_lastLoadedBlock)
							{
								for (auto& slot : m_lastLoadedBlock->slots)
								{
									if ((static_cast<uint16_t>(slot.number) & 0xff) == paramNumber)
										slot.value = paramValue;
								}
							}
						}
						return true;
					}

					// Active-edit-buffer reply synthesised by the device wrapper at
					// kAddrActiveEditBuffer (an address outside the protocol's
					// documented space, so the real firmware never targets it).
					// Standard program-block sysex format — accumulate segments and
					// decode with decodeProgramBlock.
					if (parsed->address >= sxxLib::srv330::kAddrActiveEditBuffer &&
						parsed->address <  sxxLib::srv330::kAddrActiveEditBuffer +
						                   sxxLib::srv330::kProgramBlockStride)
					{
						const uint32_t programBase = sxxLib::srv330::kAddrActiveEditBuffer;
						const auto offset = parsed->address - programBase;

						if (!m_pendingProgramActive || m_pendingProgramBaseAddress != programBase)
						{
							m_pendingProgram.fill(0xFF);
							m_pendingProgramBaseAddress = programBase;
							m_pendingProgramActive = true;
						}

						const auto copyMax  = m_pendingProgram.size() - offset;
						const auto copySize = std::min(parsed->dataSize, copyMax);
						std::memcpy(m_pendingProgram.data() + offset, parsed->data, copySize);

						if (auto block = sxxLib::srv330::decodeProgramBlock(m_pendingProgram.data(), m_pendingProgram.size()))
							applyProgramBlock(*block);

						return true;
					}
				}
			}
		}

		return false;
	}
}
