#include "espJit_internal.hpp"

namespace espJit
{
#if CHIPS_JIT_ASMJIT
	struct Code::Impl
	{
		asmjit::JitRuntime runtime;
	};

	Code::Code() : m_impl(std::make_unique<Impl>()) {}

	Code::~Code()
	{
		if (m_entry)
			m_impl->runtime.release(m_entry);
	}

	bool Code::compile(const Program &_program)
	{
		if (m_entry)
			m_impl->runtime.release(m_entry);
		m_entry = nullptr;

		asmjit::CodeHolder code;
		code.init(m_impl->runtime.environment(), m_impl->runtime.cpuFeatures());
		if (!emit(code, _program, m_impl->runtime.cpuFeatures()))
			return false;
		return m_impl->runtime.add(&m_entry, &code) == asmjit::kErrorOk;
	}
#else
	const uint32_t g_reuseWindow = 0;

	struct Code::Impl
	{
	};
	Code::Code() = default;
	Code::~Code() = default;
	bool Code::compile(const Program &) { return false; }
#endif
} // namespace espJit
