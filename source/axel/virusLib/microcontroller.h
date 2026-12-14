#pragma once

#include "romfile.h"

#include "synthLib/deviceTypes.h"
#include "synthLib/midiTypes.h"

#include <list>
#include <mutex>
#include <limits>

#include "hdi08List.h"
#include "hdi08MidiQueue.h"
#include "hdi08TxParser.h"
#include "microcontrollerTypes.h"

namespace virusLib
{
	struct FrontpanelState;
	class DspSingle;
	class DemoPlayback;

class Microcontroller
{
	friend class DemoPlayback;
public:
	using TPreset = ROMFile::TPreset;

	explicit Microcontroller(DspSingle& _dsp, const ROMFile& romFile, bool _useEsaiBasedMidiTiming);

	bool sendMIDI(const synthLib::SMidiEvent& _ev, FrontpanelState* _fpState = nullptr);
	bool sendSysex(const synthLib::SysexBuffer& _data, std::vector<synthLib::SMidiEvent>& _responses, synthLib::MidiEventSource _source);

	bool writeSingle(BankNumber _bank, uint8_t _program, const TPreset& _data);
	bool writeMulti(BankNumber _bank, uint8_t _program, const TPreset& _data);
	bool requestMulti(BankNumber _bank, uint8_t _program, TPreset& _data);
	bool requestSingle(BankNumber _bank, uint8_t _program, TPreset& _data);

	void sendInitControlCommands(uint8_t _masterVolume = 0xff);

	void createDefaultState();
	void process();

	bool getState(std::vector<unsigned char>& _state, synthLib::StateType _type);
	bool setState(const std::vector<unsigned char>& _state, synthLib::StateType _type);
	bool setState(const std::vector<synthLib::SMidiEvent>& _events);

	void addDSP(DspSingle& _dsp, bool _useEsaiBasedMidiTiming);

	void readMidiOut(std::vector<synthLib::SMidiEvent>& _midiOut);
	void sendPendingMidiEvents(uint32_t _maxOffset);
	void refillMidiQueues();	// audio thread, before each block, see Hdi08MidiQueue::refill
	Hdi08MidiQueue& getMidiQueue(size_t _index) { return m_midiQueues[_index]; }
	bool enableMidiTimestamps();
	void enableHdi08FlowControl();

	static PresetVersion getPresetVersion(const TPreset& _preset);
	static PresetVersion getPresetVersion(uint8_t _versionCode);

	static uint8_t calcChecksum(const synthLib::SysexBuffer& _data, size_t _offset = 5, size_t _count = std::numeric_limits<size_t>::max());
	static synthLib::SysexBuffer createSingleDump(const ROMFile& _rom, BankNumber _bank, uint8_t _program, const TPreset& _preset, uint8_t _deviceId = OMNI_DEVICE_ID);
	static synthLib::SysexBuffer createMultiDump(const ROMFile& _rom, BankNumber _bank, uint8_t _program, const TPreset& _preset, uint8_t _deviceId = OMNI_DEVICE_ID);

	bool dspHasBooted() const;

	const ROMFile& getROM() const { return m_rom; }

	uint32_t getPartCount() const;


	void setSamplerate(float _samplerate);

	uint8_t getPartMidiChannel(uint8_t _part) const;
	bool isPolyPressureForPageBEnabled() const;

	// From now on the C++ arpeggiator plays what the patches' arpeggiators play: every patch, and every change to Arp
	// Mode, reaches the firmware with the arpeggiator off. The patches keep theirs, see virusLib::Arpeggiator
	void useCppArpeggiator();

	// For every MIDI channel, the patch whose arpeggio the C++ arpeggiator plays there, nullptr if none: the single on
	// the global channel in single mode, the enabled part on a channel in multi mode, see usesFirmwareArpeggiator()
	void getArpeggiatorSingles(std::array<const TPreset*, 16>& _singles) const;

private:
	static bool isMultiPartParameter(uint8_t _param);
	// Arp Mode as the firmware gets it for _part (SINGLE in single mode): off where the C++ arpeggiator plays it
	uint8_t firmwareArpMode(uint8_t _part, Page _page, uint8_t _param, uint8_t _value) const;
	uint8_t arpeggiatorPart(uint8_t _part) const;
	bool usesFirmwareArpeggiator(uint8_t _part) const;
	uint32_t getFirmwareArpeggiatorParts() const;
	// sends Arp Mode again to the parts whose arpeggio moved between the firmware and the C++ arpeggiator
	void updateFirmwareArpeggiatorParts();
	bool send(Page page, uint8_t part, uint8_t param, uint8_t value);
	bool sendParameterChange(Page _page, uint8_t _part, uint8_t _param, uint8_t _value);
	void sendControlCommand(ControlCommand command, uint8_t value);
	bool sendPreset(uint8_t program, const TPreset& _data, bool isMulti = false);
	void writeHostBitsWithWait(uint8_t flag0, uint8_t flag1);
	std::vector<dsp56k::TWord> presetToDSPWords(const TPreset& _preset, bool _isMulti) const;
	bool getSingle(BankNumber _bank, uint32_t _preset, TPreset& _result) const;

	bool partBankSelect(uint8_t _part, uint8_t _value, bool _immediatelySelectSingle);
	bool partProgramChange(uint8_t _part, uint8_t _value);
	bool multiProgramChange(uint8_t _value);
	bool loadMulti(uint8_t _program, const TPreset& _multi);
	bool loadMultiSingle(uint8_t _part);
	bool loadMultiSingle(uint8_t _part, const TPreset& _multi);

	void applyToSingleEditBuffer(Page _page, uint8_t _part, uint8_t _param, uint8_t _value);
	static void applyToSingleEditBuffer(TPreset& _single, Page _page, uint8_t _param, uint8_t _value);
	void applyToMultiEditBuffer(Page _page, uint8_t _part, uint8_t _param, uint8_t _value);
	Page globalSettingsPage() const;
	bool isPageSupported(Page _page) const;
	void processHdi08Tx(std::vector<synthLib::SMidiEvent>& _midiEvents);
	bool waitingForPresetReceiveConfirmation() const;
	bool presetWriteInProgress() const;
	void receiveUpgradedPreset();
	bool processMIDI(const synthLib::SMidiEvent& _ev, FrontpanelState* _fpState);

	static bool isValid(const TPreset& _preset, bool _isMulti);

	Hdi08List m_hdi08;
	std::vector<Hdi08TxParser> m_hdi08TxParsers;
	std::vector<Hdi08MidiQueue> m_midiQueues;

	const ROMFile& m_rom;

	std::array<TPreset,128> m_multis{};
	TPreset m_multiEditBuffer;

	std::array<uint32_t, 256> m_globalSettings;
	std::vector<std::vector<TPreset>> m_singles;

	// Multi mode
	std::array<TPreset,16> m_singleEditBuffers{};

	// Single mode
	TPreset m_singleEditBuffer{};
	uint8_t m_currentBank = 0;
	uint8_t m_currentSingle = 0;

	uint8_t m_sentPresetProgram = 0xff;
	bool m_sentPresetIsMulti = false;

	// Device does not like if we send everything at once, therefore we delay the send of Singles after sending a Multi
	struct SPendingPresetWrite
	{
		uint8_t program = 0;
		bool isMulti = false;
	};

	std::list<SPendingPresetWrite> m_pendingPresetWrites;

	// MIDI input that waits until the DSP confirmed the presets it was sent, in the order it arrived
	struct PendingInput
	{
		synthLib::SMidiEvent ev;
		FrontpanelState* fpState = nullptr;
	};

	std::vector<PendingInput> m_pendingInput;
	std::vector<synthLib::SMidiEvent> m_midiOutput;
	std::vector<synthLib::SMidiEvent> m_dspMidiOutput;	// what the DSPs sent since readMidiOut

	// The audio thread sends MIDI, the DSP thread sends pending presets in process() and the host saves and loads the
	// state from a third one. Guards the presets, the global settings, the pending writes and inputs, the TX parsers
	// and the writing side of the MIDI queues, and m_loadingState
	mutable std::recursive_mutex m_mutex;
	bool m_loadingState = false;
	bool m_cppArpeggiator = false;
	uint32_t m_firmwareArpParts = 0;	// see getFirmwareArpeggiatorParts()
	bool m_firmwareArpDirty = false;	// see process()
};

}
