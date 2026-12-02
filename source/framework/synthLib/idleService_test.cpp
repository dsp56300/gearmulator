#include "device.h"
#include "plugin.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <functional>

namespace
{
	void check(bool _ok, const char* _message)
	{
		if (!_ok) { std::fprintf(stderr, "FAIL: %s\n", _message); std::exit(1); }
	}
	struct Device : synthLib::Device
	{
		Device() : synthLib::Device({}) {}
		float getSamplerate() const override { return 32000; }
		bool isValid() const override { return true; }
		bool getState(std::vector<uint8_t>&, synthLib::StateType) override { return true; }
		bool setState(const std::vector<uint8_t>&, synthLib::StateType) override { return true; }
		uint32_t getChannelCountIn() override { return 2; }
		uint32_t getChannelCountOut() override { return 2; }
		bool setDspClockPercent(uint32_t) override { return false; }
		uint32_t getDspClockPercent() const override { return 100; }
		uint64_t getDspClockHz() const override { return 8000000; }
		void readMidiOut(std::vector<synthLib::SMidiEvent>&) override {}
		bool sendMidi(const synthLib::SMidiEvent& _event, std::vector<synthLib::SMidiEvent>& _out) override
		{
			_out.push_back(_event);
			return true;
		}
		void processAudio(const synthLib::TAudioInputs&, const synthLib::TAudioOutputs&, size_t _count) override
		{
			check(active.fetch_add(1) == 0, "exclusive ownership of the emulation");
			entered = true;
			while (hold) std::this_thread::yield();
			frames += _count;
			if (onProcess) onProcess();
			--active;
		}
		std::atomic<bool> hold{false}, entered{false};
		std::atomic<int> active{0};
		size_t frames = 0;
		std::function<void()> onProcess;
	};
}

int main()
{
	Device device;
	synthLib::Plugin plugin(&device, {});
	plugin.setHostSamplerate(32000, 0);
	plugin.setBlockSize(64);
	plugin.setMidiClockEnabled(false);
	std::vector<synthLib::SMidiEvent> midi;
	synthLib::SMidiEvent edit(synthLib::MidiEventSource::Editor);
	edit.a = 0xb0; edit.b = 7; edit.c = 90;
	plugin.addMidiEvent(edit);
	check(plugin.serviceIdle(midi, [] { return false; }) == 0 && device.frames == 0,
		"offline rendering leaves device and queued edits untouched");
	const auto serviced = plugin.serviceIdle(midi);
	check(serviced > 0 && serviced <= 320, "idle call advances at most 10 ms");
	check(!midi.empty(), "idle UI edit receives device response");
	midi.clear();
	for (int i = 0; i < 40; ++i)
	{
		edit.c = uint8_t(i);
		plugin.addMidiEvent(edit);
	}
	// getState stages queued MIDI too; the idle bound must cover that backlog.
	std::vector<uint8_t> state;
	plugin.getState(state, synthLib::StateTypeGlobal);
	std::atomic<bool> permit{true};
	device.onProcess = [&] { permit = false; };
	check(plugin.serviceIdle(midi, [&] { return permit.load(); }) == 64 && midi.size() == 16,
		"idle slice bounds a previously staged MIDI backlog");
	permit = true;
	plugin.serviceIdle(midi, [&] { return permit.load(); });
	check(midi.size() == 32, "remaining edits survive to the next idle tick");
	permit = true;
	plugin.serviceIdle(midi, [&] { return permit.load(); });
	check(midi.size() == 40, "all queued edits eventually arrive");
	for (int i = 0; i < 40; ++i) check(midi[i].c == i, "idle edit order preserved");
	device.onProcess = {};
	float silence[64]{}, output[64]{};
	synthLib::TAudioInputs inputs{};
	synthLib::TAudioOutputs outputs{};
	inputs.fill(silence); outputs.fill(output);
	plugin.process(inputs, outputs, 64, 120, 0, false, false);
	check(plugin.serviceIdle(midi) == 0, "recent host callbacks suppress idle service");
	std::this_thread::sleep_for(std::chrono::milliseconds(110));
	check(plugin.serviceIdle(midi) > 0, "idle service resumes after grace interval");
	plugin.setBlockSize(8192); // 256 ms blocks: the old 100 ms timeout would advance between callbacks
	check(plugin.serviceIdle(midi) == 0, "configured long blocks extend the grace interval");
	plugin.setBlockSize(64);
	std::atomic<bool> allowed{true};
	device.onProcess = [&] { allowed = false; };
	check(plugin.serviceIdle(midi, [&] { return allowed.load(); }) == 64,
		"offline transition is checked between slices");
	device.onProcess = {};
	device.hold = true;
	device.entered = false;
	std::thread audio([&] { plugin.process(inputs, outputs, 64, 120, 0, false, false); });
	while (!device.entered) std::this_thread::yield();
	check(plugin.serviceIdle(midi) == 0, "idle service yields to an active audio callback");
	std::this_thread::sleep_for(std::chrono::milliseconds(110));
	device.hold = false;
	audio.join();
	check(plugin.serviceIdle(midi) == 0, "grace interval begins when a long callback finishes");

	std::vector<float> longInput(8192), longOutput(8192);
	inputs.fill(longInput.data()); outputs.fill(longOutput.data());
	plugin.process(inputs, outputs, 8192, 120, 0, false, false);
	std::this_thread::sleep_for(std::chrono::milliseconds(110));
	check(plugin.serviceIdle(midi) == 0, "actual oversized callbacks extend the grace interval");
	std::puts("Bounded idle service: PASS");
}
