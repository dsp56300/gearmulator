#pragma once

#include "espMemory.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <tuple>
#include <vector>

// What the lowering of an Ensoniq ESP hands to the code generators: programs as lists of values.
//
// The chip overlaps its instructions, and nearly all of that is known when a program is compiled. The
// lowering walks its pipeline once, in the order its interpreter does, and what is left is plain
// data flow: every node is computed once, in list order, from nodes before it. Constants and values that
// nothing reads are gone by then; conditional execution has become Select.
namespace espJit
{
	enum class Op : uint8_t
	{
		// Sources. imm is the constant, the byte offset into the registers or the GPR index.
		Const,
		LoadU8,
		LoadU16,
		Load32,
		Load64,
		LoadGpr,
		Read16, // the 16-bit word at address a, zero-extended
		Read32, // the 32-bit word at address a

		// 32 bits. b may be a Const.
		Add,
		Sub,
		And,
		Or,
		Xor,
		Shl,
		Shr,
		Sar,
		ShlVar, // by the value b
		ShrVar,
		SarVar,
		SatAdd, // signed, saturating at 32 bits
		SatSub,
		SatShl, // by the constant b
		Mod, // unsigned a % b, expecting a < 2 * b
		SignExtend, // the low 24 bits, times 1 << imm, up to 8
		MinS,
		MaxS,
		LessU, // comparisons give 0 or 1
		LessS,
		IsZero,
		IsNotZero,
		CountLowOnes,

		// 64 bits
		MulWide, // signed 32 x 32 to 64
		AddX,
		SubX,
		AndX,
		OrX,
		ShlX,
		ShrX,
		SarX,
		ShlVarX,
		SignExtendX, // the low imm bits
		Clamp48X, // limited to 48 signed bits
		WidenX, // the low 24 bits of a 32-bit value, sign-extended, times 1 << imm, up to 40
		ZextX, // a 32-bit value
		Low32, // the low half, 32 bits wide
		Extract24, // 24 bits from bit imm on, 32 bits wide

		Select, // a != 0 ? b : c
		SelectX,

		// Effects. imm as for the loads.
		StoreU8,
		StoreU16,
		Store32,
		Store64,
		StoreGpr,
		Write16, // the low word of b to address a
		Write32, // b to address a, if c != 0
	};

	using NodeId = int32_t;
	constexpr NodeId NoNode = -1;

	struct Node
	{
		Op op = Op::Const;
		NodeId a = NoNode;
		NodeId b = NoNode;
		NodeId c = NoNode;
		int64_t imm = 0;
		uint64_t bits = ~0ull; // the bits that can be set
		uint32_t uses = 0; // by live nodes; an unused node without effect is not to be compiled
		NodeId lastUse = NoNode;
		bool live = false;
	};

	constexpr bool isEffect(const Op _op) { return _op >= Op::StoreU8; }

	constexpr bool isWide(const Op _op)
	{
		switch (_op)
		{
		case Op::Load64:
		case Op::MulWide:
		case Op::AddX:
		case Op::SubX:
		case Op::AndX:
		case Op::OrX:
		case Op::ShlX:
		case Op::ShrX:
		case Op::SarX:
		case Op::ShlVarX:
		case Op::SignExtendX:
		case Op::Clamp48X:
		case Op::WidenX:
		case Op::ZextX:
		case Op::SelectX:
			return true;
		default:
			return false;
		}
	}

	// The straight run of nodes between two points where the registers are complete.
	struct Block
	{
		static constexpr int32_t Return = -1;

		std::vector<Node> nodes;
		NodeId condition = NoNode;
		int32_t next = Return; // the block to run after this one, if the condition is not 0 or there is none
		int32_t otherwise = Return;
		uint32_t length = 1; // what it takes from the budget of run()
	};

	struct Program
	{
		std::vector<Block> blocks;
		size_t gprOffset = 0; // of the array LoadGpr and StoreGpr index, in the registers
		size_t memoryOffset = 0; // of the pointer Read16 and Write16 use, in the registers
		// Of Read32 and Write32. Outside of them memory reads 0. One that spans the whole of addressMask is
		// accessed without a check.
		uint32_t addressMask = 0;
		std::vector<MemoryWindow> windows;
	};

	// Builds nodes, folding what is known already.
	class Graph
	{
	public:
		std::vector<Node> nodes;

		NodeId constant(const int64_t _value) { return pure(Op::Const, NoNode, NoNode, NoNode, _value, static_cast<uint64_t>(_value)); }

		std::optional<int64_t> value(const NodeId _id) const
		{
			const Node &node = nodes[_id];
			return node.op == Op::Const ? std::optional<int64_t>(node.imm) : std::nullopt;
		}
		bool is(const NodeId _id, const int64_t _value) const { return value(_id) == _value; }
		uint64_t bits(const NodeId _id) const { return nodes[_id].bits; }

		NodeId source(const Op _op, const int64_t _imm, const uint64_t _bits, const NodeId _address = NoNode)
		{
			return append({_op, _address, NoNode, NoNode, _imm, _bits});
		}
		void effect(const Op _op, const int64_t _imm, const NodeId _a, const NodeId _b = NoNode, const NodeId _c = NoNode)
		{
			append({_op, _a, _b, _c, _imm, 0});
		}

		NodeId add(const NodeId _a, const NodeId _b)
		{
			if (const auto a = value(_a), b = value(_b); a && b)
				return word(*a + *b);
			if (is(_b, 0))
				return _a;
			if (is(_a, 0))
				return _b;
			const uint64_t sum = (bits(_a) & 0xffffffff) + (bits(_b) & 0xffffffff);
			uint64_t possible = 1;
			while (possible <= sum)
				possible <<= 1;
			return value(_a) ? pure32(Op::Add, _b, _a, possible - 1) : pure32(Op::Add, _a, _b, possible - 1);
		}
		NodeId sub(const NodeId _a, const NodeId _b)
		{
			if (const auto a = value(_a), b = value(_b); a && b)
				return word(*a - *b);
			return is(_b, 0) ? _a : pure32(Op::Sub, _a, _b);
		}
		NodeId and_(const NodeId _a, const NodeId _b)
		{
			if (const auto a = value(_a), b = value(_b); a && b)
				return word(*a & *b);
			if (value(_a))
				return and_(_b, _a);
			const uint64_t possible = bits(_a) & bits(_b) & 0xffffffff;
			if (!possible)
				return constant(0);
			if (const auto mask = value(_b))
			{
				if ((bits(_a) & ~static_cast<uint64_t>(*mask) & 0xffffffff) == 0)
					return _a;
				if (nodes[_a].op == Op::And)
					if (const auto inner = value(nodes[_a].b))
						return and_(nodes[_a].a, word(*inner & *mask));
			}
			return pure32(Op::And, _a, _b, possible);
		}
		NodeId mask(const NodeId _a, const uint32_t _mask) { return and_(_a, word(_mask)); }
		NodeId or_(const NodeId _a, const NodeId _b)
		{
			if (const auto a = value(_a), b = value(_b); a && b)
				return word(*a | *b);
			if (is(_b, 0))
				return _a;
			if (is(_a, 0))
				return _b;
			return value(_a) ? pure32(Op::Or, _b, _a, bits(_a) | bits(_b)) : pure32(Op::Or, _a, _b, bits(_a) | bits(_b));
		}
		NodeId xor_(const NodeId _a, const NodeId _b)
		{
			if (const auto a = value(_a), b = value(_b); a && b)
				return word(*a ^ *b);
			if (_a == _b)
				return constant(0);
			if (is(_b, 0))
				return _a;
			if (is(_a, 0))
				return _b;
			return value(_a) ? pure32(Op::Xor, _b, _a, bits(_a) | bits(_b)) : pure32(Op::Xor, _a, _b, bits(_a) | bits(_b));
		}
		NodeId shl(const NodeId _a, const uint32_t _count)
		{
			if (!_count)
				return _a;
			if (const auto a = value(_a))
				return word(*a << _count);
			const Node node = nodes[_a];
			if (node.op == Op::Shl)
				return shl(node.a, static_cast<uint32_t>(*value(node.b)) + _count);
			if (node.op == Op::Shr && is(node.b, _count))
				return mask(node.a, ~0u << _count);
			if (node.op == Op::And && covers(node.b, 0xffffffffu >> _count))
				return shl(node.a, _count);
			return pure32(Op::Shl, _a, constant(_count), bits(_a) << _count);
		}
		NodeId shr(const NodeId _a, const uint32_t _count)
		{
			if (!_count)
				return _a;
			if (const auto a = value(_a))
				return constant(static_cast<uint32_t>(*a) >> _count);
			const Node node = nodes[_a];
			if (node.op == Op::Shr)
				return shr(node.a, static_cast<uint32_t>(*value(node.b)) + _count);
			if (node.op == Op::Shl && is(node.b, _count) && (bits(node.a) >> (32 - _count)) == 0)
				return node.a;
			return pure32(Op::Shr, _a, constant(_count), (bits(_a) & 0xffffffff) >> _count);
		}
		NodeId sar(const NodeId _a, const uint32_t _count)
		{
			if (const auto a = value(_a))
				return word(static_cast<int32_t>(*a) >> _count);
			return (bits(_a) & 0x80000000) ? pure32(Op::Sar, _a, constant(_count)) : shr(_a, _count);
		}
		NodeId shlVar(const NodeId _a, const NodeId _count) { return value(_count) ? shl(_a, static_cast<uint32_t>(*value(_count))) : pure32(Op::ShlVar, _a, _count); }
		NodeId shrVar(const NodeId _a, const NodeId _count)
		{
			if (const auto count = value(_count))
				return shr(_a, static_cast<uint32_t>(*count));
			uint64_t possible = 1; // an unknown count keeps no more than everything below the highest bit
			while (possible <= bits(_a) && possible < (1ull << 32))
				possible <<= 1;
			return pure32(Op::ShrVar, _a, _count, possible - 1);
		}
		NodeId sarVar(const NodeId _a, const NodeId _count) { return value(_count) ? sar(_a, static_cast<uint32_t>(*value(_count))) : pure32(Op::SarVar, _a, _count); }
		NodeId satAdd(const NodeId _a, const NodeId _b)
		{
			if (is(_a, 0))
				return _b;
			if (is(_b, 0))
				return _a;
			return pure32(Op::SatAdd, _a, _b);
		}
		NodeId satSub(const NodeId _a, const NodeId _b) { return is(_b, 0) ? _a : pure32(Op::SatSub, _a, _b); }
		NodeId satShl(const NodeId _a, const uint32_t _count) { return is(_a, 0) ? _a : pure32(Op::SatShl, _a, constant(_count)); }
		NodeId mod(const NodeId _a, const NodeId _b) { return pure32(Op::Mod, _a, _b, bits(_a)); }
		NodeId lessU(const NodeId _a, const NodeId _b)
		{
			if (const auto a = value(_a), b = value(_b); a && b)
				return constant(static_cast<uint32_t>(*a) < static_cast<uint32_t>(*b));
			return is(_b, 0) ? constant(0) : pure32(Op::LessU, _a, _b, 1);
		}
		NodeId isZero(const NodeId _a)
		{
			if (const auto a = value(_a))
				return constant(static_cast<uint32_t>(*a) == 0);
			return bits(_a) == 1 ? xor_(_a, constant(1)) : pure32(Op::IsZero, _a, NoNode, 1);
		}
		NodeId isNotZero(const NodeId _a)
		{
			if (const auto a = value(_a))
				return constant(static_cast<uint32_t>(*a) != 0);
			return bits(_a) == 1 ? _a : pure32(Op::IsNotZero, _a, NoNode, 1);
		}
		NodeId lessS(const NodeId _a, const NodeId _b)
		{
			if (const auto a = value(_a), b = value(_b); a && b)
				return constant(static_cast<int32_t>(*a) < static_cast<int32_t>(*b));
			return pure32(Op::LessS, _a, _b, 1);
		}
		NodeId minS(const NodeId _a, const NodeId _b)
		{
			if (const auto a = value(_a), b = value(_b); a && b)
				return static_cast<int32_t>(*a) < static_cast<int32_t>(*b) ? _a : _b;
			return pure32(Op::MinS, _a, _b);
		}
		NodeId maxS(const NodeId _a, const NodeId _b)
		{
			if (const auto a = value(_a), b = value(_b); a && b)
				return static_cast<int32_t>(*a) > static_cast<int32_t>(*b) ? _a : _b;
			return pure32(Op::MaxS, _a, _b);
		}
		NodeId signExtend(const NodeId _a, const uint32_t _shift = 0)
		{
			if (const auto a = value(_a))
				return word(sign24(*a) * (int64_t{1} << _shift));
			if (nodes[_a].op == Op::And && covers(nodes[_a].b, 0xffffff))
				return signExtend(nodes[_a].a, _shift);
			return pure(Op::SignExtend, _a, NoNode, NoNode, _shift, 0xffffffff & (~0ull << _shift));
		}
		NodeId countLowOnes(const NodeId _a) { return pure32(Op::CountLowOnes, _a, NoNode, 0x3f); }
		NodeId select(const NodeId _condition, const NodeId _a, const NodeId _b)
		{
			if (const auto condition = value(_condition))
				return *condition ? _a : _b;
			if (nodes[_b].op == Op::Select && nodes[_b].a == _condition)
				return select(_condition, _a, nodes[_b].c);
			return _a == _b ? _a : pure(Op::Select, _condition, _a, _b, 0, bits(_a) | bits(_b));
		}

		NodeId mulWide(const NodeId _a, const NodeId _b)
		{
			if (is(_a, 0) || is(_b, 0))
				return constant(0);
			if (const auto a = value(_a), b = value(_b); a && b)
				return constant(static_cast<int64_t>(static_cast<int32_t>(*a)) * static_cast<int32_t>(*b));
			return value(_a) ? pure(Op::MulWide, _b, _a) : pure(Op::MulWide, _a, _b);
		}
		NodeId addX(const NodeId _a, const NodeId _b)
		{
			if (is(_a, 0))
				return _b;
			return is(_b, 0) ? _a : pure(Op::AddX, _a, _b);
		}
		NodeId subX(const NodeId _a, const NodeId _b) { return is(_b, 0) ? _a : pure(Op::SubX, _a, _b); }
		NodeId signExtendX(const NodeId _a, const uint32_t _bits)
		{
			if (const auto a = value(_a))
				return constant(static_cast<int64_t>(static_cast<uint64_t>(*a) << (64 - _bits)) >> (64 - _bits));
			return pure(Op::SignExtendX, _a, NoNode, NoNode, _bits);
		}
		NodeId clamp48X(const NodeId _a)
		{
			constexpr int64_t limit = int64_t{1} << 47;
			if (const auto a = value(_a))
				return constant(*a < -limit ? -limit : *a >= limit ? limit - 1 : *a);
			return pure(Op::Clamp48X, _a, NoNode);
		}
		NodeId widenX(const NodeId _a, const uint32_t _shift = 0)
		{
			if (const auto a = value(_a))
				return constant(sign24(*a) * (int64_t{1} << _shift));
			return pure(Op::WidenX, _a, NoNode, NoNode, _shift);
		}
		NodeId extract24(const NodeId _a, const uint32_t _bit)
		{
			if (const auto a = value(_a))
				return constant((static_cast<uint64_t>(*a) >> _bit) & 0xffffff);
			const Node &node = nodes[_a];
			// What was widened to there comes back out
			if (node.op == Op::WidenX && node.imm == _bit && (bits(node.a) >> 24) == 0)
				return node.a;
			return pure(Op::Extract24, _a, NoNode, NoNode, _bit, 0xffffff);
		}
		NodeId andX(const NodeId _a, const int64_t _mask) { return is(_a, 0) ? _a : pure(Op::AndX, _a, constant(_mask)); }
		NodeId orX(const NodeId _a, const NodeId _b)
		{
			if (is(_a, 0))
				return _b;
			return is(_b, 0) ? _a : pure(Op::OrX, _a, _b);
		}
		NodeId shlX(const NodeId _a, const uint32_t _count)
		{
			if (is(_a, 0) || !_count)
				return _a;
			const Node node = nodes[_a];
			if (node.op == Op::WidenX && node.imm + _count <= 40)
				return widenX(node.a, static_cast<uint32_t>(node.imm) + _count);
			return pure(Op::ShlX, _a, constant(_count));
		}
		NodeId shrX(const NodeId _a, const uint32_t _count) { return is(_a, 0) ? _a : pure(Op::ShrX, _a, constant(_count), NoNode, 0, ~0ull >> _count); }
		NodeId sarX(const NodeId _a, const uint32_t _count)
		{
			if (is(_a, 0) || !_count)
				return _a;
			const Node node = nodes[_a];
			if (node.op == Op::WidenX && node.imm >= _count)
				return widenX(node.a, static_cast<uint32_t>(node.imm) - _count);
			return pure(Op::SarX, _a, constant(_count));
		}
		NodeId shlVarX(const NodeId _a, const NodeId _count) { return is(_a, 0) ? _a : pure(Op::ShlVarX, _a, _count); }
		NodeId low32(const NodeId _a)
		{
			if (const auto a = value(_a))
				return word(*a);
			return pure(Op::Low32, _a, NoNode, NoNode, 0, bits(_a) & 0xffffffff);
		}
		NodeId zextX(const NodeId _a) { return value(_a) ? constant(static_cast<uint32_t>(*value(_a))) : pure(Op::ZextX, _a, NoNode, NoNode, 0, bits(_a) & 0xffffffff); }
		NodeId selectX(const NodeId _condition, const NodeId _a, const NodeId _b)
		{
			if (const auto condition = value(_condition))
				return *condition ? _a : _b;
			return _a == _b ? _a : pure(Op::SelectX, _condition, _a, _b);
		}

	private:
		static int64_t sign24(const int64_t _value) { return static_cast<int64_t>(static_cast<uint64_t>(_value) << 40) >> 40; }

		// _mask is a constant with all of _bits set.
		bool covers(const NodeId _mask, const uint32_t _bits) const
		{
			const auto mask = value(_mask);
			return mask && (static_cast<uint32_t>(*mask) & _bits) == _bits;
		}

		NodeId word(const int64_t _value) { return constant(static_cast<uint32_t>(_value)); }

		NodeId append(const Node &_node)
		{
			nodes.push_back(_node);
			return static_cast<NodeId>(nodes.size() - 1);
		}
		NodeId pure32(const Op _op, const NodeId _a, const NodeId _b, const uint64_t _bits = ~0ull)
		{
			return pure(_op, _a, _b, NoNode, 0, _bits & 0xffffffff);
		}
		// The same operation on the same values is the same node.
		NodeId pure(const Op _op, const NodeId _a, const NodeId _b, const NodeId _c = NoNode, const int64_t _imm = 0, const uint64_t _bits = ~0ull)
		{
			const auto [it, isNew] = m_known.try_emplace(std::tuple(_op, _a, _b, _c, _imm), static_cast<NodeId>(nodes.size()));
			if (isNew)
				append({_op, _a, _b, _c, _imm, _bits});
			return it->second;
		}

		std::map<std::tuple<Op, NodeId, NodeId, NodeId, int64_t>, NodeId> m_known;
	};

	// A member of the registers: loaded when it is first read, stored at the end if the pass changed it.
	struct Field
	{
		Op load;
		Op store;
		size_t offset;
		uint64_t bits;
		NodeId initial = NoNode;
		NodeId now = NoNode;

		static constexpr Field u8(const size_t _offset, const uint64_t _bits) { return {Op::LoadU8, Op::StoreU8, _offset, _bits}; }
		static constexpr Field u16(const size_t _offset, const uint64_t _bits) { return {Op::LoadU16, Op::StoreU16, _offset, _bits}; }
		static constexpr Field u32(const size_t _offset, const uint64_t _bits) { return {Op::Load32, Op::Store32, _offset, _bits}; }
		static constexpr Field x64(const size_t _offset) { return {Op::Load64, Op::Store64, _offset, ~0ull}; }

		NodeId read(Graph &_g)
		{
			if (now == NoNode)
				now = initial = _g.source(load, static_cast<int64_t>(offset), bits);
			return now;
		}
		void write(Graph &_g, const NodeId _value, const NodeId _valid)
		{
			if (_g.is(_valid, 1))
				now = _value;
			else
				now = isWide(load) ? _g.selectX(_valid, _value, read(_g)) : _g.select(_valid, _value, read(_g));
		}
		void storeIfChanged(Graph &_g) const
		{
			if (now != initial)
				_g.effect(store, static_cast<int64_t>(offset), now);
		}
	};

	// One flag, as a bit of some value.
	struct Flag
	{
		NodeId node = NoNode;
		uint32_t bit = 0;
	};

	inline NodeId flagBit(Graph &_g, const Flag &_flag) { return _g.mask(_g.shr(_flag.node, _flag.bit), 1); }

	// The word with flag i at bit _first + i.
	NodeId packFlags(Graph &_g, std::span<const Flag> _flags, uint32_t _first);

	// The array of registers without a special meaning.
	class GprFile
	{
	public:
		GprFile(Graph &_graph, const size_t _count, const uint64_t _bits, const uint32_t _reuseWindow)
			: g(_graph), m_values(_count), m_bits(_bits), m_reuseWindow(_reuseWindow)
		{
		}

		// _now counts the instructions.
		NodeId read(size_t _index, uint32_t _now);
		void write(size_t _index, NodeId _value, NodeId _valid, uint32_t _now);

	private:
		struct Value
		{
			NodeId node = NoNode;
			uint32_t touched = 0;
		};

		Graph &g;
		std::vector<Value> m_values;
		const uint64_t m_bits;
		const uint32_t m_reuseWindow;
	};

	// Marks what the end state, the memory, the condition or a later node needs. A register store is dead when
	// the block stores again before it loads.
	void markLive(Block &_block);
} // namespace espJit
