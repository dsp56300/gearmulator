// Regression for replacing a parameter grid twice before the next RmlUi update.
#include <RmlUi/Core.h>
#include <RmlUi/Core/CoreInstance.h>
#include "Core/DataView.h"
#include "Core/DataModel.h"
#include <cstdio>
#include <cstdlib>

namespace
{
	void check(bool _ok, const char* _message)
	{
		if (!_ok)
		{
			std::fprintf(stderr, "FAIL: %s\n", _message);
			std::exit(1);
		}
	}
	struct View : Rml::DataView
	{
		inline static int live = 0;
		explicit View(Rml::Element* _element) : DataView(_element, 0) { ++live; }
		~View() override { --live; }
		bool Initialize(Rml::DataModel&, Rml::Element*, const Rml::String&, const Rml::String&) override { return true; }
		bool Update(Rml::DataModel&) override { return false; }
		Rml::StringList GetVariableNameList() const override { return {"value"}; }
		void Release() override { delete this; }
	};
	struct System : Rml::SystemInterface
	{
		int stale = 0;
		using Rml::SystemInterface::SystemInterface;
		bool LogMessage(Rml::Log::Type, const Rml::String& _text) override
		{
			if (_text.find("Could not retrieve element in view") != _text.npos)
				++stale;
			return true;
		}
	};
	struct Renderer : Rml::RenderInterface
	{
		using Rml::RenderInterface::RenderInterface;
		Rml::CompiledGeometryHandle CompileGeometry(Rml::Span<const Rml::Vertex>, Rml::Span<const int>) override { return 0; }
		void RenderGeometry(Rml::CompiledGeometryHandle, Rml::Vector2f, Rml::TextureHandle) override {}
		void ReleaseGeometry(Rml::CompiledGeometryHandle) override {}
		Rml::TextureHandle LoadTexture(Rml::Vector2i&, const Rml::String&) override { return 0; }
		Rml::TextureHandle GenerateTexture(Rml::Span<const Rml::byte>, Rml::Vector2i) override { return 0; }
		void ReleaseTexture(Rml::TextureHandle) override {}
		void EnableScissorRegion(bool) override {}
		void SetScissorRegion(Rml::Rectanglei) override {}
	};
}

int main()
{
	Rml::CoreInstance core;
	System system(core);
	Renderer renderer(core);
	Rml::SetSystemInterface(core, &system);
	Rml::SetRenderInterface(core, &renderer);
	check(Rml::Initialise(core), "initialize");
	{
		Rml::DataModel model(core);
		Rml::Element other(core, "div");
		for (bool activate : {false, true})
			for (int i = 0; i < 100; ++i)
			{
				auto element = std::make_unique<Rml::Element>(core, "div");
				model.AddView(Rml::DataViewPtr(new View(element.get())));
				if (activate)
					model.Update(true);
				model.OnElementRemove(element.get());
				element.reset();
				model.Update(true);
				model.OnElementRemove(&other);
				check(View::live == 0, "pending and active views destroyed after removal");
			}
	}
	auto* context = Rml::CreateContext(core, "test", {800, 600});
	int value = 12;
	auto model = context->CreateDataModel("partCurrent");
	model.Bind("value", &value);
	auto* document = context->LoadDocumentFromMemory(
		"<rml><head></head><body><div data-model='partCurrent'><div id='grid'></div></div></body></rml>");
	auto* grid = document->GetElementById("grid");
	for (int i = 0; i < 100; ++i)
	{
		grid->SetInnerRML("<div>{{value}}</div>");
		grid->SetInnerRML("<div>{{value}}</div>");
		value = i;
		model.GetModelHandle().DirtyVariable("value");
		context->Update();
		check(grid->GetInnerRML().find(std::to_string(value)) != Rml::String::npos, "replacement binding still updates");
	}
	Rml::RemoveContext(core, "test");
	Rml::Shutdown(core);
	check(system.stale == 0, "no stale bindings or warnings during repeated rebuilds");
	std::puts("Data view lifetime: PASS");
}
