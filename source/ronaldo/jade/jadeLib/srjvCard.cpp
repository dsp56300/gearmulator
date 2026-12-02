#include "srjvCard.h"

#include "jadePresetDecoder.h"
#include "jadeSysex.h"
#include "rom.h"

#include <algorithm>
#include <array>
#include <cstring>

namespace jadeLib::srjv
{
	namespace
	{
		constexpr size_t   BlockSize        = 0x100000;
		constexpr uint32_t PatchStrideJv80  = 362;	// 26-byte common + 4 x 84-byte tones
		constexpr uint32_t PatchStrideJd990 = 379;	// [1 layer byte][378 packed]
		constexpr uint8_t  ModelJv80        = 0x02;
		constexpr uint8_t  ModelJd990       = 0x03;

		// Public JD-990 patch: tone t at 0x76 + 0x5C*t (jadeSysex.h sub-blocks).
		constexpr uint32_t ToneBase = 0x76;
		constexpr uint32_t ToneSize = 0x5C;

		constexpr uint8_t WaveSourceInt  = 0;
		constexpr uint8_t WaveSourceCard = 1;
		constexpr uint8_t WaveSourceExp  = 2;

		uint32_t be(const uint8_t* _p, const uint32_t _n)
		{
			uint32_t v = 0;
			for (uint32_t i = 0; i < _n; ++i)
				v = (v << 8) | _p[i];
			return v;
		}

		std::string readString(const uint8_t* _p, const size_t _n)
		{
			std::string s;
			for (size_t i = 0; i < _n && _p[i]; ++i)
				s += (_p[i] >= 0x20 && _p[i] < 0x7F) ? static_cast<char>(_p[i]) : '.';
			while (!s.empty() && s.back() == ' ')
				s.pop_back();
			return s;
		}

		// JV-80 records pack fields least-significant bit first (SRJV encoder layout).
		class BitReader
		{
		public:
			explicit BitReader(const uint8_t* _data) : m_data(_data) {}

			uint32_t u(const uint32_t _bits)
			{
				uint32_t v = 0;
				for (uint32_t i = 0; i < _bits; ++i, ++m_pos)
					v |= static_cast<uint32_t>((m_data[m_pos >> 3] >> (m_pos & 7)) & 1) << i;
				return v;
			}

			int32_t s(const uint32_t _bits)
			{
				auto v = static_cast<int32_t>(u(_bits));
				if (v >= (1 << (_bits - 1)))
					v -= 1 << _bits;
				return v;
			}

			void skip(const uint32_t _bits) { m_pos += _bits; }

		private:
			const uint8_t* m_data;
			uint32_t       m_pos = 0;
		};

		struct Jv80Tone
		{
			uint8_t waveGroup, wave, fxmByte, toneSwitch;
			uint8_t veloRangeLow, veloRangeHigh, volumeSwitch, hold1Switch;
			uint8_t ctlDest[3][4];		// modulation / aftertouch / expression
			int8_t  ctlSense[3][4];
			uint8_t lfoForm[2], lfoOffset[2], lfoSync[2], lfoRate[2], lfoDelay[2], lfoFadeTime[2], lfoFadePol[2];
			uint8_t lfoFadeNeg[2];		// pad bit after sync; the fade handler reads its sign from here
			int8_t  lfoDepthPitch[2], lfoDepthTvf[2], lfoDepthTva[2];
			int8_t  pitchCoarse, pitchFine;
			uint8_t pitchRandom, panKF, pitchKF, penvTimeKF;
			int8_t  penvVeloLevel;
			uint8_t penvVeloOnTime, penvVeloOffTime;
			int8_t  penvDepth;
			uint8_t penvT[4];
			int8_t  penvL[4];
			uint8_t cutoff, resonance, resonanceMode, cutoffKF, tvfTimeKF, tvfVeloCurve, filterMode;
			int8_t  tvfVeloLevel;
			uint8_t tvfVeloOnTime, tvfVeloOffTime;
			int8_t  tvfDepth;
			uint8_t tvfT[4], tvfL[4];
			uint8_t tvaLevel, pan, toneDelayTime, tvaLevelKF, tvaTimeKF, tvaVeloCurve, toneDelayMode;
			int8_t  tvaVeloLevel;
			uint8_t tvaVeloOnTime, tvaVeloOffTime;
			uint8_t tvaT[4], tvaL[3];
			uint8_t dryLevel, reverbSend, chorusSend;
		};

		struct Jv80Patch
		{
			char    name[12];
			uint8_t veloSwitch, reverbType, reverbLevel, reverbTime, reverbFeedback;
			uint8_t chorusType, chorusLevelRaw, chorusDepth, chorusRate, chorusFeedback, chorusOutput;
			uint8_t analogFeel, patchLevel, patchPan;
			int8_t  bendRangeDown;
			uint8_t bendRangeUp, keyAssign, soloLegato, portamentoSW, portamentoMode, portamentoType, portamentoTime;
			Jv80Tone tone[4];
		};

		Jv80Patch parseJv80Record(const uint8_t* _rec)
		{
			Jv80Patch p{};
			BitReader r(_rec);

			for (char& c : p.name)
				c = static_cast<char>(r.u(8));
			p.reverbType     = static_cast<uint8_t>(r.u(3));
			p.chorusType     = static_cast<uint8_t>(r.u(2));
			r.skip(2);
			p.veloSwitch     = static_cast<uint8_t>(r.u(1));
			p.reverbLevel    = static_cast<uint8_t>(r.u(8)) & 0x7F;
			p.reverbTime     = static_cast<uint8_t>(r.u(8));
			p.reverbFeedback = static_cast<uint8_t>(r.u(8));
			p.chorusLevelRaw = static_cast<uint8_t>(r.u(8));	// bit 7 selects the alt wet response
			p.chorusDepth    = static_cast<uint8_t>(r.u(8));
			p.chorusRate     = static_cast<uint8_t>(r.u(7));
			p.chorusOutput   = static_cast<uint8_t>(r.u(1));
			p.chorusFeedback = static_cast<uint8_t>(r.u(8));
			p.analogFeel     = static_cast<uint8_t>(r.u(8));
			p.patchLevel     = static_cast<uint8_t>(r.u(8));
			p.patchPan       = static_cast<uint8_t>(r.u(8));
			p.bendRangeDown  = static_cast<int8_t>(r.s(8));
			p.bendRangeUp    = static_cast<uint8_t>(r.u(4));
			// Bit order is portamento mode, solo legato, portamento switch, then key assign.
			p.portamentoMode = static_cast<uint8_t>(r.u(1));
			p.soloLegato     = static_cast<uint8_t>(r.u(1));
			p.portamentoSW   = static_cast<uint8_t>(r.u(1));
			p.keyAssign      = static_cast<uint8_t>(r.u(1));
			p.portamentoTime = static_cast<uint8_t>(r.u(7));
			p.portamentoType = static_cast<uint8_t>(r.u(1));

			for (int ti = 0; ti < 4; ++ti)
			{
				auto& t = p.tone[ti];
				t.waveGroup  = static_cast<uint8_t>(r.u(2));
				r.skip(5);	// the SRJV project places FXM here; the firmware reads byte 2 instead
				t.toneSwitch = static_cast<uint8_t>(r.u(1));
				const auto waveL = r.u(4);
				const auto waveM = r.u(4);
				t.wave = static_cast<uint8_t>((waveM << 4) | waveL);
				t.fxmByte = _rec[26 + 84 * ti + 2];		// bit 7 = FXM on, low nibble = depth
				r.skip(8);
				t.veloRangeLow  = static_cast<uint8_t>(r.u(8));
				t.veloRangeHigh = static_cast<uint8_t>(r.u(8));

				for (int g = 0; g < 3; ++g)
				{
					for (int i = 0; i < 4; ++i)
						t.ctlDest[g][i] = static_cast<uint8_t>(r.u(4));
					for (int i = 0; i < 4; ++i)
						t.ctlSense[g][i] = static_cast<int8_t>(r.s(8));
				}

				for (int l = 0; l < 2; ++l)
				{
					t.lfoForm[l]    = static_cast<uint8_t>(r.u(3));
					t.lfoOffset[l]  = static_cast<uint8_t>(r.u(3));
					t.lfoSync[l]    = static_cast<uint8_t>(r.u(1));
					t.lfoFadeNeg[l] = static_cast<uint8_t>(r.u(1));
					// full rate byte incl. the bit-7 pad: the firmware indexes the
					// (256-wide) rate tables with the whole byte
					t.lfoRate[l]    = static_cast<uint8_t>(r.u(8));
					const auto dL = r.u(4);
					const auto dM = r.u(4);
					t.lfoDelay[l]  = static_cast<uint8_t>((dM << 4) | dL);
					t.lfoFadeTime[l] = static_cast<uint8_t>(r.u(7));
					t.lfoFadePol[l]  = static_cast<uint8_t>(r.u(1));
				}
				for (int l = 0; l < 2; ++l)
				{
					t.lfoDepthPitch[l] = static_cast<int8_t>(r.s(8));
					t.lfoDepthTvf[l]   = static_cast<int8_t>(r.s(8));
					t.lfoDepthTva[l]   = static_cast<int8_t>(r.s(8));
				}

				t.pitchCoarse = static_cast<int8_t>(r.s(8));
				t.pitchFine   = static_cast<int8_t>(r.s(8));
				t.pitchRandom = static_cast<uint8_t>(r.u(4));
				t.panKF       = static_cast<uint8_t>(r.u(4));
				t.pitchKF     = static_cast<uint8_t>(r.u(4));
				t.penvTimeKF  = static_cast<uint8_t>(r.u(4));
				t.penvVeloLevel   = static_cast<int8_t>(r.s(8));
				t.penvVeloOnTime  = static_cast<uint8_t>(r.u(4));
				t.penvVeloOffTime = static_cast<uint8_t>(r.u(4));
				t.penvDepth = static_cast<int8_t>(r.s(8));
				for (int i = 0; i < 4; ++i)
				{
					t.penvT[i] = static_cast<uint8_t>(r.u(8));
					t.penvL[i] = static_cast<int8_t>(r.s(8));
				}

				t.cutoff        = static_cast<uint8_t>(r.u(8));
				t.resonance     = static_cast<uint8_t>(r.u(7));
				t.resonanceMode = static_cast<uint8_t>(r.u(1));
				t.cutoffKF      = static_cast<uint8_t>(r.u(4));
				t.tvfTimeKF     = static_cast<uint8_t>(r.u(4));
				t.tvfVeloCurve  = static_cast<uint8_t>(r.u(3));
				t.filterMode    = static_cast<uint8_t>(r.u(2));
				r.skip(3);
				t.tvfVeloLevel   = static_cast<int8_t>(r.s(8));
				t.tvfVeloOnTime  = static_cast<uint8_t>(r.u(4));
				t.tvfVeloOffTime = static_cast<uint8_t>(r.u(4));
				t.tvfDepth = static_cast<int8_t>(r.s(8));
				for (int i = 0; i < 4; ++i)
				{
					t.tvfT[i] = static_cast<uint8_t>(r.u(8));
					t.tvfL[i] = static_cast<uint8_t>(r.u(8));
				}

				t.tvaLevel = static_cast<uint8_t>(r.u(8));
				const auto panL = r.u(4);
				const auto panM = r.u(4);
				t.pan = static_cast<uint8_t>((panM << 4) | panL);
				// The low nibble comes first.
				const auto tdA = r.u(4);
				const auto tdB = r.u(4);
				t.toneDelayTime = static_cast<uint8_t>((tdB << 4) | tdA);
				t.tvaLevelKF    = static_cast<uint8_t>(r.u(4));
				t.tvaTimeKF     = static_cast<uint8_t>(r.u(4));
				t.tvaVeloCurve  = static_cast<uint8_t>(r.u(3));
				t.toneDelayMode = static_cast<uint8_t>(r.u(2));
				r.skip(1);
				t.volumeSwitch = static_cast<uint8_t>(r.u(1));
				t.hold1Switch  = static_cast<uint8_t>(r.u(1));
				t.tvaVeloLevel   = static_cast<int8_t>(r.s(8));
				t.tvaVeloOnTime  = static_cast<uint8_t>(r.u(4));
				t.tvaVeloOffTime = static_cast<uint8_t>(r.u(4));
				for (int i = 0; i < 4; ++i)
				{
					t.tvaT[i] = static_cast<uint8_t>(r.u(8));
					if (i < 3)
						t.tvaL[i] = static_cast<uint8_t>(r.u(8));
				}
				t.dryLevel   = static_cast<uint8_t>(r.u(8));
				t.reverbSend = static_cast<uint8_t>(r.u(8));
				t.chorusSend = static_cast<uint8_t>(r.u(8));
			}
			return p;
		}

		// Byte offsets in the normalized v1.05 program ROM.
		namespace table
		{
			constexpr size_t Level = 0x2e55c;
			constexpr size_t AnalogFeel = 0x2e5dd;
			constexpr size_t PortaRate = 0x2e65d;
			constexpr size_t ChorusRate = 0x2e76d;
			constexpr size_t ChorusDepth = 0x2e7ed;
			constexpr size_t DelayTap = 0x2eadb;
			constexpr size_t DelayFbk = 0x2eb5b;
			constexpr size_t DelayTap23 = 0x2ebdb;
			constexpr size_t ReverbTime = 0x2ec53;
			constexpr size_t WaveInt = 0x2eede;
			constexpr size_t FxmDepth = 0x2ef5f;
			constexpr size_t ToneDelayTime = 0x2ef72;
			constexpr size_t RandPitch = 0x2eff2;
			constexpr size_t PitchKf = 0x2f002;
			constexpr size_t Kf50 = 0x2f012;
			constexpr size_t VeloTime = 0x2f052;
			constexpr size_t TimeKf = 0x2f061;
			constexpr size_t Time = 0x2f070;
			constexpr size_t Sens = 0x2f0f0;
			constexpr size_t Cutoff = 0x2f173;
			constexpr size_t CutoffKf = 0x2f1f3;
			constexpr size_t TvfDepth = 0x2f203;
			constexpr size_t BiasLevel = 0x2f262;
			constexpr size_t TvaKfLevel = 0x2f271;
			constexpr size_t TvaKfPoint = 0x2f2f1;
			constexpr size_t Pan = 0x2f980;
			constexpr size_t PanKf = 0x2fa01;
			constexpr size_t TvaLvl = 0x2fa2e;
			constexpr size_t LfoDepthPitch = 0x2faae;
			constexpr size_t LfoDepthTvf = 0x2faee;
			constexpr size_t LfoDepthTva = 0x2fb2e;
			constexpr size_t LfoDelay = 0x2fbf4;
			constexpr size_t LfoFade = 0x2fc75;
			constexpr size_t CsLfoB = 0x2fd0e;
			constexpr size_t CsPitch = 0x2fd8e;
			constexpr size_t CsLevel = 0x2fe0e;
			constexpr size_t CsLevelMod = 0x2fe8e;
			constexpr size_t CsLfoA = 0x2fece;
			constexpr size_t WetNormal = 0x3a3f3;
			constexpr size_t WetAlt = 0x3a473;
			constexpr size_t LfoRate = 0x3a4f3;
			constexpr size_t LfoRateRnd = 0x3a573;
		}

		uint8_t clamp100(const int _v) { return static_cast<uint8_t>(std::clamp(_v, 0, 100)); }

		// linear velocity sense: 50 +- |v|*50/32, clamped
		uint8_t linSense(const int _v)
		{
			const int r = std::min((std::abs(_v) * 50) >> 5, 50);
			return static_cast<uint8_t>(_v < 0 ? 50 - r : 50 + r);
		}

		// pitch-coarse corrections for specific JV-880 INT waves (0-based)
		int coarseAdjust(const uint8_t _jvWave)
		{
			switch (_jvWave)
			{
			case 17: case 44: case 48: case 52: case 78: return -12;
			case 55:           return 12;
			case 77: case 79:  return -7;
			case 99:           return 5;
			default:           return 0;
			}
		}

		// control-source depth, dispatched on the JV destination value
		uint8_t csDepth(const uint8_t* _rom, const uint8_t _jvDest, const int8_t _v, const Jv80Tone& _t)
		{
			// The firmware indexes these curves with the full wrapped byte.
			const auto i = static_cast<uint8_t>(static_cast<uint8_t>(_v) + 64);
			switch (_jvDest)
			{
			case 0:  return 50;						// OFF
			case 1:  return _rom[table::CsPitch + i];				// pitch
			case 2:
			case 3:
			case 11:
			case 12: return _rom[table::Level + i];				// cutoff / resonance / LFO1-rate...
			case 5:
			case 6:  return _rom[table::CsLfoA + i];				// P-LFO2 / F-LFO1
			case 7:
			case 8:
			case 9:
			case 10: return _rom[table::CsLfoB + i];				// F-LFO2 / A-LFO1/2 / ...
			case 4:									// LEVEL: base modulated by TVA level
			default:
				{
					const int base = _rom[table::CsLevel + i];
					const int m = (0x80 - _t.tvaLevel) & 0xFF;
					if (i < 0x40)
						return static_cast<uint8_t>((base - ((_rom[table::CsLevelMod + 0x3F - i] * m) >> 7)) & 0xFF);
					return static_cast<uint8_t>((base + ((_rom[table::CsLevelMod + i - 0x40] * m) >> 7)) & 0xFF);
				}
			}
		}

		// wet level for reverb/chorus: average send of the switched-on tones,
		// scaled by the (raw) level and shaped by a response table
		uint8_t wetLevel(const uint8_t _rawLevel, const Jv80Patch& _p, const bool _chorus, const uint8_t* _tbl)
		{
			int sum = _p.tone[0].toneSwitch ? (_chorus ? _p.tone[0].chorusSend : _p.tone[0].reverbSend) : 0;
			int n = _p.tone[0].toneSwitch ? 1 : 0;
			for (int t = 1; t < 4; ++t)
			{
				if (!_p.tone[t].toneSwitch)
					continue;
				sum += _chorus ? _p.tone[t].chorusSend : _p.tone[t].reverbSend;
				++n;
			}
			if (!n)
				return _tbl[0];
			return _tbl[((sum / n) * _rawLevel >> 7) & 0x7F];
		}

		void convertTone(const uint8_t* _rom, const Jv80Tone& _t, uint8_t* o, const CardSlot _slot)
		{
			const uint8_t grp = _t.waveGroup & 3;
			int coarse = _t.pitchCoarse;

			if (grp == 0)		// INT: map onto the JD-990's copy of the JV-880 waves
			{
				const uint32_t jd = _rom[table::WaveInt + std::min<uint8_t>(_t.wave, 128)] - 1;
				o[0] = WaveSourceInt;
				o[1] = static_cast<uint8_t>(jd >> 7);
				o[2] = static_cast<uint8_t>(jd & 0x7F);
				coarse += coarseAdjust(_t.wave);
			}
			else
			{
				// Group 1 = "this card's own waves": the JD-990 source that plays
				// them is whichever slot the card is fitted in (EXP for an SR-JV
				// board, CARD for a PCM-slot data card - e.g. the SL-JD80 sound
				// library's drum patches). Other groups reference a data card.
				const auto own = _slot == CardSlot::PcmCard ? WaveSourceCard : WaveSourceExp;
				o[0] = grp == 1 ? own : WaveSourceCard;
				o[1] = _t.wave >> 7;
				o[2] = _t.wave & 0x7F;
			}
			o[3] = 3;			// FXM color
			o[4] = (_t.fxmByte & 0x80) ? _rom[table::FxmDepth + (_t.fxmByte & 0x0F)] : 0;
			o[5] = 0;			// sync slave

			// tone delay; time 128 = KEY-OFF forces the K-OFF mode
			if (_t.toneDelayTime >= 128)
			{
				o[6] = 2;
				o[7] = 0;
			}
			else
			{
				o[6] = _t.toneDelayMode == 2 ? 1 : 0;	// NORMAL/HOLD -> 0, PLAY-MATE -> 1
				o[7] = _rom[table::ToneDelayTime + _t.toneDelayTime];
			}

			// coarse: byte-arithmetic like the firmware (negative underflow
			// clamps to the maximum)
			const auto cb = static_cast<uint8_t>(coarse + 48);
			o[8] = cb > 96 ? 96 : cb;
			o[9] = clamp100(_t.pitchFine + 50);
			o[10] = _rom[table::RandPitch + _t.pitchRandom];
			o[11] = _rom[table::PitchKf + _t.pitchKF];
			{
				const auto x = static_cast<uint8_t>(_t.penvDepth + 12);
				o[12] = x >= 12 ? x : static_cast<uint8_t>(24 - x);
			}
			o[13] = 1;			// bender on

			// pitch envelope. The firmware folds the depth to its magnitude and
			// flips the level signs when the depth was negative; levels go
			// through the velocity-sense curve, the velo sense through its own.
			{
				const int flip = _t.penvDepth < 0 ? -1 : 1;
				const auto pl = [_rom, flip](const int8_t _v)
				{
					return _rom[table::Sens + std::clamp(flip * _v + 64, 0, 127)];
				};
				const int pvi = std::min(std::abs(static_cast<int>(_t.penvVeloLevel)), 127);
				o[14] = clamp100(_t.penvVeloLevel < 0 ? 50 - _rom[table::Kf50 + pvi] : 50 + _rom[table::Kf50 + pvi]);
				o[15] = _rom[table::VeloTime + std::min<uint8_t>(_t.penvVeloOnTime, 14)];
				o[16] = _rom[table::TimeKf + std::min<uint8_t>(_t.penvTimeKF, 14)];
				o[17] = 50;
				o[18] = _rom[table::Time + _t.penvT[0]];
				o[19] = pl(_t.penvL[0]);
				o[20] = _rom[table::Time + _t.penvT[2]];
				o[21] = pl(_t.penvL[2]);
				o[22] = _rom[table::Time + _t.penvT[3]];
				o[23] = pl(_t.penvL[3]);
			}

			// TVF. JV OFF becomes an HPF at zero with neutral key-follow/depth.
			o[24] = _t.filterMode == 1 ? 2 : 0;
			if (_t.filterMode == 0)
			{
				o[25] = 0;
				o[26] = 0;
				o[27] = 10;
				o[28] = 50;
			}
			else
			{
				o[25] = _rom[table::Cutoff + _t.cutoff];
				o[26] = _t.resonance >> (_t.resonanceMode ? 1 : 2);
				o[27] = _rom[table::CutoffKf + _t.cutoffKF];
				const int depth = _t.tvfDepth;
				const int magnitude = std::abs(depth) <= 63 ? _rom[table::TvfDepth + std::abs(depth)] : 0;
				o[28] = static_cast<uint8_t>(depth < 0 ? 50 - magnitude : 50 + magnitude);
			}
			o[29] = linSense(_t.tvfVeloLevel);
			o[30] = _rom[table::VeloTime + std::min<uint8_t>(_t.tvfVeloOnTime, 14)];
			o[31] = _rom[table::TimeKf + std::min<uint8_t>(_t.tvfTimeKF, 14)];
			for (int i = 0; i < 4; ++i)
			{
				o[32 + i * 2] = _rom[table::Time + _t.tvfT[i]];
				o[33 + i * 2] = _rom[table::Level + _t.tvfL[i]];
			}

			// TVA level + bias emulate the JV level-key-follow via the bias
			// block, with per-KF level/point tables.
			{
				const uint8_t kf = std::min<uint8_t>(_t.tvaLevelKF, 14);
				const uint8_t lv = _t.tvaLevel;
				if (kf == 7)
				{
					o[40] = _rom[table::Level + lv];
					o[41] = 1;
					o[42] = 60;
					o[43] = 10;
				}
				else
				{
					const int pair = kf < 7 ? kf : 14 - kf;
					const auto curveIndex = pair * 256 + lv;
					const auto level = _rom[table::TvaKfLevel + curveIndex];
					const auto point = _rom[table::TvaKfPoint + curveIndex];
					o[40] = _rom[table::Level + level];
					if (kf < 7)
					{
						const int pt = 0x78 - point;
						o[41] = 0;
						o[42] = static_cast<uint8_t>(pt < 0 ? 0x7F : pt);
					}
					else
					{
						o[41] = 1;
						o[42] = point;
					}
					o[43] = _rom[table::BiasLevel + kf];
				}

				// near-silent tones: the firmware floors a converted level <= 3
				// to 0 unless a modulation/aftertouch route targets LEVEL (its
				// sense byte must differ from 0x40), which pins it to 3 instead
				if (o[40] <= 3)
				{
					bool modulated = false;
					for (int g = 0; g < 2 && !modulated; ++g)
					{
						for (int i = 0; i < 4; ++i)
						{
							if (static_cast<uint8_t>(_t.ctlSense[g][i]) != 0x40 && _t.ctlDest[g][i] == 4)
							{
								modulated = true;
								break;
							}
						}
					}
					o[40] = modulated ? 3 : 0;
				}
			}
			o[44] = _rom[table::Pan + std::min<uint8_t>(_t.pan, 128)];
			o[45] = _rom[table::PanKf + std::min<uint8_t>(_t.panKF, 14)];
			o[46] = linSense(_t.tvaVeloLevel);
			o[47] = _rom[table::VeloTime + std::min<uint8_t>(_t.tvaVeloOnTime, 14)];
			o[48] = _rom[table::TimeKf + std::min<uint8_t>(_t.tvaTimeKF, 14)];
			for (int i = 0; i < 4; ++i)
			{
				o[49 + i * 2] = _rom[table::Time + _t.tvaT[i]];
				if (i < 3)
					o[50 + i * 2] = _rom[table::TvaLvl + _t.tvaL[i]];
			}
			{
				static constexpr uint8_t curveMap[7] = {2, 2, 2, 4, 4, 5, 6};
				o[56] = curveMap[std::min<uint8_t>(_t.tvaVeloCurve, 6)];
			}
			o[57] = 1;			// hold control

			// LFOs
			static constexpr uint8_t formMap[6] = {0, 1, 2, 3, 5, 6};
			static constexpr uint8_t offsetMap[5] = {2, 2, 1, 0, 0};
			for (int l = 0; l < 2; ++l)
			{
				uint8_t* lo = o + 58 + l * 9;
				const uint8_t form = std::min<uint8_t>(_t.lfoForm[l], 5);
				lo[0] = formMap[form];
				// RND rate curve exactly for forms 4/5; the full rate byte
				// (incl. its pad bit) is the index, as in the firmware
				lo[1] = _rom[(_t.lfoForm[l] == 4 || _t.lfoForm[l] == 5 ? table::LfoRateRnd : table::LfoRate) + _t.lfoRate[l]];
				lo[2] = _rom[table::LfoDelay + std::min<uint8_t>(_t.lfoDelay[l], 128)];
				// fade sign = bit 7 of this LFO's form byte (the pad after sync)
				{
					const uint8_t fi = _t.lfoFadeTime[l] | (_t.lfoFadePol[l] << 7);
					lo[3] = clamp100(_t.lfoFadeNeg[l] ? 50 - _rom[table::LfoFade + fi] : 50 + _rom[table::LfoFade + fi]);
				}
				lo[4] = offsetMap[std::min<uint8_t>(_t.lfoOffset[l], 4)];
				lo[5] = _t.lfoSync[l];
				const auto depth = [](const uint8_t* _tbl, const int8_t _v)
				{
					const int i = std::min(std::abs(static_cast<int>(_v)), 63);
					return clamp100(_v < 0 ? 50 - _tbl[i] : 50 + _tbl[i]);
				};
				lo[6] = depth(_rom + table::LfoDepthPitch, _t.lfoDepthPitch[l]);
				lo[7] = depth(_rom + table::LfoDepthTvf, _t.lfoDepthTvf[l]);
				lo[8] = depth(_rom + table::LfoDepthTva, _t.lfoDepthTva[l]);
			}

			// control sources: cs1 <- modulation matrix, cs2 <- aftertouch (the
			// expression matrix is dropped, matching the firmware)
			for (int g = 0; g < 2; ++g)
			{
				uint8_t* co = o + 76 + g * 8;
				for (int s = 0; s < 4; ++s)
				{
					const uint8_t d = _t.ctlDest[g][s];
					co[s * 2]     = d ? static_cast<uint8_t>(d - 1) : 0;
					co[s * 2 + 1] = csDepth(_rom, d, _t.ctlSense[g][s], _t);
				}
			}
		}

		void convertPatch(const uint8_t* _rom, const Jv80Patch& _p, uint8_t* _pub, const CardSlot _slot)
		{
			std::memset(_pub, 0, sysex::PatchSize);
			uint8_t* pub = _pub;

			std::memset(pub, ' ', 16);
			std::memcpy(pub, _p.name, 12);
			for (int i = 0; i < 16; ++i)
				if (pub[i] < 0x20 || pub[i] >= 0x7F)
					pub[i] = ' ';

			pub[0x10] = _rom[table::Level + _p.patchLevel];
			pub[0x11] = _rom[table::Level + _p.patchPan];
			pub[0x12] = _rom[table::AnalogFeel + _p.analogFeel];
			pub[0x13] = 0;
			pub[0x14] = static_cast<uint8_t>(std::clamp<int>(-_p.bendRangeDown, 0, 127));
			pub[0x15] = _p.bendRangeUp;
			pub[0x16] = 0;					// tone control source 1 = MOD
			pub[0x17] = 1;					// tone control source 2 = AFTERTOUCH

			uint8_t layer = 0;
			for (int t = 0; t < 4; ++t)
				if (_p.tone[t].toneSwitch)
					layer |= 1 << t;
			pub[0x18] = layer;
			pub[0x19] = 1;					// firmware: edit tone always B

			pub[0x1A] = _p.portamentoSW;
			pub[0x1B] = 1 - _p.portamentoMode;	// LEGATO/NORMAL order swaps
			pub[0x1C] = _p.portamentoType;
			pub[0x1D] = _p.portamentoType ? _rom[table::PortaRate + _p.portamentoTime]
			                              : static_cast<uint8_t>((_p.portamentoTime * 5) >> 3);
			pub[0x1E] = _p.keyAssign;
			pub[0x1F] = _p.soloLegato;
			pub[0x20] = 0;

			static constexpr uint8_t eqFlat[7] = {0, 15, 8, 0, 15, 1, 15};
			std::memcpy(pub + 0x21, eqFlat, 7);
			pub[0x28] = 0;
			pub[0x29] = 0;
			for (int t = 0; t < 4; ++t)
			{
				pub[0x2A + t] = 0;
				pub[0x2E + t] = 127;
			}

			// velocity ranges: the firmware keeps the side whose bound is
			// farther from 64
			for (int t = 0; t < 4; ++t)
			{
				const auto& tn = _p.tone[t];
				if (_p.veloSwitch)
				{
					const int dl = std::abs(tn.veloRangeLow - 64);
					const int dh = std::abs(tn.veloRangeHigh - 64);
					if (dh >= dl)
					{
						pub[0x32 + t] = 2;
						pub[0x36 + t] = tn.veloRangeLow;
					}
					else
					{
						pub[0x32 + t] = 1;
						pub[0x36 + t] = tn.veloRangeHigh;
					}
					// the temp-area setter clamps to the velocity point range (min 1)
					if (pub[0x36 + t] == 0)
						pub[0x36 + t] = 1;
				}
				else
				{
					pub[0x32 + t] = 0;
					pub[0x36 + t] = 64;
				}
				pub[0x3A + t] = 0;
			}

			// effects balance: average dry vs max(avg rev send, avg cho send)
			{
				int dry = 0, rev = 0, cho = 0;
				for (const auto& tn : _p.tone)
				{
					dry += tn.dryLevel;
					rev += tn.reverbSend;
					cho += tn.chorusSend;
				}
				dry >>= 2; rev >>= 2; cho >>= 2;
				const int wet = std::max(rev, cho);
				pub[0x3E] = static_cast<uint8_t>((dry + wet) ? (wet * 100) / (dry + wet) : 0);
			}

			// group A block (bypassed), values as the firmware writes them
			static constexpr uint8_t groupA[28] = {0, 0, 50, 1, 0, 50, 0, 0, 0, 0, 0, 0, 50, 50,
			                                       0, 0, 50, 50, 50, 15, 15, 15, 15, 15, 15, 0, 50, 50};
			std::memcpy(pub + 0x3F, groupA, sizeof(groupA));

			// group B: chorus / delay / reverb
			const uint8_t revType = _p.reverbType;
			const bool delayType = revType >= 6;
			pub[0x5B] = 0;
			pub[0x5C] = 1;
			pub[0x5D] = delayType ? 1 : 0;
			pub[0x5E] = delayType ? 0 : 1;

			{
				static constexpr uint8_t choDelay[3] = {51, 51, 67};
				const int ty = std::min<uint8_t>(_p.chorusType, 2);
				const uint8_t rateIdx = _p.chorusRate | (_p.chorusOutput << 7);
				pub[0x5F] = _rom[table::ChorusRate + ty * 256 + rateIdx];
				pub[0x60] = ty == 2 ? _rom[table::ChorusDepth + ty * 256 + _p.chorusDepth]
				                    : static_cast<uint8_t>((_rom[table::ChorusDepth + ty * 256 + rateIdx] * _p.chorusDepth) / 127 + 1);
				pub[0x61] = choDelay[ty];
				const uint8_t fb = _p.chorusFeedback;
				pub[0x62] = static_cast<uint8_t>(50 + (((fb >= 64) ? fb + 1 : fb) >> 2));
				pub[0x63] = wetLevel(_p.chorusLevelRaw, _p, true,
				                     (_p.chorusLevelRaw & 0x80) ? _rom + table::WetAlt : _rom + table::WetNormal);
			}

			{
				const uint8_t tap = _rom[table::DelayTap + _p.reverbTime];
				const uint8_t lvl = _rom[table::Level + _p.reverbLevel];
				pub[0x64] = 0;
				pub[0x65] = 0;
				pub[0x66] = tap;
				pub[0x67] = revType != 7 ? lvl : 0;
				pub[0x68] = 0;
				pub[0x69] = revType == 7 ? _rom[table::DelayTap23 + tap] : tap;
				pub[0x6A] = revType != 6 ? lvl : 0;
				pub[0x6B] = 0;
				pub[0x6C] = tap;
				pub[0x6D] = revType != 6 ? lvl : 0;
				// the temp-area setter clamps to the JD delay feedback range (max 98)
				pub[0x6E] = std::min<uint8_t>(_rom[table::DelayFbk + _p.reverbFeedback], 98);
			}

			// The firmware leaves the reverb-block parameters untouched for the
			// JV delay reverb types (the block is switched off); we write the
			// type-5 values instead so the output is deterministic.
			{
				static constexpr uint8_t jdType[6] = {0, 1, 2, 3, 3, 3};
				static constexpr uint8_t consts[6][3] = {{10, 10, 9}, {10, 10, 9}, {10, 20, 13},
				                                          {20, 20, 13}, {20, 20, 13}, {20, 20, 13}};
				const int rt = delayType ? 5 : revType;
				pub[0x6F] = jdType[rt];
				pub[0x70] = consts[rt][0];
				pub[0x71] = consts[rt][1];
				pub[0x72] = consts[rt][2];
				pub[0x73] = _rom[table::ReverbTime + std::max(rt - 1, 0) * 128 + _p.reverbTime];
				pub[0x74] = wetLevel(_p.reverbLevel, _p, false, _rom + table::WetNormal);
			}
			pub[0x75] = 1;

			for (int t = 0; t < 4; ++t)
				convertTone(_rom, _p.tone[t], pub + ToneBase + ToneSize * t, _slot);
		}

		// Temp-patch DT1 dump: common (0x76) + four 0x5C tone blocks, the same
		// sub-block split the firmware answers RQ1 with (see jadePresetDecoder).
		synthLib::SysexBuffer emitTempPatch(const uint8_t* _pub)
		{
			static constexpr uint32_t offs[5] = { 0x00, 0x76, 0xD2, 0x12E, 0x18A };
			static constexpr uint32_t lens[5] = { 0x76, 0x5C, 0x5C, 0x5C, 0x5C };
			const uint32_t base = sysex::makeAddress(sysex::AreaTempPatch, 0, 0, 0);
			synthLib::SysexBuffer dump;
			for (int i = 0; i < 5; ++i)
			{
				const auto dt1 = sysex::buildDT1(base + offs[i], _pub + offs[i], lens[i]);
				dump.insert(dump.end(), dt1.begin(), dt1.end());
			}
			return dump;
		}
	}

	CardInfo getCardInfo(const std::vector<uint8_t>& _logical)
	{
		CardInfo info;
		if (_logical.size() < BlockSize || (_logical.size() % BlockSize) != 0)
			return info;

		const auto blocks = static_cast<uint32_t>(_logical.size() / BlockSize);
		for (uint32_t b = 0; b < blocks; ++b)
		{
			const uint8_t* h = _logical.data() + static_cast<size_t>(b) * BlockSize;
			const uint8_t model = h[0x53];
			const uint32_t numPatches = be(h + 0x66, 2);
			const uint32_t patchTbl = be(h + 0x8C, 4);

			if (b == 0)
			{
				info.name = readString(h + 0x20, 16);
				info.date = readString(h + 0x30, 10);
				info.multisampleCount = be(h + 0x62, 2);
			}

			if (!numPatches || !patchTbl)
				continue;
			if (patchTbl >= _logical.size())
				continue;

			if (model == ModelJv80 && !info.jv80PatchCount &&
				patchTbl + static_cast<size_t>(numPatches) * PatchStrideJv80 <= _logical.size())
			{
				info.jv80PatchCount = numPatches;
				info.jv80PatchTable = patchTbl;
			}
			else if (model == ModelJd990 && !info.jd990PatchCount &&
				patchTbl + static_cast<size_t>(numPatches) * PatchStrideJd990 <= _logical.size())
			{
				info.jd990PatchCount = numPatches;
				info.jd990PatchTable = patchTbl;
			}
			else if (model == 0x05 && !info.jv1080PatchCount &&
				patchTbl + static_cast<size_t>(numPatches) * 401 <= _logical.size())
			{
				info.jv1080PatchCount = numPatches;
				info.jv1080PatchTable = patchTbl;
			}
		}
		return info;
	}

	synthLib::SysexBuffer decodePatch(const std::vector<uint8_t>& _logical, const CardInfo& _info, const uint32_t _index,
		const Rom& _firmware, const CardSlot _slot)
	{
		if (_index >= _info.patchCount())
			return {};

		uint8_t pub[sysex::PatchSize];

		if (_info.hasNativeBank())
		{
			// Native bit-packed JD-990 record, same encoding as the firmware's
			// preset pools: [layer byte][378 packed], extract table indexes the
			// packed part.
			const uint8_t* rec = _logical.data() + _info.jd990PatchTable + static_cast<size_t>(_index) * PatchStrideJd990;
			decodeRecord(rec + 1, g_presetPatchTable, pub, sysex::PatchSize);
			pub[0x18] = rec[0] >> 4;
			pub[0x19] = rec[0] & 0x0F;
		}
		else
		{
			return decodePatchJv80(_logical, _info, _index, _firmware, _slot);
		}

		return emitTempPatch(pub);
	}

	synthLib::SysexBuffer decodePatchJv80(const std::vector<uint8_t>& _logical, const CardInfo& _info, const uint32_t _index,
		const Rom& _firmware, const CardSlot _slot)
	{
		if (_index >= _info.jv80PatchCount || !_firmware.isValid())
			return {};

		uint8_t pub[sysex::PatchSize];
		const uint8_t* rec = _logical.data() + _info.jv80PatchTable + static_cast<size_t>(_index) * PatchStrideJv80;
		const auto jv = parseJv80Record(rec);
		convertPatch(_firmware.getData().data(), jv, pub, _slot);
		return emitTempPatch(pub);
	}
}
