// Does the SN2 firmware honour MIDI running status on receive?
//
// The manual only documents running status for the *transmit* side (External Part MIDI Data Streams,
// OS2.0 manual p.156). MIDI 1.0 makes running status mandatory for receivers, but rather than assume,
// feed the emulated H8's UART raw bytes and listen: send one 0x90 status byte followed by bare
// note/velocity pairs. If running status is honoured every note sounds; if not, only the first does.
//
// Raw bytes reach the UART verbatim by riding in the sysex field - the rate limiter hands those to the
// H8 byte for byte (paced at the real 31250 baud) without interpreting them.

#include <iostream>
#include <string>
#include <cstdio>
#include <memory>
#include <vector>

#include "dsp56kEmu/types.h"

#include "novaLib/novahardware.h"
#include "novaLib/novamiditypes.h"

#include "synthLib/midiRunningStatus.h"
#include "synthLib/midiTypes.h"
#include "synthLib/wavWriter.h"

namespace
{
	std::string hex(const std::vector<uint8_t>& _b)
	{
		char buf[8];
		std::string r;
		for (const auto b : _b)
		{
			snprintf(buf, sizeof(buf), "%02X ", b);
			r += buf;
		}
		return r;
	}

	bool encode(const char* _what, const std::vector<uint8_t>& _in, const std::vector<uint8_t>& _expected, const bool _convertNoteOff)
	{
		synthLib::MidiRunningStatus rs;
		rs.setConvertNoteOff(_convertNoteOff);

		std::vector<uint8_t> out;
		for (const auto b : _in)
		{
			if (const auto o = rs.write(b))
				out.push_back(*o);
		}

		const bool ok = out == _expected;
		std::cout << (ok ? "  PASS  " : "  FAIL  ") << _what << '\n';
		std::cout << "          in  (" << _in.size() << "): " << hex(_in) << '\n';
		std::cout << "          out (" << out.size() << "): " << hex(out) << '\n';
		if (!ok)
			std::cout << "          exp (" << _expected.size() << "): " << hex(_expected) << '\n';
		return ok;
	}

	bool testEncoder()
	{
		std::cout << "=== MidiRunningStatus unit tests ===\n";
		bool ok = true;

		// Repeated status is dropped.
		ok &= encode("repeated note ons collapse to one status",
			{0x90,0x3C,0x64, 0x90,0x40,0x64, 0x90,0x43,0x64},
			{0x90,0x3C,0x64,       0x40,0x64,       0x43,0x64}, false);

		// A different status must be re-sent.
		ok &= encode("changing status is kept",
			{0x90,0x3C,0x64, 0xB0,0x07,0x64, 0x90,0x40,0x64},
			{0x90,0x3C,0x64, 0xB0,0x07,0x64, 0x90,0x40,0x64}, false);

		// Note off keeps its own status when conversion is off...
		ok &= encode("note off keeps 0x8n without conversion",
			{0x90,0x3C,0x64, 0x80,0x3C,0x40},
			{0x90,0x3C,0x64, 0x80,0x3C,0x40}, false);

		// ...and joins the note ons' running status when it is on.
		ok &= encode("note off -> note on vel 0 stays on running status",
			{0x90,0x3C,0x64, 0x80,0x3C,0x40},
			{0x90,0x3C,0x64,       0x3C,0x00}, true);

		// The full chord + release case this is all for: 4 notes on, 4 off = 24 bytes -> 9.
		ok &= encode("chord + release collapses to a single status",
			{0x90,0x3C,0x64, 0x90,0x40,0x64, 0x90,0x43,0x64, 0x90,0x47,0x64,
			 0x80,0x3C,0x40, 0x80,0x40,0x40, 0x80,0x43,0x40, 0x80,0x47,0x40},
			{0x90,0x3C,0x64,       0x40,0x64,       0x43,0x64,       0x47,0x64,
			       0x3C,0x00,       0x40,0x00,       0x43,0x00,       0x47,0x00}, true);

		// Incoming running status is understood too (bare pairs after one status).
		ok &= encode("incoming running status is preserved",
			{0x90,0x3C,0x64, 0x40,0x64, 0x43,0x64},
			{0x90,0x3C,0x64, 0x40,0x64, 0x43,0x64}, false);

		// Realtime may interleave and must not disturb running status.
		ok &= encode("realtime passes through without breaking the run",
			{0x90,0x3C,0x64, 0xF8, 0x90,0x40,0x64},
			{0x90,0x3C,0x64, 0xF8,       0x40,0x64}, false);

		// System common cancels running status: the next channel message needs its status again.
		ok &= encode("system common cancels running status",
			{0x90,0x3C,0x64, 0xF0,0x7D,0xF7, 0x90,0x40,0x64},
			{0x90,0x3C,0x64, 0xF0,0x7D,0xF7, 0x90,0x40,0x64}, false);

		std::cout << (ok ? "=== ALL ENCODER TESTS PASSED ===\n\n" : "=== ENCODER TESTS FAILED ===\n\n");
		return ok;
	}
}

int main()
{
	if (!testEncoder())
		return -1;

	const std::unique_ptr<nova::Hardware> hw(new nova::Hardware());

	if(!hw->isValid())
	{
		std::cout << "ROM not found\n";
		return -1;
	}

	constexpr uint32_t blockSize = 64;

	std::vector<dsp56k::TWord> stereo;
	stereo.resize(blockSize << 1);

	synthLib::AsyncWriter writer("nova_rs.wav", nova::g_samplerate, false);

	const auto render = [&](const double _seconds)
	{
		const auto blocks = static_cast<uint32_t>(_seconds * nova::g_samplerate / blockSize);

		for(uint32_t b = 0; b < blocks; ++b)
		{
			hw->processAudio(blockSize);

			std::vector<synthLib::SMidiEvent> discard;
			hw->getMidi().readMidi(discard);

			auto& outs = hw->getAudioOutputs();

			for(size_t i = 0; i < blockSize; ++i)
			{
				stereo[(i << 1)    ] = 0;
				stereo[(i << 1) + 1] = 0;

				for(size_t o = 0; o < outs.size(); o += 2)
				{
					stereo[(i << 1)    ] += outs[o + 0][i];
					stereo[(i << 1) + 1] += outs[o + 1][i];
				}
			}

			writer.append([&](std::vector<dsp56k::TWord>& _wavOut)
			{
				_wavOut.insert(_wavOut.end(), stereo.begin(), stereo.end());
			});
		}
	};

	const auto sendRaw = [&](const std::initializer_list<uint8_t> _bytes)
	{
		synthLib::SMidiEvent e;
		e.sysex.insert(e.sysex.end(), _bytes.begin(), _bytes.end());	// delivered to the UART verbatim
		hw->getMidi().writeMidi(e);
	};

	std::cout << "booting...\n";
	render(10.0);
	std::cout << "boot done, starting running-status probe\n";

	// Note 1 - control, full status. Also establishes 0x90 as the running status.
	std::cout << "note 1: FULL status    90 3C 64\n";
	sendRaw({0x90, 0x3C, 0x64});
	render(0.7);
	sendRaw({0x90, 0x3C, 0x00});
	render(0.4);

	// Notes 2..4 - running status only: no status byte, just note/velocity pairs.
	std::cout << "note 2: RUNNING status    3E 64  (no status byte)\n";
	sendRaw({0x3E, 0x64});
	render(0.7);
	sendRaw({0x3E, 0x00});
	render(0.4);

	std::cout << "note 3: RUNNING status    41 64  (no status byte)\n";
	sendRaw({0x41, 0x64});
	render(0.7);
	sendRaw({0x41, 0x00});
	render(0.4);

	std::cout << "note 4: RUNNING status    43 64  (no status byte)\n";
	sendRaw({0x43, 0x64});
	render(0.7);
	sendRaw({0x43, 0x00});
	render(1.0);

	std::cout << "done, wrote nova_rs.wav  (expect 4 onsets if running status is honoured, 1 if not)\n";

	return 0;
}
