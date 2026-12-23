#pragma once

#include <atomic>

#include "wJucePlugin/wController.h"

#include "juce_events/juce_events.h"

#include "mqLib/mqmiditypes.h"
#include "mqLib/mqtypes.h"

#include "baseLib/event.h"

namespace mqJucePlugin
{
	class Xphorm;

	class AudioPluginAudioProcessor;

	class Controller : public wJucePlugin::Controller
	{
	public:
	    enum MidiPacketType
	    {
	        RequestSingle,
	        RequestMulti,
	        RequestDrum,
	        RequestSingleBank,
	        RequestMultiBank,
	        RequestDrumBank,
	        RequestGlobal,
	        RequestMode,
	        RequestAllSingles,
	        RequestPattern,
	        SingleParameterChange,
	        MultiParameterChange,
	        GlobalParameterChange,
	        SingleDump,
	        SingleDumpQ,
			MultiDump,
	        GlobalDump,
	        ModeDump,
	        PatternDump,

	        Count
	    };

		// step sequencer pattern of the current sound, built from the editor's pattern parameters
		synthLib::SysexBuffer createPatternDump(uint8_t _part) const;
		bool sendPattern(const synthLib::SysexBuffer& _sysex, uint8_t _part);

		// reset the step sequencer pattern of the given part to its default and send it to the device
		void initPattern(uint8_t _part);

		baseLib::Event<bool> onPlayModeChanged;
		baseLib::Event<uint8_t> onPatchNameChanged;

		// default to omni: the device id stored in the device's global data can be anything
		// (we do not overwrite it at startup), and the device ignores sysex addressed to a
		// non-matching id
	    Controller(AudioPluginAudioProcessor &, unsigned char _deviceId = wLib::IdDeviceOmni);
		~Controller() override;

	    void sendSingle(const synthLib::SysexBuffer& _sysex);
	    void sendSingle(const synthLib::SysexBuffer& _sysex, uint8_t _part);

	    // The dump that loads single _sysex into the edit buffer of _part. Safe to call from any thread
	    bool createSingleEditBufferDump(synthLib::SysexBuffer& _result, const synthLib::SysexBuffer& _sysex, uint8_t _part, bool _multiMode) const;

	    // what sendSingle() does once the single for _part is sent
	    void onSingleSent(uint8_t _part);
		void sendMulti(const synthLib::SysexBuffer& _sysex) override;
		void sendDrum(const synthLib::SysexBuffer& _sysex);

		bool sendSysEx(MidiPacketType _type) const;
	    bool sendSysEx(MidiPacketType _type, std::map<pluginLib::MidiDataType, uint8_t>& _params) const;

	    bool isMultiMode() const override;
	    void setPlayMode(bool _multiMode) override;

		mqLib::DeviceModel getModel() const { return m_model; }
	    // the same as isMultiMode(), for threads that must not read the global data, the audio thread for example
	    bool isMultiModeAnyThread() const { return m_multiMode; }

		synthLib::SysexBuffer createSingleDump(mqLib::MidiBufferNum _buffer, mqLib::MidiSoundLocation _location, uint8_t _locationOffset, uint8_t _part) const;
		synthLib::SysexBuffer createSingleDump(mqLib::MidiBufferNum _buffer, mqLib::MidiSoundLocation _location, uint8_t _locationOffset, const pluginLib::MidiPacket
		                                      ::AnyPartParamValues& _values) const;
	    bool parseSingle(pluginLib::MidiPacket::Data& _data, pluginLib::MidiPacket::AnyPartParamValues& _paramValues, const synthLib::SysexBuffer& _sysex) const;

		std::string getSingleName(const pluginLib::MidiPacket::ParamValues& _values) const;
	    std::string getSingleName(const pluginLib::MidiPacket::AnyPartParamValues& _values) const;
	    std::string getCategory(const pluginLib::MidiPacket::AnyPartParamValues& _values) const;

		const std::string& getPatchName(uint8_t _part) const;

		// Xphorm, Q only
		Xphorm* getXphorm() const { return m_xphorm.get(); }

		// stores a sound into a program of the device, bank 0 to 2 = A to C
		void storeSingle(synthLib::SysexBuffer _single, uint8_t _bank, uint8_t _number) const;
		void requestProgram(uint8_t _bank, uint8_t _number) const;

		// writes a sound parameter of a part, whether it changes or not
		void sendSingleParameterValue(uint8_t _part, uint32_t _index, uint8_t _value) const;

	private:

	    void onStateLoaded() override;

	    void parseSingle(const pluginLib::SysEx& _msg, const pluginLib::MidiPacket::Data& _data, const pluginLib::MidiPacket::ParamValues& _params);
	    void parseMulti(const pluginLib::SysEx& _msg, const pluginLib::MidiPacket::Data& _data, const pluginLib::MidiPacket::ParamValues& _params);
	    bool parseMidiPacket(MidiPacketType _type, pluginLib::MidiPacket::Data& _data, pluginLib::MidiPacket::AnyPartParamValues& _params, const pluginLib::SysEx& _sysex) const;

	    bool parseSysexMessage(const pluginLib::SysEx&, synthLib::MidiEventSource _source) override;

		void sendParameterChange(const pluginLib::Parameter& _parameter, pluginLib::ParamValue _value, pluginLib::Parameter::Origin _origin) override;
	    bool sendGlobalParameterChange(mqLib::GlobalParameter _param, uint8_t _value);
	    bool sendModeDump(uint8_t _modeData) const;
		void requestSingle(mqLib::MidiBufferNum _buf, mqLib::MidiSoundLocation _location, uint8_t _locationOffset = 0) const;

		// The Q multi instrument's MI{part}SoundBank parameter (part 0 scope): 0-3 = sound banks
		// A/B/C/X, 4/5 = drum map banks D/E. Returns null outside Q multi mode or if unknown.
		pluginLib::Parameter* getPartSoundBankParameter(uint8_t _part);

	public:
		void requestMulti(mqLib::MidiBufferNum _buf, mqLib::MidiSoundLocation _location, uint8_t _locationOffset = 0) const;

	private:

	    uint8_t getGlobalParam(mqLib::GlobalParameter _type) const;

		// GDATA byte offset (== GlobalParameterChange address) for a global parameter,
		// accounting for the Q's different global data layout (see mqLib::getGlobalParameterIndex).
		uint32_t globalParameterIndex(mqLib::GlobalParameter _p) const;

		bool isDerivedParameter(pluginLib::Parameter& _derived, pluginLib::Parameter& _base) const override;

		void requestAllPatches() const override;

		// all step sequencer (page 200) parameters of a part. They are not public, so
		// getExposedParameters() does not return them - enumerate via the descriptions instead.
		std::vector<pluginLib::Parameter*> getPatternParameters(uint8_t _part) const;

		const mqLib::DeviceModel m_model;

	    Patch m_singleEditBuffer;
	    std::array<Patch,16> m_singleEditBuffers;

		// Q: multi instruments served by a drum map instead of a sound - either referenced
		// explicitly in the multi (sound banks D/E) or claimed by the sequencer's drum
		// track (detected via the spurious blank answer for the slot's sound edit buffer).
		// Rebuilt on every received multi.
		std::array<bool, 16> m_isDrumSlot{};
		// name of the drum map in the Q's drum map edit buffer, empty until received
		std::string m_drumEditBufferName;
	    std::array<uint8_t, 200> m_globalData{};
	    // Q play mode (0 = Sound/single, 1 = Multi). The Q switches its play mode via the
	    // dedicated Mode dump (like the XT), not via the global data - see setPlayMode().
	    std::array<uint8_t, 1> m_modeData{};

		// The Q applies its stored play mode only late during its boot sequence, after it has
		// already answered the initial mode request - re-request a few times to pick up the
		// final mode, the UI follows via onPlayModeChanged. Note that the base class privately
		// uses juce::Timer for its midi processing, hence a separate timer object.
		struct ModeRequestTimer final : juce::Timer
		{
			explicit ModeRequestTimer(Controller& _controller) : controller(_controller) {}

			void timerCallback() override
			{
				controller.sendSysEx(RequestMode);

				if (!remaining || !--remaining)
					stopTimer();
			}

			Controller& controller;
			uint8_t remaining = 0;
		};

		ModeRequestTimer m_modeRequestTimer{*this};
	    std::atomic<bool> m_multiMode = false;

		std::unique_ptr<Xphorm> m_xphorm;
	};
}