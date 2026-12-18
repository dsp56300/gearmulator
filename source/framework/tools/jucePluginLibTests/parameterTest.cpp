#include "jucePluginLibTests.h"

#include <iostream>
#include <vector>

#include "jucePluginLib/controller.h"
#include "jucePluginLib/parameter.h"
#include "jucePluginLib/processor.h"

#include "juceUiLib/messageBox.h"

#include "synthLib/deviceException.h"

namespace
{
	// a parameter hands what it sends to the synth to its controller, the test records it there
	class TestController final : public pluginLib::Controller
	{
	public:
		struct Change
		{
			pluginLib::ParamValue value = 0;
			pluginLib::Parameter::Origin origin = pluginLib::Parameter::Origin::Unknown;
		};

		std::vector<Change> changes;

		explicit TestController(pluginLib::Processor& _processor)
			: Controller(_processor, "jucePluginLibTests_parameter_descriptions_not_there.json")
		{
		}

		void sendParameterChange(const pluginLib::Parameter&, const pluginLib::ParamValue _value, const pluginLib::Parameter::Origin _origin) override
		{
			changes.push_back({_value, _origin});
		}

		bool parseSysexMessage(const pluginLib::SysEx&, const synthLib::MidiEventSource) override { return false; }
		void onStateLoaded() override {}
	};

	class TestProcessor final : public pluginLib::Processor
	{
	public:
		TestProcessor() : Processor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true),
			{"ParameterTest", "The Usual Suspects", true, true, false, false, "PrmT", "", {}})
		{
		}

		synthLib::Device* newDevice(const synthLib::DeviceCreateParams&) override
		{
			throw synthLib::DeviceException(synthLib::DeviceError::FirmwareMissing, "no device in this test");
		}

		juce::AudioProcessorEditor* createEditor() override { return nullptr; }
		bool hasEditor() const override { return false; }

	private:
		pluginLib::Controller* createController() override { return nullptr; }
	};
}

void testParameterFirstChange()
{
	std::cout << "Testing first parameter change..." << std::endl;

	// the parameter descriptions json does not exist, the test does not need one, but the controller would report
	// that in a message box
	genericUI::MessageBox::setHeadless(true);

	// the controller is a timer and the rate limiter of a parameter uses juce::Timer::callAfterDelay, both need a
	// message thread, which is this thread
	juce::MessageManager::getInstance();

	TestProcessor processor;
	TestController controller(processor);

	// 0..100 with no step, so a normalised 0.25 is exactly 25
	pluginLib::Description desc;
	desc.page = 1;
	desc.index = 0;
	desc.classFlags = 0;
	desc.name = "Cutoff";
	desc.displayName = "Cutoff";
	desc.range = juce::Range<int>(0, 100);
	desc.defaultValue = 0;
	desc.isPublic = true;
	desc.isDiscrete = false;
	desc.isBool = false;
	desc.isBipolar = false;

	// a parameter the host can automate, part 0 of the synth
	pluginLib::Parameter param(controller, desc, 0, 0, [](const uint8_t _part, bool) { return "Ch " + juce::String(_part + 1); });

	// Creating a parameter, or a parameter that follows another one, must not talk to the synth either. That is all
	// that an "ignore the initial update" guard used to do for us: it dropped the first value every parameter ever
	// received, at a time when a change that collided with the write of a preset was lost (BUG-10425).
	TEST_ASSERT(controller.changes.empty());

	pluginLib::Parameter derived(controller, desc, 0, 1, [](const uint8_t _part, bool) { return "Ch " + juce::String(_part + 1); });
	param.addDerivedParameter(&derived);
	TEST_ASSERT(controller.changes.empty());

	// A host writes a parameter before the device has told the plugin its values, and the device only does that
	// while audio runs. The first change must reach the device, it used to be swallowed and the same value had to be
	// written a second time before the sound changed.
	param.setValue(0.25f);
	TEST_ASSERT(controller.changes.size() == 1);
	TEST_ASSERT(controller.changes[0].value == 25);
	TEST_ASSERT(controller.changes[0].origin == pluginLib::Parameter::Origin::HostAutomation);

	// the same value again is not sent a second time
	param.setValue(0.25f);
	TEST_ASSERT(controller.changes.size() == 1);

	// the device reports its value, for example the single dump it sends after a requestTotal()
	param.setValueFromSynth(60, pluginLib::Parameter::Origin::PresetChange);
	TEST_ASSERT(controller.changes.size() == 1);	// a value that came from the synth is not sent back to it
	TEST_ASSERT(param.getUnnormalizedValue() == 60);

	// the host writes after that, which now differs from what the synth reported. That is why the second write of
	// the same value applied in the report: the dump that arrived in between had reset the known value
	param.setValue(0.25f);
	TEST_ASSERT(controller.changes.size() == 2);
	TEST_ASSERT(controller.changes[1].value == 25);
	TEST_ASSERT(controller.changes[1].origin == pluginLib::Parameter::Origin::HostAutomation);

	// a parameter that follows another one takes its value without sending anything of its own
	param.setValueFromSynth(70, pluginLib::Parameter::Origin::PresetChange);
	TEST_ASSERT(controller.changes.size() == 2);
	TEST_ASSERT(derived.getUnnormalizedValue() == 70);
}
