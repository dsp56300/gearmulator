#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "baseLib/binarystream.h"

namespace pluginLib
{
	// A discrete hardware time control synchronized to host quarter-note tempo.
	// Mapping tables are supplied by the device, in milliseconds, at construction.
	class TempoSync
	{
	public:
		struct Division { const char* name; double beats; };
		inline static constexpr std::array<Division, 21> Divisions{{
			{"1/64 triplet", 1.0 / 24}, {"1/64", 1.0 / 16}, {"1/64 dotted", 3.0 / 32},
			{"1/32 triplet", 1.0 / 12}, {"1/32", 1.0 / 8}, {"1/32 dotted", 3.0 / 16},
			{"1/16 triplet", 1.0 / 6}, {"1/16", 1.0 / 4}, {"1/16 dotted", 3.0 / 8},
			{"1/8 triplet", 1.0 / 3}, {"1/8", 1.0 / 2}, {"1/8 dotted", 3.0 / 4},
			{"1/4 triplet", 2.0 / 3}, {"1/4", 1}, {"1/4 dotted", 1.5},
			{"1/2 triplet", 4.0 / 3}, {"1/2", 2}, {"1/2 dotted", 3},
			{"1/1 triplet", 8.0 / 3}, {"1/1", 4}, {"1/1 dotted", 6}
		}};
		struct Control
		{
			uint8_t parameter;
			std::string name;
			std::vector<double> milliseconds;
			std::function<void(int)> apply;
			std::function<bool()> enabled;
			std::atomic<uint8_t> division{0}; // 0 = free, otherwise index + 1
		};

		void add(uint8_t _parameter, std::string _name, std::vector<double> _times)
		{
			auto control = std::make_unique<Control>();
			control->parameter = _parameter;
			control->name = std::move(_name);
			control->milliseconds = std::move(_times);
			m_controls.push_back(std::move(control));
		}
		const auto& controls() const { return m_controls; }
		Control* find(uint8_t _parameter) const
		{
			for (const auto& control : m_controls)
				if (control->parameter == _parameter)
					return control.get();
			return nullptr;
		}
		void select(uint8_t _parameter, uint8_t _division)
		{
			std::lock_guard lock(m_mutex);
			if (auto* control = find(_parameter))
				control->division = _division <= Divisions.size() ? _division : 0;
		}
		void clear()
		{
			std::lock_guard lock(m_mutex);
			for (const auto& control : m_controls)
				control->division = 0;
		}
		double bpm() const { return m_bpm; }
		bool available(const Control& _control) const { return !_control.enabled || _control.enabled(); }
		double target(uint8_t _division) const { return 60000.0 / bpm() * Divisions[_division - 1].beats; }
		bool inRange(const Control& _control, uint8_t _division) const
		{
			const double time = target(_division);
			double low = INFINITY, high = 0;
			for (double value : _control.milliseconds)
				if (std::isfinite(value) && value >= 0)
				{
					low = std::min(low, value);
					high = std::max(high, value);
				}
			return time >= low && time <= high;
		}
		static int nearest(const Control& _control, double _time)
		{
			int best = -1;
			double error = INFINITY;
			for (size_t i = 0; i < _control.milliseconds.size(); ++i)
			{
				const double value = _control.milliseconds[i];
				const double next = std::abs(value - _time);
				if (value >= 0 && std::isfinite(value) && next < error)
				{
					error = next;
					best = int(i);
				}
			}
			return best;
		}
		void process(double _bpm)
		{
			if (std::isfinite(_bpm) && _bpm > 0)
				m_bpm = _bpm;
			// UI selection must not stall rendering. Retry on the next host block.
			std::unique_lock lock(m_mutex, std::try_to_lock);
			if (!lock.owns_lock())
				return;
			for (const auto& control : m_controls)
			{
				const uint8_t division = control->division;
				if (!division || !control->apply || !available(*control))
					continue;
				const int value = nearest(*control, target(division));
				if (value >= 0)
					control->apply(value);
			}
		}
		void save(baseLib::BinaryStream& _stream) const
		{
			baseLib::ChunkWriter chunk(_stream, "TMSY", 1);
			_stream.write(uint8_t(m_controls.size()));
			for (const auto& control : m_controls)
			{
				_stream.write(control->parameter);
				_stream.write(control->division.load());
			}
		}
		void load(baseLib::ChunkReader& _reader)
		{
			clear(); // old states have free-running knobs
			_reader.add("TMSY", 1, [this](baseLib::BinaryStream& _stream, uint32_t)
			{
				const auto count = _stream.read<uint8_t>();
				for (unsigned i = 0; i < count; ++i)
				{
					const auto parameter = _stream.read<uint8_t>();
					select(parameter, _stream.read<uint8_t>());
				}
			});
		}

	private:
		std::vector<std::unique_ptr<Control>> m_controls;
		std::atomic<double> m_bpm{120};
		std::mutex m_mutex;
	};
}
