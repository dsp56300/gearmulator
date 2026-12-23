#include "globalDumpAnalyzer.h"

#include <algorithm>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>

#include "novaLib/novamidi.h"
#include "novaLib/novaparams.h"
#include "novaLib/novatypes.h"

GlobalDumpAnalyzer::GlobalDumpAnalyzer(nova::Midi& _midi) : m_midi(_midi)
{
	uint32_t skipped = 0;
	for(uint32_t i = 0; i < nova::getGlobalParamCount(); ++i)
	{
		const nova::Param p = nova::getGlobalParam(i);
		if(p.isPackedNRPN())
		{
			++skipped;
			continue;
		}
		m_params.push_back(p);
	}

	std::cout << "GlobalDumpAnalyzer: " << m_params.size() << " params to test ("
		<< skipped << " packed NRPNs skipped)\n";
	std::cout.flush();
}

bool GlobalDumpAnalyzer::process(const uint32_t _samples)
{
	const float dt = static_cast<float>(_samples) / static_cast<float>(nova::g_samplerate);
	m_timeout -= dt;

	// Drain MIDI during non-collecting states
	if(m_state == State::WaitForBoot || m_state == State::SendValueA ||
	   m_state == State::SendValueB || m_state == State::RequestDumpA ||
	   m_state == State::RequestDumpB || m_state == State::CompareDumps)
	{
		std::vector<synthLib::SMidiEvent> discard;
		m_midi.readMidi(discard);
	}

	switch(m_state)
	{
	case State::WaitForBoot:
		if(m_timeout <= 0)
		{
			std::cout << "Boot wait done, requesting baseline dumps...\n";
			std::cout.flush();
			m_state = State::RequestBaseline;
		}
		return true;

	case State::RequestBaseline:
		sendGlobalRequest();
		m_timeout = 5.0f;
		m_state = State::WaitBaseline;
		return true;

	case State::WaitBaseline:
		if(collectDumps(m_baselineMain, m_baselineExt))
		{
			std::cout << "Baseline received: main=" << m_baselineMain.size()
				<< " ext=" << m_baselineExt.size() << " bytes\n";
			std::cout.flush();
			m_state = State::SendValueA;
		}
		else if(m_timeout <= 0)
		{
			std::cout << "Timeout waiting for baseline, retrying...\n";
			std::cout.flush();
			m_state = State::RequestBaseline;
		}
		return true;

	case State::SendValueA:
		{
			if(m_paramIndex >= m_params.size())
			{
				m_state = State::Done;
				return true;
			}

			nova::Param& p = m_params[m_paramIndex];
			m_valueA = p.minValue;
			m_valueB = p.maxValue;

			std::cout << "[" << (m_paramIndex + 1) << "/" << m_params.size() << "] "
				<< p.getName() << " (" << static_cast<int>(m_valueA) << " -> " << static_cast<int>(m_valueB) << ")";
			std::cout.flush();

			std::vector<synthLib::SMidiEvent> events;
			p.toEvents(events, p.toParamValue(m_valueA));
			for(size_t i = 0; i < events.size(); ++i)
				m_midi.writeMidi(events[i]);

			m_timeout = 1.0f;
			m_state = State::RequestDumpA;
		}
		return true;

	case State::RequestDumpA:
		if(m_timeout <= 0)
		{
			sendGlobalRequest();
			m_timeout = 5.0f;
			m_dumpAMain.clear();
			m_dumpAExt.clear();
			m_state = State::WaitDumpA;
		}
		return true;

	case State::WaitDumpA:
		if(collectDumps(m_dumpAMain, m_dumpAExt))
		{
			m_state = State::SendValueB;
		}
		else if(m_timeout <= 0)
		{
			std::cout << " [TIMEOUT A]\n";
			std::cout.flush();
			advanceParam();
			m_state = State::SendValueA;
		}
		return true;

	case State::SendValueB:
		{
			nova::Param& p = m_params[m_paramIndex];

			std::vector<synthLib::SMidiEvent> events;
			p.toEvents(events, p.toParamValue(m_valueB));
			for(size_t i = 0; i < events.size(); ++i)
				m_midi.writeMidi(events[i]);

			m_timeout = 1.0f;
			m_state = State::RequestDumpB;
		}
		return true;

	case State::RequestDumpB:
		if(m_timeout <= 0)
		{
			sendGlobalRequest();
			m_timeout = 5.0f;
			m_dumpBMain.clear();
			m_dumpBExt.clear();
			m_state = State::WaitDumpB;
		}
		return true;

	case State::WaitDumpB:
		if(collectDumps(m_dumpBMain, m_dumpBExt))
		{
			m_state = State::CompareDumps;
		}
		else if(m_timeout <= 0)
		{
			std::cout << " [TIMEOUT B]\n";
			std::cout.flush();
			advanceParam();
			m_state = State::SendValueA;
		}
		return true;

	case State::CompareDumps:
		{
			ParamResult result;
			result.name = m_params[m_paramIndex].getName();
			result.valueA = m_valueA;
			result.valueB = m_valueB;

			diffDumps(m_dumpAMain, m_dumpBMain, "main", result.mainDiffs);
			diffDumps(m_dumpAExt, m_dumpBExt, "ext", result.extDiffs);

			if(result.mainDiffs.empty() && result.extDiffs.empty())
			{
				std::cout << " => NO CHANGE\n";
			}
			else
			{
				std::cout << " =>";
				for(size_t i = 0; i < result.mainDiffs.size(); ++i)
				{
					std::cout << " main[" << (result.mainDiffs[i].first - 8) << "]:"
						<< static_cast<int>(result.mainDiffs[i].second.first) << "->"
						<< static_cast<int>(result.mainDiffs[i].second.second);
				}
				for(size_t i = 0; i < result.extDiffs.size(); ++i)
				{
					std::cout << " ext[" << (result.extDiffs[i].first - 8) << "]:"
						<< static_cast<int>(result.extDiffs[i].second.first) << "->"
						<< static_cast<int>(result.extDiffs[i].second.second);
				}
				std::cout << "\n";
			}
			std::cout.flush();

			m_results.push_back(result);

			// Restore value A
			nova::Param& p = m_params[m_paramIndex];
			std::vector<synthLib::SMidiEvent> events;
			p.toEvents(events, p.toParamValue(m_valueA));
			for(size_t i = 0; i < events.size(); ++i)
				m_midi.writeMidi(events[i]);

			advanceParam();
			m_state = State::SendValueA;
		}
		return true;

	case State::Done:
		writeResults();
		return false;
	}

	return true;
}

void GlobalDumpAnalyzer::sendGlobalRequest()
{
	synthLib::SMidiEvent ev;
	ev.source = synthLib::MidiEventSource::Editor;
	ev.sysex = {0xf0, 0x00, 0x20, 0x29, 0x01,
		static_cast<uint8_t>(nova::SysexByte::SynthSn2Rack),
		0x00,
		static_cast<uint8_t>(nova::SysexMessageType::GlobalParametersRequest),
		0xf7};
	m_midi.writeMidi(ev);
}

void GlobalDumpAnalyzer::sendNRPN(uint8_t _nrpnMsb, uint8_t _nrpnLsb, uint8_t _value)
{
	synthLib::SMidiEvent ev;
	ev.source = synthLib::MidiEventSource::Editor;
	ev.a = synthLib::M_CONTROLCHANGE;
	ev.b = synthLib::MC_NRPNMSB; ev.c = _nrpnMsb;
	m_midi.writeMidi(ev);
	ev.b = synthLib::MC_NRPNLSB; ev.c = _nrpnLsb;
	m_midi.writeMidi(ev);
	ev.b = synthLib::MC_DATAENTRYMSB; ev.c = _value;
	m_midi.writeMidi(ev);
}

void GlobalDumpAnalyzer::sendCC(uint8_t _cc, uint8_t _value)
{
	synthLib::SMidiEvent ev;
	ev.source = synthLib::MidiEventSource::Editor;
	ev.a = synthLib::M_CONTROLCHANGE;
	ev.b = _cc;
	ev.c = _value;
	m_midi.writeMidi(ev);
}

bool GlobalDumpAnalyzer::collectDumps(std::vector<uint8_t>& _main, std::vector<uint8_t>& _ext)
{
	std::vector<synthLib::SMidiEvent> results;
	m_midi.readMidi(results);

	for(size_t i = 0; i < results.size(); ++i)
	{
		const synthLib::SMidiEvent& e = results[i];
		if(e.sysex.empty() || e.sysex.size() < 8)
			continue;

		if(e.sysex[0] != 0xf0 || e.sysex[1] != 0x00 || e.sysex[2] != 0x20 || e.sysex[3] != 0x29)
			continue;

		const uint8_t msgType = e.sysex[7];

		if(msgType == static_cast<uint8_t>(nova::SysexMessageType::GlobalDump))
			_main.assign(e.sysex.begin(), e.sysex.end());
		else if(msgType == static_cast<uint8_t>(nova::SysexMessageType::GlobalDumpExtended))
			_ext.assign(e.sysex.begin(), e.sysex.end());
	}

	// Both must be received
	return !_main.empty() && !_ext.empty();
}

void GlobalDumpAnalyzer::diffDumps(
	const std::vector<uint8_t>& _a, const std::vector<uint8_t>& _b,
	const std::string& _prefix,
	std::vector<std::pair<size_t, std::pair<uint8_t, uint8_t>>>& _diffs)
{
	const size_t sz = std::min(_a.size(), _b.size());
	for(size_t i = 0; i < sz; ++i)
	{
		if(_a[i] != _b[i])
			_diffs.push_back(std::make_pair(i, std::make_pair(_a[i], _b[i])));
	}
}

void GlobalDumpAnalyzer::advanceParam()
{
	++m_paramIndex;
	if(m_paramIndex % 10 == 0)
		writeResults();
}

void GlobalDumpAnalyzer::writeResults() const
{
	std::ofstream f("globalDumpMap.txt");

	f << "Global Dump Parameter Mapping (Main 0x0F + Extended 0x15)\n";
	f << "=========================================================\n\n";
	f << "Main dump size: " << m_baselineMain.size() << " bytes\n";
	f << "Extended dump size: " << m_baselineExt.size() << " bytes\n\n";

	// Hex dump baselines
	f << "Main baseline (first 64 data bytes, offset from byte 8):\n";
	for(size_t i = 8; i < 72 && i < m_baselineMain.size(); ++i)
	{
		f << std::hex << std::setfill('0') << std::setw(2) << static_cast<int>(m_baselineMain[i]);
		if((i - 8) % 16 == 15) f << "\n"; else f << " ";
	}
	f << "\n\nExtended baseline (first 64 data bytes, offset from byte 8):\n";
	for(size_t i = 8; i < 72 && i < m_baselineExt.size(); ++i)
	{
		f << std::hex << std::setfill('0') << std::setw(2) << static_cast<int>(m_baselineExt[i]);
		if((i - 8) % 16 == 15) f << "\n"; else f << " ";
	}
	f << "\n\n";

	f << "Parameter -> Byte Offset Mapping:\n";
	f << "=================================\n\n";

	std::map<size_t, std::vector<std::string>> mainOffsetToParams;
	std::map<size_t, std::vector<std::string>> extOffsetToParams;

	for(size_t ri = 0; ri < m_results.size(); ++ri)
	{
		const ParamResult& r = m_results[ri];
		f << r.name << " (value " << std::dec << static_cast<int>(r.valueA)
		  << " -> " << static_cast<int>(r.valueB) << "): ";

		if(r.mainDiffs.empty() && r.extDiffs.empty())
		{
			f << "NO CHANGE\n";
			continue;
		}

		for(size_t i = 0; i < r.mainDiffs.size(); ++i)
		{
			const size_t off = r.mainDiffs[i].first;
			const size_t dataOff = off - 8;
			f << "main[" << std::dec << dataOff << "]:"
			  << std::hex << std::setfill('0') << std::setw(2) << static_cast<int>(r.mainDiffs[i].second.first)
			  << "->"
			  << std::hex << std::setfill('0') << std::setw(2) << static_cast<int>(r.mainDiffs[i].second.second);
			if(i + 1 < r.mainDiffs.size() || !r.extDiffs.empty()) f << ", ";
			mainOffsetToParams[dataOff].push_back(r.name);
		}
		for(size_t i = 0; i < r.extDiffs.size(); ++i)
		{
			const size_t off = r.extDiffs[i].first;
			const size_t dataOff = off - 8;
			f << "ext[" << std::dec << dataOff << "]:"
			  << std::hex << std::setfill('0') << std::setw(2) << static_cast<int>(r.extDiffs[i].second.first)
			  << "->"
			  << std::hex << std::setfill('0') << std::setw(2) << static_cast<int>(r.extDiffs[i].second.second);
			if(i + 1 < r.extDiffs.size()) f << ", ";
			extOffsetToParams[dataOff].push_back(r.name);
		}
		f << "\n";
	}

	f << "\n\nReverse Map: Main Dump (0x0F) Data Offset -> Parameter(s):\n";
	f << "==========================================================\n\n";
	for(std::map<size_t, std::vector<std::string>>::const_iterator it = mainOffsetToParams.begin(); it != mainOffsetToParams.end(); ++it)
	{
		f << "Main offset " << std::dec << std::setw(3) << it->first << ": ";
		for(size_t i = 0; i < it->second.size(); ++i)
		{
			if(i > 0) f << ", ";
			f << it->second[i];
		}
		f << "\n";
	}

	f << "\n\nReverse Map: Extended Dump (0x15) Data Offset -> Parameter(s):\n";
	f << "==============================================================\n\n";
	for(std::map<size_t, std::vector<std::string>>::const_iterator it = extOffsetToParams.begin(); it != extOffsetToParams.end(); ++it)
	{
		f << "Ext offset " << std::dec << std::setw(3) << it->first << ": ";
		for(size_t i = 0; i < it->second.size(); ++i)
		{
			if(i > 0) f << ", ";
			f << it->second[i];
		}
		f << "\n";
	}

	f.close();
	std::cout << "Results written to globalDumpMap.txt (" << m_results.size() << " params tested)\n";
	std::cout.flush();
}
