// Checks nova::getProgramLayout() against the emulated device: sends every parameter's NRPN/CC edit and compares
// the program dumps the device answers with, to see which dump byte(s) the edit changes.
//
// Usage: novaRomMap <romfile.bin> [outfile.csv]
//
// Method (program mode, channel 0 / current program = buffer 9):
//   baseline = request program dump
//   for each param: send edit value A, capture dump; send value B, capture dump;
//                   the bytes that differ between A and B are where the firmware stores that param.
//   (value-dependent side-effect bytes such as a checksum show up for nearly every param and are
//    reported separately so they can be excluded.)

#include <cstdint>
#include <cstdio>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "novaLib/novahardware.h"
#include "novaLib/novamiditypes.h"
#include "novaLib/novaparam.h"
#include "novaLib/novaparams.h"

#include "baseLib/filesystem.h"

namespace
{
	constexpr uint32_t kBlock = 64;

	struct Dump { std::vector<uint8_t> main, ext; };	// 0x00 data, 0x1E data (payload only)

	void drain(nova::Hardware& _hw)
	{
		std::vector<synthLib::SMidiEvent> ev;
		_hw.getMidi().readMidi(ev);
	}

	void run(nova::Hardware& _hw, const uint32_t _blocks)
	{
		for(uint32_t i = 0; i < _blocks; ++i)
			_hw.processAudio(kBlock);
	}

	void sendSysex(nova::Hardware& _hw, const std::vector<uint8_t>& _s)
	{
		synthLib::SMidiEvent e(synthLib::MidiEventSource::Host);
		e.sysex.assign(_s.begin(), _s.end());
		_hw.getMidi().writeMidi(e);
	}

	bool isDump(const synthLib::SysexBuffer& s, uint8_t type)
	{
		return s.size() > nova::Sysex::HeaderSize && s.back() == 0xf7 &&
			nova::Sysex::isNovationHeader(s.data(), s.size()) &&
			s[nova::SysexIndex::MessageType] == type;
	}

	// Request the current single program and collect the 0x00 (main) + 0x1E (ext) payloads.
	Dump requestProgram(nova::Hardware& _hw)
	{
		drain(_hw);
		sendSysex(_hw, {0xf0, 0x00, 0x20, 0x29, 0x01, 0x24, 0x00,
			static_cast<uint8_t>(nova::SysexMessageType::SingleProgramRequest), 0xf7});

		Dump d;
		bool gotMain = false, gotExt = false;
		for(uint32_t step = 0; step < 800 && !(gotMain && gotExt); ++step)
		{
			_hw.processAudio(kBlock);
			std::vector<synthLib::SMidiEvent> ev;
			_hw.getMidi().readMidi(ev);
			for(const auto& e : ev)
			{
				if(isDump(e.sysex, static_cast<uint8_t>(nova::SysexMessageType::ProgramDumpToBuffer)))
				{
					d.main.assign(e.sysex.begin() + nova::Sysex::ProgramDataStart, e.sysex.end() - 1);
					gotMain = true;
				}
				else if(isDump(e.sysex, static_cast<uint8_t>(nova::SysexMessageType::ProgramDumpExtended)))
				{
					d.ext.assign(e.sysex.begin() + nova::Sysex::ProgramDataStart, e.sysex.end() - 1);
					gotExt = true;
				}
			}
		}
		return d;
	}

	// Request the current performance and collect the 0x05 (main) payload (20-byte header + 8x44 parts).
	std::vector<uint8_t> requestPerf(nova::Hardware& _hw)
	{
		drain(_hw);
		sendSysex(_hw, {0xf0, 0x00, 0x20, 0x29, 0x01, 0x24, 0x00,
			static_cast<uint8_t>(nova::SysexMessageType::SinglePerformanceRequest), 0xf7});
		// The 0x08 response is a large bundle (global-ext + 8 part programs + perf main/arp/ext); the
		// 0x05 perf main arrives only after ~3 KB of part-program data, so use a generous window.
		std::vector<uint8_t> perf;
		for(uint32_t step = 0; step < 6000 && perf.empty(); ++step)
		{
			_hw.processAudio(kBlock);
			std::vector<synthLib::SMidiEvent> ev;
			_hw.getMidi().readMidi(ev);
			for(const auto& e : ev)
				if(isDump(e.sysex, static_cast<uint8_t>(nova::SysexMessageType::PerformanceDump)))
					perf.assign(e.sysex.begin() + nova::Sysex::PerfDataStart, e.sysex.end() - 1);
		}
		return perf;
	}

	void poke(nova::Hardware& _hw, const nova::Param& _p, uint8_t _value)
	{
		std::vector<synthLib::SMidiEvent> evs;
		_p.toEvents(evs, _value, synthLib::MidiEventSource::Host);
		for(auto& e : evs)
			_hw.getMidi().writeMidi(e);
		run(_hw, 24);	// let the firmware ingest the edit
	}

	std::vector<int> diffOffsets(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b)
	{
		std::vector<int> out;
		const auto n = std::min(a.size(), b.size());
		for(size_t i = 0; i < n; ++i)
			if(a[i] != b[i])
				out.push_back(static_cast<int>(i));
		return out;
	}

	std::string join(const std::vector<int>& v)
	{
		std::string s;
		for(size_t i = 0; i < v.size(); ++i) { if(i) s += " "; s += std::to_string(v[i]); }
		return s;
	}

	// ===== State-reload reproduction (see "reload" mode) =====
	struct ReloadResult { int curPart = -1, oscType = -1, widthLFO1 = -1, e1sus = -1; };

	void sendRaw(nova::Hardware& _hw, const std::vector<uint8_t>& _sysex, const uint32_t _settle = 20)
	{
		synthLib::SMidiEvent e(synthLib::MidiEventSource::Host);
		e.sysex.assign(_sysex.begin(), _sysex.end());
		_hw.getMidi().writeMidi(e);
		run(_hw, _settle);
	}

	// Boot a fresh device, enter performance mode, then replay the saved dumps in the order chosen by
	// _strat, and read back the CURRENT part's live program (SingleProgramRequest -> current program).
	ReloadResult runStrategy(const std::vector<uint8_t>& _rom, const std::string& _romPath,
		const std::vector<std::vector<uint8_t>>& _dumps, const std::string& _strat)
	{
		const auto hwPtr = std::make_unique<nova::Hardware>(_rom, _romPath);
		nova::Hardware& hw = *hwPtr;
		for(uint32_t i = 0; i < 2000 && !hw.hasBooted(); ++i)
			hw.processAudio(kBlock);
		run(hw, static_cast<uint32_t>(3.0 * nova::g_samplerate / kBlock));

		hw.getFrontPanel().setPressed(nova::KeyCode::KeyPerformance, true);
		run(hw, static_cast<uint32_t>(0.25 * nova::g_samplerate / kBlock));
		hw.getFrontPanel().setPressed(nova::KeyCode::KeyPerformance, false);
		run(hw, static_cast<uint32_t>(2.0 * nova::g_samplerate / kBlock));

		const auto cc = [&](uint8_t c, uint8_t v){ synthLib::SMidiEvent e(synthLib::MidiEventSource::Editor); e.a = synthLib::M_CONTROLCHANGE; e.b = c; e.c = v; hw.getMidi().writeMidi(e); };
		cc(synthLib::MC_NRPNMSB, 0); cc(synthLib::MC_NRPNLSB, 1); cc(synthLib::MC_DATAENTRYMSB, static_cast<uint8_t>(nova::PackedNRPN1::MemoryProtectOff));
		run(hw, 50);

		const auto type    = [](const std::vector<uint8_t>& d){ return d.size() > 7 ? d[7] : uint8_t(0); };
		const auto isPerf  = [&](const std::vector<uint8_t>& d){ uint8_t t = type(d); return t == 0x05 || t == 0x1b || t == 0x20; };
		const auto isGlobal= [&](const std::vector<uint8_t>& d){ uint8_t t = type(d); return t == 0x0f || t == 0x15; };
		const auto isProg  = [&](const std::vector<uint8_t>& d){ uint8_t t = type(d); return t == 0x00 || t == 0x1e; };

		int curPart = -1;
		for(const auto& d : _dumps)
			if(type(d) == 0x05 && d.size() > nova::Sysex::PerfDataStart + 18)
				curPart = d[nova::Sysex::PerfDataStart + 18];

		if(_strat == "perffirst")
		{
			for(const auto& d : _dumps) if(isGlobal(d)) sendRaw(hw, d);
			for(const auto& d : _dumps) if(isPerf(d))   sendRaw(hw, d);
			for(const auto& d : _dumps) if(isProg(d))   sendRaw(hw, d);
		}
		else
		{
			for(const auto& d : _dumps) sendRaw(hw, d);	// fileorder (= current Device::setState order)
			if(_strat == "fileorder_ad")
			{
				// re-send the current part's program (main+ext) into the current edit buffer via AutoDetect
				for(const auto& d : _dumps)
					if(isProg(d) && d.size() > 8 && d[8] == static_cast<uint8_t>(curPart))
					{
						auto copy = d;
						copy[8] = static_cast<uint8_t>(nova::SysexBuffer::AutoDetect);
						sendRaw(hw, copy);
					}
			}
		}
		run(hw, static_cast<uint32_t>(1.0 * nova::g_samplerate / kBlock));

		const Dump d = requestProgram(hw);
		ReloadResult r; r.curPart = curPart;
		if(d.main.size() > 196) { r.oscType = d.main[22]; r.widthLFO1 = d.main[45]; r.e1sus = d.main[196]; }
		return r;
	}
}

int main(int _argc, char** _argv)
{
	const std::string mode = _argc > 3 ? _argv[3] : "prog";

	if(_argc < 2 || (mode == "reload" && _argc < 5))
	{
		printf("Usage: novaRomMap <rom.bin> [outfile.csv] [mode]\n"
			"       novaRomMap <rom.bin> <outfile.csv> reload <state.syx>\n");
		return 1;
	}

	const std::string romPath = _argv[1];
	const std::string outPath = _argc > 2 ? _argv[2] : "rom_map.csv";

	std::vector<uint8_t> romData;
	if(!baseLib::filesystem::readFile(romData, romPath))
	{
		printf("Failed to read ROM: %s\n", romPath.c_str());
		return -1;
	}
	printf("ROM %s (%zu bytes)\n", romPath.c_str(), romData.size());

	// Hardware is a large object (audio ring buffers) — must be heap-allocated (cf. novaTestConsole).
	const auto hwPtr = std::make_unique<nova::Hardware>(romData, romPath);
	nova::Hardware& hw = *hwPtr;
	if(!hw.isValid())
	{
		printf("ROM not valid\n");
		return -1;
	}

	printf("Booting...\n");
	for(uint32_t i = 0; i < 2000 && !hw.hasBooted(); ++i)
		hw.processAudio(kBlock);
	run(hw, static_cast<uint32_t>(3.0 * nova::g_samplerate / kBlock));	// settle firmware init
	printf("Booted=%d\n", hw.hasBooted() ? 1 : 0);

	// Performance-mode validation: poke each per-part (multi) param and diff the 0x05 perf dump,
	// reporting changes as "<part>:<offsetWithinPart>" (or "hdr:<n>"). Compare to g_partLayout.

	// Bit-level mode: for a fixed list of params, poke min vs max and print the actual program-dump
	// byte values at the changed offsets, so the changed bits reveal each param's mask/shift.
	if(mode == "bits")
	{
		static const char* names[] = {
			// every masked (bit-field) single param in novadumplayout, plus the firmware-only additions,
			// so the changed bits give exact mask/shift and reveal wire-vs-paramValue encoding.
			"SpecialFilterWidth", "ArpOutputRanging", "ArpConstantPitch", "VCODrift",
			"OscTriggerMode", "PolyMode", "ConstantGate", "DrumOneShot",
			"UnisonVoices",
			"ArpOctaveRange", "VocoderSibilanceLevel",
			"ArpMute", "VocoderInputAudioInput", "ArpOutput",
			"ArpEditGate", "VocoderWidth",
			"ChorusType", "PanEffects",
			"VocSibilanceType",
			"DelayRatio",
		};
		const Dump b0 = requestProgram(hw);
		printf("baseline main=%zu ext=%zu\n", b0.main.size(), b0.ext.size());
		for(const char* nm : names)
		{
			const nova::Param* p = nullptr;
			for(uint32_t i = 0; i < nova::getSingleParamCount(); ++i)
				if(nova::getSingleParam(i).getName() == nm) { p = &nova::getSingleParam(i); break; }
			if(!p) { printf("%-20s NOT FOUND\n", nm); continue; }
			poke(hw, *p, p->getMin()); const Dump da = requestProgram(hw);
			poke(hw, *p, p->getMax()); const Dump db = requestProgram(hw);
			printf("%-20s min=%d max=%d :", nm, p->getMin(), p->getMax());
			bool any = false;
			for(int o : diffOffsets(da.main, db.main))
			{
				const uint8_t a = da.main[o], b = db.main[o], x = a ^ b;
				int shift = 0; while(shift < 8 && !((x >> shift) & 1)) ++shift;
				printf("  main[%d] %02x->%02x xor=%02x (mask>>shift=0x%02x shift=%d)", o, a, b, x, x >> shift, shift);
				any = true;
			}
			for(int o : diffOffsets(da.ext, db.ext))
			{
				const uint8_t a = da.ext[o], b = db.ext[o], x = a ^ b;
				printf("  ext[%d] %02x->%02x xor=%02x", o, a, b, x);
				any = true;
			}
			if(!any) printf("  (no change)");
			printf("\n");
		}
		return 0;
	}

	if(mode == "unison")
	{
		// Sweep UnisonVoices over its full packed-NRPN selector range and print the program byte the
		// firmware actually writes, so we can derive the exact on/count encoding for byte 238 bits 2-6.
		const nova::Param* p = nullptr;
		for(uint32_t i = 0; i < nova::getSingleParamCount(); ++i)
			if(nova::getSingleParam(i).getName() == "UnisonVoices") { p = &nova::getSingleParam(i); break; }
		if(!p) { printf("UnisonVoices NOT FOUND\n"); return -1; }
		printf("UnisonVoices sweep (selector -> program byte 238):\n");
		for(int v = p->getMin(); v <= p->getMax(); ++v)
		{
			poke(hw, *p, static_cast<uint8_t>(v));
			const Dump d = requestProgram(hw);
			const int byte = d.main.size() > 238 ? d.main[238] : -1;
			const int field = byte >= 0 ? ((byte >> 2) & 0x1f) : -1;
			char bits[6] = {};
			for(int b = 0; b < 5; ++b) bits[4 - b] = (field >> b) & 1 ? '1' : '0';
			printf("  selector=%d  byte238=0x%02x  field(bits2-6)=%2d  binary=%s\n", v, byte, field, bits);
		}
		return 0;
	}

	if(mode == "reload")
	{
		// Reproduce a state restore: replay a saved getState() blob (extracted to a .syx) and read back the
		// current edit part's live program, under different replay strategies, to find why the current part reverts.
		const std::string syxPath = _argv[4];
		std::vector<uint8_t> syx;
		if(!baseLib::filesystem::readFile(syx, syxPath)) { printf("failed to read %s\n", syxPath.c_str()); return -1; }
		std::vector<std::vector<uint8_t>> dumps;
		for(size_t p = 0; p < syx.size(); )
		{
			if(syx[p] != 0xf0) { ++p; continue; }
			size_t q = p;
			while(q < syx.size() && syx[q] != 0xf7) ++q;
			if(q >= syx.size()) break;
			dumps.emplace_back(syx.begin() + p, syx.begin() + q + 1);
			p = q + 1;
		}
		printf("reload: %zu dumps from %s (expect current part program OscType=0 [Square], WidthLFO1=64, E1Sus=0)\n",
			dumps.size(), syxPath.c_str());
		for(const char* s : {"fileorder", "perffirst", "fileorder_ad"})
		{
			const auto r = runStrategy(romData, romPath, dumps, s);
			const bool ok = (r.oscType == 0 && r.widthLFO1 == 64 && r.e1sus == 0);
			printf("  [%-13s] curPart=%d  current-program OscType(22)=%d WidthLFO1(45)=%d E1Sus(196)=%d  %s\n",
				s, r.curPart, r.oscType, r.widthLFO1, r.e1sus, ok ? "<== EDITS PRESERVED" : "(reverted)");
		}
		return 0;
	}

	if(mode == "perf")
	{
		// Hold the Perf button long enough for the firmware's key-matrix scan to register it
		// (~250ms, as novaTestConsole does), then let the mode switch settle.
		const uint32_t hold = static_cast<uint32_t>(0.25 * nova::g_samplerate / kBlock);
		hw.getFrontPanel().setPressed(nova::KeyCode::KeyPerformance, true);
		run(hw, hold);
		hw.getFrontPanel().setPressed(nova::KeyCode::KeyPerformance, false);
		run(hw, static_cast<uint32_t>(2.0 * nova::g_samplerate / kBlock));

		// Diagnostic: which dump types does the performance request actually return?
		{
			drain(hw);
			sendSysex(hw, {0xf0, 0x00, 0x20, 0x29, 0x01, 0x24, 0x00,
				static_cast<uint8_t>(nova::SysexMessageType::SinglePerformanceRequest), 0xf7});
			std::map<int, int> seen;
			for(uint32_t s = 0; s < 1500; ++s)
			{
				hw.processAudio(kBlock);
				std::vector<synthLib::SMidiEvent> ev; hw.getMidi().readMidi(ev);
				for(const auto& e : ev)
					if(e.sysex.size() > nova::Sysex::HeaderSize && nova::Sysex::isNovationHeader(e.sysex.data(), e.sysex.size()))
						seen[e.sysex[nova::SysexIndex::MessageType]] = static_cast<int>(e.sysex.size());
			}
			printf("0x08 response types: ");
			for(const auto& [t, sz] : seen) printf("0x%02x(%d) ", t, sz);
			printf("\n");
		}

		const std::vector<uint8_t> pbase = requestPerf(hw);
		printf("baseline perf dump: %zu bytes\n", pbase.size());
		if(pbase.size() < nova::Sysex::PerfHdrSize + nova::Sysex::PerfPartSize)
		{
			printf("ERROR: no performance dump received\n");
			return -2;
		}
		FILE* po = fopen(outPath.c_str(), "w");
		fprintf(po, "name,cc,nrpn,packed,minV,maxV,perf_changes\n");
		std::map<int, int> localHits; int ptested = 0;
		for(uint32_t i = 0; i < nova::getMultiParamCount(); ++i)
		{
			const auto& p = nova::getMultiParam(i);
			if(!p.isValid() || (p.cc == nova::MidiController::None && p.nrpn == nova::NRPN::None)) continue;
			const uint8_t a = p.getMin(), b = p.getMax();
			if(a == b) continue;
			poke(hw, p, a); run(hw, 200); const auto da = requestPerf(hw);
			poke(hw, p, b); run(hw, 200); const auto db = requestPerf(hw);
			std::string s;
			if(da.size() >= pbase.size() && db.size() >= pbase.size())
			{
				for(int o : diffOffsets(da, db))
				{
					if(!s.empty()) s += " ";
					if(o < static_cast<int>(nova::Sysex::PerfHdrSize))
						s += "hdr:" + std::to_string(o);
					else
					{
						const int part = (o - static_cast<int>(nova::Sysex::PerfHdrSize)) / static_cast<int>(nova::Sysex::PerfPartSize);
						const int local = (o - static_cast<int>(nova::Sysex::PerfHdrSize)) % static_cast<int>(nova::Sysex::PerfPartSize);
						s += std::to_string(part) + ":" + std::to_string(local);
						localHits[local]++;
					}
				}
			}
			else s = "REQUEST_FAILED";
			fprintf(po, "%s,%d,0x%04x,%d,%d,%d,%s\n", p.getName().c_str(),
				p.cc == nova::MidiController::None ? -1 : static_cast<int>(p.cc),
				static_cast<int>(p.nrpn), p.isPackedNRPN() ? 1 : 0, a, b, s.c_str());
			fflush(po); ++ptested;
		}
		fprintf(po, "# side-effect local offsets (changed by many params):\n");
		for(const auto& [o, c] : localHits)
			if(c > ptested / 3) fprintf(po, "# local offset %d changed by %d/%d params\n", o, c, ptested);
		fclose(po);
		printf("Done (perf). tested=%d params, wrote %s\n", ptested, outPath.c_str());
		return 0;
	}

	Dump base = requestProgram(hw);
	printf("baseline program dump: main=%zu ext=%zu bytes\n", base.main.size(), base.ext.size());
	if(base.main.size() < 286)
	{
		printf("ERROR: did not receive a program main dump (got %zu bytes)\n", base.main.size());
		return -2;
	}

	FILE* out = fopen(outPath.c_str(), "w");
	fprintf(out, "name,cc,nrpn,packed,minV,maxV,main_offsets,ext_offsets\n");

	std::map<int, int> mainHits, extHits;	// offset -> how many params changed it (side-effect detector)
	int tested = 0;

	for(uint32_t i = 0; i < nova::getSingleParamCount(); ++i)
	{
		const auto& p = nova::getSingleParam(i);
		if(!p.isValid() || (p.cc == nova::MidiController::None && p.nrpn == nova::NRPN::None))
			continue;

		const uint8_t a = p.getMin();
		const uint8_t b = p.getMax();
		if(a == b)
			continue;

		poke(hw, p, a);
		const Dump da = requestProgram(hw);
		poke(hw, p, b);
		const Dump db = requestProgram(hw);

		if(da.main.size() < 286 || db.main.size() < 286)
		{
			fprintf(out, "%s,,,,,,REQUEST_FAILED,\n", p.getName().c_str());
			continue;
		}

		const auto dm = diffOffsets(da.main, db.main);
		const auto de = diffOffsets(da.ext, db.ext);
		for(int o : dm) mainHits[o]++;
		for(int o : de) extHits[o]++;

		fprintf(out, "%s,%d,0x%04x,%d,%d,%d,%s,%s\n",
			p.getName().c_str(),
			p.cc == nova::MidiController::None ? -1 : static_cast<int>(p.cc),
			static_cast<int>(p.nrpn),
			p.isPackedNRPN() ? 1 : 0,
			a, b, join(dm).c_str(), join(de).c_str());
		fflush(out);
		++tested;
		if((tested % 25) == 0)
			printf("  tested %d params...\n", tested);
	}

	fprintf(out, "# side-effect offsets (changed by many params; likely checksum/flags)\n");
	for(const auto& [off, cnt] : mainHits)
		if(cnt > tested / 3)
			fprintf(out, "# main offset %d changed by %d/%d params\n", off, cnt, tested);
	for(const auto& [off, cnt] : extHits)
		if(cnt > tested / 3)
			fprintf(out, "# ext offset %d changed by %d/%d params\n", off, cnt, tested);

	fclose(out);
	printf("Done. tested=%d params, wrote %s\n", tested, outPath.c_str());
	return 0;
}
