#include "espJit_internal.hpp"

#if CHIPS_JIT_X86_64

#include <asmjit/x86.h>

namespace espJit
{
	const uint32_t g_reuseWindow = 6;

	namespace
	{
		using namespace asmjit;

		class Emitter
		{
		public:
			Emitter(CodeHolder &_code, const Program &_program, const bool _bmi2) : c(&_code), m_program(_program), m_bmi2(_bmi2) {}

			bool run()
			{
				FuncNode *function = c.addFunc(FuncSignatureT<uint32_t, void *, uint32_t, uint32_t>());
				m_registers = c.newIntPtr();
				m_budget = c.newUInt32();
				const x86::Gp first = c.newUInt32();
				function->setArg(0, m_registers);
				function->setArg(1, first);
				function->setArg(2, m_budget);
				if (contains(m_program, {Op::Clamp48X}))
				{
					m_max48 = c.newInt64();
					m_min48 = c.newInt64();
					c.mov(m_max48, 0x00007fffffffffffll);
					c.mov(m_min48, -0x0000800000000000ll);
				}
				if (contains(m_program, {Op::Read16, Op::Write16}))
				{
					m_memory = c.newIntPtr();
					c.mov(m_memory, field(static_cast<int64_t>(m_program.memoryOffset), 8));
				}
				if (contains(m_program, {Op::Read32, Op::Write32}))
					for (const MemoryWindow &window : m_program.windows)
					{
						m_windows.push_back(c.newIntPtr());
						c.mov(m_windows.back(), reinterpret_cast<uint64_t>(window.data));
					}

				m_exit = c.newLabel();
				for (size_t i = 0; i < m_program.blocks.size(); ++i)
					m_labels.push_back(c.newLabel());
				for (size_t i = 1; i < m_labels.size(); ++i)
				{
					c.cmp(first, static_cast<uint32_t>(i));
					c.je(m_labels[i]);
				}
				for (size_t i = 0; i < m_labels.size(); ++i)
					block(i);
				c.bind(m_exit);
				c.ret(m_budget);
				c.endFunc();
				return c.finalize() == kErrorOk;
			}

		private:
			const Label &label(const int32_t _block) const { return _block == Block::Return ? m_exit : m_labels[_block]; }

			void block(const size_t _index)
			{
				const Block &block = m_program.blocks[_index];
				m_nodes = block.nodes.data();
				m_values.assign(block.nodes.size(), x86::Gp());
				const std::vector<bool> fused = fusedComparisons(block);

				c.bind(m_labels[_index]);
				c.cmp(m_budget, block.length);
				c.jb(m_exit);
				c.sub(m_budget, block.length);
				for (NodeId id = 0; id < static_cast<NodeId>(block.nodes.size()); ++id)
					if (m_nodes[id].live && m_nodes[id].op != Op::Const && !fused[id])
						node(id);

				if (block.condition != NoNode)
					c.j(condition(block.condition), label(block.next));
				const int32_t next = block.condition != NoNode ? block.otherwise : block.next;
				if (next != static_cast<int32_t>(_index) + 1)
					c.jmp(label(next));
			}

			x86::Mem field(const int64_t _offset, const uint32_t _size) const { return x86::Mem(m_registers, static_cast<int32_t>(_offset), _size); }
			int64_t gprOffset(const int64_t _index) const { return static_cast<int64_t>(m_program.gprOffset) + _index * 4; }

			bool isConst(const NodeId _id) const { return m_nodes[_id].op == Op::Const; }
			int32_t imm(const NodeId _id) const { return static_cast<int32_t>(m_nodes[_id].imm); }

			static x86::Gp sized(const x86::Gp &_register, const bool _wide)
			{
				if (_wide)
					return _register.r64();
				return _register.r32();
			}

			x86::Gp value(const NodeId _id, const bool _wide)
			{
				if (isConst(_id))
				{
					const x86::Gp result = c.newUInt64();
					c.mov(result, _wide ? m_nodes[_id].imm : static_cast<int64_t>(static_cast<uint32_t>(m_nodes[_id].imm)));
					return sized(result, _wide);
				}
				return sized(m_values[_id], _wide);
			}
			x86::Gp w(const NodeId _id) { return value(_id, false); }
			x86::Gp x(const NodeId _id) { return value(_id, true); }

			// The destination of _id, holding _a. The register of a value that is not needed any more is taken over.
			x86::Gp from(const NodeId _id, const NodeId _a, const bool _wide)
			{
				const Node &a = m_nodes[_a];
				if (a.op != Op::Const && a.lastUse == _id && a.uses == 1)
					m_values[_id] = m_values[_a];
				else
				{
					m_values[_id] = c.newUInt64();
					if (a.op != Op::Const)
						_wide ? c.mov(m_values[_id].r64(), m_values[_a].r64()) : c.mov(m_values[_id].r32(), m_values[_a].r32());
					else if (_wide)
						c.mov(m_values[_id].r64(), a.imm);
					else
						c.mov(m_values[_id].r32(), imm(_a));
				}
				return sized(m_values[_id], _wide);
			}

			enum class Shift
			{
				Left,
				Right,
				Arithmetic,
			};

			void variableShift(const NodeId _id, const Node &_n, const Shift _shift, const bool _wide = false)
			{
				if (!m_bmi2)
				{
					const x86::Gp count = w(_n.b);
					const x86::Gp d = from(_id, _n.a, _wide);
					switch (_shift)
					{
					case Shift::Left: c.shl(d, count.r8()); break;
					case Shift::Right: c.shr(d, count.r8()); break;
					case Shift::Arithmetic: c.sar(d, count.r8()); break;
					}
					return;
				}
				const x86::Gp a = value(_n.a, _wide), count = value(_n.b, _wide);
				m_values[_id] = c.newUInt64();
				const x86::Gp d = sized(m_values[_id], _wide);
				switch (_shift)
				{
				case Shift::Left: c.shlx(d, a, count); break;
				case Shift::Right: c.shrx(d, a, count); break;
				case Shift::Arithmetic: c.sarx(d, a, count); break;
				}
			}

			// Sets the flags for a value being not 0.
			x86::CondCode condition(const NodeId _id)
			{
				if (!isConst(_id) && m_nodes[_id].uses == 1)
					return comparison(_id);
				const x86::Gp value = w(_id);
				c.test(value, value);
				return x86::CondCode::kNotZero;
			}
			x86::CondCode comparison(const NodeId _id)
			{
				const Node &n = m_nodes[_id];
				switch (n.op)
				{
				case Op::LessU:
				case Op::LessS:
				{
					const x86::Gp a = w(n.a);
					isConst(n.b) ? c.cmp(a, imm(n.b)) : c.cmp(a, w(n.b));
					return n.op == Op::LessU ? x86::CondCode::kUnsignedLT : x86::CondCode::kSignedLT;
				}
				case Op::IsZero:
				case Op::IsNotZero:
				{
					const x86::Gp a = w(n.a);
					c.test(a, a);
					return n.op == Op::IsZero ? x86::CondCode::kZero : x86::CondCode::kNotZero;
				}
				default:
				{
					const x86::Gp value = w(_id);
					c.test(value, value);
					return x86::CondCode::kNotZero;
				}
				}
			}

			// Runs _access(array, index) for the window _address is in, if any.
			template <typename Access>
			void withWindow(const x86::Gp &_address, const bool _write, const Access &_access)
			{
				const Label done = c.newLabel();
				for (size_t i = 0; i < m_windows.size(); ++i)
				{
					const MemoryWindow &window = m_program.windows[i];
					if (coversAll(window, m_program.addressMask))
					{
						if (!_write || window.writable)
							_access(m_windows[i], _address.r64());
						break;
					}
					const Label next = c.newLabel();
					const x86::Gp index = c.newUInt64();
					c.mov(index.r32(), _address.r32());
					c.sub(index.r32(), static_cast<int32_t>(window.base));
					c.cmp(index.r32(), static_cast<int32_t>(window.words));
					c.jae(next);
					if (!_write || window.writable)
						_access(m_windows[i], index);
					c.jmp(done);
					c.bind(next);
				}
				c.bind(done);
			}

			void node(const NodeId _id)
			{
				const Node &n = m_nodes[_id];
				auto fresh = [&] { return (m_values[_id] = c.newUInt64()).r32(); };
				// d = a op b
				auto binary = [&](const InstId _instruction, const bool _wide = false) {
					if (isConst(n.b) && (!_wide || Support::isInt32(m_nodes[n.b].imm)))
						c.emit(_instruction, from(_id, n.a, _wide), Imm(imm(n.b)));
					else
					{
						const x86::Gp b = value(n.b, _wide);
						c.emit(_instruction, from(_id, n.a, _wide), b);
					}
				};
				auto shift = [&](const InstId _instruction, const bool _wide = false) {
					c.emit(_instruction, from(_id, n.a, _wide), Imm(imm(n.b)));
				};
				switch (n.op)
				{
				case Op::LoadU8: c.movzx(fresh(), field(n.imm, 1)); break;
				case Op::LoadU16: c.movzx(fresh(), field(n.imm, 2)); break;
				case Op::Load32: c.mov(fresh(), field(n.imm, 4)); break;
				case Op::Load64: c.mov(fresh().r64(), field(n.imm, 8)); break;
				case Op::LoadGpr: c.mov(fresh(), field(gprOffset(n.imm), 4)); break;
				case Op::Read16:
				{
					const x86::Gp address = x(n.a);
					c.movzx(fresh(), x86::word_ptr(m_memory, address, 1));
					break;
				}

				case Op::Read32:
				{
					const x86::Gp address = x(n.a), d = fresh();
					c.xor_(d, d);
					withWindow(address, false, [&](const x86::Gp &_array, const x86::Gp &_index) { c.mov(d, x86::dword_ptr(_array, _index, 2)); });
					break;
				}

				case Op::Add: binary(x86::Inst::kIdAdd); break;
				case Op::Sub: binary(x86::Inst::kIdSub); break;
				case Op::And: binary(x86::Inst::kIdAnd); break;
				case Op::Or: binary(x86::Inst::kIdOr); break;
				case Op::Xor: binary(x86::Inst::kIdXor); break;
				case Op::Shl: shift(x86::Inst::kIdShl); break;
				case Op::Shr: shift(x86::Inst::kIdShr); break;
				case Op::Sar: shift(x86::Inst::kIdSar); break;
				case Op::ShlVar: variableShift(_id, n, Shift::Left); break;
				case Op::ShrVar: variableShift(_id, n, Shift::Right); break;
				case Op::SarVar: variableShift(_id, n, Shift::Arithmetic); break;

				case Op::SatAdd:
				case Op::SatSub:
				{
					// An addition overflows towards the sign of its first operand.
					const x86::Gp b = w(n.b), rail = c.newUInt32();
					c.mov(rail, w(n.a));
					c.sar(rail, 31);
					c.xor_(rail, 0x7fffffff);
					const x86::Gp d = n.a == n.b ? fresh() : from(_id, n.a, false);
					if (n.a == n.b)
						c.mov(d, b);
					n.op == Op::SatAdd ? c.add(d, b) : c.sub(d, b);
					c.cmovo(d, rail);
					break;
				}
				case Op::SatShl:
				{
					const x86::Gp a = w(n.a), rail = c.newUInt32(), back = c.newUInt32();
					const x86::Gp d = fresh();
					c.mov(rail, a);
					c.sar(rail, 31);
					c.xor_(rail, 0x7fffffff);
					c.mov(d, a);
					c.shl(d, imm(n.b));
					c.mov(back, d);
					c.sar(back, imm(n.b));
					c.cmp(back, a);
					c.cmovne(d, rail);
					break;
				}
				case Op::Mod:
				{
					const x86::Gp a = w(n.a), modulus = w(n.b);
					const x86::Gp d = fresh();
					const Label done = c.newLabel();
					c.mov(d, a);
					c.sub(d, modulus);
					c.cmovb(d, a);
					c.cmp(d, modulus);
					c.jb(done);
					// Rare. Exact in double precision, and it leaves eax and edx alone, which a division would not.
					const x86::Xmm dividend = c.newXmmSd(), divisor = c.newXmmSd();
					const x86::Gp quotient = c.newUInt32();
					c.xorps(dividend, dividend);
					c.xorps(divisor, divisor);
					c.cvtsi2sd(dividend, d);
					c.cvtsi2sd(divisor, modulus);
					c.divsd(dividend, divisor);
					c.cvttsd2si(quotient, dividend);
					c.imul(quotient, modulus);
					c.sub(d, quotient);
					c.bind(done);
					break;
				}
				case Op::SignExtend:
				{
					const x86::Gp d = from(_id, n.a, false);
					c.shl(d, 8);
					if (n.imm != 8)
						c.sar(d, static_cast<int32_t>(8 - n.imm));
					break;
				}
				case Op::MinS:
				case Op::MaxS:
				{
					const x86::Gp b = w(n.b), d = from(_id, n.a, false);
					c.cmp(d, b);
					n.op == Op::MinS ? c.cmovg(d, b) : c.cmovl(d, b);
					break;
				}
				case Op::LessU:
				case Op::LessS:
				case Op::IsZero:
				case Op::IsNotZero:
				{
					const x86::CondCode code = comparison(_id);
					const x86::Gp d = fresh();
					c.set(code, d.r8());
					c.movzx(d, d.r8());
					break;
				}
				case Op::CountLowOnes: // of 24 bits
				{
					const x86::Gp d = from(_id, n.a, false);
					c.not_(d);
					c.bsf(d, d);
					break;
				}

				case Op::MulWide:
				{
					const x86::Gp a = w(n.a), b = c.newInt64();
					c.movsxd(b, w(n.b));
					const x86::Gp d = fresh().r64();
					c.movsxd(d, a);
					c.imul(d, b);
					break;
				}
				case Op::AddX: binary(x86::Inst::kIdAdd, true); break;
				case Op::SubX: binary(x86::Inst::kIdSub, true); break;
				case Op::AndX: binary(x86::Inst::kIdAnd, true); break;
				case Op::OrX: binary(x86::Inst::kIdOr, true); break;
				case Op::ShlX: shift(x86::Inst::kIdShl, true); break;
				case Op::ShrX: shift(x86::Inst::kIdShr, true); break;
				case Op::SarX: shift(x86::Inst::kIdSar, true); break;
				case Op::ShlVarX: variableShift(_id, n, Shift::Left, true); break;
				case Op::SignExtendX:
				{
					const x86::Gp d = from(_id, n.a, true);
					c.shl(d, static_cast<int32_t>(64 - n.imm));
					c.sar(d, static_cast<int32_t>(64 - n.imm));
					break;
				}
				case Op::Clamp48X:
				{
					const x86::Gp d = from(_id, n.a, true);
					c.cmp(d, m_max48);
					c.cmovg(d, m_max48);
					c.cmp(d, m_min48);
					c.cmovl(d, m_min48);
					break;
				}
				case Op::WidenX:
				{
					const x86::Gp d = from(_id, n.a, true);
					c.shl(d, 40);
					if (n.imm != 40)
						c.sar(d, static_cast<int32_t>(40 - n.imm));
					break;
				}
				case Op::Extract24:
				{
					const x86::Gp d = from(_id, n.a, true);
					if (n.imm)
						c.shr(d, static_cast<int32_t>(n.imm));
					c.and_(d.r32(), 0xffffff);
					break;
				}
				case Op::Low32:
				case Op::ZextX:
				{
					const x86::Gp a = w(n.a);
					c.mov(fresh(), a);
					break;
				}

				case Op::Select:
				case Op::SelectX:
				{
					const bool wide = n.op == Op::SelectX;
					const x86::Gp a = value(n.b, wide);
					const x86::Gp d = from(_id, n.c, wide);
					c.cmov(condition(n.a), d, a);
					break;
				}

				case Op::StoreU8: c.mov(field(n.imm, 1), w(n.a).r8()); break;
				case Op::StoreU16: c.mov(field(n.imm, 2), w(n.a).r16()); break;
				case Op::Store32: c.mov(field(n.imm, 4), w(n.a)); break;
				case Op::Store64: c.mov(field(n.imm, 8), x(n.a)); break;
				case Op::StoreGpr: c.mov(field(gprOffset(n.imm), 4), w(n.a)); break;
				case Op::Write16:
				{
					const x86::Gp address = x(n.a);
					c.mov(x86::word_ptr(m_memory, address, 1), w(n.b).r16());
					break;
				}

				case Op::Write32:
				{
					const x86::Gp address = x(n.a), value = w(n.b);
					const Label skip = c.newLabel();
					if (!isConst(n.c))
					{
						c.test(w(n.c), w(n.c));
						c.jz(skip);
					}
					withWindow(address, true, [&](const x86::Gp &_array, const x86::Gp &_index) { c.mov(x86::dword_ptr(_array, _index, 2), value); });
					c.bind(skip);
					break;
				}

				case Op::Const: break;
				}
			}

			x86::Compiler c;
			const Program &m_program;
			const bool m_bmi2;
			const Node *m_nodes = nullptr; // of the current block, as is m_values
			std::vector<x86::Gp> m_values;
			std::vector<Label> m_labels;
			Label m_exit;
			x86::Gp m_registers;
			x86::Gp m_budget;
			x86::Gp m_memory;
			std::vector<x86::Gp> m_windows;
			x86::Gp m_max48;
			x86::Gp m_min48;
		};
	} // namespace

	bool emit(CodeHolder &_code, const Program &_program, const CpuFeatures &_features)
	{
		return Emitter(_code, _program, _features.x86().hasBMI2()).run();
	}
} // namespace espJit
#endif
