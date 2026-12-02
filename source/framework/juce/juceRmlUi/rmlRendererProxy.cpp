#include "rmlRendererProxy.h"

#include <cassert>

#include "rmlDataProvider.h"
#include "rmlHelper.h"
#include "rmlCanvasFrame.h"

#include "baseLib/filesystem.h"

#include "juce_graphics/juce_graphics.h"

#include "RmlUi/Core/Core.h"
#include "RmlUi/Core/Log.h"
#include "RmlUi/Core/Variant.h"

namespace juceRmlUi
{
	// ReSharper disable once CppCompileTimeConstantCanBeReplacedWithBooleanConstant
	static_assert(!RendererProxy::InvalidHandle, "expression should return false, is used like that in if expressions");

	RendererProxy::RendererProxy(Rml::CoreInstance& _coreInstance, DataProvider& _dataProvider) : RenderInterface(_coreInstance), m_dataProvider(_dataProvider)
	{
	}

	RendererProxy::~RendererProxy()
	{
		assert(m_handles.empty());
	}

	Rml::CompiledGeometryHandle RendererProxy::CompileGeometry(const Rml::Span<const Rml::Vertex> _vertices, const Rml::Span<const int> _indices)
	{
		auto dummyHandle = createDummyHandle();

		auto vertices = copySpan(_vertices);
		auto indices = copySpan(_indices);

		addRenderFunction(dummyHandle, [this, dummyHandle, v = std::move(vertices), i = std::move(indices)]
		{
			if (exists(dummyHandle))
				return;
			auto handle = m_renderer->CompileGeometry(v, i);
			addHandle<HandleCompiledGeometry>(dummyHandle, handle);
		});

		return dummyHandle;
	}

	void RendererProxy::RenderGeometry(Rml::CompiledGeometryHandle _geometry, Rml::Vector2f _translation, Rml::TextureHandle _texture)
	{
		if (auto* f = canvasFrame())
		{
			if (f->insideCanvas)
			{
				if (f->texture || !_texture) f->eligible = false;
				f->texture = _texture;
			}
			f->commands.push_back({CanvasFrame::Geometry, _geometry, CanvasFrame::floatBits(_translation.x),
				CanvasFrame::floatBits(_translation.y), f->insideCanvas ? 0 : _texture, f->insideCanvas});
		}
		addRenderFunction([this, _geometry, _translation, _texture]
		{
			if (const auto realGeometry = getRealHandle<HandleCompiledGeometry>(_geometry))
			{
				if (!_texture)
					m_renderer->RenderGeometry(realGeometry, _translation, _texture);
				else if (const auto realTexture = getRealHandle<HandleTexture>(_texture))
					m_renderer->RenderGeometry(realGeometry, _translation, realTexture);
			}
		});
	}

	void RendererProxy::ReleaseGeometry(Rml::CompiledGeometryHandle _geometry)
	{
		addRenderFunction([this, _geometry]
		{
			if (const auto realGeometry = getRealHandle<HandleCompiledGeometry>(_geometry))
			{
				m_renderer->ReleaseGeometry(realGeometry);
				removeHandle(_geometry);
			}
		});
	}

	Rml::TextureHandle RendererProxy::LoadTexture(Rml::Vector2i& _textureDimensions, const Rml::String& _source)
	{
		auto dummyHandle = createDummyHandle();

		juce::Image image;
		if (!loadImage(image, _textureDimensions, _source))
			return {};

		auto cachedImage = std::make_shared<juce::Image>(std::move(image));

		addRenderFunction(dummyHandle, [this, dummyHandle, source = _source, cachedImage]() mutable
		{
			if (exists(dummyHandle))
				return;

			juce::Image image;

			if (cachedImage && cachedImage->isValid())
			{
				image = std::move(*cachedImage);
				cachedImage.reset();
			}
			else
			{
				Rml::Vector2i dims;
				if (!loadImage(image, dims, source))
					return;
			}

			std::vector<uint8_t> buffer;

			auto w = image.getWidth();
			auto h = image.getHeight();

			const auto wNew = static_cast<int>(getValidTextureSize(w));
			const auto hNew = static_cast<int>(getValidTextureSize(h));

			if (wNew != w || hNew != h)
			{
				image = image.rescaled(wNew, hNew, juce::Graphics::mediumResamplingQuality);

				w = wNew;
				h = hNew;
			}

			helper::toBuffer(core_instance, buffer, image);

			const auto handle = m_renderer->GenerateTexture(buffer, Rml::Vector2i(w, h));
			addHandle<HandleTexture>(dummyHandle, handle);
		});

		return dummyHandle;
	}

	Rml::TextureHandle RendererProxy::GenerateTexture(const Rml::Span<const unsigned char> _source, Rml::Vector2i _sourceDimensions)
	{
		auto dummyHandle = createDummyHandle();

		auto s = copySpan(_source);

		addRenderFunction(dummyHandle, [this, dummyHandle, source = std::move(s), _sourceDimensions]
		{
			if (exists(dummyHandle))
				return;

			auto handle = m_renderer->GenerateTexture(source, _sourceDimensions);
			addHandle<HandleTexture>(dummyHandle, handle);
		});

		return dummyHandle;
	}

	bool RendererProxy::UpdateTexture(const Rml::TextureHandle _texture, const Rml::Span<const unsigned char> _source, Rml::Vector2i _sourceDimensions)
	{
		// Deferred like everything else, so the result of the real renderer cannot be returned. All our renderers
		// implement it. The restore function of the texture keeps its initial contents, which is fine: setRenderer()
		// has RmlUi release all textures before it switches, and they are generated again from their current contents.
		addRenderFunction([this, _texture, source = copySpan(_source), _sourceDimensions]
		{
			if (const auto realTexture = getRealHandle<HandleTexture>(_texture))
			{
				[[maybe_unused]] const auto updated = m_renderer->UpdateTexture(realTexture, source, _sourceDimensions);
				assert(updated && "renderer failed to update a texture in place");
			}
		});
		return true;
	}

	void RendererProxy::ReleaseTexture(Rml::TextureHandle _texture)
	{
		addRenderFunction([this, _texture]
		{
			if (const auto realTexture = getRealHandle<HandleTexture>(_texture))
			{
				m_renderer->ReleaseTexture(realTexture);
				removeHandle(_texture);
			}
		});
	}

	void RendererProxy::EnableScissorRegion(bool _enable)
	{
		if (auto* f = canvasFrame()) f->commands.push_back({CanvasFrame::ScissorEnabled, _enable});
		addRenderFunction([this, _enable]
		{
			m_renderer->EnableScissorRegion(_enable);
		});
	}

	void RendererProxy::SetScissorRegion(Rml::Rectanglei _region)
	{
		if (auto* f = canvasFrame())
			f->commands.push_back({CanvasFrame::Scissor, uintptr_t(_region.Left()), uintptr_t(_region.Top()),
				uintptr_t(_region.Right()), uintptr_t(_region.Bottom())});
		addRenderFunction([this, _region]
		{
			m_renderer->SetScissorRegion(_region);
		});
	}

	void RendererProxy::EnableClipMask(const bool _enable)
	{
		if (auto* f = canvasFrame()) f->commands.push_back({CanvasFrame::ClipEnabled, _enable});
		addRenderFunction([this, _enable]
		{
			m_renderer->EnableClipMask(_enable);
		});
	}

	void RendererProxy::RenderToClipMask(Rml::ClipMaskOperation _operation, Rml::CompiledGeometryHandle _geometry, Rml::Vector2f _translation)
	{
		if (auto* f = canvasFrame())
			f->commands.push_back({CanvasFrame::Clip, uintptr_t(_operation), _geometry,
				CanvasFrame::floatBits(_translation.x), CanvasFrame::floatBits(_translation.y)});
		addRenderFunction([this, _operation, _geometry, _translation]
		{
			if (const auto realGeometry = getRealHandle<HandleCompiledGeometry>(_geometry))
			{
				m_renderer->RenderToClipMask(_operation, realGeometry, _translation);
			}
		});
	}

	void RendererProxy::SetTransform(const Rml::Matrix4f* _transform)
	{
		if (auto* f = canvasFrame())
		{
			if (_transform) f->eligible = false;
			else f->commands.push_back({CanvasFrame::NoTransform});
		}
		const auto isNull = _transform == nullptr;

		Rml::Matrix4f m;

		if (_transform)
			m = *_transform;

		addRenderFunction([this, isNull, matrix = m]
		{
			if (isNull)
				m_renderer->SetTransform({});
			else
				m_renderer->SetTransform(&matrix);
		});
	}

	Rml::LayerHandle RendererProxy::PushLayer()
	{
		if (!canLayer())
			return {};

		auto dummyHandle = createDummyHandle();

		// Deliberately not registered for context restore. A layer only exists within the render
		// pass that pushed it, so replaying the push on a new renderer would put a handle on the
		// stack that the pass never asked for, on top of the one already there.
		addRenderFunction([this, dummyHandle]
		{
			auto handle = m_renderer->PushLayer();
			addHandle<HandleLayer>(dummyHandle, handle);
			m_layerHandles.push(dummyHandle);
		});
		return dummyHandle;
	}

	void RendererProxy::CompositeLayers(Rml::LayerHandle _source, Rml::LayerHandle _destination, Rml::BlendMode _blendMode, const Rml::Span<const Rml::CompiledFilterHandle> _filters)
	{
		if (!canLayer())
			return;

		auto f = copySpan(_filters);
		addRenderFunction([this, _source, _destination, _blendMode, filters = std::move(f)]
		{
			auto realSource = _source;
			if (realSource)
			{
				realSource = getRealHandle<HandleLayer>(_source);
				if (!realSource)
					return;
			}

			auto realDestination = _destination;
			if (realDestination)
			{
				realDestination = getRealHandle<HandleLayer>(_destination);
				if (!realDestination)
					return;
			}
			
			std::vector<Rml::CompiledFilterHandle> realFilters;
			for (const auto& filter : filters)
			{
				if (const auto realFilter = getRealHandle<HandleCompiledFilter>(filter))
					realFilters.push_back(realFilter);
			}
			m_renderer->CompositeLayers(realSource, realDestination, _blendMode, realFilters);
		});
	}

	void RendererProxy::PopLayer()
	{
		if (!canLayer())
			return;

		addRenderFunction([this]
		{
			// The push that belongs to this pop can be missing: canLayer is read without a lock
			// and openGLContextClosing() flips it from the GL thread, so a pass can have its
			// PushLayer suppressed and its PopLayer let through. Leave the renderer's own stack
			// alone in that case rather than popping ours empty.
			if (m_layerHandles.empty())
				return;

			m_renderer->PopLayer();

			const auto dummy = m_layerHandles.top();
			m_layerHandles.pop();
			removeHandle(dummy);
		});
	}

	Rml::TextureHandle RendererProxy::SaveLayerAsTexture()
	{
		if (!canLayer())
			return {};

		auto dummyHandle = createDummyHandle();
		addRenderFunction([this, dummyHandle]
		{
			if (exists(dummyHandle))
				return;
			auto handle = m_renderer->SaveLayerAsTexture();
			addHandle<HandleTexture>(dummyHandle, handle);
		});
		return dummyHandle;
	}

	Rml::CompiledFilterHandle RendererProxy::SaveLayerAsMaskImage()
	{
		if (!canLayer() || !canFilter())
			return {};

		auto dummyHandle = createDummyHandle();
		addRenderFunction(dummyHandle, [this, dummyHandle]
		{
			if (exists(dummyHandle))
				return;
			auto handle = m_renderer->SaveLayerAsMaskImage();
			addHandle<HandleCompiledFilter>(dummyHandle, handle);
		});
		return dummyHandle;
	}

	Rml::CompiledFilterHandle RendererProxy::CompileFilter(const Rml::String& _name, const Rml::Dictionary& _parameters)
	{
		// A renderer without filters gets a handle with nothing behind it: CompositeLayers drops it, so the element is
		// drawn without the effect. RmlUi takes an empty handle for an error and logs it again whenever the element's
		// effects are rebuilt, on every press or knob change of a skin that uses filter (BUG-10441)
		if (!canFilter())
			return createDummyHandle();

		auto dummyHandle = createDummyHandle();
		addRenderFunction(dummyHandle, [this, dummyHandle, name = _name, parameters = _parameters]
		{
			if (exists(dummyHandle))
				return;
			auto handle = m_renderer->CompileFilter(name, parameters);
			addHandle<HandleCompiledFilter>(dummyHandle, handle);
		});
		return dummyHandle;
	}

	void RendererProxy::ReleaseFilter(Rml::CompiledFilterHandle _filter)
	{
		if (!canFilter())
			return;

		addRenderFunction([this, _filter]
		{
			if (const auto realFilter = getRealHandle<HandleCompiledFilter>(_filter))
			{
				m_renderer->ReleaseFilter(realFilter);
				removeHandle(_filter);
			}
		});
	}

	Rml::CompiledShaderHandle RendererProxy::CompileShader(const Rml::String& _name, const Rml::Dictionary& _parameters)
	{
		if (!canShader())
			return {};

		auto dummyHandle = createDummyHandle();
		addRenderFunction(dummyHandle, [this, dummyHandle, name = _name, parameters = _parameters]
		{
			if (exists(dummyHandle))
				return;
			auto handle = m_renderer->CompileShader(name, parameters);
			addHandle<HandleCompiledShader>(dummyHandle, handle);
		});
		return dummyHandle;
	}

	void RendererProxy::RenderShader(Rml::CompiledShaderHandle _shader, const Rml::CompiledGeometryHandle _geometry, const Rml::Vector2f _translation, const Rml::TextureHandle _texture)
	{
		if (!canShader())
			return;

		addRenderFunction([this, _shader, _geometry, _translation, _texture]
		{
			if (const auto realShader = getRealHandle<HandleCompiledShader>(_shader))
			{
				if (const auto realGeometry = getRealHandle<HandleCompiledGeometry>(_geometry))
				{
					m_renderer->RenderShader(realShader, realGeometry, _translation, _texture);
				}
			}
		});
	}

	void RendererProxy::ReleaseShader(Rml::CompiledShaderHandle _shader)
	{
		if (!canShader())
			return;

		addRenderFunction([this, _shader]
		{
			if (const auto realShader = getRealHandle<HandleCompiledShader>(_shader))
			{
				m_renderer->ReleaseShader(realShader);
				removeHandle(_shader);
			}
		});
	}

	void RendererProxy::addRenderFunction(Func _func)
	{
		std::lock_guard lock(m_mutex);
		m_enqueuedFunctions.push_back(std::move(_func));
	}

	void RendererProxy::addRenderFunction(Handle _dummy, const Func& _func)
	{
		std::lock_guard lock(m_mutex);
		m_restoreContextFuncs.insert({ _dummy, _func });
		m_enqueuedFunctions.push_back(_func);
	}

	bool RendererProxy::executeRenderFunctions()
	{
		std::vector<std::vector<Func>> renderFunctions;

		{
			std::lock_guard lock(m_mutexRender);

			if (!m_renderer)
				return false;

			// Take the queue away and run it with the lock released. Holding it for the whole
			// frame blocks the message thread in finishFrame() and setRenderer() for exactly as
			// long as the frame takes, so every mouse and key event queues behind it. It also
			// deadlocks any render function that reaches back into the proxy, because the mutex
			// is not recursive, and lets one that enqueues more work invalidate the iteration.
			std::swap(renderFunctions, m_renderFunctions);
		}

		for (const auto& funcs : renderFunctions)
		{
			for (const auto& func : funcs)
				func();
		}

		return false;
	}

	bool RendererProxy::hasRenderFunctions()
	{
		std::lock_guard lock(m_mutexRender);
		return !m_renderFunctions.empty();
	}

	CanvasFrame& RendererProxy::enableCanvasFrame()
	{
		if (!m_canvasFrame) m_canvasFrame = std::make_unique<CanvasFrame>();
		return *m_canvasFrame;
	}

	bool RendererProxy::discardRepeatedDraws(bool _discard)
	{
		std::lock_guard renderLock(m_mutexRender);
		std::lock_guard lock(m_mutex);
		auto& f = *m_canvasFrame;
		// Only the draw-only operations recorded above may be elided. Resource creation,
		// texture updates, layer passes, filters, shaders and queued work all force a draw.
		if (!f.eligible || f.commands.size() != m_enqueuedFunctions.size() || !m_renderFunctions.empty())
		{
			f.invalidate();
			return false;
		}
		const bool same = f.previousBounds == f.bounds && f.commands == f.previous;
		if (!same)
		{
			f.invalidate();
			f.previous.swap(f.commands);
			f.previousBounds = f.bounds;
		}
		if (same && _discard)
			m_enqueuedFunctions.clear();
		return same;
	}

	void RendererProxy::finishFrame()
	{
		std::lock_guard lockR(m_mutexRender);
		std::lock_guard lock(m_mutex);
		m_renderFunctions.emplace_back(std::move(m_enqueuedFunctions));
		m_enqueuedFunctions.clear();
	}

	namespace
	{
		void release(Rml::RenderInterface* _r, const RendererProxy::HandleCompiledGeometry& _h) { _r->ReleaseGeometry(_h.handle); }
		void release(Rml::RenderInterface* _r, const RendererProxy::HandleTexture& _h         ) { _r->ReleaseTexture(_h.handle); }
		void release(Rml::RenderInterface* _r, const RendererProxy::HandleCompiledFilter& _h  ) { _r->ReleaseFilter(_h.handle); }
		void release(Rml::RenderInterface* _r, const RendererProxy::HandleCompiledShader& _h  ) { _r->ReleaseShader(_h.handle); }
		void release(Rml::RenderInterface* _r, const RendererProxy::HandleLayer&              ) { _r->PopLayer(); }
	}

	void RendererProxy::setRenderer(Rml::RenderInterface* _renderer, const RendererConfig& _config)
	{
		std::lock_guard lockR(m_mutexRender);

		if (m_renderer)
		{
			// Textures that RmlUi created from a render layer (box-shadow and other effects) cannot be restored by
			// us, their content only exists inside the current renderer. Have RmlUi drop all cached textures while
			// that renderer is still alive to release them, they are regenerated on demand afterwards. Without this
			// the elements using them render nothing at all until something else invalidates them, a window resize
			// for example.
			Rml::ReleaseTextures(core_instance, this);

			// old renderer might have functions left that need to be executed, for example to release resources

			{
				std::lock_guard lock(m_mutex);
				if (!m_enqueuedFunctions.empty())
					m_renderFunctions.emplace_back(std::move(m_enqueuedFunctions));
				m_enqueuedFunctions.clear();
			}

			for (const auto& funcs : m_renderFunctions)
			{
				for (const auto& func : funcs)
					func();
			}

			m_renderFunctions.clear();

			m_enqueuedFunctions.clear();

			// all handles that we have left need to be released by the old renderer
			for (const auto& [dummy,real] : m_handles)
			{
				std::visit([this](auto&& _arg)
		        {
					release(m_renderer, _arg);
		        }, real);
			}

			m_handles.clear();

			// Pass-scoped, and the pass it belonged to cannot survive the switch
			m_layerHandles = {};
		}

		m_canvasFrame.reset();
		m_renderer = _renderer;
		m_canLayer.store(_config.canLayer, std::memory_order_relaxed);
		m_canFilter.store(_config.canFilter, std::memory_order_relaxed);
		m_canShader.store(_config.canShader, std::memory_order_relaxed);

		if (m_renderer)
		{
			// restore context for all handles that are still alive
			for (const auto& restoreContextFunc : m_restoreContextFuncs)
				restoreContextFunc.second();
		}
	}

	void RendererProxy::setTextureParameters(const uint32_t _maxTextureSize, const bool _npotTextureSupported)
	{
		m_maxTextureSize = _maxTextureSize;
		m_npotTextureSupported = _npotTextureSupported;
	}

	uint32_t RendererProxy::getValidTextureSize(const uint32_t _size) const
	{
		if (supportsNpotTextures())
			return std::min(_size, m_maxTextureSize);

		auto s = juce::nextPowerOfTwo(static_cast<int>(_size));
		return std::min(s, static_cast<int>(m_maxTextureSize));
	}

	bool RendererProxy::loadImage(juce::Image& _image, Rml::Vector2i& _textureDimensions, const Rml::String& _source) const
	{
		auto generateDummyImage = [&_image, &_textureDimensions]()
		{
			// Generate a dummy image (1x1 transparent pixel)
			_image = juce::Image(juce::Image::PixelFormat::ARGB, 64, 64, true);

			juce::Graphics g(_image);

			g.fillAll(juce::Colour(0xffff00ff));
			g.setOpacity(1.0f);
			g.setColour(juce::Colours::white);
			g.drawText("Image N/A", 0, 0, _image.getWidth(), _image.getHeight(), juce::Justification::centred, true);

			_textureDimensions.x = _image.getWidth();
			_textureDimensions.y = _image.getHeight();

			return true;
		};

		const char* ptr;
		uint32_t fileSize;

		try
		{
			ptr = m_dataProvider.getResourceByFilename(baseLib::filesystem::getFilenameWithoutPath(_source), fileSize);
		}
		catch (std::runtime_error& e)
		{
			Rml::Log::Message(core_instance, Rml::Log::LT_ERROR, "image file not found: %s", e.what());
			return generateDummyImage();
		}

		if (!ptr)
		{
			Rml::Log::Message(core_instance, Rml::Log::LT_ERROR, "image file not found: %s", _source.c_str());
			return generateDummyImage();
		}

		// Load the texture from the file
		_image = juce::ImageFileFormat::loadFrom(ptr, fileSize);
		if (_image.isNull())
		{
			Rml::Log::Message(core_instance, Rml::Log::LT_ERROR, "Failed to load image from source %s", _source.c_str());
			return generateDummyImage();
		}

		_textureDimensions.x = _image.getWidth();
		_textureDimensions.y = _image.getHeight();

		return true;
	}
}
