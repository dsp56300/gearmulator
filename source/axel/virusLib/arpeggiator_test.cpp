// virusLib::Arpeggiator turns Virus patches into synthLib::Arpeggiator settings, with the pattern table it reads from
// the firmware. A small fake firmware stands in for the real one here, which is not available to a test.
#include "arpeggiator.h"

#include "dsp56kEmu/memory.h"

#include "baseLib/os.h"

#include <cstdio>
#include <cstdlib>
#include <vector>

namespace
{
	using namespace virusLib;
	using namespace synthLib;

	void expect(const bool _condition, const int _line)
	{
		if (_condition)
			return;
		std::fprintf(stderr, "virusArpeggiator_test: check in line %d failed\n", _line);
		std::abort();
	}

#define EXPECT(C) expect((C), __LINE__)

	constexpr float g_samplerate = 48000.0f;
	constexpr uint64_t g_step = 6000;	// a sixteenth at 120 BPM

	// The parts of a firmware that virusLib::Arpeggiator looks at: the code that picks a pattern, the table, the steps
	void writeFirmware(dsp56k::Memory& _memory)
	{
		using namespace dsp56k;

		constexpr TWord code = 0x100;
		constexpr TWord table = 0x2000;

		const TWord pick[] = {0x56f400, table, 0x0110c2, 0x44f400, table + 63, 0x200045};
		for (TWord i = 0; i < std::size(pick); ++i)
			_memory.set(MemArea_P, code + i, pick[i]);

		TWord address = 0x3000;

		auto step = [&](const double _length, const double _duration, const TWord _velocity)
		{
			_memory.set(MemArea_X, address++, static_cast<TWord>(_length * 65536.0));
			_memory.set(MemArea_X, address++, static_cast<TWord>(_duration * 65536.0));
			_memory.set(MemArea_X, address++, _velocity << 16);
		};

		for (TWord p = 0; p < 64; ++p)
		{
			_memory.set(MemArea_X, table + p, address);

			// Pattern 1: half a step at velocity 100, then a whole one at 127. Every other: a quarter step at 100. The TI
			// does not read 0, the patch has its own
			if (p == 1)
			{
				step(0.5, 1.0, 100);
				step(1.0, 1.0, 127);
			}
			else
			{
				step(0.25, 1.0, 100);
			}

			_memory.set(MemArea_X, address++, 0xff0000);
		}
	}

	ROMFile::TPreset patch(const uint8_t _pattern)
	{
		ROMFile::TPreset p{};
		p[128 + 1] = 1;		// Arp Mode Up, where the TI keeps it
		p[128 + 2] = _pattern;
		p[128 + 5] = 64;	// Note Length, 100%
		p[128 + 16] = 57;	// Clock Tempo, 120 BPM
		p[128 + 17] = 4;	// Arp Clock, 1/16
		return p;
	}

	struct Note
	{
		uint64_t time;
		bool on;
		uint8_t velocity;

		bool operator == (const Note& _n) const { return time == _n.time && on == _n.on && velocity == _n.velocity; }
	};

	Note on(const uint64_t _time, const uint8_t _velocity) { return {_time, true, _velocity}; }
	Note off(const uint64_t _time) { return {_time, false, 64}; }

	// Holds middle C on channel 4, where the patch plays
	std::vector<Note> play(virusLib::Arpeggiator _arp, const ROMFile::TPreset& _patch, const uint64_t _samples)
	{
		std::array<const ROMFile::TPreset*, 16> singles{};
		singles[3] = &_patch;

		std::vector<Note> notes;
		double ppq = 0.0;

		for (uint64_t t = 0; t < _samples; t += 512)
		{
			std::vector<SMidiEvent> in, out;

			SMidiEvent transport(MidiEventSource::Internal);
			transport.type = MidiEventType::HostTransport;
			transport.transport = {ppq, 120.0f, true, true};
			in.push_back(transport);

			if (t == 0)
				in.emplace_back(MidiEventSource::Host, M_NOTEON | 3, 60, 90, 0);

			_arp.process(singles, in, out, 512, g_samplerate);

			for (const auto& e : out)
			{
				EXPECT((e.a & 0x0f) == 3 && e.b == 60);
				notes.push_back({t + e.offset, (e.a & 0xf0) == M_NOTEON, e.c});
			}

			ppq += 512 * 2.0 / g_samplerate;
		}
		return notes;
	}
}

int main()
{
	baseLib::disableErrorDialogs();

	dsp56k::DefaultMemoryValidator validator;
	dsp56k::Memory memory(validator, 0x10000);
	writeFirmware(memory);

	virusLib::Arpeggiator arp;
	EXPECT(arp.readPatterns(memory, DeviceModel::TI));

	// The key's velocity is moved by the step's, 100 being no change. The second step is legato
	EXPECT(play(arp, patch(1), 2 * g_step + 1) == std::vector<Note>({on(0, 90), off(3000), on(6000, 117), off(12000), on(12000, 90)}));

	// Note Length scales every step, but never past the next one. The firmware rounds to its ticks of 1/192 note: half
	// a step at 127/64 is 11.9 of the 12 ticks of a step, so 12
	auto longer = patch(1);
	longer[128 + 5] = 127;
	EXPECT(play(arp, longer, 2 * g_step + 1) == std::vector<Note>({on(0, 90), off(6000), on(6000, 117), off(12000), on(12000, 90)}));

	// The shortest note is one tick, 500 samples here
	auto shortest = patch(1);
	shortest[128 + 5] = 0;
	EXPECT(play(arp, shortest, g_step + 1000) == std::vector<Note>({on(0, 90), off(500), on(6000, 117), off(6500)}));

	// Swing goes into the ticks of every step, a half rounded to even as the firmware does: with 32, a pair of steps is
	// 13.5 and 10.5 ticks, so 14 and 10
	auto swing = patch(1);
	swing[128 + 6] = 32;
	EXPECT(play(arp, swing, 2 * g_step + 1) == std::vector<Note>({on(0, 90), off(3000), on(7000, 117), off(12000), on(12000, 90)}));

	// The patch's own pattern, four steps of which the first and the third play. The rest after each belongs to it:
	// the length is a share of two steps
	auto own = patch(0);
	own[256 + 127] = 3;
	const uint8_t steps[] = {64, 100, 1,  0, 0, 0,  32, 110, 1,  0, 0, 0};
	std::copy(std::begin(steps), std::end(steps), own.begin() + 384);
	EXPECT(play(arp, own, 4 * g_step + 1) == std::vector<Note>({on(0, 90), off(6000), on(12000, 100), off(15000), on(24000, 90)}));

	// Arp Clock 1/12 makes a step a third of a quarter
	auto triplets = patch(2);
	triplets[128 + 17] = 13;
	EXPECT(play(arp, triplets, 8001) == std::vector<Note>({on(0, 90), off(2000), on(8000, 90)}));

	// Without Arp Mode the note goes to the device as it is
	auto none = patch(1);
	none[128 + 1] = 0;
	EXPECT(play(arp, none, g_step).empty());

	// Since version 12 of its patches, the TI keeps Arp Mode at page B 15 and no longer looks at 1. The A, B and C have
	// only 1 (BUG-10631)
	auto d2 = patch(1);
	d2[0] = 12;
	d2[128 + 1] = 0;
	d2[128 + 15] = 1;
	EXPECT(play(arp, d2, 2 * g_step + 1) == play(arp, patch(1), 2 * g_step + 1));
	d2[128 + 1] = 1;
	d2[128 + 15] = 0;
	EXPECT(play(arp, d2, g_step).empty());
	EXPECT(virusLib::Arpeggiator::getArpMode(d2, false) == 1);

	// The A, B and C have no pattern of the patch's own: 0 is the first preset one
	virusLib::Arpeggiator c;
	EXPECT(c.readPatterns(memory, DeviceModel::C));
	EXPECT(play(c, patch(0), g_step + 1) == std::vector<Note>({on(0, 90), off(1500), on(6000, 90)}));

	// The A plays pattern 1 whatever the patch says about Pattern, Note Length and Swing, and counts a tick for every
	// unit of Arp Clock: 1/16 plays eighths
	virusLib::Arpeggiator a;
	EXPECT(a.readPatterns(memory, DeviceModel::A));
	auto eighths = patch(5);
	eighths[128 + 5] = 0;
	eighths[128 + 6] = 32;
	EXPECT(play(a, eighths, 4 * g_step + 1) == std::vector<Note>({on(0, 90), off(6000), on(12000, 117), off(24000), on(24000, 90)}));

	// And it rounds a half tick up: with Arp Clock 3/128 (7) a step is 9 ticks, half of it 4.5, so 5
	auto nine = eighths;
	nine[128 + 17] = 7;
	EXPECT(play(a, nine, 4501) == std::vector<Note>({on(0, 90), off(2500), on(4500, 117)}));

	// No pattern table, no arpeggiator: the firmware has to keep its own
	dsp56k::Memory empty(validator, 0x10000);
	virusLib::Arpeggiator nothing;
	EXPECT(!nothing.readPatterns(empty, DeviceModel::TI));
	EXPECT(!nothing.isValid());

	// A patch that takes Arp Input or modulates the arpeggiator keeps the firmware's: in slot 4 as the source, Swing as
	// the destination of LFO 1, Pattern as the second destination of slot 1, which only the TI has, on page 6E
	EXPECT(!virusLib::Arpeggiator::needsFirmware(patch(1), true));
	auto arpInput = patch(1);
	arpInput[128 + 103] = 28;
	EXPECT(virusLib::Arpeggiator::needsFirmware(arpInput, true));
	auto swingByLfo = patch(1);
	swingByLfo[128 + 79] = 115;
	EXPECT(virusLib::Arpeggiator::needsFirmware(swingByLfo, false));
	auto patternTI = patch(1);
	patternTI[256 + 90] = 116;
	EXPECT(virusLib::Arpeggiator::needsFirmware(patternTI, true));
	EXPECT(!virusLib::Arpeggiator::needsFirmware(patternTI, false));

	std::puts("virusArpeggiator_test: all passed");
	return 0;
}
