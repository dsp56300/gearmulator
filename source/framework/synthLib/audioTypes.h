#pragma once

#include <array>
#include <cstdint>

namespace synthLib
{
	// The most channels a device takes and gives. Passed across the DSP bridge's library boundary: a change bumps
	// bridgeLib::g_protocolVersion
	template<typename T> using TAudioInputsT		= std::array<const T*,8>;
	template<typename T> using TAudioOutputsT		= std::array<T*,12>;

	using TAudioInputs		= TAudioInputsT<float>;
	using TAudioOutputs		= TAudioOutputsT<float>;
	using TAudioInputsInt	= TAudioInputsT<uint32_t>;
	using TAudioOutputsInt	= TAudioOutputsT<uint32_t>;
}
