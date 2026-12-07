// MIDI events cross the DSP bridge as Command::Midi. The host's transport travels the same way, as a marker, so that the
// device on the server follows the host as a local one does
#include "commands.h"

#include "baseLib/binarystream.h"
#include "baseLib/os.h"

#include "synthLib/midiTypes.h"

#include <cstdio>
#include <cstdlib>

namespace
{
	using namespace synthLib;

	void expect(const bool _condition, const int _line)
	{
		if (_condition)
			return;
		std::fprintf(stderr, "bridgeLib_test: check in line %d failed\n", _line);
		std::abort();
	}

#define EXPECT(C) expect((C), __LINE__)

	bool sameTransport(const HostTransport& _a, const HostTransport& _b)
	{
		return _a.ppqPos == _b.ppqPos && _a.bpm == _b.bpm && _a.isPlaying == _b.isPlaying &&	// NOLINT(clang-diagnostic-float-equal)
			_a.hasPpqPosition == _b.hasPpqPosition;
	}

	bool same(const SMidiEvent& _a, const SMidiEvent& _b)
	{
		return _a.a == _b.a && _a.b == _b.b && _a.c == _b.c && _a.sysex == _b.sysex && _a.offset == _b.offset &&
			_a.source == _b.source && _a.replyTo == _b.replyTo && _a.type == _b.type && sameTransport(_a.transport, _b.transport);
	}
}

int main()
{
	baseLib::disableErrorDialogs();

	SMidiEvent note(MidiEventSource::Host, M_NOTEON | 3, 60, 100, 17);

	// the device's reply to a request of the editor, it has to come back as one
	SMidiEvent dump(MidiEventSource::Device);
	dump.sysex = {M_STARTOFSYSEX, 0x00, 0x20, 0x33, 0x01, M_ENDOFSYSEX};
	dump.offset = 4;
	dump.replyTo = MidiEventSource::Editor;

	SMidiEvent transport(MidiEventSource::Internal);
	transport.type = MidiEventType::HostTransport;
	transport.transport = {1234.5678901234, 97.5f, true, true};
	transport.offset = 300;

	baseLib::BinaryStream stream;
	bridgeLib::writeMidiEvent(stream, transport);
	bridgeLib::writeMidiEvent(stream, dump);
	bridgeLib::writeMidiEvent(stream, note);
	stream.setReadPos(0);

	// One event for all of them, as the receiver does it: nothing of one may stay in the next
	SMidiEvent received(MidiEventSource::Host);

	bridgeLib::readMidiEvent(stream, received);
	EXPECT(same(received, transport));

	bridgeLib::readMidiEvent(stream, received);
	EXPECT(same(received, dump));

	bridgeLib::readMidiEvent(stream, received);
	EXPECT(same(received, note));
	EXPECT(received.type == MidiEventType::Midi);

	// A device that needs more ROM files than its firmware gets them all, each with its name and hash (Jade)
	bridgeLib::DeviceCreateParams params;
	params.params.romName = "firmware.bin";
	params.params.romData = {1, 2, 3};
	params.params.customData = 0x80000000u;
	params.params.extraRoms = {{"wa.bin", {4, 5}, baseLib::MD5(std::vector<uint8_t>{4, 5})}, {"sr-jv80-01.bin", {}, {}}};

	baseLib::BinaryStream paramsStream;
	params.write(paramsStream);
	paramsStream.setReadPos(0);

	bridgeLib::DeviceCreateParams paramsReceived;
	paramsReceived.read(paramsStream);
	const auto& r = paramsReceived.params;
	EXPECT(r.romName == "firmware.bin" && r.romData == params.params.romData && r.customData == 0x80000000u);
	EXPECT(r.extraRoms.size() == 2);
	EXPECT(r.extraRoms[0].name == "wa.bin" && r.extraRoms[0].data == params.params.extraRoms[0].data &&
		r.extraRoms[0].hash == params.params.extraRoms[0].hash);
	EXPECT(r.extraRoms[1].name == "sr-jv80-01.bin" && r.extraRoms[1].data.empty());

	std::puts("bridgeLib_test: all passed");
	return 0;
}
