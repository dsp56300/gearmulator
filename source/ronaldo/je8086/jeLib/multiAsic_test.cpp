// Checks that MultiAsic produces the same output with any number of threads, for both the JP-8000 (4 chips) and the
// JP-8080 (5 chips). It does not need a ROM: each chip runs a random program made of arithmetic and store
// instructions, and the first chip gets a new input value every frame. Also tests chips::FrameWorkers on its own.

#include "je8086devices.h"

#include <chrono>
#include <cstdio>
#include <thread>
#include <random>
#include <vector>

namespace
{
	using namespace jeLib::devices;

	// The same routes the boards use, see je8086.cpp
	const std::vector<GramRoute> g_keyboardRoutes = {{0, 1, 0x00, 0x04}, {1, 2, 0x00, 0x0a}, {2, 3, 0x00, 0x0e}, {2, 3, 0x20, 0x22}};
	const std::vector<GramRoute> g_rackRoutes = {{0, 1, 0x10, 0x16}, {1, 2, 0x00, 0x16}, {2, 3, 0x00, 0x16}, {3, 4, 0x00, 0x12}, {4, 0, 0x10, 0x12}};

	constexpr uint32_t Frames = 3000;

	// Returns every frame's output, plus a hash of every chip's GRAM after each frame
	template<typename TAsics> std::vector<int32_t> render(const std::vector<GramRoute>& _routes, const size_t _threads, uint64_t& _changes)
	{
		TAsics asics(_routes);
		asics.setThreads(_threads);

		std::mt19937 rng(1234);
		const uint8_t config[] = {0xaa, 0, 0x90, 0x54, 0xc7, 0, 0, 0};

		for (size_t i = 0; i < TAsics::Count; ++i)
		{
			asics.visit(i, [&](auto& _asic)
			{
				for (uint32_t j = 0; j < 8; ++j)
					_asic.hostWrite(0x2000 + j, config[j]);

				for (uint32_t c = 0; c < 2; ++c)
				{
					for (uint32_t pc = 0; pc < 768; ++pc)
					{
						// Arithmetic and store instructions, some of which read their operand from GRAM
						uint32_t word = ((pc % 32) * 4 << 16) | ((0x40 + rng() % 8) << 10) | ((rng() % 4) << 8) | (rng() % 256);
						if (pc % 7 == 3)
							word = ((pc % 32) * 4 << 16) | ((1 + rng() % 4) << 10) | ((rng() % 4) << 8) | (rng() % 256);
						_asic.writePMem32(static_cast<uint16_t>(c * 1024 + pc), word);
					}
				}
			});
		}

		std::vector<int32_t> result;
		uint32_t last = 0;
		uint64_t cycles = 0;
		std::mt19937 input(99);

		for (uint32_t f = 0; f < Frames; ++f)
		{
			asics.first().writeGRAM(static_cast<int32_t>(input() & 0xffffff) - 0x800000, 0x00);
			asics.first().writeGRAM(static_cast<int32_t>(input() & 0xffffff) - 0x800000, 0x10);

			cycles += TAsics::StepsPerFrame;
			asics.runForCycles(cycles, [&](const int32_t _left, const int32_t _right)
			{
				result.push_back(_left);
				result.push_back(_right);
			});

			// FNV-1a hash of every GRAM word of every chip
			uint32_t hash = 2166136261u;
			asics.forEach([&](const auto& _asic)
			{
				for (uint32_t i = 0; i < 256; ++i)
					hash = (hash ^ static_cast<uint32_t>(_asic.readGRAM(static_cast<uint8_t>(i)))) * 16777619u;
			});
			result.push_back(static_cast<int32_t>(hash));
			_changes += hash != last;
			last = hash;
		}
		return result;
	}

	template<typename TAsics> unsigned check(const char* _name, const std::vector<GramRoute>& _routes)
	{
		unsigned failures = 0;
		uint64_t changes = 0;
		const auto reference = render<TAsics>(_routes, 1, changes);

		// If GRAM never changes, the comparison below proves nothing
		if (changes < Frames / 2)
		{
			std::printf("%s: GRAM changes in %llu of %u frames, too few\n", _name, static_cast<unsigned long long>(changes), Frames);
			++failures;
		}

		for (size_t threads = 2; threads <= TAsics::Count; ++threads)
		{
			uint64_t unused = 0;
			if (render<TAsics>(_routes, threads, unused) != reference)
			{
				std::printf("%s: %zu threads differ from one\n", _name, threads);
				++failures;
			}
		}

		// Going back to one thread must remove the workers
		{
			TAsics asics(_routes);
			asics.setThreads(TAsics::Count);
			asics.setThreads(1);
			if (asics.threads() != 1)
			{
				std::printf("%s: setThreads(1) after %zu\n", _name, TAsics::Count);
				++failures;
			}
		}

		std::printf("%s: %zu chips, GRAM changes in %llu of %u frames, %u failures\n", _name, TAsics::Count,
			static_cast<unsigned long long>(changes), Frames, failures);
		return failures;
	}

	// Checks FrameWorkers on its own: every frame runs once per worker, the workers wake up after sleeping, and they
	// can be destroyed while asleep or spinning
	unsigned checkWorkers()
	{
		unsigned failures = 0;
		auto check = [&](const bool _value, const char* _message)
		{
			if (!_value)
			{
				std::printf("FrameWorkers: %s\n", _message);
				++failures;
			}
		};

		constexpr size_t Count = 3;

		// The workers write these during a frame. The test only reads them after finish() returns.
		std::array<uint64_t, Count> frames{};
		std::array<uint64_t, Count> sums{};
		uint64_t input = 0;

		{
			chips::FrameWorkers workers(Count, [&](const size_t _index)
			{
				++frames[_index];
				sums[_index] += input * (_index + 1);
			}, "test");

			check(workers.size() == Count, "worker count");

			uint64_t expected = 0;
			bool everyFrame = true;

			const auto frame = [&](const uint64_t _number)
			{
				input = _number;
				expected += _number;
				workers.start();
				workers.finish();
				for (size_t i = 0; i < Count; ++i)
					everyFrame &= frames[i] == _number && sums[i] == expected * (i + 1);
			};

			// Frames back to back, so the workers keep spinning
			uint64_t number = 0;
			while (number < 100000)
				frame(++number);
			check(everyFrame, "each worker runs each frame exactly once, and is done when finish() returns");

			// Frames with pauses, so the workers go to sleep and start() has to wake them
			everyFrame = true;
			for (int i = 0; i < 20; ++i)
			{
				std::this_thread::sleep_for(std::chrono::milliseconds(5));
				frame(++number);
				frame(++number);
			}
			check(everyFrame, "frames still run after the workers have gone to sleep");

			// Destroy the workers while they are asleep
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
		}

		{
			// Destroy the workers while they are spinning, without ever running a frame
			chips::FrameWorkers workers(Count, [](size_t) {}, "test");
		}

		std::printf("FrameWorkers: %u failures\n", failures);
		return failures;
	}
}

int main()
{
	unsigned failures = checkWorkers();
	failures += check<KeyboardAsics>("JP-8000", g_keyboardRoutes);
	failures += check<RackAsics>("JP-8080", g_rackRoutes);
	return failures ? 1 : 0;
}
