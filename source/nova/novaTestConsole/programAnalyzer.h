#pragma once

#include <array>
#include <cstdint>
#include <set>
#include <vector>

#include "novaLib/novaparam.h"

namespace nova
{
	class Midi;
}

class ProgramAnalyzer
{
public:
	enum class State : uint8_t
	{
		SendParameterA,
		SendParameterB,
	};

	explicit ProgramAnalyzer(nova::Midi& _midi);

	void process(uint32_t _samples);

private:
	void processMidiOut();
	void processMidiOut(const synthLib::SMidiEvent& _event);
	static bool readDump(std::vector<unsigned char>& _dst, const std::vector<unsigned char>& _src);
	bool compareDumps(const std::vector<uint8_t>& _dumpA, const std::vector<uint8_t>& _dumpB);
	void setNextParameter();
	void startNextParameter();
	void start();
	void start(uint8_t _paramValueA, uint8_t _paramValueB);
	void sendParameterRequest();
	void writeBoundParametersToFile() const;

	nova::Midi& m_midi;
	std::vector<synthLib::SMidiEvent> m_midiOut;

	State m_state = State::SendParameterA;
	std::vector<nova::Param> m_params;
	std::vector<uint8_t> m_dumpA, m_dumpB;
	float m_timeout = 0;
	uint8_t m_paramValueA = 0;
	uint8_t m_paramValueB = 0;
	std::array<std::set<std::string>, 296 + 98> m_boundParameters;
	std::set<std::string> m_notFoundParameters;
};
