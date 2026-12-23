#include "es5510_lowering.hpp"

namespace
{
	using namespace es5510;
	using namespace espJit;

	constexpr uint32_t kMask24 = 0x00ffffff;
	constexpr uint32_t kSign24 = 0x00800000;
	constexpr uint32_t kMax24 = 0x007fffff;

	constexpr uint8_t kAluCompare = 0x4;
	constexpr uint8_t kAluMove = 0x9;
	constexpr uint8_t kAluEnd = 0xf;

	constexpr uint8_t kRegMacLow = 0xf2;
	constexpr uint8_t kRegMacHigh = 0xf3;
	constexpr uint8_t kRegCcr = 0xfa;

	// The accumulator. Bit 48 differs from bit 47 exactly when an odd number of the additions since the last load
	// overflowed 48 bits, which is what the chip's sticky-toggle latch holds. Only explicit writes to MACL can part
	// the two; latchError is their difference.
	struct Accumulator
	{
		NodeId value = NoNode; // its low 50 bits count
		NodeId latchError = NoNode;
		bool inRange = false; // the latch is known to be clear and the value to fit 48 bits
		NodeId top = NoNode; // when inRange: the 48 bits in the upper part of a 64-bit word, or NoNode

		bool operator==(const Accumulator &_other) const { return value == _other.value && latchError == _other.latchError; }
	};

	class Lowering
	{
	public:
		Lowering(const std::array<DecodedInstruction, ProgramWords> &_program, const size_t _count, const uint32_t _reuseWindow)
			: m_program(_program), m_count(_count), m_gprs(g, GprCount, kMask24, _reuseWindow)
		{
			m_zero = g.constant(0);
			m_one = g.constant(1);
			m_dolCount = m_zero; // END empties the FIFO
			for (uint32_t i = 0; i < 5; ++i)
				m_flags[i] = {NoNode, i + 3};
		}

		std::vector<Node> run()
		{
			for (m_pc = 0; m_pc < m_count; ++m_pc)
				instruction();
			end();
			return std::move(g.nodes);
		}

	private:
		// ---- pipeline, in the order of ES5510::execute_one() ----

		void instruction()
		{
			const DecodedInstruction &instr = m_program[m_pc];
			Stage &stage = m_stages[m_pc];

			stage.ramAddress = issueRam(instr);

			const NodeId pop = g.isNotZero(m_dolCount);
			if (m_pc >= 1)
				commitMac(m_pc - 1);
			else
				m_shadow = accumulator();
			if (m_pc >= 2)
				applyRam(m_pc - 2, pop);

			// The MAC reads its operands before the previous ALU result arrives.
			stage.macC = instr.op_select.mac_src == SrcDstReg ? readRegister(instr.c_reg) : read(m_dil);
			stage.macD = readRegister(instr.d_reg);

			if (m_pc >= 1)
			{
				commitAlu(m_pc - 1);
				m_stages[m_pc - 1].ramData = read(m_dol0);
			}

			stage.valid = m_one;
			if (instr.skippable)
			{
				const NodeId cmr = read(m_cmr);
				const NodeId hit = g.isNotZero(g.mask(g.and_(packFlags(), cmr), FlagMask));
				const NodeId skip = g.xor_(hit, g.mask(g.shr(cmr, 2), 1));
				stage.valid = g.xor_(skip, m_one);
			}

			if (instr.alu_op != kAluEnd)
			{
				stage.aluA = instr.op_select.alu_src == SrcDstReg ? readRegister(instr.a_reg) : read(m_dil);
				stage.aluB = readRegister(instr.b_reg);
			}
		}

		void end()
		{
			// END is a multiplier and RAM issue like any other; halting completes both.
			m_pc = m_count;
			commitMac(m_count - 1);
			if (m_count >= 2)
				applyRam(m_count - 2, g.isNotZero(m_dolCount));
			m_stages[m_count - 1].ramData = read(m_dol0);
			applyRam(m_count - 1, g.isNotZero(m_dolCount));

			storeAccumulators();
			if (m_flags[0].node != NoNode)
				write(m_ccr, packFlags());
			for (Field *field : {&m_ser[0], &m_ser[1], &m_ser[2], &m_ser[3], &m_ser[4], &m_ser[5], &m_ser[6], &m_ser[7], &m_ccr, &m_cmr, &m_dil,
								 &m_memsiz, &m_memmask, &m_memincrement, &m_memshift, &m_dlength, &m_abase, &m_bbase, &m_dbase, &m_sigreg,
								 &m_mulshift, &m_dol0, &m_dol1})
				field->storeIfChanged(g);
		}

		NodeId issueRam(const DecodedInstruction &_instr)
		{
			const auto access = _instr.ram_control.access;
			if (access == RamControlIO)
				return NoNode;
			const NodeId offset = readGpr(static_cast<uint8_t>(m_pc));
			NodeId address = NoNode;
			if (access == RamControlDelay)
				address = g.mod(g.add(offset, read(m_dbase)), g.add(read(m_dlength), read(m_memincrement)));
			else
				address = g.add(offset, read(access == RamControlTableA ? m_abase : m_bbase));
			const NodeId shift = read(m_memshift);
			const NodeId mask = g.and_(read(m_memmask), g.shlVar(g.constant(DramMask), shift));
			return g.shrVar(g.and_(address, mask), shift);
		}

		void applyRam(const size_t _pc, const NodeId _pop)
		{
			const RamControl control = m_program[_pc].ram_control;
			const Stage &stage = m_stages[_pc];
			const bool io = control.access == RamControlIO;
			if (control.cycle != RamCycleWrite)
				write(m_dil, io ? m_zero : g.shl(g.source(Op::Read16, 0, 0xffff, stage.ramAddress), 8));
			if (control.cycle == RamCycleRead)
				return;
			if (control.cycle == RamCycleWrite && !io)
				g.effect(Op::Write16, 0, stage.ramAddress, g.shr(stage.ramData, 8));

			const NodeId shift = g.and_(_pop, g.lessU(m_one, m_dolCount));
			if (!g.is(shift, 0))
				write(m_dol0, g.select(shift, read(m_dol1), read(m_dol0)));
			m_dolCount = g.select(g.and_(_pop, g.isNotZero(m_dolCount)), g.sub(m_dolCount, m_one), m_dolCount);
		}

		void push(const NodeId _value, const NodeId _valid)
		{
			// A word pushed into a full FIFO replaces both.
			const NodeId second = g.and_(_valid, g.isZero(g.xor_(m_dolCount, m_one)));
			const NodeId first = g.and_(_valid, g.xor_(second, m_one));
			if (!g.is(first, 0))
				write(m_dol0, g.select(first, _value, read(m_dol0)));
			if (!g.is(second, 0))
				write(m_dol1, g.select(second, _value, read(m_dol1)));
			m_dolCount = g.select(_valid, g.add(second, m_one), m_dolCount);
		}

		void commitMac(const size_t _pc)
		{
			const DecodedInstruction &instr = m_program[_pc];
			const Stage &stage = m_stages[_pc];

			// Both factors sit in the upper 24 bits of a word, so the product shifted by one or two has its 48 bits
			// in the upper part of the double word and the wrap at 48 bits comes free.
			const NodeId product =
				g.shlVarX(g.mulWide(g.shl(stage.macC, 8), g.shl(stage.macD, 8)), read(m_mulshift));

			Accumulator next;
			next.latchError = m_zero;
			const bool ontoZero = instr.accumulate && accumulator().inRange && g.is(accumulator().value, 0);
			if (instr.accumulate && !ontoZero)
			{
				const Accumulator old = accumulator();
				next = {g.addX(old.value, g.sarX(product, 16)), old.latchError, false, NoNode};
				if (next.value == old.value)
					next = old;
			}
			else
			{
				next = {g.sarX(product, 16), m_zero, true, product};
			}

			m_shadow = next;
			if (g.is(stage.valid, 1))
				m_accumulator = next;
			else
				m_accumulator = selectAccumulator(stage.valid, next, accumulator());

			if (instr.op_select.mac_dst & SrcDstReg)
				writeRegister(instr.c_reg, high(next), stage.valid);
			if (instr.op_select.mac_dst & SrcDstDelay)
				push(high(next), stage.valid);
		}

		void commitAlu(const size_t _pc)
		{
			const DecodedInstruction &instr = m_program[_pc];
			const Stage &stage = m_stages[_pc];
			if (instr.alu_op == kAluEnd)
				return;

			std::array<Flag, 5> flags; // Z, LT, V, C, N
			const NodeId result = alu(instr.alu_op, stage.aluA, stage.aluB, flags);

			const bool toRegister = instr.alu_op != kAluCompare && (instr.op_select.alu_dst & SrcDstReg);
			if (toRegister)
				writeRegister(instr.a_reg, result, stage.valid);
			if (instr.alu_op != kAluCompare && (instr.op_select.alu_dst & SrcDstDelay))
				push(result, stage.valid);

			if (instr.skippable || instr.alu_op == kAluMove)
				return;
			for (size_t i = 0; i < flags.size(); ++i)
			{
				if (flags[i].node == NoNode)
					continue;
				// A result written to CCR meets the flags of its operation as a wired AND.
				if (toRegister && instr.a_reg == kRegCcr)
					m_flags[i] = {g.and_(flagBit(m_flags[i]), flagBit(flags[i])), 0};
				else
					m_flags[i] = flags[i];
			}
		}

		// ---- ALU ----

		NodeId alu(const uint8_t _op, const NodeId _a, const NodeId _b, std::array<Flag, 5> &_flags)
		{
			// References, not a structured binding: C++17 does not let a lambda capture one (Apple clang refuses)
			auto &z = _flags[0];
			auto &lt = _flags[1];
			auto &v = _flags[2];
			auto &c = _flags[3];
			auto &n = _flags[4];
			const Flag clear{m_zero, 0};
			// N, V and LT = N ^ V, with N and V both in bit 23
			auto setSigned = [&](const NodeId _n, const NodeId _v) {
				n = {_n, 23};
				v = {_v, 23};
				lt = {g.xor_(_n, _v), 23};
			};
			switch (_op)
			{
			case 0x0: // ADD
			case 0x2: // ADDU
			{
				const NodeId raw = g.add(_a, _b);
				const NodeId wrapped = g.mask(raw, kMask24);
				const NodeId result = _op == 0x0 ? g.shr(g.satAdd(g.shl(_a, 8), g.shl(_b, 8)), 8) : wrapped;
				setSigned(result, g.and_(g.xor_(_a, raw), g.xor_(_b, raw)));
				c = {raw, 24};
				z = {g.isZero(wrapped), 0};
				return result;
			}
			case 0x1: // SUB
			case 0x3: // SUBU
			case 0x4: // CMP
			{
				const NodeId raw = g.sub(_a, _b);
				const NodeId wrapped = g.mask(raw, kMask24);
				const NodeId result = _op == 0x1 ? g.shr(g.satSub(g.shl(_a, 8), g.shl(_b, 8)), 8) : wrapped;
				setSigned(result, g.and_(g.xor_(_a, _b), g.xor_(_a, raw)));
				c = {g.lessU(_a, _b), 0};
				z = {g.isZero(wrapped), 0};
				return result;
			}
			case 0x5: // AND
			case 0x6: // OR
			case 0x7: // XOR
			{
				const NodeId result = _op == 0x5 ? g.and_(_a, _b) : _op == 0x6 ? g.or_(_a, _b) : g.xor_(_a, _b);
				n = {result, 23};
				z = {g.isZero(result), 0};
				return result;
			}
			case 0x8: // ABS, one's complement
			{
				const NodeId top = g.shl(_b, 8);
				const NodeId result = g.mask(g.xor_(_b, g.sar(top, 31)), kMask24);
				n = clear;
				c = {_b, 23};
				z = {g.isZero(result), 0};
				return result;
			}
			case 0xa: // ASL2
			case 0xb: // ASL8
			{
				const uint32_t shift = _op == 0xa ? 2 : 8;
				const NodeId top = g.shl(_b, 8);
				const NodeId result = g.shr(g.satShl(top, shift), 8);
				n = {result, 23};
				v = {g.isNotZero(g.xor_(g.sar(g.shl(top, shift), shift), top)), 0};
				z = {g.isZero(g.mask(g.shl(_b, shift), kMask24)), 0};
				return result;
			}
			case 0xc: // LS15
			{
				const NodeId result = g.mask(g.shl(_b, 15), kMax24);
				n = clear;
				c = {_b, 8};
				z = {g.isZero(result), 0};
				return result;
			}
			case 0xd: // DIFF: V comes from the A bus
			{
				const NodeId max = g.constant(kMax24);
				const NodeId raw = g.sub(max, _b);
				const NodeId result = g.mask(raw, kMask24);
				setSigned(result, g.xor_(_a, _b));
				c = {g.lessU(max, _b), 0};
				z = {g.isZero(result), 0};
				return result;
			}
			case 0xe: // ASR
			{
				const NodeId result = g.or_(g.shr(_b, 1), g.mask(_b, kSign24));
				n = {_b, 23};
				c = {_b, 0};
				z = {g.isZero(result), 0};
				return result;
			}
			default: // MOV
				return _b;
			}
		}

		NodeId flagBit(const Flag &_flag)
		{
			return g.mask(g.shr(_flag.node == NoNode ? read(m_ccr) : _flag.node, _flag.bit), 1);
		}

		// The flags as m_ccr has them.
		NodeId packFlags()
		{
			for (Flag &flag : m_flags)
				if (flag.node == NoNode)
					flag.node = read(m_ccr);
			return espJit::packFlags(g, m_flags, 3);
		}

		// ---- accumulator ----

		Accumulator accumulator()
		{
			if (m_accumulator.value == NoNode)
			{
				m_accumulator.value = g.source(Op::Load64, offsetof(Registers, m_machl), ~0ull);
				m_accumulator.latchError =
					g.xor_(g.source(Op::LoadU8, offsetof(Registers, m_mac_overflow), 1), outOfRange(m_accumulator.value));
				m_initialAccumulator = m_accumulator;
			}
			return m_accumulator;
		}
		NodeId outOfRange(const NodeId _value)
		{
			const NodeId upper = g.low32(g.shrX(_value, 32));
			return g.mask(g.xor_(g.shr(upper, 15), g.shr(upper, 16)), 1);
		}
		NodeId latch(const Accumulator &_acc) { return _acc.inRange ? m_zero : g.xor_(outOfRange(_acc.value), _acc.latchError); }
		NodeId rawHigh(const Accumulator &_acc)
		{
			if (_acc.top != NoNode)
				return g.extract24(_acc.top, 40);
			return g.extract24(_acc.value, 24);
		}
		// What saturated reads give follows bit 47 the other way round.
		NodeId railHigh(const Accumulator &_acc) { return g.select(bit47(_acc), g.constant(kMax24), g.constant(kSign24)); }
		NodeId railLow(const Accumulator &_acc) { return g.select(bit47(_acc), g.constant(kMask24), m_zero); }
		NodeId bit47(const Accumulator &_acc) { return g.mask(g.low32(g.shrX(_acc.value, 47)), 1); }

		NodeId high(const Accumulator &_acc)
		{
			if (_acc.inRange)
				return rawHigh(_acc);
			if (g.is(_acc.latchError, 0))
			{
				// Bits 24 to 48 are the result with one bit too many: doubling them with saturation limits it to 24.
				const NodeId half = g.low32(g.shrX(_acc.value, 17));
				return g.shr(g.satAdd(half, half), 8);
			}
			return g.select(latch(_acc), railHigh(_acc), rawHigh(_acc));
		}

		Accumulator selectAccumulator(const NodeId _condition, const Accumulator &_a, const Accumulator &_b)
		{
			if (_a == _b)
				return _a;
			return {g.selectX(_condition, _a.value, _b.value), g.select(_condition, _a.latchError, _b.latchError), _a.inRange && _b.inRange, NoNode};
		}

		NodeId readMac(const bool _high)
		{
			const Accumulator committed = accumulator();
			if (_high && m_shadow == committed)
				return high(committed);
			const NodeId raw = _high ? rawHigh(committed) : g.extract24(committed.value, 0);
			const NodeId railed = latch(m_shadow);
			return g.is(railed, 0) ? raw : g.select(railed, _high ? railHigh(m_shadow) : railLow(m_shadow), raw);
		}

		void writeMac(const bool _high, const NodeId _value, const NodeId _valid)
		{
			const Accumulator old = accumulator();
			const NodeId wide = g.zextX(_value);
			Accumulator next;
			if (_high)
			{
				next.value = g.orX(g.andX(old.value, kMask24), g.shlX(wide, 24));
				next.latchError = m_zero;
			}
			else
			{
				next.value = g.orX(g.andX(old.value, static_cast<int64_t>(kMask24) << 24), wide);
				next.latchError = latch(old);
			}
			next.value = g.sarX(g.shlX(next.value, 16), 16);
			next.inRange = g.is(next.latchError, 0);
			m_accumulator = selectAccumulator(_valid, next, old);
			m_shadow = selectAccumulator(_valid, next, m_shadow);
		}

		void storeAccumulators()
		{
			auto wrapped = [&](const Accumulator &_acc) { return _acc.inRange ? _acc.value : g.sarX(g.shlX(_acc.value, 14), 14); };
			const Accumulator acc = accumulator();
			if (!(acc == m_initialAccumulator) || m_initialAccumulator.value == NoNode)
			{
				g.effect(Op::Store64, offsetof(Registers, m_machl), wrapped(acc));
				g.effect(Op::StoreU8, offsetof(Registers, m_mac_overflow), latch(acc));
			}
			g.effect(Op::Store64, offsetof(Registers, m_mac_sat), wrapped(m_shadow));
			g.effect(Op::StoreU8, offsetof(Registers, m_mac_shadow_overflow), latch(m_shadow));
		}

		// ---- registers ----

		NodeId read(Field &_field) { return _field.read(g); }
		void write(Field &_field, const NodeId _value) { _field.now = _value; }
		void write(Field &_field, const NodeId _value, const NodeId _valid) { _field.write(g, _value, _valid); }

		NodeId readGpr(const uint8_t _index) { return m_gprs.read(_index, static_cast<uint32_t>(m_pc)); }

		static uint8_t serialIndex(const uint8_t _index) { return static_cast<uint8_t>(_index - 0xea); }

		NodeId readRegister(const uint8_t _index)
		{
			if (_index < GprCount)
				return readGpr(_index);
			if (_index >= 0xea && _index <= 0xf1)
				return g.shl(read(m_ser[serialIndex(_index)]), 8);
			auto address = [&](Field &_field) { return g.or_(read(_field), g.constant(0x0f)); };
			switch (_index)
			{
			case kRegMacLow:
				return readMac(false);
			case kRegMacHigh:
				return readMac(true);
			case 0xf4:
				return read(m_dil);
			case 0xf5:
				return address(m_dlength);
			case 0xf6:
				return address(m_abase);
			case 0xf7:
				return address(m_bbase);
			case 0xf8:
				return address(m_dbase);
			case 0xf9:
				return g.or_(g.mask(read(m_sigreg), 0x00c00000), g.constant(0x003fffff));
			case kRegCcr:
				return g.or_(g.shl(packFlags(), 16), g.constant(0x0007ffff));
			case 0xfb:
				return g.or_(g.shl(read(m_cmr), 16), g.constant(0x0003ffff));
			case 0xfc:
				return g.constant(kMask24);
			case 0xfd:
				return g.constant(kSign24);
			case 0xfe:
				return g.constant(kMax24);
			default:
				return m_zero;
			}
		}

		void writeRegister(const uint8_t _index, const NodeId _value, const NodeId _valid)
		{
			if (_index < GprCount)
			{
				m_gprs.write(_index, _value, _valid, static_cast<uint32_t>(m_pc));
				return;
			}
			if (_index >= 0xea && _index <= 0xf1)
			{
				write(m_ser[serialIndex(_index)], g.shr(_value, 8), _valid);
				return;
			}
			switch (_index)
			{
			case kRegMacLow:
				writeMac(false, _value, _valid);
				break;
			case kRegMacHigh:
				writeMac(true, _value, _valid);
				break;
			case 0xf4: // MEMSIZ
			{
				const NodeId shift = g.countLowOnes(_value);
				const NodeId increment = g.shlVar(m_one, shift);
				const NodeId size = g.sub(increment, m_one);
				const NodeId mask = g.mask(g.xor_(size, g.constant(kMask24)), kMask24);
				write(m_memshift, shift, _valid);
				write(m_memsiz, size, _valid);
				write(m_memmask, mask, _valid);
				write(m_memincrement, increment, _valid);
				write(m_dbase, g.and_(read(m_dbase), mask), _valid);
				break;
			}
			case 0xf5:
				write(m_dlength, g.mask(_value, 0x00fffff0), _valid);
				break;
			case 0xf6:
				write(m_abase, g.mask(_value, 0x00fffff0), _valid);
				break;
			case 0xf7:
				write(m_bbase, g.mask(_value, 0x00fffff0), _valid);
				break;
			case 0xf8:
				write(m_dbase, g.mask(_value, 0x00fffff0), _valid);
				break;
			case 0xf9:
				write(m_sigreg, _value, _valid);
				write(m_mulshift, g.sub(g.constant(2), g.mask(g.shr(_value, 22), 1)), _valid);
				break;
			case kRegCcr:
			{
				const NodeId packed = g.select(_valid, g.mask(g.shr(_value, 16), FlagMask), g.is(_valid, 1) ? m_zero : packFlags());
				for (uint32_t i = 0; i < 5; ++i)
					m_flags[i] = {packed, i + 3};
				break;
			}
			case 0xfb:
				write(m_cmr, g.mask(g.shr(_value, 16), FlagMask | FlagNot), _valid);
				break;
			default:
				break;
			}
		}

		struct Stage
		{
			NodeId ramAddress = NoNode;
			NodeId ramData = NoNode; // the FIFO head one instruction after the issue
			NodeId macC = NoNode;
			NodeId macD = NoNode;
			NodeId aluA = NoNode;
			NodeId aluB = NoNode;
			NodeId valid = NoNode; // not skipped
		};

		Graph g;
		const std::array<DecodedInstruction, ProgramWords> &m_program;
		const size_t m_count;
		size_t m_pc = 0;
		NodeId m_zero = NoNode;
		NodeId m_one = NoNode;

		std::array<Stage, ProgramWords> m_stages;
		GprFile m_gprs;
		std::array<Flag, 5> m_flags; // Z, LT, V, C, N; a node of NoNode is the initial m_ccr
		Accumulator m_accumulator;
		Accumulator m_initialAccumulator;
		Accumulator m_shadow;
		NodeId m_dolCount = NoNode;

		std::array<Field, 8> m_ser{Field::u16(offsetof(Registers, m_ser0r), 0xffff), Field::u16(offsetof(Registers, m_ser0l), 0xffff),
								   Field::u16(offsetof(Registers, m_ser1r), 0xffff), Field::u16(offsetof(Registers, m_ser1l), 0xffff),
								   Field::u16(offsetof(Registers, m_ser2r), 0xffff), Field::u16(offsetof(Registers, m_ser2l), 0xffff),
								   Field::u16(offsetof(Registers, m_ser3r), 0xffff), Field::u16(offsetof(Registers, m_ser3l), 0xffff)};
		Field m_ccr = Field::u8(offsetof(Registers, m_ccr), FlagMask);
		Field m_cmr = Field::u8(offsetof(Registers, m_cmr), FlagMask | FlagNot);
		Field m_dil = Field::u32(offsetof(Registers, m_dil), kMask24);
		Field m_memsiz = Field::u32(offsetof(Registers, m_memsiz), kMask24);
		Field m_memmask = Field::u32(offsetof(Registers, m_memmask), kMask24);
		Field m_memincrement = Field::u32(offsetof(Registers, m_memincrement), 0x01ffffff);
		Field m_memshift = Field::u32(offsetof(Registers, m_memshift), 0x1f);
		Field m_dlength = Field::u32(offsetof(Registers, m_dlength), kMask24);
		Field m_abase = Field::u32(offsetof(Registers, m_abase), kMask24);
		Field m_bbase = Field::u32(offsetof(Registers, m_bbase), kMask24);
		Field m_dbase = Field::u32(offsetof(Registers, m_dbase), kMask24);
		Field m_sigreg = Field::u32(offsetof(Registers, m_sigreg), kMask24);
		Field m_mulshift = Field::u32(offsetof(Registers, m_mulshift), 3);
		Field m_dol0 = Field::u32(offsetof(Registers, m_dol), kMask24);
		Field m_dol1 = Field::u32(offsetof(Registers, m_dol) + sizeof(int32_t), kMask24);
	};
} // namespace

namespace es5510
{
	std::optional<espJit::Program> lower(const std::array<uint64_t, ProgramWords> &_program, const bool _ioCallbacks, const uint32_t _reuseWindow)
	{
		std::array<DecodedInstruction, ProgramWords> decoded;
		for (size_t pc = 0; pc < ProgramWords; ++pc)
		{
			decoded[pc] = decode(_program[pc]);
			if (_ioCallbacks && decoded[pc].ram_control.access == RamControlIO)
				return {};
			if (decoded[pc].alu_op != kAluEnd)
				continue;
			// run_once() releases HALT for the first instruction, so an END there runs a second time.
			if (pc == 0)
				return {};
			Block block;
			block.nodes = Lowering(decoded, pc + 1, _reuseWindow).run();
			markLive(block);
			espJit::Program result;
			result.gprOffset = offsetof(Registers, m_gpr);
			result.memoryOffset = offsetof(Registers, m_dram_data);
			result.blocks.push_back(std::move(block));
			return result;
		}
		return {};
	}
} // namespace es5510
