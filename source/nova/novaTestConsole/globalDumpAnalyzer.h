#pragma once

#include <array>
#include <cstdint>
#include <fstream>
#include <string>
#include <vector>

#include "novaLib/novaparam.h"
#include "novaLib/novamiditypes.h"
#include "synthLib/midiTypes.h"

namespace nova { class Midi; }

class GlobalDumpAnalyzer
{
public:
	explicit GlobalDumpAnalyzer(nova::Midi& _midi);

	// Call every audio block. Returns false when done.
	bool process(uint32_t _samples);

private:
	enum class State
	{
		WaitForBoot,
		RequestBaseline,
		WaitBaseline,
		SendValueA,
		RequestDumpA,
		WaitDumpA,
		SendValueB,
		RequestDumpB,
		WaitDumpB,
		CompareDumps,
		Done
	};

	void sendGlobalRequest();
	void sendNRPN(uint8_t _nrpnMsb, uint8_t _nrpnLsb, uint8_t _value);
	void sendCC(uint8_t _cc, uint8_t _value);
	bool collectDumps(std::vector<uint8_t>& _main, std::vector<uint8_t>& _ext);
	void advanceParam();
	void writeResults() const;
	static void diffDumps(const std::vector<uint8_t>& _a, const std::vector<uint8_t>& _b,
		const std::string& _prefix, std::vector<std::pair<size_t, std::pair<uint8_t, uint8_t>>>& _diffs);

	nova::Midi& m_midi;
	State m_state = State::WaitForBoot;
	float m_timeout = 0;

	std::vector<nova::Param> m_params;
	size_t m_paramIndex = 0;
	uint8_t m_valueA = 0;
	uint8_t m_valueB = 127;

	std::vector<uint8_t> m_baselineMain;
	std::vector<uint8_t> m_baselineExt;
	std::vector<uint8_t> m_dumpAMain;
	std::vector<uint8_t> m_dumpAExt;
	std::vector<uint8_t> m_dumpBMain;
	std::vector<uint8_t> m_dumpBExt;

	struct ParamResult
	{
		std::string name;
		uint8_t valueA;
		uint8_t valueB;
		std::vector<std::pair<size_t, std::pair<uint8_t, uint8_t>>> mainDiffs;  // main dump (0x0F)
		std::vector<std::pair<size_t, std::pair<uint8_t, uint8_t>>> extDiffs;   // extended dump (0x15)
	};
	std::vector<ParamResult> m_results;
};
