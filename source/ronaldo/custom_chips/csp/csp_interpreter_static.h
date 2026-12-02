#pragma once

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "csp_common.h"
#include "csp_base.h"

template <class Variant = CSPVariantSDE>
class CSPInterpreterStatic : public CSPBase<Variant>
{
public:
	using Base = CSPBase<Variant>;
	using Base::instrCache;
	using Base::coefs;
	using Base::eramMask;
	using Base::eramDataMask;
	using Base::eramConnected;
	using Base::muted;
	using Base::writeIramOffset;
	using Base::readIramOffset;
	using Base::runtime;	// ERAM/IRAM/positions + I/O + carried pipeline state

	explicit CSPInterpreterStatic(CSPRuntime* _rt = nullptr) : Base(_rt) { this->m_memOffsBaked = false; }

	void clear()
	{
		Base::clear();
	}

	void cacheProgram()
	{
		Base::cacheProgram();
		this->carryPlan = assignRegs(instrCache, Variant::kPramLimit);
	}

	inline void runProgram()
	{
		CSPRuntime& rt = runtime();	// shared ERAM/IRAM/positions + serial+synth I/O
		rt.synthReadCount = 0;	// per-frame SynthBus read index (kHasSynthBus variants)
		cspCarryIn(rt, this->carryPlan);
		cspHostPassStart(rt);
		cspFaderTick(rt, muted, this->faderRate);
		// Variant::kPramLimit is a compile-time literal — loop bound folds
		int jumpAt[4] = {-1, -1, -1, -1};
		for (int pc = 0, limit = 0; pc < PRAM_SIZE && limit < Variant::kPramLimit; pc++, limit++)
		{
			if (jumpAt[limit & 3] >= 0)
			{
				pc = jumpAt[limit & 3];
				jumpAt[limit & 3] = -1;
			}

			CSPInstr &currentInstr = instrCache[pc];
			// A jump changes pc for the next slot, not this instruction's coefficient.
			const int32_t coef = coefs[pc];
			cspCmpTick(rt);

			// ERAM
			this->eramSlot(currentInstr);

			// NOP
			if (currentInstr.nop) continue;

			// Multiplier inputs
			int64_t mulInputA_24 = 0;
			int64_t mulInputB_16 = coef;

			// Store
			int32_t readAcc = 0;
			int64_t storedValue = 0;	// the 24-bit value a store writes
			if (currentInstr.storeDest != kStoreNone)
			{
				readAcc = currentInstr.access.save ? rt.accs[currentInstr.access.readReg] : 0;
				mulInputA_24 = readAcc;
				bool ovf = mulInputA_24 > 0x7fffff || mulInputA_24 < -0x800000;
				if (currentInstr.storeSaturate)
					mulInputA_24 = clamp_bits<24>(mulInputA_24);
				else
					mulInputA_24 = sign_extend<24>(mulInputA_24);
				storedValue = mulInputA_24;

				const auto takeJump = [&] { jumpAt[(limit + 3) & 3] = coef & 0x3ff; };
				switch (currentInstr.storeDest)
				{
				case kStoreSynthBus:
					// SynthBus is a 24-bit parallel input bus (no store address, just an IRAM destination)
					if constexpr (Variant::kHasSynthBus)
						mulInputA_24 = rt.synthInput[rt.synthReadCount++ & 31];
					else
						mulInputA_24 = sign_extend<24>(0x800000);
					writeIramOffset(currentInstr.memOffs, mulInputA_24);
					break;

				case kStoreIram:
					writeIramOffset(currentInstr.memOffs, mulInputA_24);
					break;

				case kStoreSerialIn:
					mulInputA_24 = rt.sioInput[currentInstr.serialIODestSlot];
					break;
				case kStoreSerialOut:
					rt.sioOutput[currentInstr.serialIODestSlot] = mulInputA_24;
					break;

				case kStoreERAMTap:
					mulInputA_24 = rt.eramReadLatch;
					writeIramOffset(currentInstr.memOffs, mulInputA_24);
					break;

				case kStoreERAMWriteLatch:
					rt.eramWriteLatch = mulInputA_24;
					break;
				case kStoreERAMVarOffset:
					// The multiplier and the coefficient registers see the 24-bit store value
					rt.eramVarOffset = (int64_t(readAcc) & ~int64_t(0xffffff)) | (mulInputA_24 & 0xffffff);
					rt.mulCoefA = (mulInputA_24 & 0x3ff) << 13;
					rt.mulCoefB = mulInputA_24;
					break;
				case kStoreHostInterface:
					rt.hostRegister = static_cast<int32_t>(mulInputA_24);
					if (limit < Variant::kHostReadbackSlots)
						rt.hostReadback = rt.hostRegister;
					break;
				case kStoreMulCoefA:
					rt.mulCoefA = mulInputA_24;
					break;
				case kStoreMulCoefB:
					rt.mulCoefB = mulInputA_24;
					break;

				case kStoreJmpAlways:
					takeJump();
					break;
				case kStoreJmpGT0:
					if (mulInputA_24 > 0)
						takeJump();
					break;
				case kStoreJmpOVF:
					if (ovf)
						takeJump();
					break;
				case kStoreJmpLT0:
					if (mulInputA_24 < 0)
						takeJump();
					break;
				case kStoreJmpEQ0:
					if (mulInputA_24 == 0)
						takeJump();
					break;
				case kStoreJmpGE0:
					if (mulInputA_24 >= 0)
						takeJump();
					break;

				default:
					break;
				}
			}
			else
			{
				mulInputA_24 = readIramOffset(currentInstr.memOffs);
				if (currentInstr.access.save)
				{
					const int64_t acc = rt.accs[currentInstr.access.readReg];
					storedValue = currentInstr.storeSaturate ? clamp_bits<24>(acc) : sign_extend<24>(acc);
				}
			}

			int64_t sumResult = currentInstr.accumulate ? rt.accs[currentInstr.access.srcReg] : 0;

			// Immediate load coef
			mulInputA_24 = currentInstr.useImm ? currentInstr.imm : mulInputA_24;

			// CMP opcode 5
			const bool opcode5ShouldSkip = cspCmpSkip(rt, currentInstr.access.save != kNone, storedValue);

			// Custom coef mult
			int64_t mulCoef = coef & 1 ? rt.mulCoefB : rt.mulCoefA;
			if (currentInstr.mulBFromVariable)
			{
				switch (coef & 7)
				{
				case 0x0:
					break; // invalid?
				case 0x1:
					mulInputB_16 = rt.faderGain << 4;
					break;
				case 0x2:
				case 0x3:
					break; // done elsewhere
				case 0x4:
				case 0x5:
					mulInputB_16 = ~(mulCoef >> 8);
					break;
				case 0x6:
				case 0x7:
					mulInputB_16 = mulCoef >> 8;
					break;
				}
			}

			// A skipped op zeroes the coefficient and the magnitude of input A, but A keeps its sign
			uint8_t signA = (mulInputA_24 >> (MUL_BITS_A - 1)) & 1;
			if (opcode5ShouldSkip)
			{
				mulInputA_24 = 0;
				mulInputB_16 = 0;
			}

			// Multiplier
			uint8_t signB = (mulInputB_16 >> (MUL_BITS_B - 1)) & 1;
			uint8_t finalSign = signA ^ signB;
			int64_t mulInputA_24_abs = mulInputA_24;
			int64_t mulInputB_16_abs = mulInputB_16;
			if (signA)
				mulInputA_24_abs = ~mulInputA_24_abs + 1;
			if (signB)
				mulInputB_16_abs = ~mulInputB_16_abs + 1;
			int64_t mulResult = mulInputA_24_abs * mulInputB_16_abs;
			if (finalSign && !currentInstr.mulShouldAbs4)
				mulResult = ~mulResult + 1;
			else if (finalSign)
				mulResult = mulResult - 1;

			// Interp
			if (currentInstr.mulBFromVariable && ((coef & 7) == 2 || (coef & 7) == 3))
			{
				mulInputB_16 = 0x8000 + ((~(mulCoef >= 0 ? mulCoef : ~mulCoef)) >> 8);
				if (mulCoef < 0)
					mulInputB_16 += 1;
				mulResult = mulInputA_24 * mulInputB_16;
				if (mulCoef < 0)
					mulResult = -mulResult;
			}

			// Abs
			if (currentInstr.mulShouldAbs8 && finalSign)
				mulResult = ~mulResult;

			// Neg
			if (currentInstr.mulForceNeg)
			{
				if (mulResult >= 0)
					mulResult = ~mulResult;
				mulResult &= MUL_MASK_R;
				if (mulInputA_24 == 0)
					mulResult = signB ? -0x4000000000 : 0x3fffffffff;
				if (mulInputB_16 == 0)
					mulResult = signA ? -0x4000000000 : 0x3fffffffff;
			}

			// Post multiplier scaler
			mulResult >>= currentInstr.scalerAmnt;

			// The accumulators are 30 bits wide and wrap.
			sumResult = sign_extend<ACC_BITS>(static_cast<int32_t>(sumResult + mulResult));

			rt.accs[currentInstr.access.destReg] = static_cast<int32_t>(sumResult);

			// CMP opcode 5
			if (currentInstr.mulShouldClamp5)
				cspCmpLatch(rt, sumResult);
		}
		cspCarryOut(rt, this->carryPlan);
		cspCmpPassEnd(rt);
		cspSerialPassEnd(rt, this->loadMode);
	}
};
