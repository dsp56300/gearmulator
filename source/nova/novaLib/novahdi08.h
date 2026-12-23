#pragma once

#include <array>
#include <deque>
#include <functional>

#include "dsp56kEmu/types.h"

namespace nova
{
	class Dsp;

	class Hdi08
	{
	public:
		enum class Register
		{
			HdiICR			= 0x00000,	// Interface Control Register (ICR)
			HdiCVR			= 0x00001,	// Command Vector Register (CVR)
			HdiISR			= 0x00002,	// Interface Status Register (ISR)
			HdiIVR			= 0x00003,	// Interrupt Vector Register (IVR)
			HdiUnused4		= 0x00004,
			HdiTXH			= 0x00005,	// Receive Byte Registers (RXH:RXM:RXL)
			HdiTXM			= 0x00006,	//   or Transmit Byte Registers (TXH:TXM:TXL)
			HdiTXL			= 0x00007,	//   byte order depends on HLEND endianess setting
		};

		enum IsrBits
		{
			Rxdf			= 1<<0,		// ISR Receive Data Register Full (RXDF) Bit 0
			Txde			= 1<<1,		// ISR Transmit Data Register Empty (TXDE) Bit 1
			Trdy			= 1<<2,		// ISR Transmitter Ready (TRDY) Bit 2
			Hf2				= 1<<3,		// ISR Host Flag 2 (HF2) Bit 3
			Hf3				= 1<<4,		// ISR Host Flag 3 (HF3) Bit 4
			IsrReserved5	= 1<<5,		// ISR Reserved Bits 5-6
			IsrReverved6	= 1<<6,		// ISR Reserved Bits 5-6
			Hreq			= 1<<7,		// ISR Host Request (HREQ) Bit 7
		};

		enum IcrBits
		{
			Rreq			= 1<<0,		// ICR Receive Request Enable (RREQ) Bit 0
			Treq			= 1<<1,		// ICR Transmit Request Enable (TREQ) Bit 1
			Hdrq			= 1<<2,		// ICR Double Host Request (HDRQ) Bit 2
			Hf0				= 1<<3,		// ICR Host Flag 0 (HF0) Bit 3
			Hf1				= 1<<4,		// ICR Host Flag 1 (HF1) Bit 4
			Hlend			= 1<<5,		// ICR Host Little Endian (HLEND) Bit 5
			Hm0				= Hlend,
			Hm1				= 1<<6,		// ICR Host Mode Control (HM1 and HM0 bits) Bits 5-6
			Init			= 1<<7,		// ICR Initialize Bit (INIT) Bit 7
		};

		enum TxIdx
		{
			TxIdxH,
			TxIdxM,
			TxIdxL
		};

		using TxCallback = std::function<void(dsp56k::TWord)>;

		Hdi08(Dsp& _dsp, uint32_t _baseAddr);

		void setTxCallback(TxCallback _callback)
		{
			m_txCallback = std::move(_callback);
		}

		void initDspCallbacks();

		// the H8's accesses, _addr is the bus address (see DspBus)
		uint8_t read(uint32_t _addr);
		void write(uint32_t _addr, uint8_t _val);

	private:
		bool isIdleScreen() const;
		void printLCD() const;
		void transferTxToDsp();
		void transferHf01ToDsp();
		void transferRxDspToUc();
		void updateIsrFromDsp();
		dsp56k::TWord readRX();
		void popRX();

		Dsp& m_dsp;
		const uint32_t m_baseAddr;

		uint8_t m_cvr = 0x32;
		uint8_t m_ivr = 0xf;
		uint8_t m_isr = 0;
		uint8_t m_icr = 0;

		uint8_t m_hf01 = 0;

		std::array<uint8_t, 3> m_tx;	// TxIdx enum
		std::deque<dsp56k::TWord> m_rxBuffer;

		TxCallback m_txCallback;

		std::array<char, 44> m_lcdContent;
		int32_t m_lcdIndex = static_cast<int32_t>(std::size(m_lcdContent));
	};
}
