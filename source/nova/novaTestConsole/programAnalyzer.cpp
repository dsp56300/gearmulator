#include "programAnalyzer.h"

#include <cassert>
#include <fstream>
#include <iostream>

#include "dsp56kBase/logging.h"

#include "novaLib/novamidi.h"
#include "novaLib/novaparams.h"
#include "novaLib/novatypes.h"

namespace
{
	template<typename T>
	void checkPackedNRPN()
	{
		for (uint8_t p=0; p<128; ++p)
		{
			const auto pnrpn = static_cast<T>(p);

			bool found = false;

			for (uint32_t i=0; i<nova::getSingleParamCount(); ++i)
			{
				nova::Param param = nova::getSingleParam(i);

				if (!param.isOfType<T>())
					continue;

				if (param.getMin() <= p && p <= param.getMax())
				{
					found = true;
					break;
				}
			}

			if (!found)
				LOG("PackedNRPN " << static_cast<int>(p) << " not mapped to single: " << nova::toString(pnrpn));
		}
	}	
}

ProgramAnalyzer::ProgramAnalyzer(nova::Midi& _midi) : m_midi(_midi)
{
	m_params.reserve(nova::getSingleParamCount());
	for (uint32_t i = 0; i < nova::getSingleParamCount(); ++i)
		m_params.push_back(nova::getSingleParam(i));
	start();

	for (uint8_t cc=0; cc<128; ++cc)
	{
		const auto c = static_cast<nova::MidiController>(cc);

		bool found = false;

		for (uint32_t i=0; i<nova::getSingleParamCount(); ++i)
		{
			nova::Param p = nova::getSingleParam(i);

			if (p.cc == c)
			{
				found = true;
				break;
			}
		}

		if (!found)
			LOG("Midi controller " << static_cast<int>(cc) << " not mapped to single: " << nova::toString(c));
	}

	for (uint32_t n=0; n<0xffff; ++n)
	{
		const auto nrpn = static_cast<nova::NRPN>(n);
		const auto name = nova::toString(nrpn);

		if (name.empty())
			continue;

		bool found = false;

		for (uint32_t i=0; i<nova::getSingleParamCount(); ++i)
		{
			nova::Param p = nova::getSingleParam(i);

			if (p.nrpn == nrpn)
			{
				found = true;
				break;
			}
		}

		if (!found)
			LOG("NRPN " << static_cast<int>(nrpn) << " not mapped to single: " << name);
	}

	checkPackedNRPN<nova::PackedNRPN0>();
	checkPackedNRPN<nova::PackedNRPN1>();
	checkPackedNRPN<nova::PackedNRPN84>();
	checkPackedNRPN<nova::PackedNRPN100>();
	checkPackedNRPN<nova::PackedNRPN109>();
	checkPackedNRPN<nova::PackedNRPN110>();
	checkPackedNRPN<nova::PackedNRPN113>();
}

void ProgramAnalyzer::process(const uint32_t _samples)
{
	processMidiOut();

	const auto deltaTime = static_cast<float>(_samples) / static_cast<float>(nova::g_samplerate);

	m_timeout -= deltaTime;

	if (m_timeout <= 0)
	{
		sendParameterRequest();
	}
}

void ProgramAnalyzer::processMidiOut()
{
	m_midiOut.clear();
	m_midi.readMidi(m_midiOut);
	for (const auto& midiOut : m_midiOut)
		processMidiOut(midiOut);
}

void ProgramAnalyzer::processMidiOut(const synthLib::SMidiEvent& _event)
{
	const auto& sysex = _event.sysex;

	if (sysex.empty())
		return;

	switch (m_state)
	{
	case State::SendParameterA:
		if (readDump(m_dumpA, sysex))
		{
			m_state = State::SendParameterB;
			m_timeout = 0.5f;
		}
		break;

	case State::SendParameterB:
		if (readDump(m_dumpB, sysex))
		{
			m_dumpB.insert(m_dumpB.end(), sysex.begin(), sysex.end());

			const auto diffFound = compareDumps(m_dumpA, m_dumpB);

			if (!diffFound)
			{
				auto& p = m_params.front();
				const auto packed = p.isPackedNRPN();

				if (packed && m_paramValueA == p.getMin() && m_paramValueB == p.getMax())
					start((p.getMax() + p.getMax())>>1, ((p.getMax() + p.getMax())>>1) + 1);
				else if (!packed && m_paramValueA == p.getMin() && m_paramValueB == p.getMax())
					start(0, 1);
				else if (!packed && m_paramValueA == 0 && m_paramValueB == 1)
					start(63, 65);
				else if (!packed && m_paramValueA == 63 && m_paramValueB == 65)
					start(1, 2);
				else
				{
					m_notFoundParameters.insert(m_params.front().getName());
//					assert(false && "unable to find parameter");
					startNextParameter();
				}
			}
			else
			{
				startNextParameter();
			}
		}
		break;

	default:;
	}
}

bool ProgramAnalyzer::readDump(std::vector<unsigned char>& _dst, const std::vector<unsigned char>& _src)
{
	if(_src.size() == 296)
	{
		_dst = _src;
		return false;
	}

	if (_src.size() == 98)
	{
		if (_dst.size() == 296)
		{
			_dst.insert(_dst.end(), _src.begin(), _src.end());
			return true;
		}
	}
	else
	{
		assert(false && "unknown dump size");
	}

	return false;
}

bool ProgramAnalyzer::compareDumps(const std::vector<uint8_t>& _dumpA, const std::vector<uint8_t>& _dumpB)
{
	uint32_t diffsFound = 0;

	for (size_t i=0; i<_dumpA.size(); ++i)
	{
		if (_dumpA[i] == _dumpB[i])
			continue;

		std::cout << "First " << HEXN(_dumpA[i], 2) << 
			" != Second " << HEXN(_dumpB[i], 2) << 
			" at " << i << 
			", param " << m_params.front().getName() <<
			", min " << HEXN(m_params.front().getMin(), 2) << ", max " << HEXN(m_params.front().getMax(), 2) << '\n';

		++diffsFound;

		m_boundParameters[i].insert(m_params.front().getName());
	}

	if (!diffsFound)
		std::cout << "No differences found\n";

	std::cout << '\n';

	return diffsFound != 0;
}

void ProgramAnalyzer::setNextParameter()
{
	m_params.erase(m_params.begin());

	writeBoundParametersToFile();

	if (m_params.empty())
		return;
}

void ProgramAnalyzer::startNextParameter()
{
	setNextParameter();
	if (!m_params.empty())
		start();
	else
		exit(0);
}

void ProgramAnalyzer::start()
{
	start(m_params.front().getMin(), m_params.front().getMax());
}

void ProgramAnalyzer::start(const uint8_t _paramValueA, const uint8_t _paramValueB)
{
	m_dumpA.clear();
	m_dumpB.clear();

	m_paramValueA = _paramValueA;
	m_paramValueB = _paramValueB;

	m_state = State::SendParameterA;

	m_timeout = 0.5f;
}

void ProgramAnalyzer::sendParameterRequest()
{
	auto& p = m_params.front();

	const auto value = m_state == State::SendParameterA ? m_paramValueA : m_paramValueB;

	std::cout << "Sending " << p.getName() << " with value " << static_cast<int>(value) << " and requesting dump\n";

	std::vector<synthLib::SMidiEvent> events;

	p.toEvents(events, p.toParamValue(value));

	for (auto && event : events)
		m_midi.writeMidi(event);

	synthLib::SMidiEvent e;
	e.sysex = {0xf0, 0x00, 0x20, 0x29, 0x01, 0x24, 0x00, 0x03, 0xf7};	// request current program
	m_midi.writeMidi(e);

	m_timeout = 3;
}

void ProgramAnalyzer::writeBoundParametersToFile() const
{
	std::ofstream s("boundParameters.txt");

	s << "Offset Data Parameter\n";

	for (size_t i=0; i<m_boundParameters.size(); ++i)
	{
		auto& b = m_boundParameters[i];
		auto& v = m_dumpA[i];

		s << std::dec << std::setfill('0') << std::setw(3) << i << "    ";
		s << HEXN(v, 2) << "  ";

		for (const auto& value : b)
			s << ' ' << value;

		s << '\n';
	}

	s << '\n';

	s << "Unbound parameters\n\n";

	for (const auto& p : m_notFoundParameters)
		s << p << '\n';

	s.close();
}
