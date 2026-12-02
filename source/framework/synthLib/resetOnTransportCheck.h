#pragma once

// For the tests of devices that reset on play, see Device::canResetOnTransport(). Plays the way a user does: input
// while the host plays, a stop, a while stopped, then play again with no input. The tail of the input has to ring on
// through the stop and to be gone after the play. Header only, for test targets.

#include "device.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <vector>

namespace synthLib::resetOnTransportCheck
{
	// a sine with a noise burst at the start, to fill the reverbs and delays
	inline float signal(const size_t _i, const float _samplerate)
	{
		const auto t = static_cast<double>(_i) / _samplerate;
		auto v = 0.25 * std::sin(2.0 * 3.14159265358979 * 330.0 * t);
		if (_i < static_cast<size_t>(_samplerate * 0.05f))
		{
			uint32_t x = static_cast<uint32_t>(_i) * 2654435761u + 1u;
			x ^= x >> 13; x *= 0x5bd1e995u; x ^= x >> 15;
			v += 0.5 * (static_cast<double>(x & 0xffff) / 32768.0 - 1.0);
		}
		return static_cast<float>(v);
	}

	struct Run
	{
		float peak = 0.0f;		// from _skip on
		double firstBlockMs = 0.0;	// wall clock time of the first block
		std::vector<float> left, right;	// the first _record samples
	};

	// the largest step from one sample to the next in _a, starting with the step from _before to its first sample
	inline float largestStep(const float _before, const std::vector<float>& _a)
	{
		float step = 0.0f;
		float last = _before;
		for (const auto v : _a)
		{
			step = std::max(step, std::fabs(v - last));
			last = v;
		}
		return step;
	}

	// _samples in blocks of _blockSize as Plugin::process() hands them over: the host's transport in every block, a
	// discontinuity marker first in the first one when _marker. _input plays the signal, otherwise silence. _midi is
	// played at its offsets, counted from the start of the run
	inline Run run(Device& _device, const size_t _samples, const bool _playing, const bool _marker, const bool _input,
		const size_t _skip = 0, const std::vector<SMidiEvent>& _midi = {}, const size_t _blockSize = 256,
		const size_t _record = 0)
	{
		Run result;
		std::vector<float> in(_blockSize, 0.0f), l(_blockSize), r(_blockSize);
		std::vector<SMidiEvent> midiIn, midiOut;

		for (size_t pos = 0; pos < _samples; pos += _blockSize)
		{
			const auto size = std::min(_blockSize, _samples - pos);
			for (size_t i = 0; i < size; ++i)
				in[i] = _input ? signal(pos + i, _device.getSamplerate()) : 0.0f;

			midiIn.clear();
			if (_marker && pos == 0)
				midiIn.emplace_back(MidiEventSource::Internal).type = MidiEventType::TransportDiscontinuity;
			auto& transport = midiIn.emplace_back(MidiEventSource::Internal);
			transport.type = MidiEventType::HostTransport;
			transport.transport.isPlaying = _playing;
			for (const auto& e : _midi)
			{
				if (e.offset < pos || e.offset >= pos + size)
					continue;
				midiIn.push_back(e);
				midiIn.back().offset = static_cast<uint32_t>(e.offset - pos);
			}

			const TAudioInputs inputs = {in.data(), in.data(), nullptr, nullptr};
			TAudioOutputs outputs{};
			outputs[0] = l.data();
			outputs[1] = r.data();

			const auto start = std::chrono::steady_clock::now();
			_device.process(inputs, outputs, size, midiIn, midiOut);
			if (pos == 0)
				result.firstBlockMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();

			for (size_t i = 0; i < size; ++i)
			{
				if (pos + i >= _skip)
					result.peak = std::max({result.peak, std::fabs(l[i]), std::fabs(r[i])});
				if (pos + i < _record)
				{
					result.left.push_back(l[i]);
					result.right.push_back(r[i]);
				}
			}
		}
		return result;
	}

	struct Result
	{
		float idle = 0.0f;			// with no input and every tail died away
		float stopped = 0.0f;		// while stopped after the input: the tail rings on
		float played = 0.0f;		// after the play, past the fade of what played before
		float withoutReset = 0.0f;	// the same, with the reset off
		double resetMs = 0.0;		// wall clock time of the block that started playing
		float tailStep = 0.0f;		// the largest step from sample to sample in the stopped tail's last 10 ms
		float click = 0.0f;			// the largest one from there over the first 10 ms of the play
		float ownStep = 0.0f;		// the same with the reset off: the tail's own steps, where it changes fast

		// the tail rang on through the stop and is gone after the play, down to what the unit idles at or -48 dBFS:
		// what is left of a long feedback loop after the settle. A program without a tail, a chorus, has nothing to
		// cut. Where the tail is cut it does not click: no step much larger than the tail's own, before the play or
		// with it going on through it, or than -54 dBFS
		bool passed(const float _floor = 4e-3f) const
		{
			const auto quiet = std::max(2.0f * idle, _floor);
			return stopped >= played && played <= quiet && (withoutReset > 4.0f * played || withoutReset <= quiet) &&
				!clicks();
		}
		bool clicks() const { return click > std::max(3.0f * std::max(tailStep, ownStep), 2e-3f); }
	};

	// The device must be running (booted, its patch loaded). _input samples of input while playing, a stop, _stopped
	// samples stopped, then _render samples after a play
	inline Result check(Device& _device, const size_t _input, const size_t _stopped, const size_t _render)
	{
		const auto rate = static_cast<size_t>(_device.getSamplerate());
		const auto edge = rate / 100;
		const auto faded = rate * 3 / 100;	// Device::resetForPlay() fades the old output out over 20 ms
		const auto wasEnabled = _device.getResetOnTransport();
		Result result;

		run(_device, rate * 15, false, false, false);
		result.idle = run(_device, rate * 3, false, false, false).peak;

		auto playOnce = [&](const bool _reset, float& _click, Result* _edges)
		{
			_device.setResetOnTransport(_reset);
			run(_device, rate / 10, false, false, false);
			run(_device, _input, true, true, true);										// play, with input
			const auto stopped = run(_device, _stopped - edge, false, true, false);		// stop
			const auto last = run(_device, edge, false, false, false, 0, {}, 256, edge);
			auto played = run(_device, _render, true, true, false, faded, {}, 256, edge);	// play again
			_click = std::max(largestStep(last.left.back(), played.left), largestStep(last.right.back(), played.right));
			if (_edges)
			{
				_edges->stopped = std::max(stopped.peak, last.peak);
				_edges->tailStep = std::max(largestStep(last.left.front(), last.left), largestStep(last.right.front(), last.right));
			}
			return played;
		};

		const auto with = playOnce(true, result.click, &result);
		result.played = with.peak;
		result.resetMs = with.firstBlockMs;
		result.withoutReset = playOnce(false, result.ownStep, nullptr).peak;

		_device.setResetOnTransport(wasEnabled);
		return result;
	}

	struct Replays
	{
		float on = 0.0f, off = 0.0f;			// largest difference of the two plays
		float levelOn = 0.0f, levelOff = 0.0f;	// RMS of the plays
	};

	// Two plays of the same input, after stops of different lengths, so that a free running LFO would be elsewhere:
	// the largest difference of their outputs over _render samples past the fade, with the reset on and off. With it on
	// an LFO starts from the same phase on each play and the two come out alike. The levels show whether the reset left
	// the effect working: with it off they hold the tail of the play before, too
	inline Replays replays(Device& _device, const size_t _render)
	{
		const auto rate = static_cast<size_t>(_device.getSamplerate());
		const auto faded = rate * 3 / 100;
		const auto wasEnabled = _device.getResetOnTransport();

		auto measure = [&](const bool _reset, float& _difference, float& _level)
		{
			_device.setResetOnTransport(_reset);
			run(_device, rate, false, true, false);
			const auto a = run(_device, _render, true, true, true, 0, {}, 256, _render);
			run(_device, rate + rate * 37 / 100, false, true, false);
			const auto b = run(_device, _render, true, true, true, 0, {}, 256, _render);
			float d = 0.0f;
			double energy = 0.0;
			for (size_t i = faded; i < a.left.size(); ++i)
			{
				d = std::max({d, std::fabs(a.left[i] - b.left[i]), std::fabs(a.right[i] - b.right[i])});
				energy += a.left[i] * a.left[i] + a.right[i] * a.right[i] + b.left[i] * b.left[i] + b.right[i] * b.right[i];
			}
			_difference = d;
			_level = a.left.size() > faded ? static_cast<float>(std::sqrt(energy / (4.0 * (a.left.size() - faded)))) : 0.0f;
		};

		Replays result;
		measure(true, result.on, result.levelOn);
		measure(false, result.off, result.levelOff);
		_device.setResetOnTransport(wasEnabled);
		return result;
	}
}
