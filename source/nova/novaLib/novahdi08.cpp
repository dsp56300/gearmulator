#include "novahdi08.h"

#include "novadsp.h"
#include "novahardware.h"
#include "novamidi.h"
#include "novamiditypes.h"
#include "novatypes.h"
#include "dsp56kBase/logging.h"
#include "synthLib/frontPanelSysex.h"
#include "synthLib/midiTypes.h"

#include <cstring>
#include <thread>

namespace nova
{

	/*
		HF3 = Set by DSP while waiting to receive address
		HF0 = Has to be set by UC to set address for next write
		HF1 = FX DSP
	*/

	Hdi08::Hdi08(Dsp& _dsp, const uint32_t _baseAddr) : m_dsp(_dsp), m_baseAddr(_baseAddr)
	{
		m_tx.fill(0);
		m_lcdContent.fill(' ');
	}

	uint8_t Hdi08::read(const uint32_t _addr)
	{
		const auto hdiAddr = (_addr - m_baseAddr) >> g_addrShift;
		const auto hdiReg = static_cast<Register>(hdiAddr);

		switch (hdiReg)
		{
		case Register::HdiICR:
			LOG('[' << m_dsp.getName() << "] HDI08 read ICR=" << HEXN(m_icr,2));
			return static_cast<int8_t>(m_icr);
		case Register::HdiCVR:
			LOG('[' << m_dsp.getName() << "] HDI08 read CVR=" << HEXN(m_cvr,2));
			return static_cast<int8_t>(m_cvr);
		case Register::HdiISR:
			updateIsrFromDsp();
//			LOG('[' << m_dsp.getName() << "] HDI08 read ISR=" << HEXN(m_isr,2));
			return static_cast<int8_t>(m_isr);
		case Register::HdiIVR:
			return static_cast<int8_t>(m_ivr);
		case Register::HdiUnused4:
			LOG('[' << m_dsp.getName() << "] HDI08 read Unused4");
			assert(false);
			return 0;
		case Register::HdiTXH:
//			LOG('[' << m_dsp.getName() << "] HDI08 read TXH");
			transferRxDspToUc();
			return static_cast<int8_t>((readRX() >> 16) & 0xff);
		case Register::HdiTXM:
//			LOG('[' << m_dsp.getName() << "] HDI08 read TXM");
			return static_cast<int8_t>((readRX() >> 8) & 0xff);
		case Register::HdiTXL:
//			LOG('[' << m_dsp.getName() << "] HDI08 read TXL");
			const auto result = static_cast<int8_t>(readRX() & 0xff);
			popRX();
			return result;
		}
		return 0;
	}

	void Hdi08::write(const uint32_t _address, uint8_t _value)
	{
		const auto hdiAddr = (_address - m_baseAddr) >> g_addrShift;
		const auto hdiReg = static_cast<Register>(hdiAddr);

		const auto v = static_cast<uint8_t>(_value);

		switch (hdiReg)
		{
		case Register::HdiICR:
//			LOG('[' << m_dsp.getName() << "] HDI08 write ICR=" << HEXN(v,2));
			m_icr = v;
			transferHf01ToDsp();
			break;
		case Register::HdiCVR:
			LOG('[' << m_dsp.getName() << "] HDI08 write CVR=" << HEXN(v,2));
			m_cvr = v;
			break;
		case Register::HdiISR:
			LOG('[' << m_dsp.getName() << "] HDI08 write ISR=" << HEXN(v,2));
			break;
		case Register::HdiIVR:
			m_ivr = v;
			break;
		case Register::HdiUnused4:
//			LOG('[' << m_dsp.getName() << "] HDI08 write Unused4=" << HEXN(v,2));
			assert(false);
			break;
		case Register::HdiTXH:
//			LOG('[' << m_dsp.getName() << "] HDI08 write TXH=" << HEXN(v,2));
			m_tx[TxIdxH] = v;
			break;
		case Register::HdiTXM:
//			LOG('[' << m_dsp.getName() << "] HDI08 write TXM=" << HEXN(v,2));
			m_tx[TxIdxM] = v;
			break;
		case Register::HdiTXL:
//			LOG('[' << m_dsp.getName() << "] HDI08 write TXL=" << HEXN(v,2));
			m_tx[TxIdxL] = v;
			transferTxToDsp();
			break;
		}
	}

	// True if the LCD shows the firmware's idle screen, i.e. a slot readout: the mode plus its program /
	// performance ("Prog A000", "Perf A000", ...) or, on a Nova II, the arpeggiator pattern ("Arp V127")
	// - it lays its idle screen out differently and the mode/slot half does not land in this buffer.
	// The slot is NOT always A000: it comes from the global config, and a flash without a valid global
	// (an OS-only ROM the firmware is flashing from scratch, see novaRomBuild) boots into e.g. "Perf D127".
	// So match the shape - keyword, bank letter, 3 digits - instead of a fixed slot.
	bool Hdi08::isIdleScreen() const
	{
		constexpr const char* keywords[] = {"Prog ", "Perf ", "Arp "};

		const auto isDigit = [](const char _c) { return _c >= '0' && _c <= '9'; };

		for (const auto* keyword : keywords)
		{
			const auto len = std::strlen(keyword);

			for(size_t i=0; i+len+4 <= m_lcdContent.size(); ++i)
			{
				if(std::memcmp(&m_lcdContent[i], keyword, len))
					continue;

				const auto* slot = &m_lcdContent[i] + len;	// bank letter + 3 digits

				if(slot[0] < 'A' || slot[0] > 'Z')
					continue;
				if(!isDigit(slot[1]) || !isDigit(slot[2]) || !isDigit(slot[3]))
					continue;
				return true;
			}
		}
		return false;
	}

	void Hdi08::printLCD() const
	{
		if(m_dsp.getConfig().usage != DspUsage::Io)
			return;

		const std::string lineA = std::string(m_lcdContent.data(), m_lcdContent.size()>>1);
		const std::string lineB = std::string(m_lcdContent.data() + (m_lcdContent.size()>>1), m_lcdContent.size()>>1);
		LOG("LCD: '" << lineA << "' / '" << lineB << "'");

		// Send the LCD content to the editor, as a front panel frame. Internal, not Device: the synth sends no such MIDI,
		// so it must not reach a MIDI output (EMU-169).
		std::vector<synthLib::SMidiEvent> frames;
		synthLib::fp::sendLcdText(frames, Sysex::LcdColumns, 2, reinterpret_cast<const uint8_t*>(m_lcdContent.data()));
		for(const auto& ev : frames)
			m_dsp.getHardware().getMidi().writeToHost(ev);
	}

	void Hdi08::transferTxToDsp()
	{
		const dsp56k::TWord h = m_tx[TxIdxH];
		const dsp56k::TWord m = m_tx[TxIdxM];
		const dsp56k::TWord l = m_tx[TxIdxL];

		const dsp56k::TWord w = (h << 16) | (m << 8) | l;

		m_tx.fill(0);
		assert(!(m_icr & Hlend));

		if(m_lcdIndex < 0)
		{
			m_lcdIndex = 0;
		}
		else if(static_cast<uint32_t>(m_lcdIndex) < m_lcdContent.size())
		{
			char ch[3];
			ch[0] = static_cast<char>((w >> 16) & 0xff);
			ch[1] = static_cast<char>((w >> 8) & 0xff);
			ch[2] = static_cast<char>((w ) & 0xff);

			for (const char c : ch)
			{
				m_lcdContent[m_lcdIndex++] = c;

				if(m_lcdIndex >= static_cast<int32_t>(m_lcdContent.size()))
				{
					if(!m_dsp.getHardware().hasBooted() && isIdleScreen())
						m_dsp.getHardware().bootFinished();
					printLCD();
					break;
				}
			}
		}
//		LOG("TX2DSP: " << HEX(w));
		m_txCallback(w);
		// No wait here, and the queue never blocks the H8: if the DSP's RX is momentarily full the word waits
		// in the queue (dsp56k::HDI08Queue) and is delivered when the DSP next makes room (readRxCallback
		// pump). Previously the H8 was parked until the DSP had drained its RX after *every single word* -
		// and while the H8 is parked its emulated clock stops while the audio keeps advancing, so each
		// round-trip pushed the note later by however much audio slipped past - milliseconds, and
		// scheduling-dependent. On a chord every note paid its own round-trips one after another, which is
		// what made chords audibly strummed.
	}

	void Hdi08::transferHf01ToDsp()
	{
		const auto hf01 = m_icr & (IcrBits::Hf0 | IcrBits::Hf1);

		if(hf01 == m_hf01)
			return;

		m_hf01 = static_cast<uint8_t>(hf01);
		
		const auto hf0 = static_cast<uint8_t>((hf01 & IcrBits::Hf0) ? 1 : 0);
		const auto hf1 = static_cast<uint8_t>((hf01 & IcrBits::Hf1) ? 1 : 0);

		// Flag DELIVERY is per-DSP. While a DSP still runs its ROM bootstrap loader it reads HF0/HF1 directly,
		// so the flags go through the pending latch. Once it is running its firmware they must travel in the
		// HDI08 queue, ordered with the data words (m_txCallback) - otherwise the running firmware sees the
		// flag move out of step with its data and desyncs. The IO DSP boots first and drives the LCD, so a
		// desync there shows up as the LCD freezing and the H8 stuck in its command dispatcher chewing garbage.
		if(!m_dsp.hasBooted())
		{
			m_dsp.getDspHdi08().setPendingHostFlags01(hf01);
		}
		else
		{
			if(hf01 & IcrBits::Hf0)
				m_lcdIndex = -1;
			m_dsp.getHostQueue().writeHostFlags(hf0, hf1);
		}

		// HF3 WAIT is gated on the WHOLE machine still booting (independent of the per-DSP mechanism above).
		// While booting, the firmware announces each address with HF0 and then polls the ISR for HF3 ("DSP
		// ready for the address") in a software delay loop - we only pre-satisfy HF3 once the machine is up.
		// Wait for the DSP's real HF3 here so that poll passes on its first read and never enters the delay.
		// Real flag -> no HOSTDMA corruption. The DSP cannot stall on its audio meanwhile: while booting, its
		// audio interfaces run on their own (Dsp::runFree). exec() keeps the queued flag/data moving toward the
		// DSP while we wait.
		if(!m_dsp.getHardware().hasBooted() && (hf01 & IcrBits::Hf0))
		{
			updateIsrFromDsp();
			while(!(m_isr & IsrBits::Hf3) && !m_dsp.getHardware().isBeingDestroyed() && !m_dsp.getHardware().hasBootTimedOut())
			{
				m_dsp.getHostQueue().exec();
				std::this_thread::yield();
				updateIsrFromDsp();
			}
		}
	}

	void Hdi08::transferRxDspToUc()
	{
		auto& hdi08 = m_dsp.getDspHdi08();

		while(hdi08.hasTX())
		{
			const auto tx = hdi08.readTX();
			m_rxBuffer.push_back(tx);
//			LOG("HOTX: " << HEX(tx));
		}
	}

	void Hdi08::updateIsrFromDsp()
	{
		constexpr uint8_t clearMask = IsrBits::Rxdf | IsrBits::Txde | IsrBits::Trdy | IsrBits::Hf2 | IsrBits::Hf3;
		m_isr &= ~clearMask;

		const auto& dspHdi = m_dsp.getDspHdi08();

		const auto hf23 = dspHdi.readControlRegister() & (IsrBits::Hf2 | IsrBits::Hf3);

		m_isr |= hf23;

		// TXDE ("the DSP is ready for the next word") and TRDY are always true here: the DSP's RX is an 8192
		// word ring, so there is effectively always room to write. Reporting them unconditionally also handles
		// the UC firmware bug this used to block for - a spinloop waits for TXDE and, if it is not set on the
		// first read, reuses E0 as its countdown, which the calling code needs too and so corrupts the UC
		// state. Answering TXDE straight away satisfies that spinloop on its first poll, and does it without
		// parking the H8 on the DSP: the firmware polls the ISR constantly, and each park cost a thread
		// round-trip during which the H8's clock stopped while the audio ran on, smearing note timing.
		m_isr |= Txde;
		m_isr |= Trdy;

		// HF3 ("the DSP is ready to receive the address") is what the UC firmware polls for, after it sets HF0 to
		// announce an address, before it sends it. Report HF3 set for the duration of that HF0 window so the poll
		// exits on its first read. Answering with the DSP's *real* HF3 instead turns the poll into a spin in real
		// H8 cycles while the DSP thread catches up on its own core - and because the MIDI receive UART is clocked
		// by those same H8 cycles (see Midi::tick, one byte / 5120 cycles), the spin shifts bytes into the UART
		// the busy firmware never reads, overrunning it and corrupting a bulk sysex restore ("Incoming Sysex
		// Message - Data Error", scheduling-dependent - only some instances of a multi-instance load hit it). The
		// old blocking waitForDsp hid this by freezing the H8 clock - and the MIDI feed with it - during the wait.
		//
		// Two guards, both required:
		//  - getHardware().hasBooted() (whole system booted), NOT the per-DSP hasBooted(): the DSPs boot one at a
		//    time, and a DSP finishes before the H8 has bootstrapped the rest. Forcing that DSP's HF3 mid-boot
		//    corrupts the still-running HOSTDMA handshake and the boot deadlocks (observed: only the first DSP's
		//    thread ever comes up, the audio ring stalls, the H8/uc thread never spins up).
		//  - only inside the HF0 announce window: outside it the DSP's real (already-cleared) HF3 must show
		//    through, matching the old wait which only ever pre-satisfied HF3 at the announce, so any firmware
		//    step that waits for HF3 to clear again still sees it clear.
		if(m_dsp.getHardware().hasBooted() && (m_hf01 & IcrBits::Hf0))
			m_isr |= IsrBits::Hf3;

		// RXDF must cover BOTH stages of the receive path, not just the DSP's TX FIFO. transferRxDspToUc()
		// drains the whole FIFO into m_rxBuffer while the firmware consumes exactly one word per TXH/TXM/TXL
		// triple, so whenever the DSP pushed more than one word before the UC read, the surplus sits in
		// m_rxBuffer with the DSP FIFO already empty. Reporting RXDF from hasTX() alone then says "nothing to
		// receive" while a reply is in fact pending, and the firmware's reply wait (ISR bit 0)
		// spins forever. Real hardware has only one stage, so this is the faithful
		// reading: the receive path holds a word the host has not read yet.
		if(dspHdi.hasTX() || !m_rxBuffer.empty())
		{
			m_isr |= Rxdf;
		}
	}

	dsp56k::TWord Hdi08::readRX()
	{
		// Deliberately does NOT drain the DSP here - the caller does that once, on the first byte of the
		// read sequence (TXH, this firmware is big-endian). A 24-bit RX word is read as three separate byte
		// accesses, so draining on each one lets a concurrently running DSP deliver a word mid-sequence: the
		// H byte returns 0 from an empty buffer and M/L then return the new word's bytes - a torn read. With
		// the drain only at TXH, front() cannot change between the three reads (the DSP thread only appends),
		// and an empty buffer at TXH stays empty, so all three bytes read 0 together.
		// Same defect and same fix as mc68k::Hdi08 (mc68k 0d5dbaf).
		if(m_rxBuffer.empty())
		{
			LOG("Read RX: No data from DSP");
			return 0;
		}
		return m_rxBuffer.front();
	}

	void Hdi08::popRX()
	{
		if(!m_rxBuffer.empty())
			m_rxBuffer.pop_front();
	}

	void Hdi08::initDspCallbacks()
	{
		auto& dspHdi = m_dsp.getDspHdi08();
		dspHdi.setReadRxCallback([this]
		{
			// The DSP just popped a word from its RX, so there is room now: drain the next queued words into
			// it. Fires on the DSP thread after the pop completes (see HDI08::readRX), so pushing back into
			// the same RX here is sequential and safe.
			m_dsp.getHostQueue().exec();
		});
		dspHdi.setHostStateChangedCallback([this]
		{
			// The DSP just read its status register and consumed a pending host-flag change: pump so the next
			// queued flag is latched now. This is what advances a flag PULSE - the queue holds each flag until
			// the DSP has observed the previous one, and this is the event that says "observed". Pumping here
			// (event-driven, on the DSP's own read) is why no periodic/polling pump is needed.
			m_dsp.getHostQueue().exec();
		});
	}
}
