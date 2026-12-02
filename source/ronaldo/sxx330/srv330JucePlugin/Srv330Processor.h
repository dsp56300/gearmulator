#pragma once

#include "sxxJucePlugin/sxxPluginProcessor.h"

class Srv330Processor : public sxxJucePlugin::Processor
{
public:
	Srv330Processor();
	~Srv330Processor() override;

	jucePluginEditorLib::PluginEditorState* createEditorState() override;
};
