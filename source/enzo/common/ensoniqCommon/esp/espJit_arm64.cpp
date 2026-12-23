#include "espJit_internal.hpp"

#if CHIPS_JIT_ARM64

#include <asmjit/a64.h>

namespace espJit
{
	const uint32_t g_reuseWindow = 24;

	namespace
	{
		using namespace asmjit;
		using Cond = arm::CondCode;

		class Emitter
		{
		public:
			Emitter(CodeHolder &_code, const Program &_program) : c(&_code), m_program(_program) {}

			bool run()
			{
				FuncNode *function = c.addFunc(FuncSignatureT<uint32_t, void *, uint32_t, uint32_t>());
				m_registers = c.newIntPtr();
				m_budget = c.newUInt32();
				const a64::Gp first = c.newUInt32();
				function->setArg(0, m_registers);
				function->setArg(1, first);
				function->setArg(2, m_budget);

				// Constants that recur all over the code
				if (contains(m_program, {Op::SatAdd, Op::SatSub, Op::SatShl}))
				{
					m_max = c.newUInt32();
					c.mov(m_max.w(), 0x7fffffff);
				}
				if (contains(m_program, {Op::Clamp48X}))
				{
					m_max48 = c.newUInt64();
					m_min48 = c.newUInt64();
					c.mov(m_max48.x(), 0x00007fffffffffffull);
					c.mvn(m_min48.x(), m_max48.x());
				}
				if (contains(m_program, {Op::Read16, Op::Write16}))
				{
					m_memory = c.newIntPtr();
					c.ldr(m_memory, field(static_cast<int64_t>(m_program.memoryOffset)));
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
					compare(first.w(), static_cast<uint32_t>(i));
					c.b(Cond::kEQ, m_labels[i]);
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
				m_values.assign(block.nodes.size(), a64::Gp());
				const std::vector<bool> fused = fusedComparisons(block);

				c.bind(m_labels[_index]);
				compare(m_budget.w(), block.length);
				c.b(Cond::kLO, m_exit);
				subtract(m_budget.w(), m_budget.w(), block.length);
				for (NodeId id = 0; id < static_cast<NodeId>(block.nodes.size()); ++id)
					if (m_nodes[id].live && m_nodes[id].op != Op::Const && !fused[id])
						node(id);

				if (block.condition != NoNode)
					c.b(condition(block.condition), label(block.next));
				const int32_t next = block.condition != NoNode ? block.otherwise : block.next;
				if (next != static_cast<int32_t>(_index) + 1)
					c.b(label(next));
			}

			a64::Mem field(const int64_t _offset) const { return a64::ptr(m_registers, static_cast<int32_t>(_offset)); }
			int64_t gprOffset(const int64_t _index) const { return static_cast<int64_t>(m_program.gprOffset) + _index * 4; }

			bool isConst(const NodeId _id) const { return m_nodes[_id].op == Op::Const; }
			uint32_t imm(const NodeId _id) const { return static_cast<uint32_t>(m_nodes[_id].imm); }

			a64::Gp x(const NodeId _id)
			{
				if (!isConst(_id))
					return m_values[_id].x();
				if (!m_nodes[_id].imm)
					return a64::xzr;
				const a64::Gp result = c.newUInt64();
				c.mov(result.x(), static_cast<uint64_t>(m_nodes[_id].imm));
				return result.x();
			}
			a64::Gp w(const NodeId _id)
			{
				if (!isConst(_id))
					return m_values[_id].w();
				if (!imm(_id))
					return a64::wzr;
				const a64::Gp result = c.newUInt32();
				c.mov(result.w(), imm(_id));
				return result.w();
			}

			bool logicalImm(const NodeId _id) const { return isConst(_id) && a64::Utils::isLogicalImm(imm(_id), 32); }
			static bool addSubImm(const uint32_t _value) { return _value < 0x1000 || (_value < 0x1000000 && !(_value & 0xfff)); }
			bool addSubImm(const NodeId _id) const { return isConst(_id) && addSubImm(imm(_id)); }

			void compare(const a64::Gp &_a, const uint32_t _b)
			{
				if (addSubImm(_b))
				{
					c.cmp(_a, _b);
					return;
				}
				const a64::Gp b = c.newUInt32();
				c.mov(b.w(), _b);
				c.cmp(_a, b.w());
			}
			void subtract(const a64::Gp &_result, const a64::Gp &_a, const uint32_t _b)
			{
				if (addSubImm(_b))
				{
					c.sub(_result, _a, _b);
					return;
				}
				const a64::Gp b = c.newUInt32();
				c.mov(b.w(), _b);
				c.sub(_result, _a, b.w());
			}

			// Sets the flags for a value being not 0.
			Cond condition(const NodeId _id)
			{
				const Node &n = m_nodes[_id];
				if (isConst(_id) || n.uses != 1)
				{
					c.cmp(w(_id), 0);
					return Cond::kNE;
				}
				return comparison(_id);
			}
			Cond comparison(const NodeId _id)
			{
				const Node &n = m_nodes[_id];
				switch (n.op)
				{
				case Op::LessU:
				case Op::LessS:
					if (isConst(n.b))
						compare(w(n.a), imm(n.b));
					else
						c.cmp(w(n.a), w(n.b));
					return n.op == Op::LessU ? Cond::kLO : Cond::kLT;
				case Op::IsZero:
					c.cmp(w(n.a), 0);
					return Cond::kEQ;
				case Op::IsNotZero:
					c.cmp(w(n.a), 0);
					return Cond::kNE;
				default:
					c.cmp(w(_id), 0);
					return Cond::kNE;
				}
			}

			// Runs _access(array, index) for the window _address is in, if any.
			template <typename Access>
			void withWindow(const a64::Gp &_address, const bool _write, const Access &_access)
			{
				const Label done = c.newLabel();
				for (size_t i = 0; i < m_windows.size(); ++i)
				{
					const MemoryWindow &window = m_program.windows[i];
					if (coversAll(window, m_program.addressMask))
					{
						if (!_write || window.writable)
							_access(m_windows[i], _address);
						break;
					}
					const Label next = c.newLabel();
					const a64::Gp index = c.newUInt32();
					subtract(index.w(), _address, window.base);
					compare(index.w(), window.words);
					c.b(Cond::kHS, next);
					if (!_write || window.writable)
						_access(m_windows[i], index.w());
					c.b(done);
					c.bind(next);
				}
				c.bind(done);
			}

			void node(const NodeId _id)
			{
				const Node &n = m_nodes[_id];
				a64::Gp d;
				if (!isEffect(n.op))
				{
					m_values[_id] = isWide(n.op) ? c.newUInt64() : c.newUInt32();
					if (isWide(n.op))
						d = m_values[_id].x();
					else
						d = m_values[_id].w();
				}
				switch (n.op)
				{
				case Op::LoadU8: c.ldrb(d, field(n.imm)); break;
				case Op::LoadU16: c.ldrh(d, field(n.imm)); break;
				case Op::Load32:
				case Op::Load64: c.ldr(d, field(n.imm)); break;
				case Op::LoadGpr: c.ldr(d, field(gprOffset(n.imm))); break;
				case Op::Read16: c.ldrh(d, a64::ptr(m_memory, w(n.a), a64::uxtw(1))); break;
				case Op::Read32:
				{
					const a64::Gp address = w(n.a);
					c.mov(d, 0);
					withWindow(address, false, [&](const a64::Gp &_array, const a64::Gp &_index) { c.ldr(d, a64::ptr(_array, _index, a64::uxtw(2))); });
					break;
				}

				case Op::Add: addSubImm(n.b) ? c.add(d, w(n.a), imm(n.b)) : c.add(d, w(n.a), w(n.b)); break;
				case Op::Sub: addSubImm(n.b) ? c.sub(d, w(n.a), imm(n.b)) : c.sub(d, w(n.a), w(n.b)); break;
				case Op::And: logicalImm(n.b) ? c.and_(d, w(n.a), imm(n.b)) : c.and_(d, w(n.a), w(n.b)); break;
				case Op::Or: logicalImm(n.b) ? c.orr(d, w(n.a), imm(n.b)) : c.orr(d, w(n.a), w(n.b)); break;
				case Op::Xor: logicalImm(n.b) ? c.eor(d, w(n.a), imm(n.b)) : c.eor(d, w(n.a), w(n.b)); break;
				case Op::Shl: c.lsl(d, w(n.a), imm(n.b)); break;
				case Op::Shr: c.lsr(d, w(n.a), imm(n.b)); break;
				case Op::Sar: c.asr(d, w(n.a), imm(n.b)); break;
				case Op::ShlVar: c.lsl(d, w(n.a), w(n.b)); break;
				case Op::ShrVar: c.lsr(d, w(n.a), w(n.b)); break;
				case Op::SarVar: c.asr(d, w(n.a), w(n.b)); break;

				case Op::SatAdd:
				case Op::SatSub:
				{
					// An addition overflows towards the sign of its first operand.
					const a64::Gp a = w(n.a), sum = c.newUInt32(), rail = c.newUInt32();
					n.op == Op::SatAdd ? c.adds(sum.w(), a, w(n.b)) : c.subs(sum.w(), a, w(n.b));
					c.eor(rail.w(), m_max.w(), a, a64::asr(31));
					c.csel(d, rail.w(), sum.w(), Cond::kVS);
					break;
				}
				case Op::SatShl:
				{
					const a64::Gp a = w(n.a), shifted = c.newUInt32(), rail = c.newUInt32();
					c.lsl(shifted.w(), a, imm(n.b));
					c.eor(rail.w(), m_max.w(), a, a64::asr(31));
					c.cmp(a, shifted.w(), a64::asr(imm(n.b)));
					c.csel(d, rail.w(), shifted.w(), Cond::kNE);
					break;
				}
				case Op::Mod:
				{
					const a64::Gp a = w(n.a), modulus = w(n.b), quotient = c.newUInt32();
					const Label done = c.newLabel();
					c.subs(d, a, modulus);
					c.csel(d, a, d, Cond::kLO);
					c.cmp(d, modulus);
					c.b(Cond::kLO, done);
					c.udiv(quotient.w(), d, modulus);
					c.msub(d, quotient.w(), modulus, d);
					c.bind(done);
					break;
				}
				case Op::SignExtend: c.sbfiz(d, w(n.a), static_cast<uint32_t>(n.imm), 24); break;
				case Op::MinS:
				case Op::MaxS:
				{
					const a64::Gp a = w(n.a), b = w(n.b);
					c.cmp(a, b);
					c.csel(d, a, b, n.op == Op::MinS ? Cond::kLT : Cond::kGT);
					break;
				}
				case Op::LessU:
				case Op::LessS:
				case Op::IsZero:
				case Op::IsNotZero: c.cset(d, comparison(_id)); break;
				case Op::CountLowOnes:
					c.mvn(d, w(n.a));
					c.rbit(d, d);
					c.clz(d, d);
					break;

				case Op::MulWide: c.smull(d, w(n.a), w(n.b)); break;
				case Op::AddX: c.add(d, x(n.a), x(n.b)); break;
				case Op::SubX: c.sub(d, x(n.a), x(n.b)); break;
				case Op::AndX: c.and_(d, x(n.a), x(n.b)); break;
				case Op::OrX: c.orr(d, x(n.a), x(n.b)); break;
				case Op::ShlX: c.lsl(d, x(n.a), imm(n.b)); break;
				case Op::ShrX: c.lsr(d, x(n.a), imm(n.b)); break;
				case Op::SarX: c.asr(d, x(n.a), imm(n.b)); break;
				case Op::ShlVarX: c.lsl(d, x(n.a), x(n.b)); break;
				case Op::SignExtendX: c.sbfx(d, x(n.a), 0, static_cast<uint32_t>(n.imm)); break;
				case Op::Clamp48X:
				{
					const a64::Gp a = x(n.a);
					c.cmp(a, m_max48.x());
					c.csel(d, a, m_max48.x(), Cond::kLT);
					c.cmp(d, m_min48.x());
					c.csel(d, d, m_min48.x(), Cond::kGT);
					break;
				}
				case Op::WidenX: c.sbfiz(d, w(n.a).x(), static_cast<uint32_t>(n.imm), 24); break;
				case Op::Extract24: c.ubfx(d.x(), x(n.a), static_cast<uint32_t>(n.imm), 24); break;
				case Op::Low32: c.mov(d, x(n.a).w()); break;
				case Op::ZextX: c.mov(d.w(), w(n.a)); break;

				case Op::Select:
				case Op::SelectX:
				{
					const bool wide = n.op == Op::SelectX;
					const a64::Gp a = wide ? x(n.b) : w(n.b), b = wide ? x(n.c) : w(n.c);
					c.csel(d, a, b, condition(n.a));
					break;
				}

				case Op::StoreU8: c.strb(w(n.a), field(n.imm)); break;
				case Op::StoreU16: c.strh(w(n.a), field(n.imm)); break;
				case Op::Store32: c.str(w(n.a), field(n.imm)); break;
				case Op::Store64: c.str(x(n.a), field(n.imm)); break;
				case Op::StoreGpr: c.str(w(n.a), field(gprOffset(n.imm))); break;
				case Op::Write16: c.strh(w(n.b), a64::ptr(m_memory, w(n.a), a64::uxtw(1))); break;
				case Op::Write32:
				{
					const a64::Gp address = w(n.a), value = w(n.b);
					const Label skip = c.newLabel();
					if (!isConst(n.c))
						c.cbz(w(n.c), skip);
					withWindow(address, true, [&](const a64::Gp &_array, const a64::Gp &_index) { c.str(value, a64::ptr(_array, _index, a64::uxtw(2))); });
					c.bind(skip);
					break;
				}

				case Op::Const: break;
				}
			}

			a64::Compiler c;
			const Program &m_program;
			const Node *m_nodes = nullptr; // of the current block, as is m_values
			std::vector<a64::Gp> m_values;
			std::vector<Label> m_labels;
			Label m_exit;
			a64::Gp m_registers;
			a64::Gp m_budget;
			a64::Gp m_memory;
			std::vector<a64::Gp> m_windows;
			a64::Gp m_max;
			a64::Gp m_max48;
			a64::Gp m_min48;
		};
	} // namespace

	bool emit(CodeHolder &_code, const Program &_program, const CpuFeatures &) { return Emitter(_code, _program).run(); }
} // namespace espJit
#endif
