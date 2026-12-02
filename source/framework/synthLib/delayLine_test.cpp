#include "delayLine.h"

#include <cstdlib>

namespace
{
	using namespace synthLib;

	void expect(const bool _condition)
	{
		if (!_condition)
			std::abort();
	}

	void testDelaysEveryChannel()
	{
		DelayLine<3> delay;
		delay.setLength(4);

		for (int i = 0; i < 20; ++i)
		{
			DelayLine<3>::Frame frame{static_cast<float>(i), static_cast<float>(i * 10), static_cast<float>(-i)};
			delay.process(frame);

			const float expected = i < 4 ? 0.0f : static_cast<float>(i - 4);
			expect(frame[0] == expected);
			expect(frame[1] == expected * 10);
			expect(frame[2] == -expected);
		}
	}

	void testZeroLengthPassesThrough()
	{
		DelayLine<1> delay;
		DelayLine<1>::Frame frame{1.5f};
		delay.process(frame);
		expect(frame[0] == 1.5f);
	}

	void testLengthChangeRestartsFromSilence()
	{
		DelayLine<1> delay;
		delay.setLength(2);
		for (int i = 1; i <= 5; ++i)
		{
			DelayLine<1>::Frame frame{static_cast<float>(i)};
			delay.process(frame);
		}

		delay.setLength(3);
		for (int i = 0; i < 3; ++i)
		{
			DelayLine<1>::Frame frame{100.0f};
			delay.process(frame);
			expect(frame[0] == 0.0f);
		}
		DelayLine<1>::Frame frame{0.0f};
		delay.process(frame);
		expect(frame[0] == 100.0f);
	}
}

int main()
{
	testDelaysEveryChannel();
	testZeroLengthPassesThrough();
	testLengthChangeRestartsFromSilence();
	return 0;
}
