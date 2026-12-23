#pragma once

#include <array>
#include <vector>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>

#include "mqmiditypes.h"

#include "synthLib/deviceTypes.h"
#include "synthLib/midiTypes.h"

#include "wLib/wState.h"

namespace synthLib
{
	struct SMidiEvent;
}

namespace mqLib
{
	class MicroQ;

	using SysEx = wLib::SysEx;
	using Responses = wLib::Responses;

	class State : public wLib::State
	{
	public:
		enum class DumpType
		{
			Single,
			Multi,
			Drum,
			Global,
			Mode,
			SingleQ,

			Count
		};

		struct Dump
		{
			DumpType type;
			SysexCommand cmdRequest;
			SysexCommand cmdDump;
			SysexCommand cmdParamChange;
			SysexCommand cmdParamRequest;
			uint32_t firstParamIndex;
			uint32_t idxParamIndexH;
			uint32_t idxParamIndexL;
			uint32_t idxParamValue;
			uint32_t dumpSize;
		};

		static constexpr Dump Dumps[] = 
		{
			{DumpType::Single, SysexCommand::SingleRequest, SysexCommand::SingleDump, SysexCommand::SingleParameterChange, SysexCommand::SingleParameterRequest, IdxSingleParamFirst, IdxSingleParamIndexH, IdxSingleParamIndexL, IdxSingleParamValue, 392},
			{DumpType::Multi, SysexCommand::MultiRequest, SysexCommand::MultiDump, SysexCommand::MultiParameterChange, SysexCommand::MultiParameterRequest, IdxMultiParamFirst, IdxMultiParamIndexH, IdxMultiParamIndexL, IdxMultiParamValue, 393},
			{DumpType::Drum, SysexCommand::DrumRequest, SysexCommand::DrumDump, SysexCommand::DrumParameterChange, SysexCommand::DrumParameterRequest, IdxDrumParamFirst, IdxDrumParamIndexH, IdxDrumParamIndexL, IdxDrumParamValue, 393},
			{DumpType::Global, SysexCommand::GlobalRequest, SysexCommand::GlobalDump, SysexCommand::GlobalParameterChange, SysexCommand::GlobalParameterRequest, IdxGlobalParamFirst, IdxGlobalParamIndexH, IdxGlobalParamIndexL, IdxGlobalParamValue, 207},
			{DumpType::Mode, SysexCommand::ModeRequest, SysexCommand::ModeDump , SysexCommand::ModeParameterChange, SysexCommand::ModeParameterRequest, IdxModeParamFirst, IdxModeParamIndexH, IdxModeParamIndexL, IdxModeParamValue, 9},	// F0 3E id dev 17 MODF FDAT CHK F7

			{DumpType::SingleQ, SysexCommand::SingleRequest, SysexCommand::SingleDump, SysexCommand::SingleParameterChange, SysexCommand::SingleParameterRequest, IdxSingleParamFirst, IdxSingleParamIndexH, IdxSingleParamIndexL, IdxSingleParamValue, 393},
		};

		// A microQ single dump is 392 bytes, a Q single 393 (one byte inserted at param index 245).
		// Single edit-buffer/ROM storage uses the SingleQ (max) size so it holds either model;
		// singleDumpSize() returns the active model's wire size for parsing/emitting.
		static constexpr uint32_t g_singleDumpSize  = Dumps[static_cast<uint32_t>(DumpType::Single)].dumpSize;	// 392 (microQ)
		static constexpr uint32_t g_singleDumpSizeQ = Dumps[static_cast<uint32_t>(DumpType::SingleQ)].dumpSize;	// 393 (Q)

		using Single = std::array<uint8_t, g_singleDumpSize>;	// 392, microQ single (the patch manager relies on this size)
		using Multi = std::array<uint8_t, Dumps[static_cast<uint32_t>(DumpType::Multi)].dumpSize>;
		using DrumMap = std::array<uint8_t, Dumps[static_cast<uint32_t>(DumpType::Drum)].dumpSize>;
		using Global = std::array<uint8_t, Dumps[static_cast<uint32_t>(DumpType::Global)].dumpSize>;
		using Mode = std::array<uint8_t, Dumps[static_cast<uint32_t>(DumpType::Mode)].dumpSize>;

		using SingleQ = std::array<uint8_t, Dumps[static_cast<uint32_t>(DumpType::SingleQ)].dumpSize>;

		State(MicroQ& _mq);

		bool loadState(const SysEx& _sysex);

		bool receive(Responses& _responses, const synthLib::SMidiEvent& _data, Origin _sender);
		bool receive(Responses& _responses, const SysEx& _data, Origin _sender);
		void createInitState();

		// The edit buffers the state asked the firmware for since the last call, after a program change for example.
		// Their dumps are for the state and the editor, see Device::stateReceive()
		Responses takeOwnRequests() { return std::exchange(m_ownRequests, {}); }

		bool getState(std::vector<uint8_t>& _state, synthLib::StateType _type) const;
		bool setState(const std::vector<uint8_t>& _state, synthLib::StateType _type);

		static bool setSingleName(SysEx& _sysex, const std::string& _name);
		static bool setCategory(SysEx& _sysex, const std::string& _name);

		static void createSequencerMultiData(std::vector<uint8_t>& _data);

		// The sysex command, or SysexCommand::Invalid if _data is not a valid Waldorf Q/microQ
		// sysex (wrong F0/F7 framing or manufacturer/model id).
		static SysexCommand getCommand(const SysEx& _data);

		template<size_t Size> static bool append(SysEx& _dst, const std::array<uint8_t, Size>& _src)
		{
			if(!isValid(_src))
				return false;
			auto src = _src;
			updateChecksum(src);
			_dst.insert(_dst.end(), src.begin(), src.end());
			return true;
		}

		template<size_t Size> static void updateChecksum(std::array<uint8_t, Size>& _src)
		{
			uint8_t& c = _src[_src.size() - 2];
			c = 0;
			for(size_t i = wLib::IdxCommand; i<_src.size()-2; ++i)
				c += _src[i];
			c &= 0x7f;
		}

		static bool updateChecksum(SysEx& _src)
		{
			if(_src.size() < 3)
				return false;
			uint8_t& c = _src[_src.size() - 2];
			c = 0;
			for(size_t i= wLib::IdxCommand; i<_src.size()-2; ++i)
				c += _src[i];
			c &= 0x7f;
			return true;
		}

	private:

		uint32_t singleDumpSize() const { return m_machineId == IdQ ? g_singleDumpSizeQ : g_singleDumpSize; }

		// current play mode. The Q reports it in the Mode dump, the microQ in the global data
		bool isMultiMode() const;
		bool appendSingle(SysEx& _dst, const SingleQ& _single) const;
		SysEx convertSingleTo(const SingleQ& _single) const;

		bool parseSingleDump(const SysEx& _data);
		bool parsePattern(const SysEx& _data);
		bool parseMultiDump(const SysEx& _data);
		bool parseDrumDump(const SysEx& _data);
		bool parseGlobalDump(const SysEx& _data);
		bool parseModeDump(const SysEx& _data);

		bool modifySingle(const SysEx& _data);
		bool modifyMulti(const SysEx& _data);
		bool modifyDrum(const SysEx& _data);
		bool modifyGlobal(const SysEx& _data);
		bool modifyMode(const SysEx& _data);

		uint8_t* getSingleParameter(const SysEx& _data);
		uint8_t* getMultiParameter(const SysEx& _data);
		uint8_t* getDrumParameter(const SysEx& _data);
		uint8_t* getGlobalParameter(const SysEx& _data);
		uint8_t* getModeParameter(const SysEx& _data);

		bool getSingle(Responses& _responses, const SysEx& _data);
		SingleQ* getSingle(MidiBufferNum _buf, uint8_t _loc);

		bool getMulti(Responses& _responses, const SysEx& _data);
		Multi* getMulti(MidiBufferNum _buf, uint8_t _loc);

		bool getDrumMap(Responses& _responses, const SysEx& _data);
		DrumMap* getDrumMap(MidiBufferNum _buf, uint8_t _loc);

		bool getGlobal(Responses& _responses);
		Global* getGlobal();

		bool getMode(Responses& _responses);
		Mode* getMode();

		bool getDump(DumpType _type, Responses& _responses, const SysEx& _data);
		bool parseDump(DumpType _type, const SysEx& _data);
		bool modifyDump(DumpType _type, const SysEx& _data);
		bool forwardFilterTypeChangeAsSingleDump(const SysEx& _data);
		bool requestDumpParameter(DumpType _type, Responses& _responses, const SysEx& _data);

		// sends our copy of the sound at an edit buffer location to the device
		bool sendSingleMirror(uint8_t _location);
		void sendSingle(const SysEx& _single) const;

		// Xphorm (Q), see q::g_xphormMode
		void appendXphormTargets(SysEx& _dst) const;
		void reloadXphormTarget(const SysEx& _single) const;
		bool isXphormSwitchedOff(const SysEx& _data);

		uint8_t getGlobalParameter(GlobalParameter _parameter) const;
		void setGlobalParameter(GlobalParameter _parameter, uint8_t _value);

		// Single storage is a SingleQ (393, max); SingleQ shares its underlying std::array type with
		// Multi, so single validity can't be an isValid() overload - hence the distinct name. Header
		// check like the others: a received dump starts with 0xf0, a never-received buffer is zeroed.
		static bool isValidSingle(const SingleQ& _single)
		{
			return _single.front() == 0xf0;
		}

		static bool isValid(const Multi& _multi)
		{
			return _multi.front() == 0xf0;
			// we cannot do this anymore as drum map & multi have the same length
//			return _multi[IdxMultiParamFirst] > 0;			// Note: no version number in a multi, assume that Multi volume has to be > 0 to be valid
		}
		/*
		static bool isValid(const DrumMap& _drum)
		{
			return _drum[IdxDrumParamFirst + 5] >= 4;		// Note: no version number in a drum map, check for transpose value for instrument 0
		}
		*/
		static bool isValid(const Global& _global)
		{
			// A received dump is the full SysEx (convertTo copies it verbatim), so it
			// begins with the 0xf0 status byte; a never-received dump is zero-filled.
			// The microQ has its version byte '1' at IdxGlobalParamFirst, but the Q has
			// 0x00 there, so validate via the header instead - same approach as
			// isValid(Mode)/isValid(Multi).
			return _global.front() == 0xf0;
		}

		static bool isValid(const Mode& _mode)
		{
			return _mode.front() == 0xf0;					// unable to derive from the packet itself
		}

		void forwardToDevice(const SysEx& _data) const;

		void requestGlobal() const;
		void requestMode() const;
		void requestSingle(MidiBufferNum _buf, MidiSoundLocation _location);
		void requestMulti(MidiBufferNum _buf, uint8_t _location);
		void sendOwnRequest(SysEx&& _request);
		void sendModeDump(uint8_t _mode) const;
		void sendMulti(const std::vector<uint8_t>& _multiData) const;
		void sendGlobalParameter(GlobalParameter _param, uint8_t _value);
		void enableControllers();
		void sendSysex(const std::initializer_list<uint8_t>& _data) const;
		void sendSysex(const SysEx& _data) const;

		// multi data from outside that the Q must not receive in single mode, see holdBackMultiData in mqstate.cpp
		bool holdBackMultiData() const;
		bool isMultiInstrumentSingle(const SysEx& _data) const;
		void sendHeldBackMultiData();
		bool appendSingle(SysEx& _dst, const SingleQ& _single, MidiBufferNum _buf, uint8_t _loc) const;
		SysEx convertSingleTo(const SingleQ& _single, MidiBufferNum _buf, uint8_t _loc) const;

		MicroQ& m_mq;
		uint8_t m_machineId;	// sysex model id: IdQ (0x0f) for the Q, IdMicroQ (0x10) for the microQ
		bool m_multiHeldBack = false;	// multi data was kept away from the Q in single mode, it is sent when multi mode is switched on

		// ROM
		std::array<SingleQ, 300> m_romSingles{SingleQ{}};
		std::array<DrumMap, 20> m_romDrumMaps{DrumMap{}};
		std::array<Multi, 100> m_romMultis{Multi{}};

		// Edit Buffers
		std::array<SingleQ, 16> m_currentMultiSingles{SingleQ{}};
		std::array<SingleQ, 1> m_currentInstrumentSingles{SingleQ{}};
		std::array<SingleQ, 32> m_currentDrumMapSingles{SingleQ{}};
		Multi m_currentMulti{};
		DrumMap m_currentDrumMap{};

		// Q step sequencer pattern edit buffer (PATD). Variable size, empty on the microQ (no patterns).
		SysEx m_currentPattern{};

		// Global settings, only available once
		Global m_global{};
		Mode m_mode{};

		// current state, valid while receiving data
		Origin m_sender = Origin::External;
		bool m_isEditBuffer = false;

		synthLib::SMidiEvent m_lastBankSelectMSB;
		synthLib::SMidiEvent m_lastBankSelectLSB;

		Responses m_ownRequests;
	};
}
