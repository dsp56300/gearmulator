#include <vector>
#include <thread>
#include <cstring>	// memcpy
#include <cmath>	// floor/abs

#include "microcontroller.h"

#include "dspSingle.h"
#include "arpeggiator.h"
#include "frontpanelState.h"
#include "synthLib/midiTypes.h"

using namespace dsp56k;
using namespace synthLib;

namespace virusLib
{

constexpr virusLib::PlayMode g_defaultPlayMode = virusLib::PlayModeSingle;

constexpr uint32_t g_sysexPresetHeaderSize = 9;
constexpr uint32_t g_sysexPresetFooterSize = 2;	// checksum, f7

constexpr uint32_t g_singleRamBankCount = 2;

// Page B: where a patch keeps Arp Mode, and the parameter the A, B and C take it as. The TI takes it as 15
constexpr uint8_t g_arpMode = 1;
constexpr uint8_t g_arpModeParamTI = 15;

// Virus TI, page D: Switches/EQ Enable, Arpeggiator Enable, Delay Enable, Reverb Enable
constexpr uint8_t g_eqEnableTI = 0x19;
constexpr uint8_t g_arpEnableTI = 0x1a;
constexpr uint8_t g_reverbEnableTI = 0x1c;

// Global settings, the soft knobs: mode 1 and 2, global destination 1 and 2. Then the MIDI controllers of 1 and 2 on the
// A, B and C, mode and global destination 3 on the TI
constexpr uint8_t g_softKnobConfig = 110;

// Factory settings of the A, B and C: mode Single, Clock Tempo and Effect Send, controller 1
constexpr uint8_t g_softKnobDefaultsABC[] = {0, 0, 78, 27, 1, 1};

// Up to Chord. Arp>Matrix (7, TI) modulates instead of playing notes, the firmware keeps playing that
static bool playsNotes(const uint32_t _arpMode)
{
	return _arpMode >= 1 && _arpMode <= 6;
}

const std::set<uint8_t> g_pageA = {0x05, 0x0A, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1D,
                                   0x1E, 0x1F, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2A, 0x2B, 0x2C, 0x2D,
                                   0x2E, 0x2F, 0x30, 0x31, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3A, 0x3B, 0x3C, 0x3D,
                                   0x3E, 0x3F, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4A, 0x4B, 0x4C, 0x4D, 0x4E, 0x4F,
                                   0x50, 0x51, 0x52, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5A, 0x5B, 0x5D, 0x5E, 0x61,
                                   0x62, 0x63, 0x64, 0x65, 0x66, 0x69, 0x6A, 0x6B, 0x6C, 0x6D, 0x6E, 0x7B};

const std::set<uint8_t> g_pageB = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x11,
                                   0x12, 0x13, 0x15, 0x19, 0x1A, 0x1B, 0x1C, 0x1E, 0x1F, 0x20, 0x21, 0x22, 0x23, 0x24,
                                   0x26, 0x27, 0x29, 0x2A, 0x2B, 0x2C, 0x2D, 0x2E, 0x2F, 0x30, 0x31, 0x32, 0x36, 0x37,
                                   0x38, 0x39, 0x3A, 0x3C, 0x3D, 0x3E, 0x3F, 0x40, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46,
                                   0x47, 0x48, 0x49, 0x4A, 0x4B, 0x4C, 0x4D, 0x4E, 0x4F, 0x50, 0x51, 0x52, 0x54, 0x55,
                                   0x56, 0x57, 0x58, 0x59, 0x5A, 0x5B, 0x5C, 0x5D, 0x5E, 0x5F, 0x60, 0x61, 0x62, 0x63,
                                   0x64, 0x65, 0x67, 0x68, 0x69, 0x6A, 0x6B, 0x6C, 0x6D, 0x6E, 0x6F, 0x7B, 0x7C};

constexpr uint8_t g_pageC_global[] = {45,  63,  64,  65,  66,  67,  68,  69,  70,  85,  86,  87,  90,  91,
                                      92,  93,  94,  95,  96,  97,  98,  99, 105, 106, 110, 111, 112, 113,
                                     114, 115, 116, 117, 118, 120, 121, 122, 123, 124, 125, 126, 127};

Microcontroller::Microcontroller(DspSingle& _dsp, const ROMFile& _romFile, bool _useEsaiBasedMidiTiming) : m_rom(_romFile)
{
	if(!_romFile.isValid())
		return;

	m_hdi08TxParsers.reserve(2);
	m_midiQueues.reserve(2);

	addDSP(_dsp, _useEsaiBasedMidiTiming);

	m_globalSettings.fill(0xffffffff);

	for(size_t i=0; i<m_multis.size(); ++i)
		m_rom.getMulti(0, m_multis[i]);

	m_multiEditBuffer = m_multis.front();
	
	bool failed = false;

	// read all singles from ROM and copy first ROM banks to RAM banks
	for(uint32_t b=0; b<128 && !failed; ++b)
	{
		std::vector<TPreset> singles;

		const auto bank = b >= g_singleRamBankCount ? b - g_singleRamBankCount : b;

		for(uint32_t p=0; p<m_rom.getPresetsPerBank(); ++p)
		{
			TPreset single;
			if(!m_rom.getSingle(bank, p, single))
				break;

			if(ROMFile::getSingleName(single).size() != 10)
			{
				failed = true;
				break;
			}

			singles.emplace_back(single);
		}

		if(!singles.empty())
			m_singles.emplace_back(std::move(singles));
	}

	if(!m_singles.empty())
	{
		const auto& singles = m_singles[0];

		if(!singles.empty())
		{
			m_singleEditBuffer = singles[0];

			for(auto i=0; i<static_cast<int>(std::min(singles.size(), m_singleEditBuffers.size())); ++i)
				m_singleEditBuffers[i] = singles[i];
		}
	}

	m_pendingInput.reserve(64);
}

void Microcontroller::sendInitControlCommands(uint8_t _masterVolume)
{
	writeHostBitsWithWait(0, 1);
//	const std::vector<TWord> magic = { 0xf4f473, 0xf4f46e, 0xf4f46f, 0xf4f477 };	// snow
//	const std::vector<TWord> magic = { 0xf4f453, 0xf4f44e, 0xf4f44f, 0xf4f457 };	// SNOW
//	const std::vector<TWord> magic = { 0xf4f454, 0xf4f449, 0xf4f453, 0xf4f44e, 0xf4f44f, 0xf4f457 };	// TISNOW
//	const std::vector<TWord> magic = { 0xf4f473, 0x407f01, 0xf4f473, 0x401000, 0xf4f46e, 0x407f01, 0xf4f46e, 0x401000, 0xf4f46f, 0x407f01, 0xf4f46f, 0x401000, 0xf4f477, 0x407f01, 0xf4f477, 0x401000 };
//	const std::vector<TWord> magic = { 0xf4f473, 0x407f00, 0xf4f46e, 0x407f01, 0xf4f46f, 0x407f02, 0xf4f477, 0x407f03 };
//	m_hdi08.writeRX(magic);

	LOG("Sending Init Control Commands");

	if(m_rom.isTIFamily())
	{
		const std::vector<TWord> initCodeDS =
		{
			0xF4F473, 0x407F00,
			0xF4F473, 0x401000,						// Samplerate 44100 Hz
//			0xF47555, 0x104000, 0x0C0104, 0x000319, 0x007F00, 0x00407F, 0x000000, 0x00007E, 0x003728, 0x607F62, 0x3E3420, 0x190040, 0x406000, 0x663100, 0x402300, 0x401509, 0x2F233E, 0x286B6A, 0x400600, 0x010200, 0x384719, 0x137F00, 0x7F7F40, 0x150000, 0x006501, 0x010057, 0x000040, 0x404040, 0x4B5402, 0x010040, 0x000040, 0x404040, 0x407B01, 0x400400, 0x000269, 0x7F4000, 0x01017F, 0x001060, 0x126801, 0x00011B, 0x7F5010, 0x0C0140, 0x000000, 0x010000, 0x000040, 0x000000, 0x004000, 0x610100, 0x000100, 0x4B0000, 0x390400, 0x000000, 0x7F0000, 0x01423E, 0x010001, 0x000124, 0x000040, 0x000000, 0x000040, 0x40282B, 0x554040, 0x404049, 0x2C4060, 0x4D4040, 0x004040, 0x401603, 0x03107F, 0x144900, 0x004002, 0x490F19, 0x2B186A, 0x184814, 0x010000, 0x410000, 0x7F607F, 0x004864, 0x334040, 0x282000, 0x000000, 0x056556, 0x071845, 0x023C00, 0x202054, 0x202049, 0x202042, 0x430001, 0x000100, 0x010001, 0x440354, 0x373062, 0x000000, 0x400304, 0x020000, 0x000000, 0x7F4040, 0x7F7F40, 0x000005, 0x000200, 0x000000, 0x010000, 0x000000, 0x004000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x400000, 0x000000, 0x000000, 0x007F7F, 0x400000, 0x000000, 0x144600, 0x404614, 0x460040, 0x460135, 0x004000, 0x400040, 0x004000, 0x400040, 0x0B2903, 0x400000, 0x000000, 0x000000, 0x010002, 0x000000, 0x010000, 0x00001F, 0x406401, 0x406400, 0x406401, 0x406400, 0x406401, 0x406400, 0x406401, 0x406400, 0x406401, 0x406400, 0x406401, 0x406400, 0x406401, 0x406400, 0x406401, 0x406400, 0x406401, 0x406400, 0x406401, 0x406400, 0x406401, 0x406400, 0x406401, 0x406400, 0x406401, 0x406400, 0x406401, 0x406400, 0x406401, 0x406400, 0x406401, 0x406400, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x02697F, 0x400001, 0x000006,
			0xF4F473, 0x401000,						// Samplerate 44100 Hz
			0xF00020, 0x330110, 0x734000, 0x00F700,
			0xF00020, 0x330110, 0x734009, 0x02F702,	// USB Mode = 3 out 1 in
			0xF00020, 0x330110, 0x73400E, 0x00F700,	// Set DSP clock base to $0 = 133 Mhz ($1 = 153 MHz)
			0xF00020, 0x330110, 0x73406D, 0x64F764, // DSP clock adjustment in percent (roughly), default $64 = 100%, max $79 = 121%
			0xF00020, 0x330110, 0x73400D, 0x00F700, // ??
			0xF00020, 0x330110, 0x734010, 0x00F700,	// Samplerate = 44100 Hz
			0xF00020, 0x330110, 0x734019, 0x01F701,	// EQ = Enable
			0xF00020, 0x330110, 0x73401A, 0x01F701,	// Arp = Enable
			0xF00020, 0x330110, 0x73401B, 0x01F701, // Delay = Enable
			0xF00020, 0x330110, 0x73401C, 0x01F701, // Reverb = Enable
			0xF00020, 0x330110, 0x73401D, 0x00F700, // Analog Input Phono Mode = off
			0xF00020, 0x330110, 0x73402D, 0x00F700,	// Second Output Select = 0
			0xF00020, 0x330110, 0x734032, 0x6EF76E, // BPM LED Brightness Ratio = $6e
			0xF00020, 0x330110, 0x734033, 0x50F750, // LED Brightness = $50
			0xF00020, 0x330110, 0x734034, 0x7fF77f, // Logo Groove = $7f
			0xF00020, 0x330110, 0x734035, 0x40F740, // Random Patch Generator Depth = $40
			0xF00020, 0x330110, 0x734036, 0x0CF70C, // Random Patch Generator Amount = $54
			0xF00020, 0x330110, 0x73403B, USB_CABLE_MIDI_DATA << 16 | 0xF700 | USB_CABLE_MIDI_DATA,		// USB Output Midi Data Cable Number
			0xF00020, 0x330110, 0x73403C, USB_CABLE_PANEL_DATA << 16 | 0xF700 | USB_CABLE_PANEL_DATA,	// USB Output Panel Data Cable Number
			0xF00020, 0x330110, 0x73403E, 0x40F740, // Keyboard Param Velocity Curve = $40
			0xF00020, 0x330110, 0x734040, 0x01F701, // Keyboard Param Local On = On
			0xF00020, 0x330110, 0x734041, 0x00F700, // Keyboard Param Channel Mode = 0
			0xF00020, 0x330110, 0x734042, 0x40F740, // Keyboard Param Transpose = $40
			0xF00020, 0x330110, 0x734043, 0x01F701, // Keyboard Param Modwheel = 1
			0xF00020, 0x330110, 0x734044, 0x40F740, // Keyboard Param Hold Pedal = $40
			0xF00020, 0x330110, 0x734045, 0x00F700, // Keyboard Param Pedal 2 Mode = 0
			0xF00020, 0x330110, 0x734046, 0x40F740, // Keyboard Param Pressure Sensitivity = $40
			0xF00020, 0x330110, 0x73404C, 0x00F700, // Pure Tuning = 0
			0xF00020, 0x330110, 0x734057, 0x01F701, // Midi Volume Enable = On
			0xF00020, 0x330110, 0x73405A, 0x00F700,	// Input Thru Level = 0
			0xF00020, 0x330110, 0x73405B, 0x00F700, // Input Boost = 0
			0xF00020, 0x330110, 0x73405C, 0x40F740,	// Master Tune = +/- 0
			0xF00020, 0x330110, 0x73405D, 0x10F710, // device ID $10 = omni
			0xF00020, 0x330110, 0x73405E, 0x01F701, // Midi Control Low Page = 1 = allow midi CC
			0xF00020, 0x330110, 0x73405F, 0x00F700, // Midi Control High Page = 0 = Do NOT allow Poly Pressure
			0xF00020, 0x330110, 0x734060, 0x00F700, // Midi Arp Send = 0 = off
			0xF00020, 0x330110, 0x73406A, 0x01F701, // Midi Clock RX = 1 = enabled
			0xF00020, 0x330110, 0x73406E, 0x00F700, // Soft Knob Config Mode 1 = 0
			0xF00020, 0x330110, 0x73406F, 0x00F700, // Soft Knob Config Mode 2 = 0
			0xF00020, 0x330110, 0x734070, 0x00F700, // Soft Knob Config Dest 1 = 0
			0xF00020, 0x330110, 0x734071, 0x00F700, // Soft Knob Config Dest 2 = 0
			0xF00020, 0x330110, 0x734072, 0x00F700, // Soft Knob Config Mode 3 = 0
//			0xF0FFFF, 0x00FFFF, 0x20FFFF, 0x33FFFF, 0x01FFFF, 0x10FFFF, 0x73FFFF, 0x01FFFF, 0x10FFFF, 0x00FFFF, 0xF7FFFF,	// parameter $10 for Part 1 = 0
			0xF00020, 0x330110, 0x734073, 0x00F700,	// Soft Knob Config Dest 3 = 0
			0xF00020, 0x330110, 0x734079, 0x01F701,	// Panel Destination = 1
			0xF00020, 0x330110, 0x73407C, 0x00F700,	// Global Channel = 0
			0xF00020, 0x330110, 0x73407D, 0x02F702, // LED Mode = 2
			0xF00020, 0x330110, 0x73407F, 0x63F763,	// Master Volume = 99
//			0xF47555, 0x104000, 0x0C0104, 0x000319, 0x007F00, 0x00407F, 0x000000, 0x00007E, 0x003728, 0x607F62, 0x3E3420, 0x190040, 0x406000, 0x663100, 0x402300, 0x401509, 0x2F233E, 0x286B6A, 0x400600, 0x010200, 0x384719, 0x137F00, 0x7F7F40, 0x150000, 0x006501, 0x010057, 0x000040, 0x404040, 0x4B5402, 0x010040, 0x000040, 0x404040, 0x407B01, 0x400400, 0x000269, 0x7F4000, 0x01017F, 0x001060, 0x126801, 0x00011B, 0x7F5010, 0x0C0140, 0x000000, 0x010000, 0x000040, 0x000000, 0x004000, 0x610100, 0x000100, 0x4B0000, 0x390400, 0x000000, 0x7F0000, 0x01423E, 0x010001, 0x000124, 0x000040, 0x000000, 0x000040, 0x40282B, 0x554040, 0x404049, 0x2C4060, 0x4D4040, 0x004040, 0x401603, 0x03107F, 0x144900, 0x004002, 0x490F19, 0x2B186A, 0x184814, 0x010000, 0x410000, 0x7F607F, 0x004864, 0x334040, 0x282000, 0x000000, 0x056556, 0x071845, 0x023C00, 0x202054, 0x202049, 0x202042, 0x430001, 0x000100, 0x010001, 0x440354, 0x373062, 0x000000, 0x400304, 0x020000, 0x000000, 0x7F4040, 0x7F7F40, 0x000005, 0x000200, 0x000000, 0x010000, 0x000000, 0x004000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x400000, 0x000000, 0x000000, 0x007F7F, 0x400000, 0x000000, 0x144600, 0x404614, 0x460040, 0x460135, 0x004000, 0x400040, 0x004000, 0x400040, 0x0B2903, 0x400000, 0x000000, 0x000000, 0x010002, 0x000000, 0x010000, 0x00001F, 0x406401, 0x406400, 0x406401, 0x406400, 0x406401, 0x406400, 0x406401, 0x406400, 0x406401, 0x406400, 0x406401, 0x406400, 0x406401, 0x406400, 0x406401, 0x406400, 0x406401, 0x406400, 0x406401, 0x406400, 0x406401, 0x406400, 0x406401, 0x406400, 0x406401, 0x406400, 0x406401, 0x406400, 0x406401, 0x406400, 0x406401, 0x406400, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x02697F, 0x400001, 0x000006,
			0xF4F473, 0x401000,						// Samplerate 44100 Hz
//			0xF4F473, 0x401001,						// Samplerate 48000 Hz
		};

		m_hdi08.writeRX(initCodeDS);

		// The init code switches EQ, Arpeggiator, Delay and Reverb on. Known as global settings, the editor shows them
		// and a state saves them
		for(auto param = g_eqEnableTI; param <= g_reverbEnableTI; ++param)
			m_globalSettings[param] = 1;

		// it sets these to zero: mode Single, no global destination
		for(size_t i=0; i<std::size(g_softKnobDefaultsABC); ++i)
			m_globalSettings[g_softKnobConfig + i] = 0;

#if 0
		constexpr uint8_t prts = 0x4f;

		enum class Output : uint8_t
		{
			Out1L,		Out1,		Out1R,
			Out2L,		Out2,		Out2R,
			Out3L,		Out3,		Out3R,
			Usb1L,		Usb1,		Usb1R,
			Usb2L,		Usb2,		Usb2R,
			Usb3L,		Usb3,		Usb3R
		};

		constexpr auto oa = static_cast<uint8_t>(Output::Usb1);
		constexpr auto ob = static_cast<uint8_t>(Output::Usb2);
		constexpr auto oc = static_cast<uint8_t>(Output::Usb3);

		constexpr uint8_t multi[] =
		{
			0x02,0x01,0x00,0x01,0x49,0x6e,0x69,0x74,0x20,0x4d,0x75,0x6c,0x74,0x69,0x00,0x39,	// Internal/"Init Multi"/Clock Tempo
			0x01,0x3c,0x00,0x10,0x00,0x01,0x01,0x00,0x40,0x40,0x40,0x40,0x40,0x00,0x40,0x40,	// Delay/Internal
			0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,	// Bank Number
			0x00,0x00,0x00,0x00,0x04,0x05,0x06,0x07,0x08,0x09,0x0a,0x0b,0x0c,0x0d,0x0e,0x0f,	// Program Number
			0x00,0x01,0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,0x0a,0x0b,0x0c,0x0d,0x0e,0x0f,	// Midi Channel
			0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,	// Low Key
			0x7f,0x7f,0x7f,0x7f,0x7f,0x7f,0x7f,0x7f,0x7f,0x7f,0x7f,0x7f,0x7f,0x7f,0x7f,0x7f,	// High Key
			0x40,0x40,0x40,0x40,0x40,0x40,0x40,0x40,0x40,0x40,0x40,0x40,0x40,0x40,0x40,0x40,	// Transpose
			0x40,0x42,0x43,0x41,0x47,0x42,0x46,0x41,0x48,0x46,0x44,0x40,0x40,0x40,0x40,0x40,	// Detune
			0x40,0x40,0x40,0x40,0x40,0x40,0x40,0x40,0x40,0x40,0x40,0x40,0x40,0x40,0x40,0x40,	// Part Volume
			0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,	// Midi Volume Init
			oa  ,oa  ,ob  ,ob  ,oc  ,oc  ,0x01,0x01,0x01,0x01,0x01,0x01,0x01,0x01,0x01,0x01,	// Output Select
			0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,	// Effect Send
			0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,	// Internal
			0x41,0x46,0x40,0x48,0x41,0x49,0x47,0x41,0x42,0x47,0x40,0x45,0x41,0x49,0x47,0x46,	// Internal
			prts,prts,prts,prts,prts,prts,prts,prts,prts,prts,prts,prts,prts,prts,prts,prts		// Part State
		};

		TPreset data;
		memcpy(&data[0], multi, std::size(multi));

		sendControlCommand(PLAY_MODE, PlayModeMulti);

		const auto words = presetToDSPWords(data, true);

		sendPreset(0, words, true);
#endif
	}
	else
	{
		// the microcontroller works with these, the DSP does not know them
		for(size_t i=0; i<std::size(g_softKnobDefaultsABC); ++i)
			m_globalSettings[g_softKnobConfig + i] = g_softKnobDefaultsABC[i];
	}

	{
		sendControlCommand(MIDI_CLOCK_RX, 0x1);				// Enable MIDI clock receive
		sendControlCommand(GLOBAL_CHANNEL, 0x0);			// Set global midi channel to 0
		sendControlCommand(MIDI_CONTROL_LOW_PAGE, 0x1);		// Enable midi CC to edit parameters on page A
		sendControlCommand(MIDI_CONTROL_HIGH_PAGE, 0x0);	// Disable poly pressure to edit parameters on page B
		sendControlCommand(MASTER_VOLUME, _masterVolume <= 127 ? _masterVolume : 92);	// Set master volume to 92, this matches the Virus TI in USB mode
		sendControlCommand(MASTER_TUNE, 64);				// Set master tune to 0
		sendControlCommand(DEVICE_ID, OMNI_DEVICE_ID);		// Set device ID to Omni
	}
}

void Microcontroller::createDefaultState()
{
	sendControlCommand(PLAY_MODE, g_defaultPlayMode);

	if constexpr (g_defaultPlayMode == PlayModeSingle)
		writeSingle(BankNumber::EditBuffer, SINGLE, m_singleEditBuffer);
	else
		loadMulti(0, m_multiEditBuffer);
}

void Microcontroller::writeHostBitsWithWait(const uint8_t flag0, const uint8_t flag1)
{
	m_hdi08.writeHostFlags(flag0, flag1);
}

bool Microcontroller::sendPreset(const uint8_t program, const TPreset& preset, const bool isMulti)
{
	if(!isMulti && !isValid(preset, false))
		return false;

	std::lock_guard lock(m_mutex);

	m_firmwareArpDirty = true;

	if(isMulti)
	{
		// if we want to send a new preset while still waiting for the upgraded one, ignore as its obsolete
		if (m_sentPresetProgram == 0 && m_sentPresetIsMulti)
			m_sentPresetProgram = 0xff;

		m_multiEditBuffer = preset;

		m_globalSettings[PLAY_MODE] = PlayModeMulti;
	}
	else
	{
		if(program == SINGLE)
		{
			m_globalSettings[PLAY_MODE] = PlayModeSingle;
			m_singleEditBuffer = preset;

			// if we want to send a new preset while still waiting for the upgraded one, ignore as its obsolete
			 if (!m_sentPresetIsMulti && m_sentPresetProgram == SINGLE)
				m_sentPresetProgram = 0xff;
		}
		else if(program < m_singleEditBuffers.size())
		{
			if(program >= getPartCount())
				return false;

			// if we want to send a new preset while still waiting for the upgraded one, ignore as its obsolete
			if (!m_sentPresetIsMulti && m_sentPresetProgram == program)
				m_sentPresetProgram = 0xff;

			m_singleEditBuffers[program] = preset;
		}
	}

	if(m_loadingState || waitingForPresetReceiveConfirmation())
	{
		LOG("Preset queued: " << (isMulti ? "Multi" : "Single") << " program " << static_cast<int>(program) << " (loading=" << m_loadingState << " waitingConfirm=" << waitingForPresetReceiveConfirmation() << " queueSize=" << m_pendingPresetWrites.size() << ")");

		// if we write a multi or a multi mode single, remove a pending single for single mode
		// If we write a single-mode single, remove all multi-related pending writes
		const auto multiRelated = isMulti || program != SINGLE;

		for (auto it = m_pendingPresetWrites.begin(); it != m_pendingPresetWrites.end();)
		{
			const auto& pendingPreset = *it;

			const auto pendingIsMultiRelated = pendingPreset.isMulti || pendingPreset.program != SINGLE;

			if (multiRelated != pendingIsMultiRelated)
				it = m_pendingPresetWrites.erase(it);
			else
				++it;
		}

		for(auto it = m_pendingPresetWrites.begin(); it != m_pendingPresetWrites.end();)
		{
			const auto& pendingPreset = *it;
			if (pendingPreset.isMulti == isMulti && pendingPreset.program == program)
				it = m_pendingPresetWrites.erase(it);
			else
				++it;
		}

		m_pendingPresetWrites.emplace_back(SPendingPresetWrite{program, isMulti});

		return true;
	}

	receiveUpgradedPreset();

	writeHostBitsWithWait(0,1);
	// Send header
	TWord buf[] = {0xf47555, static_cast<TWord>(isMulti ? 0x110000 : 0x100000)};
	buf[1] = buf[1] | (program << 8);
	m_hdi08.writeRX(buf, 2);

	if(isMulti || !m_cppArpeggiator)
	{
		m_hdi08.writeRX(presetToDSPWords(preset, isMulti));
	}
	else
	{
		// The C++ arpeggiator plays the patch's arpeggio, the firmware must not
		auto single = preset;
		single[128 + g_arpMode] = firmwareArpMode(program, PAGE_B, g_arpMode, single[128 + g_arpMode]);
		if(m_rom.isTIFamily())
		{
			const auto ti = single[128 + g_arpModeParamTI];
			single[128 + g_arpModeParamTI] = firmwareArpMode(program, PAGE_B, g_arpModeParamTI, ti);
		}
		m_hdi08.writeRX(presetToDSPWords(single, false));
	}

	LOG("Send to DSP: " << (isMulti ? "Multi" : "Single") << " to program " << static_cast<int>(program));

	for (auto& parser : m_hdi08TxParsers)
		parser.waitForPreset(isMulti ? m_rom.getMultiPresetSize() : m_rom.getSinglePresetSize());

	m_sentPresetProgram = program;
	m_sentPresetIsMulti = isMulti;

	return true;
}

void Microcontroller::sendControlCommand(const ControlCommand _command, const uint8_t _value)
{
	send(globalSettingsPage(), 0x0, _command, _value);
}

void Microcontroller::setSamplerate(const float _samplerate)
{
	// The TI's command. The A, B and C run at the fixed 46875 Hz of their crystal and take it as a page D change of the
	// single, after which the single in the DSP no longer plays a note until one of its parameters changes
	if(!m_rom.isTIFamily())
		return;

	const auto sr = static_cast<int>(std::floor(_samplerate + 0.5f));
	
	/*
		0 = 44100 Hz @ EXTAL 11289600 Hz (44100 * 256)
		1 = 48000 Hz @ EXTAL 12288000 Hz (48000 * 256)
		2 = 44100 Hz @ ^^
		3 = 32000 Hz @ ^^
		4 = 96000 Hz @ ^^
		5 = 88200 Hz @ ^^
		6 = 64000 Hz @ ^^
	*/

	TWord v;

	switch (sr)
	{
	default:
	case 44100:	v = 0;	break;
	case 48000:	v = 1;	break;
	case 32000:	v = 3;	break;
	case 96000:	v = 4;	break;
	case 88200:	v = 5;	break;
	case 64000:	v = 6;	break;
	}

	std::lock_guard lock(m_mutex);
	m_hdi08.writeRX({0xF4F473, 0x401000 + v});
}

uint32_t Microcontroller::getPartCount() const
{
	if(m_rom.getModel() == DeviceModel::Snow)
		return 4;
	return 16;
}

uint8_t Microcontroller::getPartMidiChannel(const uint8_t _part) const
{
	return m_multiEditBuffer[MD_PART_MIDI_CHANNEL + _part];
}

bool Microcontroller::isPolyPressureForPageBEnabled() const
{
	return m_globalSettings[MIDI_CONTROL_HIGH_PAGE] == 1;
}

void Microcontroller::useCppArpeggiator()
{
	std::lock_guard lock(m_mutex);

	if(m_cppArpeggiator)
		return;

	m_cppArpeggiator = true;

	// The patches that are loaded already play their arpeggiator in the firmware until it is switched off. All count as
	// changed: what plays gets Arp Mode now, the rest once it plays, see updateFirmwareArpeggiatorParts()
	m_firmwareArpParts = ~getFirmwareArpeggiatorParts();
	updateFirmwareArpeggiatorParts();
}

uint8_t Microcontroller::firmwareArpMode(const uint8_t _part, const Page _page, const uint8_t _param,
	const uint8_t _value) const
{
	if(!m_cppArpeggiator || _page != PAGE_B || (_param != g_arpMode && (_param != g_arpModeParamTI || !m_rom.isTIFamily())))
		return _value;

	return playsNotes(_value) && !usesFirmwareArpeggiator(_part) ? 0 : _value;
}

uint8_t Microcontroller::arpeggiatorPart(const uint8_t _part) const
{
	// in single mode the editor addresses the single as part 0
	return m_globalSettings[PLAY_MODE] == PlayModeSingle && _part == 0 ? static_cast<uint8_t>(SINGLE) : _part;
}

bool Microcontroller::usesFirmwareArpeggiator(const uint8_t _part) const
{
	const auto isTI = m_rom.isTIFamily();

	if(_part >= getPartCount())
		return Arpeggiator::needsFirmware(m_singleEditBuffer, isTI);

	if(Arpeggiator::needsFirmware(m_singleEditBuffers[_part], isTI))
		return true;

	// The C++ arpeggiator plays one arpeggio per MIDI channel, to every part on it, the firmware one per part. A part
	// that shares its channel with another enabled one keeps the firmware's (BUG-10629)
	const auto channel = getPartMidiChannel(_part);

	for(uint8_t p=0; p<getPartCount(); ++p)
	{
		const auto enabled = (m_multiEditBuffer[MD_PART_STATE + p] & (1 << MD_PART_ENABLE)) != 0;
		if(p != _part && enabled && getPartMidiChannel(p) == channel)
			return true;
	}
	return false;
}

uint32_t Microcontroller::getFirmwareArpeggiatorParts() const
{
	// a bit per part, the single of single mode above them
	uint32_t parts = usesFirmwareArpeggiator(SINGLE) ? 1u << 16 : 0;

	for(uint8_t p=0; p<getPartCount(); ++p)
	{
		if(usesFirmwareArpeggiator(p))
			parts |= 1u << p;
	}
	return parts;
}

void Microcontroller::updateFirmwareArpeggiatorParts()
{
	if(!m_cppArpeggiator)
		return;

	// Only what plays now gets Arp Mode: the single in single mode, where part 0 would address it as well, the parts in
	// multi mode. The others keep what they got, until they play again
	const uint32_t playing = m_globalSettings[PLAY_MODE] == PlayModeSingle ? 1u << 16 : (1u << getPartCount()) - 1;

	const auto parts = getFirmwareArpeggiatorParts() & playing;
	const auto changed = (parts ^ m_firmwareArpParts) & playing;
	m_firmwareArpParts = (m_firmwareArpParts & ~playing) | parts;

	const auto isTI = m_rom.isTIFamily();
	const auto param = isTI ? g_arpModeParamTI : g_arpMode;

	if(changed & (1u << 16))
		send(PAGE_B, SINGLE, param, Arpeggiator::getArpMode(m_singleEditBuffer, isTI));

	for(uint8_t p=0; p<getPartCount(); ++p)
	{
		if(changed & (1u << p))
			send(PAGE_B, p, param, Arpeggiator::getArpMode(m_singleEditBuffers[p], isTI));
	}
}

void Microcontroller::getArpeggiatorSingles(std::array<const TPreset*, 16>& _singles) const
{
	std::lock_guard lock(m_mutex);

	_singles.fill(nullptr);

	// The TI's firmware plays no arpeggio with the switch off
	if(m_rom.isTIFamily() && m_globalSettings[g_arpEnableTI] == 0)
		return;

	if(m_globalSettings[PLAY_MODE] == PlayModeSingle)
	{
		const auto channel = m_globalSettings[GLOBAL_CHANNEL];
		if(channel < _singles.size() && !usesFirmwareArpeggiator(SINGLE))
			_singles[channel] = &m_singleEditBuffer;
		return;
	}

	// a part that shares its channel keeps the firmware's arpeggiator, so a channel has one part here at most
	for(uint8_t p=0; p<getPartCount(); ++p)
	{
		if(!(m_multiEditBuffer[MD_PART_STATE + p] & (1 << MD_PART_ENABLE)) || usesFirmwareArpeggiator(p))
			continue;

		const auto channel = getPartMidiChannel(p);
		if(channel < _singles.size())
			_singles[channel] = &m_singleEditBuffers[p];
	}
}

bool Microcontroller::isMultiPartParameter(const uint8_t _param)
{
	return (_param >= PART_BANK_SELECT && _param <= PART_OUTPUT_SELECT) || (_param >= PART_ENABLE && _param <= PART_PROG_CHANGE_ENABLE);
}

bool Microcontroller::send(const Page _page, const uint8_t _part, const uint8_t _param, const uint8_t _value)
{
	std::lock_guard lock(m_mutex);

	// On the ABC family the global settings page is also the multi page, so it carries the per-part multi
	// parameters as well. These are addressed by part and are not single global values: deduplicating them
	// against m_globalSettings drops a write for one part just because another part already holds that value,
	// and would also report them back as globals of part 0.
	const auto isGlobalSetting = _page == globalSettingsPage() && !(_page == PAGE_C && isMultiPartParameter(_param));

	if(isGlobalSetting)
	{
		if(m_globalSettings[_param] == _value)
			return true;
		m_globalSettings[_param] = _value;
		m_firmwareArpDirty = true;	// the play mode for example
	}

	writeHostBitsWithWait(0,1);

	TWord buf[] = {0xf4f400, 0x0};
	buf[0] = buf[0] | _page;
	buf[1] = (_part << 16) | (_param << 8) | firmwareArpMode(arpeggiatorPart(_part), _page, _param, _value);
	m_hdi08.writeRX(buf, 2);

//	LOG("Send command, page " << (int)_page << ", part " << (int)_part << ", param " << (int)_param << ", value " << (int)_value);

	return true;
}

bool Microcontroller::sendParameterChange(const Page _page, const uint8_t _part, const uint8_t _param, const uint8_t _value)
{
	// The TI's USB controller passes a parameter change to the OS as the SysEx it is, which the OS parses itself and
	// takes as an edit of the host's. Sent as a command (send()), the OS takes it as an edit on its front panel and
	// reports it on the panel cable, as SysEx where the page has no controllers (EMU-271). In the MIDI queue it also
	// keeps its place between the notes
	std::lock_guard lock(m_mutex);

	SMidiEvent ev(MidiEventSource::Internal);
	const auto value = firmwareArpMode(arpeggiatorPart(_part), _page, _param, _value);
	ev.sysex = {M_STARTOFSYSEX, 0x00, 0x20, 0x33, 0x01, OMNI_DEVICE_ID, static_cast<uint8_t>(_page), _part, _param, value,
		M_ENDOFSYSEX};

	for (auto& midiQueue : m_midiQueues)
		midiQueue.add(ev);

	return true;
}

bool Microcontroller::sendMIDI(const SMidiEvent& _ev, FrontpanelState* _fpState/* = nullptr*/)
{
	// the audio thread sends MIDI, the DSP thread writes the edit buffers in process()
	std::lock_guard lock(m_mutex);

	// The DSP loses a parameter change that reaches it while it still takes a preset, and the preset it sends back
	// replaces the edit buffer without it. So channel messages wait until the DSP confirmed the preset, in the
	// order they arrived, like everything behind them (BUG-10425)
	if(_ev.source != MidiEventSource::Internal && (_ev.a & 0xf0) != 0xf0)
	{
		if(!m_pendingInput.empty() || presetWriteInProgress())
		{
			m_pendingInput.push_back({_ev, _fpState});
			return true;
		}
	}

	return processMIDI(_ev, _fpState);
}

bool Microcontroller::processMIDI(const SMidiEvent& _ev, FrontpanelState* _fpState)
{
	const uint8_t channel = _ev.a & 0x0f;
	const uint8_t status = _ev.a & 0xf0;

	const auto singleMode = m_globalSettings[PLAY_MODE] == PlayModeSingle;

	if(status != 0xf0 && singleMode && channel != m_globalSettings[GLOBAL_CHANNEL])
		return true;

	switch (status)
	{
	case M_PROGRAMCHANGE:
		if(singleMode)
			return partProgramChange(SINGLE, _ev.b);

		for(uint32_t p=0; p<getPartCount(); ++p)
		{
			if(channel == getPartMidiChannel(static_cast<uint8_t>(p)))
				partProgramChange(static_cast<uint8_t>(p), _ev.b);
		}
		return true;
	case M_CONTROLCHANGE:
		switch(_ev.b)
		{
		case MC_BANKSELECTLSB:
			{
				if(singleMode)
				{
					partBankSelect(SINGLE, _ev.c, false);
				}
				else
				{
					for(uint32_t p=0; p<getPartCount(); ++p)
					{
						if(channel == getPartMidiChannel(static_cast<uint8_t>(p)))
							partBankSelect(static_cast<uint8_t>(p), _ev.c, false);
					}
				}
			}
			return true;
		default:
			if(g_pageA.find(_ev.b) != g_pageA.end())
				applyToSingleEditBuffer(PAGE_A, singleMode ? SINGLE : channel, _ev.b, _ev.c);
			break;
		}
		break;
	case M_POLYPRESSURE:
		if(isPolyPressureForPageBEnabled())
		{
			if(g_pageB.find(_ev.b) != g_pageB.end())
			{
				applyToSingleEditBuffer(PAGE_B, singleMode ? SINGLE : channel, _ev.b, _ev.c);
				auto e = _ev;
				e.source = MidiEventSource::Device;
				m_midiOutput.push_back(e);
			}
		}
		break;
	default:
		break;
	}

	// Page B by poly pressure: Arp Mode reaches the firmware switched off when the C++ arpeggiator plays it
	const auto* ev = &_ev;
	SMidiEvent arpOff;

	if(status == M_POLYPRESSURE && isPolyPressureForPageBEnabled() &&
		firmwareArpMode(singleMode ? SINGLE : channel, PAGE_B, _ev.b, _ev.c) != _ev.c)
	{
		arpOff = _ev;
		arpOff.c = 0;
		ev = &arpOff;
	}

	for (auto& midiQueue : m_midiQueues)
		midiQueue.add(*ev);

	if(status < 0xf0 && _fpState)
	{
		for(uint32_t p=0; p<getPartCount(); ++p)
		{
			if(channel == getPartMidiChannel(static_cast<uint8_t>(p)))
				_fpState->m_midiEventReceived[p] = true;
		}
	}

	return true;
}

bool Microcontroller::sendSysex(const synthLib::SysexBuffer& _data, std::vector<SMidiEvent>& _responses, const MidiEventSource _source)
{
	if (_data.size() < 7)
		return true;	// invalid sysex or not directed to us

	std::lock_guard lock(m_mutex);

	const auto manufacturerA = _data[1];
	const auto manufacturerB = _data[2];
	const auto manufacturerC = _data[3];
	const auto productId = _data[4];
	const auto deviceId = _data[5];
	const auto cmd = _data[6];

	if (deviceId != m_globalSettings[DEVICE_ID] && deviceId != OMNI_DEVICE_ID && m_globalSettings[DEVICE_ID] != OMNI_DEVICE_ID)
	{
		// ignore messages intended for a different device but allow omni requests
		return true;
	}

	auto buildResponseHeader = [&](SMidiEvent& _ev)
	{
		auto& response = _ev.sysex;

		response.reserve(1024);

		response.push_back(M_STARTOFSYSEX);
		response.push_back(manufacturerA);
		response.push_back(manufacturerB);
		response.push_back(manufacturerC);
		response.push_back(productId);
		response.push_back(deviceId);
	};

	auto buildPresetResponse = [&](const uint8_t _type, const BankNumber _bank, const uint8_t _program, const TPreset& _dump)
	{
		if(!isValid(_dump, _type == DUMP_MULTI))
			return;

		SMidiEvent ev(MidiEventSource::Device);

		if (_type == DUMP_SINGLE)
			ev.sysex = createSingleDump(m_rom, _bank, _program, _dump, deviceId);
		else
			ev.sysex = createMultiDump(m_rom, _bank, _program, _dump, deviceId);

		_responses.emplace_back(std::move(ev));
	};

	auto buildSingleResponse = [&](const BankNumber _bank, const uint8_t _program)
	{
		TPreset dump;
		const auto res = requestSingle(_bank, _program, dump);
		if(res)
			buildPresetResponse(DUMP_SINGLE, _bank, _program, dump);
	};

	auto buildMultiResponse = [&](const BankNumber _bank, const uint8_t _program)
	{
		TPreset dump;
		const auto res = requestMulti(_bank, _program, dump);
		if(res)
			buildPresetResponse(DUMP_MULTI, _bank, _program, dump);
	};

	auto buildSingleBankResponse = [&](const BankNumber _bank)
	{
		if (_bank == BankNumber::EditBuffer)
			return;

		const auto bankIndex = toArrayIndex(_bank);

		if(bankIndex < m_singles.size())
		{
			// eat this, host, whoever you are. 128 single packets
			for(uint8_t i=0; i<m_singles[bankIndex].size(); ++i)
			{
				TPreset data;
				const auto res = requestSingle(_bank, i, data);
				buildPresetResponse(DUMP_SINGLE, _bank, i, data);
			}
		}		
	};

	auto buildMultiBankResponse = [&](const BankNumber _bank)
	{
		if(_bank == BankNumber::A)
		{
			// eat this, host, whoever you are. 128 multi packets
			for(uint8_t i=0; i<m_rom.getPresetsPerBank(); ++i)
			{
				TPreset data;
				const auto res = requestMulti(_bank, i, data);
				buildPresetResponse(DUMP_MULTI, _bank, i, data);
			}
		}
	};

	auto buildGlobalResponse = [&](const uint8_t _param)
	{
		SMidiEvent ev(MidiEventSource::Device);
		auto& response = ev.sysex;

		buildResponseHeader(ev);

		response.push_back(globalSettingsPage());
		response.push_back(0);	// part = 0
		response.push_back(_param);
		response.push_back(static_cast<uint8_t>(m_globalSettings[_param]));
		response.push_back(M_ENDOFSYSEX);

		_responses.emplace_back(std::move(ev));
	};

	auto buildGlobalResponses = [&]()
	{
		for (uint32_t i=0; i<m_globalSettings.size(); ++i)
		{
			if(m_globalSettings[i] <= 0xff)
				buildGlobalResponse(static_cast<uint8_t>(i));
		}
	};

	auto buildTotalResponse = [&]()
	{
		buildGlobalResponses();
		buildSingleBankResponse(BankNumber::A);
		buildSingleBankResponse(BankNumber::B);
		buildMultiBankResponse(BankNumber::A);
	};

	auto buildArrangementResponse = [&]()
	{
		// If we are in multi mode, we return the Single mode single first. If in single mode, it is returned last.
		// The reason is that we want to backup everything but the last loaded multi/single defines the play mode when restoring
		const bool isMultiMode = m_globalSettings[PLAY_MODE] == PlayModeMulti;

		if(isMultiMode)
			buildSingleResponse(BankNumber::EditBuffer, SINGLE);

		buildMultiResponse(BankNumber::EditBuffer, 0);

		for(uint8_t p=0; p<16; ++p)
			buildPresetResponse(DUMP_SINGLE, BankNumber::EditBuffer, p, m_singleEditBuffers[p]);

		if(!isMultiMode)
			buildSingleResponse(BankNumber::EditBuffer, SINGLE);
	};

	auto buildControllerDumpResponse = [&](const uint8_t _part)
	{
		TPreset single;

		requestSingle(BankNumber::EditBuffer, _part, single);

		const uint8_t channel = _part == SINGLE ? 0 : _part;

		for (const auto cc : g_pageA)	 _responses.emplace_back(MidiEventSource::Device, M_CONTROLCHANGE + channel, cc, single[cc], 0);
		for (const auto cc : g_pageB)	 _responses.emplace_back(MidiEventSource::Device, M_POLYPRESSURE + channel, cc, single[cc + 128], 0);
	};

	auto enqueue = [&]
	{
		SMidiEvent ev(_source);
		ev.sysex = _data;
		m_pendingInput.push_back({std::move(ev), nullptr});
		return false;
	};

	// Requests wait for pending preset writes and are answered later via MIDI. getState() cannot wait, it needs the
	// answer now and a host may save before any audio ran. The edit buffers already hold what is being written
	const bool canWait = _source != MidiEventSource::Internal;

	// nothing overtakes MIDI that waits already
	if(canWait && !m_pendingInput.empty())
		return enqueue();

	switch (cmd)
	{
		case DUMP_SINGLE: 
			{
				const auto bank = fromMidiByte(_data[7]);
				const uint8_t program = _data[8];
				LOG("Received Single dump, Bank " << (int)toMidiByte(bank) << ", program " << (int)program);
				TPreset preset;
				preset.fill(0);
				if(_data.size() == 524 && m_rom.isTIFamily())
				{
					// D preset
					auto data(_data);

					data.erase(data.begin() + 0x100 + g_sysexPresetHeaderSize);	// A/B/C checksum, not needed on D
					std::copy_n(data.data() + g_sysexPresetHeaderSize, std::min(preset.size(), _data.size() - g_sysexPresetHeaderSize - g_sysexPresetFooterSize), preset.begin());
				}
				else
				{
					std::copy_n(_data.data() + g_sysexPresetHeaderSize, std::min(preset.size(), _data.size() - g_sysexPresetHeaderSize - g_sysexPresetFooterSize), preset.begin());
				}
				return writeSingle(bank, program, preset);
			}
		case DUMP_MULTI:
			{
				const auto bank = fromMidiByte(_data[7]);
				const uint8_t program = _data[8];
				LOG("Received Multi dump, Bank " << (int)toMidiByte(bank) << ", program " << (int)program);
				TPreset preset;
				std::copy_n(_data.data() + g_sysexPresetHeaderSize, std::min(preset.size(), _data.size() - g_sysexPresetHeaderSize - g_sysexPresetFooterSize), preset.begin());
				return writeMulti(bank, program, preset);
			}
		case REQUEST_SINGLE:
			{
				const auto bank = fromMidiByte(_data[7]);
				if(canWait && (!m_pendingPresetWrites.empty() || bank == BankNumber::EditBuffer && waitingForPresetReceiveConfirmation()))
					return enqueue();
				const uint8_t program = _data[8];
				LOG("Request Single, Bank " << (int)toMidiByte(bank) << ", program " << (int)program);
				buildSingleResponse(bank, program);
				break;
			}
		case REQUEST_MULTI:
			{
				const auto bank = fromMidiByte(_data[7]);
				if(canWait && (!m_pendingPresetWrites.empty() || bank == BankNumber::EditBuffer && waitingForPresetReceiveConfirmation()))
					return enqueue();
				const uint8_t program = _data[8];
				LOG("Request Multi, Bank " << (int)bank << ", program " << (int)program);
				buildMultiResponse(bank, program);
				break;
			}
		case REQUEST_BANK_SINGLE:
			{
				const auto bank = fromMidiByte(_data[7]);
				buildSingleBankResponse(bank);
				break;
			}
		case REQUEST_BANK_MULTI:
			{
				const auto bank = fromMidiByte(_data[7]);
				buildMultiBankResponse(bank);
				break;
			}
		case REQUEST_CONTROLLER_DUMP:
			{
				const auto part = _data[8];
				if (part < 16 || part == SINGLE)
					buildControllerDumpResponse(part);
				break;
			}
		case REQUEST_GLOBAL:
			buildGlobalResponses();
			break;
		case REQUEST_TOTAL:
			if(canWait && (!m_pendingPresetWrites.empty() || waitingForPresetReceiveConfirmation()))
				return enqueue();
			buildTotalResponse();
			break;
		case REQUEST_ARRANGEMENT:
			if(canWait && (!m_pendingPresetWrites.empty() || waitingForPresetReceiveConfirmation()))
				return enqueue();
			buildArrangementResponse();
			break;
		case PAGE_6E:
		case PAGE_6F:
		case PAGE_A:
		case PAGE_B:
		case PAGE_C:
		case PAGE_D:
			{
				// a parameter change waits for the preset like one that comes as a controller
				if(canWait && presetWriteInProgress())
					return enqueue();

				const auto page = static_cast<Page>(cmd);

				if(!isPageSupported(page))
					break;

				auto part = _data[7];
				const auto param = _data[8];
				const auto value = _data[9];

				if(page == globalSettingsPage() && param == PLAY_MODE)
				{
					const auto playMode = value;

					send(page, part, param, value);

					switch(playMode)
					{
					case PlayModeSingle:
						{
							LOG("Switch to Single mode");
							return writeSingle(BankNumber::EditBuffer, SINGLE, m_singleEditBuffer);
						}
					case PlayModeMultiSingle:
					case PlayModeMulti:
						{
							writeMulti(BankNumber::EditBuffer, 0, m_multiEditBuffer);
							for(uint8_t i=0; i<16; ++i)
								writeSingle(BankNumber::EditBuffer, i, m_singleEditBuffers[i]);
							return true;
						}
					default:
						return true;
					}
				}

				// the TX parser tells MIDI output from echoed parameter changes by these, see USB_CABLE_PANEL_DATA
				if(m_rom.isTIFamily() && page == globalSettingsPage() && (param == MIDI_DATA_CABLE || param == PANEL_DATA_CABLE))
				{
					LOG("Ignoring a change of USB cable " << static_cast<int>(param) << " to " << static_cast<int>(value));
					return true;
				}

				if(!m_rom.isTIFamily() && page == PAGE_A && m_globalSettings[PLAY_MODE] != PlayModeSingle)
				{
					applyToMultiEditBuffer(page, part, param, value);
				}

				if(page == PAGE_C || (page == PAGE_B && param == CLOCK_TEMPO))
				{
					applyToMultiEditBuffer(page, part, param, value);

					const auto command = static_cast<ControlCommand>(param);

					switch(command)
					{
					case PART_BANK_SELECT:
						return partBankSelect(part, value, false);
					case PART_BANK_CHANGE:
						return partBankSelect(part, value, true);
					case PART_PROGRAM_CHANGE:
						return partProgramChange(part, value);
					case MULTI_PROGRAM_CHANGE:
						if(part == 0)
						{
							return multiProgramChange(value);
						}
						return true;
					}
				}
				else
				{
					if (m_globalSettings[PLAY_MODE] != PlayModeSingle || part == SINGLE)
					{
						// virus only applies sysex changes to other parts while in multi mode.
						applyToSingleEditBuffer(page, part, param, value);
					}
					if (m_globalSettings[PLAY_MODE] == PlayModeSingle && part == 0)
					{
						// accept parameter changes in single mode even if sent for part 0, this is how the editor does it right now
						applyToSingleEditBuffer(page, SINGLE, param, value);
					}
				}

				if(m_rom.isTIFamily() && page != globalSettingsPage())
					return sendParameterChange(page, part, param, value);

				return send(page, part, param, value);
			}
		default:
			LOG("Unknown sysex command " << HEXN(cmd, 2));
	}

	return true;
}

std::vector<TWord> Microcontroller::presetToDSPWords(const TPreset& _preset, const bool _isMulti) const
{
	const auto presetVersion = getPresetVersion(_preset);
	const auto presetModel = presetVersion <= C ? DeviceModel::ABC : DeviceModel::Snow;

	const auto targetByteSize = _isMulti ? m_rom.getMultiPresetSize() : m_rom.getSinglePresetSize();
	const auto sourceByteSize = _isMulti ? ROMFile::getMultiPresetSize(presetModel) : ROMFile::getSinglePresetSize(presetModel);

	const auto sourceWordSize = (sourceByteSize + 2) / 3;
	const auto targetWordSize = (targetByteSize + 2) / 3;

	std::vector<TWord> preset;
	preset.resize(targetWordSize, 0);

	size_t idx = 0;
	for (size_t i = 0; i < sourceWordSize && i < targetWordSize; i++)
	{
		if (i == (sourceWordSize - 1))
		{
			if (idx < sourceByteSize)
				preset[i] = _preset[idx] << 16;
			if ((idx + 1) < sourceByteSize)
				preset[i] |= _preset[idx + 1] << 8;
			if ((idx + 2) < sourceByteSize)
				preset[i] |= _preset[idx + 2];
		}
		else if (i < sourceWordSize)
		{
			preset[i] = ((_preset[idx] << 16) | (_preset[idx + 1] << 8) | _preset[idx + 2]);
		}

		idx += 3;
	}

	return preset;
}

bool Microcontroller::getSingle(BankNumber _bank, uint32_t _preset, TPreset& _result) const
{
	_result[0] = 0;

	if (_bank == BankNumber::EditBuffer)
		return false;

	const auto bank = toArrayIndex(_bank);
	
	if(bank >= m_singles.size())
		return false;

	const auto& s = m_singles[bank];
	
	if(_preset >= s.size())
		return false;

	_result = s[_preset];
	return true;
}

bool Microcontroller::requestMulti(BankNumber _bank, uint8_t _program, TPreset& _data)
{
	std::lock_guard lock(m_mutex);

	_data[0] = 0;

	if (_bank == BankNumber::EditBuffer)
	{
		receiveUpgradedPreset();

		// Use multi-edit buffer
		_data = m_multiEditBuffer;
		return true;
	}

	if (_bank != BankNumber::A || _program >= m_multis.size())
		return false;

	// Load from flash
	_data = m_multis[_program];
	return true;
}

bool Microcontroller::requestSingle(BankNumber _bank, uint8_t _program, TPreset& _data)
{
	std::lock_guard lock(m_mutex);

	if (_bank == BankNumber::EditBuffer)
	{
		receiveUpgradedPreset();

		// Use single-edit buffer
		if(_program == SINGLE)
			_data = m_singleEditBuffer;
		else
			_data = m_singleEditBuffers[_program % m_singleEditBuffers.size()];

		return true;
	}

	// Load from flash
	return getSingle(_bank, _program, _data);
}

bool Microcontroller::writeSingle(BankNumber _bank, uint8_t _program, const TPreset& _data)
{
	std::lock_guard lock(m_mutex);

	if (_bank != BankNumber::EditBuffer) 
	{
		const auto bank = toArrayIndex(_bank);

		if(bank >= m_singles.size() || bank >= g_singleRamBankCount)
			return true;	// out of range

		if(_program >= m_singles[bank].size())
			return true;	// out of range

		m_singles[bank][_program] = _data;

		return true;
	}

	if(_program >= m_singleEditBuffers.size() && _program != SINGLE)
		return false;

	LOG("Loading Single " << ROMFile::getSingleName(_data) << " to part " << static_cast<int>(_program));

	// Send to DSP
	return sendPreset(_program, _data, false);
}

bool Microcontroller::writeMulti(BankNumber _bank, uint8_t _program, const TPreset& _data)
{
	std::lock_guard lock(m_mutex);

	if(_bank == BankNumber::A && _program < m_multis.size())
	{
		m_multis[_program] = _data;
		return true;
	}

	if (_bank != BankNumber::EditBuffer) 
	{
		LOG("We do not support writing to RAM or ROM, attempt to write multi to bank " << static_cast<int>(toMidiByte(_bank)) << ", program " << static_cast<int>(_program));
		return true;
	}

	LOG("Loading Multi " << ROMFile::getMultiName(_data));

	// Convert array of uint8_t to vector of 24bit TWord
	return sendPreset(_program, _data, true);
}

bool Microcontroller::partBankSelect(const uint8_t _part, const uint8_t _value, const bool _immediatelySelectSingle)
{
	if(_part == SINGLE)
	{
		const auto bankIndex = static_cast<uint8_t>(toArrayIndex(fromMidiByte(_value)) % m_singles.size());
		m_currentBank = bankIndex;
		return true;
	}

	m_multiEditBuffer[MD_PART_BANK_NUMBER + _part] = _value;

	if(_immediatelySelectSingle)
		return partProgramChange(_part, m_multiEditBuffer[MD_PART_PROGRAM_NUMBER + _part]);

	return true;
}

bool Microcontroller::partProgramChange(const uint8_t _part, const uint8_t _value)
{
	TPreset single;

	if(_part == SINGLE)
	{
		if (getSingle(fromArrayIndex(m_currentBank), _value, single))
		{
			m_currentSingle = _value;
			return writeSingle(BankNumber::EditBuffer, SINGLE, single);
		}
		return false;
	}

	const auto bank = fromArrayIndex(m_multiEditBuffer[MD_PART_BANK_NUMBER + _part]);

	if(getSingle(bank, _value, single))
	{
		m_multiEditBuffer[MD_PART_PROGRAM_NUMBER + _part] = _value;
		return writeSingle(BankNumber::EditBuffer, _part, single);
	}

	return true;
}

bool Microcontroller::multiProgramChange(uint8_t _value)
{
	if(_value >= m_multis.size())
		return true;

	return loadMulti(_value, m_multis[_value]);
}

bool Microcontroller::loadMulti(uint8_t _program, const TPreset& _multi)
{
	if(!writeMulti(BankNumber::EditBuffer, _program, _multi))
		return false;

	for (uint8_t p = 0; p < 16; ++p)
		loadMultiSingle(p, _multi);

	return true;
}

bool Microcontroller::loadMultiSingle(uint8_t _part)
{
	return loadMultiSingle(_part, m_multiEditBuffer);
}

bool Microcontroller::loadMultiSingle(uint8_t _part, const TPreset& _multi)
{
	const auto partBank = _multi[MD_PART_BANK_NUMBER + _part];
	const auto partSingle = _multi[MD_PART_PROGRAM_NUMBER + _part];

	partBankSelect(_part, partBank, false);
	return partProgramChange(_part, partSingle);
}

void Microcontroller::process()
{
	m_hdi08.exec();

	std::lock_guard lock(m_mutex);

	// read what the DSPs send while they run, not only after a block: a DSP whose HDI08 output is full stops until it is
	// read, while the audio thread waits for its audio. The echoes of a burst of parameter changes filled it in one block
	processHdi08Tx(m_dspMidiOutput);

	// Which parts keep the firmware's arpeggiator changes with patches, channels and the play mode. The parts that
	// moved get Arp Mode again, but not while a preset is on its way, the DSP answers it with the upgraded one
	if(m_firmwareArpDirty && !m_loadingState && !presetWriteInProgress())
	{
		m_firmwareArpDirty = false;
		updateFirmwareArpeggiatorParts();
	}

	if(m_loadingState || m_pendingPresetWrites.empty() || !m_hdi08.rxEmpty() || waitingForPresetReceiveConfirmation())
		return;

	const auto preset = m_pendingPresetWrites.front();
	m_pendingPresetWrites.pop_front();

	LOG("Dequeuing pending preset: " << (preset.isMulti ? "Multi" : "Single") << " program " << static_cast<int>(preset.program) << " (remaining=" << m_pendingPresetWrites.size() << ")");

	// The edit buffer, which sendPreset() set when it queued the preset. A parameter change that a state restore applies
	// behind its presets changed it since, and would be lost with a copy taken then (BUG-10568). Any other one waits in
	// m_pendingInput until the queue is empty
	const auto& data = preset.isMulti ? m_multiEditBuffer : preset.program == SINGLE ? m_singleEditBuffer : m_singleEditBuffers[preset.program];

	sendPreset(preset.program, data, preset.isMulti);
}

bool Microcontroller::getState(std::vector<unsigned char>& _state, const StateType _type)
{
	// held for both requests, the DSP thread must not change the edit buffers in between
	std::lock_guard lock(m_mutex);

	const auto deviceId = static_cast<uint8_t>(m_globalSettings[DEVICE_ID]);

	std::vector<SMidiEvent> responses;

	if(_type == StateTypeGlobal)
		sendSysex({M_STARTOFSYSEX, 0x00, 0x20, 0x33, 0x01, deviceId, REQUEST_TOTAL, M_ENDOFSYSEX}, responses, MidiEventSource::Internal);

	sendSysex({M_STARTOFSYSEX, 0x00, 0x20, 0x33, 0x01, deviceId, REQUEST_ARRANGEMENT, M_ENDOFSYSEX}, responses, MidiEventSource::Internal);

	if(responses.empty())
		return false;

	for (const auto& response : responses)
	{
		assert(!response.sysex.empty());
		_state.insert(_state.end(), response.sysex.begin(), response.sysex.end());		
	}

	return true;
}

bool Microcontroller::setState(const std::vector<unsigned char>& _state, const StateType _type)
{
	std::vector<SMidiEvent> events;

	for(size_t i=0; i<_state.size(); ++i)
	{
		if(_state[i] == 0xf0)
		{
			const auto begin = i;

			for(++i; i<_state.size(); ++i)
			{
				if(_state[i] == 0xf7)
				{
					SMidiEvent ev(MidiEventSource::Internal);
					ev.sysex.resize(i + 1 - begin);
					memcpy(ev.sysex.data(), &_state[begin], ev.sysex.size());
					events.emplace_back(ev);
					break;
				}
			}
		}
	}

	return setState(events);
}

bool Microcontroller::setState(const std::vector<synthLib::SMidiEvent>& _events)
{
	if(_events.empty())
		return false;

	// held for the whole load, process() on the DSP thread must not send presets while it runs
	std::lock_guard lock(m_mutex);

	// delay all preset loads until everything is loaded
	m_loadingState = true;

	std::vector<SMidiEvent> unusedResponses;

	for (const auto& event : _events)
	{
		if(!event.sysex.empty())
		{
			sendSysex(event.sysex, unusedResponses, MidiEventSource::Internal);
			unusedResponses.clear();
		}
		else
		{
			sendMIDI(event);
		}
	}

	m_loadingState = false;

	return true;
}

void Microcontroller::addDSP(DspSingle& _dsp, bool _useEsaiBasedMidiTiming)
{
	m_hdi08.addHDI08(_dsp.getHDI08(), _dsp.getMemory());
	m_hdi08TxParsers.emplace_back(*this);
	m_midiQueues.emplace_back(_dsp, m_hdi08.getQueue(m_hdi08.size()-1), _useEsaiBasedMidiTiming, m_rom.isTIFamily(), m_rom.getModel() == DeviceModel::A);
}

void Microcontroller::processHdi08Tx(std::vector<synthLib::SMidiEvent>& _midiEvents)
{
	for(size_t i=0; i<m_hdi08.size(); ++i)
	{
		auto& hdi08 = m_hdi08.getHDI08(i);
		auto& parser = m_hdi08TxParsers[i];

		while(hdi08.hasTX())
		{
			if(parser.append(hdi08.readTX()))
			{
				// all DSPs echo the same parameter changes, but each plays its own parts (notes of the arpeggiator)
				for(const auto& e : parser.getMidiData())
				{
					if(i == 0 || e.sysex.empty())
						_midiEvents.push_back(e);
				}
				parser.clearMidiData();
			}
		}
	}
}

void Microcontroller::readMidiOut(std::vector<synthLib::SMidiEvent>& _midiOut)
{
	std::lock_guard lock(m_mutex);
	processHdi08Tx(m_dspMidiOutput);
	_midiOut.insert(_midiOut.end(), m_dspMidiOutput.begin(), m_dspMidiOutput.end());
	m_dspMidiOutput.clear();

	// what the DSP sent back of the preset it took is the edit buffer, before anything that came after it applies
	receiveUpgradedPreset();

	if (!m_pendingInput.empty())
	{
		// taken out of the queue, so that what runs now does not wait behind itself. A preset write it starts stops
		// the rest, which goes back
		auto pending = std::move(m_pendingInput);
		m_pendingInput.clear();

		size_t count = 0;

		for (; count < pending.size() && !presetWriteInProgress(); ++count)
		{
			const auto& input = pending[count];

			if (input.ev.sysex.empty())
			{
				processMIDI(input.ev, input.fpState);
			}
			else
			{
				// a request answered late is still a reply, like those synthLib::Device::process() marks
				const auto first = _midiOut.size();
				sendSysex(input.ev.sysex, _midiOut, input.ev.source);
				markReplies(_midiOut, first, input.ev.source);
			}
		}

		m_pendingInput.insert(m_pendingInput.begin(), std::make_move_iterator(pending.begin() + static_cast<ptrdiff_t>(count)), std::make_move_iterator(pending.end()));
	}

	if(!m_midiOutput.empty())
	{
		_midiOut.insert(_midiOut.end(), m_midiOutput.begin(), m_midiOutput.end());
		m_midiOutput.clear();
	}
}

void Microcontroller::sendPendingMidiEvents(const uint32_t _maxOffset)
{
	for (auto& midiQueue : m_midiQueues)
		midiQueue.sendPendingMidiEvents(_maxOffset);
}

bool Microcontroller::enableMidiTimestamps()
{
	bool enabled = true;
	for (auto& midiQueue : m_midiQueues)
		enabled &= midiQueue.enableTimestamps();
	return enabled;
}

void Microcontroller::enableHdi08FlowControl()
{
	for (size_t i=0; i<m_hdi08.size(); ++i)
		m_hdi08.getQueue(i).enableFlowControl(m_rom.isTIFamily());
}

void Microcontroller::refillMidiQueues()
{
	std::lock_guard lock(m_mutex);

	for (auto& midiQueue : m_midiQueues)
		midiQueue.refill();
}

PresetVersion Microcontroller::getPresetVersion(const TPreset& _preset)
{
	return getPresetVersion(_preset[0]);
}

PresetVersion Microcontroller::getPresetVersion(const uint8_t v)
{
	if(v >= D2)		return D2;
	if(v >= D)		return D;
	if(v >= C)		return C;
	if(v >= B)		return B;
	return A;
}

uint8_t Microcontroller::calcChecksum(const synthLib::SysexBuffer& _data, const size_t _offset, const size_t _count/* = std::numeric_limits<size_t>::max()*/)
{
	uint8_t cs = 0;

	for (size_t i = _offset; i < std::min(_data.size(), _count); ++i)
		cs += _data[i];

	return cs & 0x7f;
}

bool Microcontroller::dspHasBooted() const
{
	std::lock_guard lock(m_mutex);

	for (const auto &p : m_hdi08TxParsers)
	{
		if(!p.hasDspBooted())
			return false;
	}
	return true;
}

void Microcontroller::applyToSingleEditBuffer(const Page _page, const uint8_t _part, const uint8_t _param, const uint8_t _value)
{
	auto& single = _part == SINGLE ? m_singleEditBuffer : m_singleEditBuffers[_part];

	applyToSingleEditBuffer(single, _page, _param, _value);

	// The TI takes Arp Mode as parameter 15 of page B, but keeps it in the patch where the A, B and C have it, at
	// parameter 1, and loads it from there. Without the copy, a changed Arp Mode was gone once the patch was loaded again
	if(m_rom.isTIFamily() && _page == PAGE_B && _param == g_arpModeParamTI)
		applyToSingleEditBuffer(single, PAGE_B, g_arpMode, _value);

	// the patch may start or stop using the arpeggiator in its modulation matrix
	m_firmwareArpDirty = true;
}

void Microcontroller::applyToSingleEditBuffer(TPreset& _single, const Page _page, const uint8_t _param, const uint8_t _value)
{
	constexpr uint32_t paramsPerPage = 128;

	uint32_t offset;
	switch(_page)
	{
	case PAGE_A:
		// prevent that someone attempts to modify the preset version
		if(_param == 0)
			return;
		offset = 0;	break;
	case PAGE_B:	offset = 1;	break;
	case PAGE_6E:	offset = 2;	break;
	case PAGE_6F:	offset = 3;	break;
	default:
		return;
	}

	offset *= paramsPerPage;
	offset += _param;

	if(offset >= _single.size())
		return;

	_single[offset] = _value;
}

void Microcontroller::applyToMultiEditBuffer(const Page _page, const uint8_t _part, const uint8_t _param, const uint8_t _value)
{
	// multi edit buffer duplicates parameters of a single, apply them to the multi edit buffer
	switch (_page)
	{
	case PAGE_A:
		switch (_param)
		{
		case EFFECT_SEND:			m_multiEditBuffer[MD_PART_EFFECT_SEND + _part] = _value;		break;
		case DELAY_REVERB_MODE:		m_multiEditBuffer[MD_DELAY_MODE] = _value;						break;
		case DELAY_TIME:			m_multiEditBuffer[MD_DELAY_TIME] = _value;						break;
		case DELAY_FEEDBACK:		m_multiEditBuffer[MD_DELAY_FEEDBACK] = _value;					break;
		case DELAY_RATE:			m_multiEditBuffer[MD_DELAY_RATE] = _value;						break;
		case DELAY_DEPTH:			m_multiEditBuffer[MD_DELAY_DEPTH] = _value;						break;
		case DELAY_LFO_SHAPE:		m_multiEditBuffer[MD_DELAY_SHAPE] = _value;						break;
		case DELAY_COLOR:			m_multiEditBuffer[MD_DELAY_COLOR] = _value;						break;
		}
		break;
	case PAGE_B:
		if (_param == CLOCK_TEMPO)
		{
			m_multiEditBuffer[MD_CLOCK_TEMPO] = _value;
		}
		break;
	case PAGE_C:
		if (_param >= PART_MIDI_CHANNEL && _param <= PART_OUTPUT_SELECT)
		{
			const auto idx = MD_PART_MIDI_CHANNEL + ((_param-PART_MIDI_CHANNEL)*16) + _part;
			m_multiEditBuffer[idx] = _value;
		}
		else if (_param >= PART_ENABLE && _param <= PART_PROG_CHANGE_ENABLE && _param != PURE_TUNING)
		{
			// the part's switches are the bits of its state byte, in the order of their parameters
			const auto bit = 1 << (_param - PART_ENABLE);
			auto& state = m_multiEditBuffer[MD_PART_STATE + _part];
			state = static_cast<uint8_t>(_value ? (state | bit) : (state & ~bit));
		}
		break;
	}

	// a part's channel or enable decides whether it shares its channel
	m_firmwareArpDirty = true;
}

Page Microcontroller::globalSettingsPage() const
{
	return m_rom.isTIFamily() ? PAGE_D : PAGE_C;
}

bool Microcontroller::isPageSupported(Page _page) const
{
	switch (_page)
	{
	case PAGE_6E:
	case PAGE_6F:
	case PAGE_D:
		return m_rom.isTIFamily();
	case PAGE_A:
	case PAGE_B:
	case PAGE_C:
		return true;
	default:
		return false;
	}
}

bool Microcontroller::waitingForPresetReceiveConfirmation() const
{
	for (const auto& parser : m_hdi08TxParsers)
	{
		if(parser.waitingForPreset())
			return true;
	}
	return false;
}

bool Microcontroller::presetWriteInProgress() const
{
	return !m_pendingPresetWrites.empty() || waitingForPresetReceiveConfirmation();
}

void Microcontroller::receiveUpgradedPreset()
{
	const auto waitingForPresetConfirmation = waitingForPresetReceiveConfirmation();

	if(waitingForPresetConfirmation)
		return;

	std::vector<uint8_t> upgradedPreset;
	m_hdi08TxParsers.front().getPresetData(upgradedPreset);

	if(upgradedPreset.empty())
		return;

	if (m_sentPresetProgram == 0xff)
	{
		LOG("Ignoring upgraded preset as it became obsolete");
		return;
	}

	LOG("Replacing edit buffer for " << (m_sentPresetIsMulti ? "multi" : "single") << " program " << static_cast<int>(m_sentPresetProgram) << " with upgraded preset");

	auto copyTo = [&upgradedPreset, this](TPreset& _preset)
	{
		std::copy(upgradedPreset.begin(), upgradedPreset.end(), _preset.begin());
	};

	if(m_sentPresetIsMulti)
	{
		copyTo(m_multiEditBuffer);
	}
	else if(m_sentPresetProgram == SINGLE || m_sentPresetProgram < m_singleEditBuffers.size())
	{
		auto& single = m_sentPresetProgram == SINGLE ? m_singleEditBuffer : m_singleEditBuffers[m_sentPresetProgram];

		// The firmware got the arpeggiator switched off, see sendPreset(). The TI copies page B 1 to 15 when it upgrades
		const auto arpMode = Arpeggiator::getArpMode(single, m_rom.isTIFamily());
		const auto switchedOff = firmwareArpMode(m_sentPresetProgram, PAGE_B, g_arpMode, arpMode) != arpMode;

		copyTo(single);

		if(switchedOff)
		{
			single[128 + g_arpMode] = arpMode;
			if(m_rom.isTIFamily())
				single[128 + g_arpModeParamTI] = arpMode;
		}
	}
}

bool Microcontroller::isValid(const TPreset& _preset, const bool _isMulti)
{
	// the first character of the name, see ROMFile::getSingleName/getMultiName. Byte 240 of a multi is the Part State of
	// its first part, which dropped multis from a saved state (BUG-10568)
	const auto c = _preset[_isMulti ? 4 : 240];
	return c >= 32 && c <= 127;
}

SysexBuffer Microcontroller::createSingleDump(const ROMFile& _rom, const BankNumber _bank, const uint8_t _program, const TPreset& _preset, const uint8_t _deviceId)
{
	SysexBuffer sysex;
	sysex.reserve(512 + 16);

	sysex.push_back(M_STARTOFSYSEX);
	sysex.push_back(0x00);
	sysex.push_back(0x20);
	sysex.push_back(0x33);
	sysex.push_back(0x01);
	sysex.push_back(_deviceId);

	sysex.push_back(DUMP_SINGLE);
	sysex.push_back(toMidiByte(_bank));
	sysex.push_back(_program);

	const auto presetSize = _rom.getSinglePresetSize();
	const auto modelABCsize = ROMFile::getSinglePresetSize(DeviceModel::ABC);

	for (size_t i = 0; i < modelABCsize; ++i)
		sysex.push_back(_preset[i]);

	// First checksum covers the ABC portion (256 bytes). All models include this.
	sysex.push_back(calcChecksum(sysex));

	// TI/TI2/Snow presets are 512 bytes. Append the extended data with a second
	// checksum that covers the entire message including the first checksum.
	if (presetSize > modelABCsize)
	{
		for (size_t i = modelABCsize; i < presetSize; ++i)
			sysex.push_back(_preset[i]);

		sysex.push_back(calcChecksum(sysex));
	}

	sysex.push_back(M_ENDOFSYSEX);

	return sysex;
}

SysexBuffer Microcontroller::createMultiDump(const ROMFile& _rom, const BankNumber _bank, const uint8_t _program, const TPreset& _preset, const uint8_t _deviceId)
{
	SysexBuffer sysex;
	sysex.reserve(512 + 16);

	sysex.push_back(M_STARTOFSYSEX);
	sysex.push_back(0x00);
	sysex.push_back(0x20);
	sysex.push_back(0x33);
	sysex.push_back(0x01);
	sysex.push_back(_deviceId);

	sysex.push_back(DUMP_MULTI);
	sysex.push_back(toMidiByte(_bank));
	sysex.push_back(_program);

	const auto presetSize = _rom.getMultiPresetSize();
	const auto modelABCsize = ROMFile::getSinglePresetSize(DeviceModel::ABC);

	for (size_t i = 0; i < modelABCsize; ++i)
		sysex.push_back(_preset[i]);

	sysex.push_back(calcChecksum(sysex));

	if (presetSize > modelABCsize)
	{
		for (size_t i = modelABCsize; i < presetSize; ++i)
			sysex.push_back(_preset[i]);

		sysex.push_back(calcChecksum(sysex));
	}

	sysex.push_back(M_ENDOFSYSEX);

	return sysex;
}
}
