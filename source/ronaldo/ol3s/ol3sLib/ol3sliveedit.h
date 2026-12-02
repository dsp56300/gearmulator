#pragma once

#include "ol3sfactorypresets.h"
#include "synthLib/midiTypes.h"
#include "h8500/cpu.hpp"

namespace boss
{
	class Ol3sMcu;

	namespace ol3s
	{
		// Fixed addresses are selected only by a complete, verified ROM hash.
		// Keep code entry points and their working RAM together: v1.03 moves both.
		struct FirmwareLayout
		{
			const char* version;
			uint16_t mainLoop, liveRecord, dispatchSlot, busyFlag, encoderDelta, sysexModeFlag;
			uint16_t masterHandler, parameterHandler, storeHandler, modifiedHandler;
			uint32_t pageCounts, pageOffsets, parameterTypes, updateDescriptors;
			uint16_t emptyDescriptor, byteEditor, wordEditor;
			static const FirmwareLayout* forHash(uint64_t _hash);
		};

		// Sequence-tagged envelopes prevent an old device reply from overwriting
		// a newer knob/preset change still waiting in the host MIDI queue.
		Buffer editEnvelope(uint8_t _command, uint32_t _sequence, const uint8_t* _data, size_t _size);
		bool readEditEnvelope(const synthLib::SysexBuffer& _message, uint8_t _command, uint32_t& _sequence);

		// Emulator-only absolute edit. Never send this packet to hardware.
		struct LiveEdit
		{
			Algorithm algorithm{};
			uint8_t recordOffset = 0;
			uint16_t value = 0;

			Buffer message() const;
			static bool isMessage(const synthLib::SysexBuffer& _message);
			static std::optional<LiveEdit> parse(const synthLib::SysexBuffer& _message);
			const ParameterField* field(const FactoryPresets& _presets) const;
			Buffer dataSet(const FactoryPresets& _presets) const;
		};

		// Cooperative call gate: poll only BETWEEN normal MCU instructions. It
		// never runs the MCU itself, so DSP/audio and peripherals keep advancing.
		class LiveEditCall
		{
		public:
			enum class Result { Running, Complete, Failed };
			explicit LiveEditCall(Ol3sMcu& _mcu);
			bool supported(const LiveEdit& _edit) const;
			bool start(const LiveEdit& _edit);
			Result poll();
			bool active() const { return m_phase != 0; }
			bool enabled() const { return m_enabled; }
			const FirmwareLayout& firmware() const { return *m_firmware; }
			void disable() { m_enabled = false; m_phase = 0; }

		private:
			struct Mapping { uint16_t dispatch; bool word; };
			std::optional<Mapping> mapping(const LiveEdit& _edit) const;
			void enter(uint8_t _page, uint16_t _address, bool _far);

			Ol3sMcu& m_mcu;
			const FirmwareLayout* m_firmware;
			bool m_enabled = false;
			unsigned m_phase = 0;
			h8500::Cpu::Regs m_saved{};
			uint16_t m_dispatch = 0;
			uint64_t m_start = 0, m_faults = 0;
		};
	}
}
