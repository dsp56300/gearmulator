#pragma once

#include <condition_variable>
#include <mutex>

#include "dsp56kEmu/dsp.h"
#include "dsp56kEmu/dspthread.h"
#include "dsp56kEmu/peripherals.h"

#include "dsp56kEmu/dspBootCode.h"
#include "dsp56kEmu/haltDSP.h"

#include "wLib/wDsp.h"

#include "mqtypes.h"

namespace mc68k
{
	class Hdi08;
}

namespace mqLib
{
	// microQ firmware host command vectors (written to DSP via CVR by MC68K).
	// These dispatch as fast interrupts in the DSP's vector table.
	// All three reset R6 to N6 (buffer base address).
	enum class HostCommand : uint8_t
	{
		BatchStart   = 0x80,  // bclr #3,HCR  — clear HF2, begin new data batch
		BatchComplete= 0x82,  // move n6,y:$6  — signal commands pending for main loop
		SetHF2       = 0x92,  // bset #3,HCR  — set HF2 flag
	};

	class Hardware;

	class MqDsp : public wLib::Dsp
	{
	public:
		// DSP external-SRAM memory geometry. The microQ and the Q wire their DSP
		// SRAM differently, so this is a runtime parameter (selected per model by
		// getMemoryMap) rather than a compile-time constant - a single MqDsp class
		// serves both models, mirroring virusLib::DspSingle's runtime memory size.
		struct MemoryMap
		{
			dsp56k::TWord pMemSize;		// internal + bridged P memory size
			dsp56k::TWord xyMemSize;	// X/Y memory size (bridged to P at/above bridgedAddr)
			dsp56k::TWord bridgedAddr;	// start of external SRAM; X/Y is bridged to P from here up
		};

		static constexpr MemoryMap getMemoryMap(const DeviceModel _model)
		{
			if(_model == DeviceModel::Q)
			{
				// Q: each DSP has 3x KM68V1002AJ-12 (128Kx8) = 128Kx24-bit external SRAM.
				// AAR mapping differs per DSP (FX DSP maps P/X/Y at $400000, voice DSPs at
				// $080000/$0A0000); a single $420000 span covers the highest address used.
				return { 0x420000, 0x420000, 0x010000 };
			}
			// microQ: external SRAM bridged at $080000 (mapped to X and Y); only the
			// internal $0000-$1400 of P is used by the DSP, the rest is ours.
			return { 0x002000, 0x800000, 0x080000 };
		}

		MqDsp(Hardware& _hardware, mc68k::Hdi08& _hdiUC, uint32_t _index, const MemoryMap& _memoryMap);
		void exec();


		dsp56k::HDI08& hdi08()
		{
			return m_periphX.getHDI08();
		}

		dsp56k::DSP& dsp()
		{
			return m_dsp;
		}

		// Per-DSP halt helper (same mechanism Nord uses): injects a registered
		// interrupt whose handler runs ON the DSP thread and parks it there, giving
		// the caller exclusive access to this DSP's ESAI rings while halted. Used by
		// Hardware::initVoiceExpansion to hand the Q chain to steady state.
		dsp56k::HaltDSP& getHaltDSP()
		{
			return m_haltDSP;
		}

		dsp56k::Memory& memory()
		{
			return m_memory;
		}

		dsp56k::Peripherals56362& getPeriph()
		{
			return m_periphX;
		}

		void dumpPMem(const std::string& _filename);
		void dumpXYMem(const std::string& _filename) const;

		void transferHostFlagsUc2Dsdp();
		bool hdiTransferDSPtoUC(bool _ucReadRefill = false);
		void hdiSendIrqToDSP(uint8_t _irq);

		dsp56k::DSPThread& thread() { return *m_thread; }
		bool haveSentTXToDSP() const { return m_haveSentTXtoDSP; }
		bool hasThread() const { return m_thread != nullptr; }

		bool receivedMagicEsaiPacket() const { return m_receivedMagicEsaiPacket; }
		void onDspBootFinished();
		void terminateThread();

		uint32_t getIndex() const { return m_index; }

	private:
		void onUCRxEmpty(bool _needMoreData);
		void hdiTransferUCtoDSP(dsp56k::TWord _word);
		uint8_t hdiUcReadIsr(uint8_t _isr);
		void waitDspRxEmpty();
		void waitBatchProcessed();
		bool isWaitingForHostData();
		void waitForHostData();
		void wakeUp();

		Hardware& m_hardware;
		mc68k::Hdi08& m_hdiUC;
		const uint32_t m_index;
		const std::string m_name;

		dsp56k::PeripheralsNop m_periphNop;
		dsp56k::Peripherals56362 m_periphX;
		dsp56k::Memory m_memory;
		dsp56k::DSP m_dsp;
		dsp56k::HaltDSP m_haltDSP;

		bool m_haveSentTXtoDSP = false;
		uint32_t m_hdiHF01 = 0;	// uc => DSP

		std::unique_ptr<dsp56k::DSPThread> m_thread;

		bool m_receivedMagicEsaiPacket = false;
		uint32_t m_hdiTransferFailCount = 0;
		bool m_commandProcessingActive = false;	// the DSP got BatchComplete, see waitBatchProcessed
		dsp56k::TWord m_batchFlagAddr = 0;			// Y address of the flag its main loop sets when done with the batch

		dsp56k::DspBoot m_boot;

		// a boot loader that waits for the next word sleeps here instead of spinning, see waitForHostData
		std::mutex m_waitMutex;
		std::condition_variable m_waitCv;
		bool m_terminate = false;
	};
}
