#include "n2xromdata.h"

#include <cassert>

#include "n2xtypes.h"

#include "baseLib/filesystem.h"

#include "synthLib/os.h"

namespace n2x
{
	template <uint32_t Size> RomData<Size>::RomData() : RomData(synthLib::findROM(MySize, MySize))
	{
	}

	template <uint32_t Size> RomData<Size>::RomData(const std::string& _filename)
	{
		if(_filename.empty())
			return;
		if(!baseLib::filesystem::readFile(m_data, _filename))
			return;
		if(m_data.size() != MySize)
			return;
		m_filename = _filename;
	}

	template <uint32_t Size> RomData<Size>::RomData(const std::vector<uint8_t>& _data, const std::string& _filename)
	{
		if(_data.size() != MySize)
			return;
		m_data = _data;
		m_filename = _filename;
	}

	template <uint32_t Size> void RomData<Size>::saveAs(const std::string& _filename) const
	{
		baseLib::filesystem::writeFile(_filename, m_data);
	}

	template<typename T> static inline T readBigEndian(const uint8_t* _bytes)
	{
		T result(_bytes[0]);
		for (unsigned n = 1; n < sizeof(T); ++n)
			result = result << 8 | T(_bytes[n]);
		return result;
	}

	// For convenience, _packedOffset counts from MSB, but _unpackedOffset counts from LSB.
	template<unsigned Size, typename T> static inline uint8_t extractBits(T _packed, unsigned _packedOffset, unsigned _unpackedOffset)
	{
		assert(Size + _packedOffset <= std::numeric_limits<T>::digits);
		assert(Size + _unpackedOffset <= std::numeric_limits<uint8_t>::digits);
		constexpr unsigned alignToLsbShift = std::numeric_limits<T>::digits - Size;
		T mask = std::numeric_limits<T>::max() >> alignToLsbShift << _unpackedOffset;
		int shift = int(alignToLsbShift - _packedOffset - _unpackedOffset);
		T shifted = shift < 0 ? _packed << -shift : _packed >> shift;
		return shifted & mask;
	}

	template<unsigned Size, typename T> static inline void extractPacked(unsigned _count, T _packed, unsigned _packedOffset, uint8_t* _unpacked, unsigned _unpackedOffset)
	{
		for (unsigned n = 0; n < _count; ++n)
			_unpacked[n] = extractBits<Size>(_packed, _packedOffset + Size*n, _unpackedOffset);
	}

	/*
		Bit-packed program format from MSB to LSB with names from the manual:
		bytes 0-3: osc2pitch 6-0, osc2pitchfine 6-0, mix 6-0, cutoff 6-0, osc1waveform 1-0, osc2waveform 1-0
		bytes 4-7: resonance 6-0, filterenvamt 6-0, pw 6-0, fmdepth 6-0, lfo1wave 1-0, lfo1dest 1-0
		bytes 8-11: filterenvattack 5-0, filterenvdecay 5-0, filterenvsustain 5-0, filterenvrelease 5-0, voicemode 1-0, filtertype 1-0, octshift 2-0, osc2kbdtrack 0
		bytes 12-15: ampenvattack 5-0, ampenvdecay 5-0, ampenvsustain 5-0, ampenvrelease 5-0, modenvdest 1-0, unison 0, auto 0, filtertype 2, lfo1wave 2, lfo1dest 2, lfo2dest/arpmode 3
		bytes 16-19: portamento 2-0, filterkbdtrack 1, distortion 0, ringmod 0, unused (contains garbage) 0, gain 6-0, modenvattack 6-0, modenvdecay 6-0, modwheeldest 2-0, sync 0
		bytes 20-23: modenvlevel 6-0, lfo1rate 6-0, lfo1level 6-0, lfo2rate 6-0, lfo2dest/arpmode 2-0, filterkbdtrack 0
		byte 24: arprange 6-0, filtervel 0
		bytes 25-49: *_sens 7-0
	*/
	template<uint32_t Size> void RomData<Size>::unpackProgram(const uint8_t* _packed, uint8_t* _unpacked)
	{
		uint32_t packed32[6];
		for (unsigned n = 0; n < 6; ++n)
			packed32[n] = readBigEndian<uint32_t>(_packed + n*4);
		extractPacked<7>(4, packed32[0], 0, _unpacked, 0); // osc2pitch, osc2pitchfine, mix, cutoff
		extractPacked<7>(4, packed32[1], 0, _unpacked + 4, 0); // resonance, filterenvamt, pw, fmdepth
		extractPacked<6>(4, packed32[2], 0, _unpacked + 8, 1); // filterenvattack, filterenvdecay, filterenvsustain, filterenvrelease
		extractPacked<6>(4, packed32[3], 0, _unpacked + 12, 1); // ampenvattack, ampenvdecay, ampenvsustain, ampenvrelease
		_unpacked[16] = extractBits<3>(packed32[4], 0, 4); // portamento
		extractPacked<7>(3, packed32[4], 7, _unpacked + 17, 0); // gain, modenvattack, modenvdecay
		extractPacked<7>(4, packed32[5], 0, _unpacked + 20, 0); // modenvlevel, lfo1rate, lfo1level, lfo2rate
		_unpacked[24] = extractBits<7>(_packed[24], 0, 0); // arprange
		for (int n = 25; n < 50; ++n)
			_unpacked[n] = _packed[n]; // *_sens
		_unpacked[50] = extractBits<2>(packed32[0], 28, 0); // osc1waveform
		_unpacked[51] = extractBits<2>(packed32[0], 30, 0); // osc2waveform
		_unpacked[52] =
			extractBits<1>(packed32[4], 31, 0) // sync
			| extractBits<1>(packed32[4], 5, 1) // ringmod
			| extractBits<1>(packed32[4], 4, 4); // distortion
		_unpacked[53] = // filtertype
			extractBits<2>(packed32[2], 26, 0)
			| extractBits<1>(packed32[3], 28, 2);
		_unpacked[54] = extractBits<1>(packed32[2], 31, 0); // osc2kbdtrack
		_unpacked[55] = // filterkbdtrack
			extractBits<1>(packed32[5], 31, 0)
			| extractBits<1>(packed32[4], 3, 1);
		_unpacked[56] = // lfo1wave
			extractBits<2>(packed32[1], 28, 0)
			| extractBits<1>(packed32[3], 29, 2);
		_unpacked[57] = // lfo1dest
			extractBits<2>(packed32[1], 30, 0)
			| extractBits<1>(packed32[3], 30, 2);
		_unpacked[58] = extractBits<2>(packed32[2], 24, 0); // voicemode
		_unpacked[59] = extractBits<3>(packed32[4], 28, 0); // modwheeldest
		_unpacked[60] = extractBits<1>(packed32[3], 26, 0); // unison
		_unpacked[61] = extractBits<2>(packed32[3], 24, 0); // modenvdest
		_unpacked[62] = extractBits<1>(packed32[3], 27, 0); // auto
		_unpacked[63] = extractBits<1>(_packed[24], 7, 0); // filtervel
		_unpacked[64] = extractBits<3>(packed32[2], 28, 0); // octshift
		_unpacked[65] = // lfo2dest/arpmode
			extractBits<3>(packed32[5], 28, 0)
			| extractBits<1>(packed32[3], 31, 3);
	}

	/*
		Bit-packed performance format from MSB to LSB with names from the manual:
		bytes 0-1: (midichan 3-0) [A,B,C,D]
		bytes 2-3: (lfo1sync 3-0) [A,B,C,D]
		bytes 4-5: (lfo2sync 3-0) [A,B,C,D]
		byte 6: (filterenvtrig 0) [A,B,C,D], globalmidichan 3-0
		byte 7: unused (contains zero) 3-0, (midichan enabled 0) [A,B,C,D]
		bytes 8-9: (filterenvtrigmidichan 3-0) [A,B,C,D]
		bytes 10-13: (filterenvtrignotenr 7-0) [A,B,C,D]
		byte 14: (ampenvtrig 0) [A,B,C,D], unused (contains zero) 3-0
		byte 15: unused (contains zero) 7-0
		bytes 16-17: (ampenvtrigmidichan 3-0) [A,B,C,D]
		bytes 18-21: (ampenvtrignotenr 7-0) [A,B,C,D]
		byte 22: (morftrig [A,B,C,D] 3-0, unused (contains zero) 3-0
		byte 23: unused (contains sign extension) 3-0, outmode[cd]+ outmode[ab] (mode for output c/d) 7-4
		bytes 24-25: (morftrigmidichan 3-0) [A,B,C,D]
		bytes 26-29: (morftrignotenr 7-0) [A,B,C,D]
		byte 30: bendrange 3-0, unisondetune 3-0
		byte 31: midiprogchange 0, midicntrl 0, outmode[cd]+ outmode[ab] 1-0, pedaltype 1-0, localcontrol 0, unused (contains zero) 0
		byte 32: mastertune 7-0
		byte 33: unused (contains zero) 7-0
		byte 34: selected_channel 7-0
		byte 35: keyboard split 0, splitpoint 6-0
		byte 36-39: (channel pressure amt. 2-0, channel pressure dest. 2-0, channel_actived 1-0) [A, B, C, D]
		bytes 40-43: (pgmselect 7-0) [A,B,C,D]
		bytes 44-47: (expression pedal amt. 2-0, expression pedal dest. 2-0, bankselect 1-0) [A, B, C, D]
	*/
	template<uint32_t Size> void RomData<Size>::unpackPerformance(const uint8_t* _packed, uint8_t* _unpacked)
	{
		for (int slot = 0; slot < 4; ++slot) {
			unpackProgram(_packed, _unpacked);
			_packed += g_programPackedSize;
			_unpacked += g_programUnpackedSize;
		}
		uint16_t midichan = readBigEndian<uint16_t>(_packed);
		uint16_t lfo1sync = readBigEndian<uint16_t>(_packed + 2);
		uint16_t lfo2sync = readBigEndian<uint16_t>(_packed + 4);
		uint16_t filterenvtrigmidichan = readBigEndian<uint16_t>(_packed + 8);
		uint16_t ampenvtrigmidichan = readBigEndian<uint16_t>(_packed + 16);
		uint16_t morftrigmidichan = readBigEndian<uint16_t>(_packed + 24);
		for (int slot = 0; slot < 4; ++slot)
		{
			auto unpackedSlot = _unpacked + slot;
			auto packedSlot = _packed + slot;
			unsigned offset4bits = slot*4;
			unpackedSlot[0] = extractBits<1>(_packed[7], 4 + slot, 0) ? 0xff : extractBits<4>(midichan, offset4bits, 0);
			unpackedSlot[4] = extractBits<4>(lfo1sync, offset4bits, 0);
			unpackedSlot[8] = extractBits<4>(lfo2sync, offset4bits, 0);
			unpackedSlot[12] = extractBits<1>(_packed[6], slot, 0); // filterenvtrig
			unpackedSlot[16] = extractBits<4>(filterenvtrigmidichan, offset4bits, 0);
			unpackedSlot[20] = packedSlot[10]; // filterenvtrignotenr
			unpackedSlot[24] = extractBits<1>(_packed[14], slot, 0); // ampenvtrig
			unpackedSlot[28] = extractBits<4>(ampenvtrigmidichan, offset4bits, 0);
			unpackedSlot[32] = packedSlot[18]; // ampenvtrignotenr
			unpackedSlot[36] = extractBits<1>(_packed[22], slot, 0); // morftrig
			unpackedSlot[40] = extractBits<4>(morftrigmidichan, offset4bits, 0);
			unpackedSlot[44] = packedSlot[26]; // morftrignotenr
			unpackedSlot[60] = extractBits<2>(packedSlot[36], 6, 0); // channel_actived
			unpackedSlot[64] = packedSlot[40]; // pgmselect
			unpackedSlot[68] = extractBits<2>(packedSlot[44], 6, 0); // bankselect
			unpackedSlot[72] = extractBits<3>(packedSlot[36], 0, 0); // channel pressure amt.
			unpackedSlot[76] = extractBits<3>(packedSlot[36], 3, 0); // channel pressure dest.
			unpackedSlot[80] = extractBits<3>(packedSlot[44], 0, 0); // expression pedal amt.
			unpackedSlot[84] = extractBits<3>(packedSlot[44], 3, 0); // expression pedal dest.
		}
		_unpacked[48] = extractBits<4>(_packed[30], 0, 0); // bendrange
		_unpacked[49] = extractBits<4>(_packed[30], 4, 0); // unisondetune
		_unpacked[50] = // outmode[cd]+ outmode[ab]
			extractBits<2>(_packed[31], 2, 0)
			| extractBits<4>(_packed[23], 4, 4); // mode for output c/d
		_unpacked[51] = extractBits<4>(_packed[6], 4, 0); // globalmidichan
		_unpacked[52] = extractBits<1>(_packed[31], 0, 0); // midiprogchange
		_unpacked[53] = extractBits<1>(_packed[31], 1, 0); // midicntrl
		_unpacked[54] = _packed[32]; // mastertune
		_unpacked[55] = extractBits<2>(_packed[31], 4, 0); // pedaltype
		_unpacked[56] = extractBits<1>(_packed[31], 6, 0); // localcontrol
		_unpacked[57] = 0; // Keyboard octave shift isn't stored in  the packed data.
		_unpacked[58] = _packed[34]; // selected_channel
		_unpacked[59] = 0; // Arpeggio MIDI Out isn't stored in the packed data.
		_unpacked[88] = extractBits<1>(_packed[35], 0, 0); // keyboard split
		_unpacked[89] = extractBits<7>(_packed[35], 1, 0); // splitpoint
		assert(extractBits<4>(_packed[7], 0, 0) == 0);
		assert(extractBits<4>(_packed[14], 4, 0) == 0);
		assert(_packed[15] == 0);
		assert(extractBits<4>(_packed[22], 4, 0) == 0);
		assert((_packed[23] & 0b1111'0000) == (_packed[23] & 0b0000'1000 ? 0b1111'0000 : 0));
		assert(extractBits<1>(_packed[31], 7, 0) == 0);
		assert(_packed[33] == 0);
	}

	template class RomData<g_flashSize>;
	template class RomData<g_romSize>;
}
