#include "espIr.hpp"

namespace espJit
{
	NodeId packFlags(Graph &_g, const std::span<const Flag> _flags, const uint32_t _first)
	{
		// Flags that already sit in one word at the right distance move together.
		NodeId packed = _g.constant(0);
		std::vector<bool> done(_flags.size());
		auto distance = [&](const size_t _i) { return static_cast<int>(_flags[_i].bit) - static_cast<int>(_first + _i); };
		for (size_t i = 0; i < _flags.size(); ++i)
		{
			if (done[i])
				continue;
			uint32_t mask = 0;
			for (size_t k = i; k < _flags.size(); ++k)
			{
				if (_flags[k].node != _flags[i].node || distance(k) != distance(i))
					continue;
				mask |= 1u << (_first + k);
				done[k] = true;
			}
			const NodeId node = _flags[i].node;
			packed = _g.or_(packed, _g.mask(distance(i) >= 0 ? _g.shr(node, distance(i)) : _g.shl(node, -distance(i)), mask));
		}
		return packed;
	}

	NodeId GprFile::read(const size_t _index, const uint32_t _now)
	{
		auto &[node, touched] = m_values[_index];
		if (node == NoNode || (_now - touched > m_reuseWindow && !g.value(node)))
			node = g.source(Op::LoadGpr, static_cast<int64_t>(_index), m_bits);
		touched = _now;
		return node;
	}

	void GprFile::write(const size_t _index, const NodeId _value, const NodeId _valid, const uint32_t _now)
	{
		const NodeId value = g.is(_valid, 1) ? _value : g.select(_valid, _value, read(_index, _now));
		if (value != m_values[_index].node)
			g.effect(Op::StoreGpr, static_cast<int64_t>(_index), value);
		m_values[_index] = {value, _now};
	}

	void markLive(Block &_block)
	{
		std::vector<Node> &nodes = _block.nodes;
		size_t gprs = 0;
		for (const Node &node : nodes)
			if (node.op == Op::StoreGpr || node.op == Op::LoadGpr)
				gprs = std::max(gprs, static_cast<size_t>(node.imm) + 1);
		std::vector<bool> needed(gprs, true);
		if (_block.condition != NoNode)
		{
			++nodes[_block.condition].uses;
			nodes[_block.condition].lastUse = static_cast<NodeId>(nodes.size());
		}
		for (NodeId id = static_cast<NodeId>(nodes.size()) - 1; id >= 0; --id)
		{
			Node &node = nodes[id];
			if (node.op == Op::StoreGpr)
			{
				node.live = needed[node.imm];
				needed[node.imm] = false;
			}
			else
				node.live = isEffect(node.op) || node.uses != 0;
			if (!node.live)
				continue;
			if (node.op == Op::LoadGpr)
				needed[node.imm] = true;
			for (const NodeId operand : {node.a, node.b, node.c})
			{
				if (operand == NoNode)
					continue;
				++nodes[operand].uses;
				if (nodes[operand].lastUse == NoNode)
					nodes[operand].lastUse = id;
			}
		}
	}
} // namespace espJit
