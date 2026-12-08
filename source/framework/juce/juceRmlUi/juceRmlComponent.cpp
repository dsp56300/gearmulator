#include "juceRmlComponent.h"

#include <cassert>
#include <algorithm> // std::transform

#include "juceRmlComponentConfig.h"
#include "rmlDataProvider.h"
#include "rmlHelper.h"
#include "rmlCanvasFrame.h"
#include "rmlInterfaces.h"
#include "rmlNativeWindow.h"
#include "rmlPopupWindow.h"
#include "rmlRendererJuce.h"

#include "RmlUi_Renderer_GL2.h"
#include "RmlUi_Renderer_GL3.h"

#ifdef RMLUI_METAL_RENDERER
#include "RmlUi_Renderer_Metal.h"
#include "MetalContext.h"
#endif

#include "baseLib/filesystem.h"
#include "baseLib/logging.h"

#include "dsp56kBase/threadtools.h"

#include "juceUiLib/messageBox.h"

#include "RmlUi/Core/ComputedValues.h"
#include "RmlUi/Core/Context.h"
#include "RmlUi/Core/Core.h"
#include "RmlUi/Core/ElementDocument.h"
#include "RmlUi/Core/Factory.h"
#include "RmlUi/Debugger/Debugger.h"

namespace juceRmlUi
{
	namespace
	{
		bool consumed(const bool _keyEventResult)
		{
			return _keyEventResult == false;
		}

		constexpr uint32_t g_advancedRendererMinimumGLversion = 33;

		bool isSoftwareRenderer(const std::string& _glRenderer)
		{
		    static const char* indicators[] = {
		        "llvmpipe",
		        "softpipe",
		        "swiftshader",
		        "gdi generic",
				"apple software renderer"
		    };

			// make lowercase
			std::string r = _glRenderer;
			std::transform(r.begin(), r.end(), r.begin(), ::tolower);

		    for (auto* s : indicators)
		    {
		        if (r.find(s) != std::string::npos)
		            return true;
		    }
			return false;
		}

		// the event a skin receives once per frame, the inline handler attribute that opts a
		// document in, and the rate it is dispatched at if no refresh rate limit is configured
		constexpr char g_frameEvent[] = "frame";
		constexpr char g_frameEventHandler[] = "onframe";
		constexpr float g_defaultFrameEventFPS = 60.0f;

		static constexpr RendererProxy::RendererConfig g_renderConfigSoftware {true, false, false};
		static constexpr RendererProxy::RendererConfig g_renderConfigGL2 {false, false, false};
		static constexpr RendererProxy::RendererConfig g_renderConfigGL3 {true, true, true};
#ifdef RMLUI_METAL_RENDERER
		static constexpr RendererProxy::RendererConfig g_renderConfigMetal {true, true, true};
#endif

		// Map RmlUi cursor names (the strings used in RCSS `cursor:` and the
		// few extra hints RmlUi emits internally) to JUCE cursors. Unknown
		// names fall through to the default arrow.
		juce::MouseCursor translateRmlCursor(const Rml::String& _name)
		{
			if (_name.empty() || _name == "arrow" || _name == "default" || _name == "auto")
				return juce::MouseCursor::NormalCursor;
			if (_name == "pointer" || _name == "hand")
				return juce::MouseCursor::PointingHandCursor;
			if (_name == "move")
				return juce::MouseCursor::DraggingHandCursor;
			if (_name == "text")
				return juce::MouseCursor::IBeamCursor;
			if (_name == "crosshair")
				return juce::MouseCursor::CrosshairCursor;
			if (_name == "wait")
				return juce::MouseCursor::WaitCursor;
			if (_name == "ew-resize" || _name == "col-resize" || _name == "resize-horizontal")
				return juce::MouseCursor::LeftRightResizeCursor;
			if (_name == "ns-resize" || _name == "row-resize" || _name == "resize-vertical")
				return juce::MouseCursor::UpDownResizeCursor;
			if (_name == "nesw-resize")
				return juce::MouseCursor::TopRightCornerResizeCursor;
			if (_name == "nwse-resize" || _name == "resize")
				return juce::MouseCursor::TopLeftCornerResizeCursor;
			// JUCE has no native "not-allowed" cursor (NoCursor is fully
			// invisible, which would be confusing); fall back to default.
			return juce::MouseCursor::NormalCursor;
		}
	}

	RmlComponent::RmlComponent(RmlInterfaces& _interfaces, DataProvider& _dataProvider, std::string _rootRmlFilename, const float _contentScale/* = 1.0f*/, const ContextCreatedCallback& _contextCreatedCallback, const DocumentLoadFailedCallback& _docLoadFailedCallback, const RmlComponentConfig& _config)
		: m_rmlInterfaces(_interfaces)
		, m_coreInstance(_interfaces.getCoreInstance())
		, m_dataProvider(_dataProvider)
		, m_rootRmlFilename(std::move(_rootRmlFilename))
		, m_contentScale(_contentScale)
		, m_drag(*this)
		, m_nextFrameTime(_interfaces.getSystemInterface().GetElapsedTime())
		, m_config(_config)
	{
		if (_config.refreshRateLimitHz > 0 && _config.refreshRateLimitHz <= 300)
			m_targetFPS = static_cast<float>(_config.refreshRateLimitHz);

		m_renderProxy.reset(new RendererProxy(m_coreInstance, m_dataProvider));

		// An offline render never reaches a window, so there is no GL or Metal surface to draw
		// into and the software renderer is the only one that can serve it.
		if (_config.forceSoftwareRenderer == SoftwareRendererMode::ForceOn || _config.offlineRendering)
		{
			m_renderInterface.reset(new RendererJuce(m_coreInstance));
			m_renderType = Renderer::Software;
			m_renderProxy->setRenderer(m_renderInterface.get(), g_renderConfigSoftware);
			onRendererChanged();
		}
		else
		{
#ifdef RMLUI_METAL_RENDERER
			// disableMetalRenderer falls back to OpenGL below, to tell Metal specific rendering
			// problems apart from general ones
			if (RmlMetal::IsSupported() && !_config.disableMetalRenderer)
			{
					m_metalContext = std::make_unique<MetalContext>();
				m_metalContext->setListener(this);
			}
			else
			{
				}
			if (!m_metalContext)
#endif
			{
				m_openGLContext.reset(new juce::OpenGLContext());

				m_openGLContext->setMultisamplingEnabled(true);
				m_openGLContext->setRenderer(this);
				m_openGLContext->setComponentPaintingEnabled(false);
				m_openGLContext->setContinuousRepainting(false);

#if JUCE_MAC
				// Required on macOS to get a core profile, we don't want a compatibility profile
				m_openGLContext->setOpenGLVersionRequired(juce::OpenGLContext::openGL4_1);
#endif
			}
		}

		setWantsKeyboardFocus(true);

		// set some reasonable default size, correct size will be set when loading the RML document
		setSize(1280, 720);

		{
			RmlInterfaces::ScopedAccess access(*this);

			const auto files = m_dataProvider.getAllFilenames();

			for (const auto & file : files)
			{
				if (baseLib::filesystem::hasExtension(file, ".ttf"))
				{
					Rml::Log::Message(Rml::Log::LT_INFO, "Loading font face from file %s", file.c_str());
					Rml::LoadFontFace(m_coreInstance, file, true);
				}
			}

			if (_config.systemFallbackFonts)
				m_rmlInterfaces.loadSystemFallbackFonts();
		}

		try
		{
			createRmlContext(_contextCreatedCallback);
		}
		catch (std::runtime_error& e)
		{
			Rml::Log::Message(Rml::Log::LT_ERROR, "%s", e.what());

			if (m_openGLContext)
				m_openGLContext->detach();
			_docLoadFailedCallback(*this, *m_rmlContext);
			destroyRmlContext();
			deleteAllChildren();
			throw;
		}

		// Hook RmlUi cursor changes (cursor: <name> in RCSS) into JUCE so the OS cursor actually
		// updates over interactive elements. Installed only once construction can no longer fail:
		// the SystemInterface outlives us, and a throw above means the destructor that drops this
		// again never runs, leaving it holding a `this` that no longer exists.
		m_rmlInterfaces.getSystemInterface().setCursorChangedCallback([this](const Rml::String& _name)
		{
			setMouseCursor(translateRmlCursor(_name));
		});

		m_drag.onDocumentLoaded();

		m_updating = false;
		enqueueUpdate();
	}

	RmlComponent::~RmlComponent()
	{
		// Drop the cursor callback before any of our state goes away — the
		// SystemInterface may outlive this component if it's shared.
		m_rmlInterfaces.getSystemInterface().setCursorChangedCallback({});

		// before the debugger takes its documents out of the tree that the render thread walks
		stopRendering();

		m_renderProxy->setRenderer(nullptr, g_renderConfigSoftware);

		enableDebugger(false);

		destroyRmlContext();

		deleteAllChildren();
	}

	void RmlComponent::stopRendering()
	{
#ifdef RMLUI_METAL_RENDERER
		if (m_metalContext)
			m_metalContext->detach();
#endif
		if (m_openGLContext)
			m_openGLContext->detach();
	}

	void RmlComponent::newOpenGLContextCreated()
	{
		RmlInterfaces::ScopedAccess access(*this);

		using namespace juce::gl;

		auto* renderer = glGetString(GL_RENDERER);

		if (renderer)
		{
			const auto software = isSoftwareRenderer(reinterpret_cast<const char*>(renderer));

			Rml::Log::Message(Rml::Log::LT_INFO, "OpenGL Renderer: %s, is software: %d", renderer, software ? 1 : 0);

			if (software && m_config.forceSoftwareRenderer != SoftwareRendererMode::ForceOff)
			{
				Rml::Log::Message(Rml::Log::LT_WARNING, "Detected software OpenGL renderer (%s), falling back to own software renderer instead", renderer);
				m_renderType = Renderer::Software;
				return;
			}
		}
		else
		{
			if (m_config.forceSoftwareRenderer != SoftwareRendererMode::ForceOff)
			{
				Rml::Log::Message(Rml::Log::LT_WARNING, "Could not determine OpenGL renderer, falling back to own software renderer");
				m_renderType = Renderer::Software;
				return;
			}

			Rml::Log::Message(Rml::Log::LT_ERROR, "Could not determine OpenGL renderer");
		}

		m_openGLContext->setSwapInterval(1);

#if !JUCE_MAC
		// juce puts the window of this context on screen before the context exists, and the first frame waits for
		// the renderer, the shaders and the first update of the document. Until then the window is unpainted and
		// shows white, so present a black frame now. Not on macOS, where juce swaps on the message thread on 10.13
		glClearColor(0, 0, 0, 1);
		glClear(GL_COLOR_BUFFER_BIT);
		m_openGLContext->swapBuffers();
#endif

		bool haveCustomFPS = m_targetFPS > 0;

		if (!haveCustomFPS)
		{
#if JUCE_MAC
			m_targetFPS = 60; // default limit is 60 Hz on macOS
#else
			m_targetFPS = 30; // default limit is 30 Hz, updated below if renderer is capable
#endif
		}
		int major = 0, minor = 0;

#if JUCE_MAC
		constexpr auto version = g_advancedRendererMinimumGLversion;
#else
		// clear any previous error
		while (glGetError() != GL_NO_ERROR) {}

		// attempt to get the actual GL version, this requires a context supporting OpenGL 3.0 or higher
		glGetIntegerv(GL_MAJOR_VERSION, &major);
		glGetIntegerv(GL_MINOR_VERSION, &minor);

		// if that fails, we are probably on an old GL version that doesn't support these queries, so fall back to GL2
		const auto version = glGetError() == GL_NO_ERROR ? (major * 10 + minor) : 20;
#endif
		GLint maxSize = 0;
		glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxSize);

		if (version >= static_cast<int>(g_advancedRendererMinimumGLversion) && version < 60)
		{
			Rml::Log::Message(Rml::Log::LT_INFO, "Using OpenGL 3 renderer for RmlUi, version detected: %d.%d", major, minor);
			m_renderInterface.reset(new RenderInterface_GL3(m_coreInstance));
			m_renderType = Renderer::Gl3;

			if (!haveCustomFPS)
			{
				const GLubyte* vendor = glGetString(GL_VENDOR);

				if (vendor)
				{
					std::string vendorStr = reinterpret_cast<const char*>(vendor);
					std::transform(vendorStr.begin(), vendorStr.end(), vendorStr.begin(), ::tolower);

					if (vendorStr.find("nvidia") != std::string::npos || 
						vendorStr.find("amd") != std::string::npos ||
						vendorStr.find("advanced micro devices") != std::string::npos
						)
						m_targetFPS = 60;
				}
			}
			m_renderProxy->setTextureParameters(static_cast<uint32_t>(maxSize), true);
		}
		else
		{
			const auto npotSupported = m_openGLContext->isTextureNpotSupported();

			Rml::Log::Message(Rml::Log::LT_INFO, "Using OpenGL 2 renderer for RmlUi, version detected: %d.%d, max texture size %d, NPOT supported %d", major, minor, maxSize, npotSupported ? 1 : 0);

			m_renderProxy->setTextureParameters(static_cast<uint32_t>(maxSize), npotSupported);
			m_renderInterface.reset(new RenderInterface_GL2(m_coreInstance));
			m_renderType = Renderer::Gl2;
		}

		m_openGLversion = version;

		m_renderProxy->setRenderer(m_renderInterface.get(), m_renderType == Renderer::Gl3 ? g_renderConfigGL3 : g_renderConfigGL2);
		onRendererChanged();

		{
			std::scoped_lock lock(m_timerMutex);
			m_nextFrameTime = m_rmlInterfaces.getSystemInterface().GetElapsedTime();
			startNextFrameTimer();
		}

		dsp56k::ThreadTools::setCurrentThreadPriority(dsp56k::ThreadPriority::Lowest);
		dsp56k::ThreadTools::setCurrentThreadName("RmlUI-Renderer");
	}

	void RmlComponent::renderOpenGL()
	{
		// Same lock, same order as update(): the render below walks the element tree, and the message
		// thread changes that tree under the access lock only. Nothing may hold this lock while joining
		// the GL thread, or the join waits for a frame that waits for the lock - see update().
		RmlInterfaces::ScopedAccess access(*this);

		{
			// although we set that we render only manually, juce still calls this function eventhough we didn't
			// request a repaint, for example when the window is resized.
			// This results in massive flickering if the render queue is empty so we ask RmlUi to just do a
			// render for us from the OpenGL thread
			std::scoped_lock lock(m_contextRenderMutex);
			if (!m_renderProxy->hasRenderFunctions())
			{
				m_rmlContext->Render();
				m_renderProxy->finishFrame();
			}
		}

		using namespace juce::gl;

		GLint viewport[4];
		glGetIntegerv(GL_VIEWPORT, viewport);

		const Rml::Vector2i size{viewport[2], viewport[3]};

		glClearColor(0, 0, 0, 1);
		glClear(GL_COLOR_BUFFER_BIT);

		auto* gl2 = dynamic_cast<RenderInterface_GL2*>(m_renderInterface.get());
		auto* gl3 = dynamic_cast<RenderInterface_GL3*>(m_renderInterface.get());

		if (gl3)
		{
			gl3->SetViewport(size.x, size.y);
			gl3->BeginFrame();
		}
		else if (gl2)
		{
			gl2->SetViewport(size.x, size.y);
			gl2->BeginFrame();
		}

		bool haveMore = true;
		while (haveMore)
			haveMore = m_renderProxy->executeRenderFunctions();

		if (gl3)
			gl3->EndFrame();
		else if (gl2)
			gl2->EndFrame();

		GLenum err = glGetError();
		if (err != GL_NO_ERROR)
			DBG("OpenGL error: " << juce::String::toHexString((int)err));

		if (m_screenshotState == ScreenshotState::RequestScreenshot)
		{
			m_screenshot = juce::Image(juce::Image::ARGB, size.x, size.y, true);

			const juce::Image::BitmapData data(m_screenshot, juce::Image::BitmapData::writeOnly);

			glReadPixels(0, 0, size.x, size.y, GL_BGRA, GL_UNSIGNED_BYTE, data.data);

			// OpenGL has the origin in the lower left, juce in the upper left, so we need to flip the image vertically
			juce::Image flipped = juce::Image(m_screenshot.getFormat(), m_screenshot.getWidth(), m_screenshot.getHeight(), false);

			juce::Graphics g(flipped);

			// Flip vertically around the image center
			juce::AffineTransform transform = juce::AffineTransform::scale(1.0f, -1.0f)
			    .translated(0, static_cast<float>(m_screenshot.getHeight()));

			g.drawImageTransformed(m_screenshot, transform);
			m_screenshot = flipped;

			m_screenshotState = ScreenshotState::ScreenshotReady;
		}

		m_renderDone = true;
	}

	void RmlComponent::openGLContextClosing()
	{
		// nothing to be done if using software renderer, this is only done to discard the GL context as we didn't like it
		if (m_renderType == Renderer::Software)
			return;

		m_renderProxy->setRenderer(nullptr, g_renderConfigSoftware);
		m_renderInterface.reset();
	}

#ifdef RMLUI_METAL_RENDERER
	void RmlComponent::metalContextCreated(MetalContext& _context)
	{
		RmlInterfaces::ScopedAccess access(*this);

		m_renderInterface.reset(new RenderInterface_Metal(m_coreInstance, _context.getDevice()));
		m_renderType = Renderer::Metal;

		auto* metalRenderer = dynamic_cast<RenderInterface_Metal*>(m_renderInterface.get());
		if (!metalRenderer || !*metalRenderer)
		{
			Rml::Log::Message(Rml::Log::LT_ERROR, "Failed to initialize Metal renderer, falling back to software");
			m_renderInterface.reset();
			m_renderType = Renderer::Software;
			// Detaching joins this render thread and removes the native view covering the software renderer.
			juce::MessageManager::callAsync([safe = juce::Component::SafePointer<RmlComponent>(this)]
			{
				if (!safe)
					return;
				safe->m_metalContext.reset();
				safe->m_renderDone = true;
				safe->enqueueUpdate();
			});
			return;
		}

		m_renderProxy->setRenderer(m_renderInterface.get(), g_renderConfigMetal);
		onRendererChanged();

		// Set a fake GL version to trigger the advancedrenderer theme activation in update()
		m_openGLversion = g_advancedRendererMinimumGLversion;

		{
			std::scoped_lock lock(m_timerMutex);
			m_nextFrameTime = m_rmlInterfaces.getSystemInterface().GetElapsedTime();
			startNextFrameTimer();
		}

		if (!m_rmlContext)
			createRmlContext(nullptr);

		// Allow update() to proceed. Without this, the update/render
		// cycle deadlocks after a renderer switch because m_renderDone
		// defaults to false and update() waits for it.
		m_renderDone = true;
	}

	bool RmlComponent::presentCachedCanvas(CanvasFrame& f)
	{
		const auto size = getRenderSize();
		if (size != f.viewport)
		{
			f.invalidate();
			f.viewport = size;
		}
		if (!juce::Rectangle<int>(size.x, size.y).contains(f.bounds) || m_synchronousFrame ||
			m_screenshotState != ScreenshotState::NoScreenshot || !f.texture)
			f.eligible = false;

		const auto image = f.images.find(f.texture);
		const bool canPresent = f.presented == f.texture || image != f.images.end();
		const bool same = m_renderProxy->discardRepeatedDraws(canPresent);
		if (same && canPresent)
		{
			if (f.presented != f.texture)
				m_metalContext->showCanvasImage(image->second, f.bounds);
			f.presented = f.texture;
			return true;
		}

		m_metalContext->hideCanvasImage();
		f.capture = same ? f.texture : 0;
		f.presented = 0;
		return false;
	}

	void RmlComponent::renderMetal(MetalContext& _context)
	{
		// Skip frame if there's nothing to render — keeps the last presented
		// drawable visible instead of flashing black during rate limiting.
		if (!m_renderProxy->hasRenderFunctions())
			return;

		// update() handed us a frame and waits for m_renderDone before it produces the next one, so
		// every way out of here has to give it back - a frame that could not be drawn is dropped,
		// not held on to, or the component never updates again.
		const juce::ScopeGuard frameDone { [this] { m_renderDone = true; } };

		// Not getRenderSize(): that walks the juce component tree - getLocalBounds(), and the parent
		// chain that getOpenGLRenderingScale() follows - which the message thread rewrites in
		// setBounds()/resized(), so a resize in flight hands the render thread a torn rectangle.
		// updateDrawableSize() publishes the identical value from the message thread instead.
		const Rml::Vector2i size { _context.getViewportWidth(), _context.getViewportHeight() };
		if (size.x <= 0 || size.y <= 0) return;

		// Wait for the drawable before taking the access lock. nextDrawable blocks - for up to a
		// second at a time when the layer is not being presented, i.e. whenever the window is hidden
		// or covered - and holding the lock across that starved the message thread, which needs it
		// for every timer tick, until the UI stood still.
		auto* drawable = _context.nextDrawable();
		if (!drawable) return;

		RmlInterfaces::ScopedAccess access(*this);

		if (!m_rmlContext || !m_renderInterface)
			return;

		auto* metal = dynamic_cast<RenderInterface_Metal*>(m_renderInterface.get());
		if (!metal) return;

		metal->SetViewport(size.x, size.y);
		metal->BeginFrame(drawable);

		m_renderProxy->executeRenderFunctions();

		if (m_screenshotState == ScreenshotState::RequestScreenshot)
		{
			m_screenshot = juce::Image(juce::Image::ARGB, size.x, size.y, true);

			const juce::Image::BitmapData data(m_screenshot, juce::Image::BitmapData::writeOnly);

			if (metal->EndFrame(data.data, static_cast<uint32_t>(size.x), static_cast<uint32_t>(size.y), static_cast<uint32_t>(data.lineStride)))
				m_screenshotState = ScreenshotState::ScreenshotReady;
			else
				m_screenshotState = ScreenshotState::NoScreenshot;	// capture failed, do not block future requests
		}
		else if (auto* f = m_renderProxy->canvasFrame(); f && f->capture)
		{
			const auto bounds = f->bounds;
			juce::Image image(juce::Image::ARGB, bounds.getWidth(), bounds.getHeight(), false);
			const juce::Image::BitmapData data(image, juce::Image::BitmapData::writeOnly);
			if (metal->EndFrame(data.data, data.width, data.height, data.lineStride, bounds.getX(), bounds.getY()))
			{
				if (f->images.size() >= 4) f->images.clear();
				f->images[f->capture] = image;
				f->presented = f->capture;
			}
			f->capture = 0;
		}
		else
		{
			metal->EndFrame();
			if (auto* f = m_renderProxy->canvasFrame()) f->presented = f->texture;
		}
	}

	void RmlComponent::metalViewResized(MetalContext& _context)
	{
		// AppKit commits the new view size with the transaction of this run loop pass, the next frame from the
		// render thread arrives a frame or more later. Until then the old frame is stretched to the new size,
		// which squashes the whole UI. Drawn here, the frame at the new size is presented with that transaction.
		if (m_updating || !m_rmlContext || !isOnScreen())
			return;

		_context.renderSynchronously([this]
		{
			// The render thread is not drawing now. A frame it has not drawn yet is drawn together with this one.
			m_renderDone = true;

			m_synchronousFrame = true;
			update();
			m_synchronousFrame = false;

			// whether update() produced a frame, it does not when it holds one back for a skin's own size change
			return !m_renderDone;
		});
	}

	void RmlComponent::metalContextClosing(MetalContext&)
	{
		if (m_renderType == Renderer::Software)
			return;

		m_renderProxy->setRenderer(nullptr, g_renderConfigSoftware);
		m_renderInterface.reset();
	}
#endif

	void RmlComponent::visibilityChanged()
	{
		Component::visibilityChanged();
#ifdef RMLUI_METAL_RENDERER
		if (m_renderProxy && m_metalContext)
		{
			RmlInterfaces::ScopedAccess access(*this);
			if (auto* frame = m_renderProxy->canvasFrame()) frame->invalidate();
			m_metalContext->hideCanvasImage();
		}
#endif

		// we skip rendering while off screen, redraw as soon as possible instead of waiting for the next scheduled frame
		if (isVisible())
			enqueueUpdate();

		updateOpenGLAttachment();

#ifdef RMLUI_METAL_RENDERER
		if (isVisible() && m_metalContext)
			m_metalContext->attachTo(*this);
#endif
	}

	void RmlComponent::mouseDown(const juce::MouseEvent& _event)
	{
		// A press here while a list of another window is up only closes it, as with a native menu; juce dismisses
		// the list and hands the press on. A context-menu press goes through, so that it can open the next menu
		// where it was made. In this window's own list juce holds the press back itself.
		if (popupWindow::isOpen() && !_event.mods.isPopupMenu())
		{
			m_pressSwallowed = true;
			return;
		}

		Component::mouseDown(_event);
		RmlInterfaces::ScopedAccess access(*this);

		const auto button = static_cast<int>(helper::toRmlMouseButton(_event));
		m_pressedMouseButtons |= 1u << button;
		m_rmlContext->ProcessMouseButtonDown(button, toRmlModifiers(_event));
		enqueueUpdate();
	}

	void RmlComponent::mouseUp(const juce::MouseEvent& _event)
	{
		if (m_pressSwallowed)
		{
			m_pressSwallowed = false;
			return;
		}

		Component::mouseUp(_event);
		RmlInterfaces::ScopedAccess access(*this);
		const auto button = static_cast<int>(helper::toRmlMouseButton(_event));
		m_pressedMouseButtons &= ~(1u << button);
		m_rmlContext->ProcessMouseButtonUp(button, toRmlModifiers(_event));

		if (!m_rmlContext->GetHoverElement())
		{
			// RmlUi delivers a mouse-up to the hovered element only. With the cursor outside the context - a press
			// released off the window, or a focus loss that we turned into a mouse-leave - there is none, and
			// document-level listeners never learn that the button went up. Hand the release to the documents.
			const auto pos = toRmlPosition(_event);
			const int modifiers = toRmlModifiers(_event);
			Rml::Dictionary parameters;
			parameters["mouse_x"] = pos.x;
			parameters["mouse_y"] = pos.y;
			parameters["button"] = static_cast<int>(helper::toRmlMouseButton(_event));
			static constexpr const char* modifierNames[] = {"ctrl_key", "shift_key", "alt_key", "meta_key", "caps_lock_key", "num_lock_key", "scroll_lock_key"};
			for (int i = 0; i < 7; ++i)
				parameters[modifierNames[i]] = (modifiers & (1 << i)) ? 1 : 0;
			for (int i = 0; i < m_rmlContext->GetNumDocuments(); ++i)
				if (auto* document = m_rmlContext->GetDocument(i))
					document->DispatchEvent(Rml::EventId::Mouseup, parameters);
		}
		enqueueUpdate();
	}

	// The mouse moves with no button down, but the context still holds a press: its release never arrived. Without
	// one the context keeps the press, and the next move drags whatever was clicked and never lets go of it.
	void RmlComponent::releaseLostMouseButtons(const juce::MouseEvent& _event)
	{
		if (!m_pressedMouseButtons || _event.mods.isAnyMouseButtonDown())
			return;

		for (int button = 0; button < 32; ++button)
		{
			if (m_pressedMouseButtons & (1u << button))
				m_rmlContext->ProcessMouseButtonUp(button, toRmlModifiers(_event));
		}
		m_pressedMouseButtons = 0;
	}

	void RmlComponent::mouseMove(const juce::MouseEvent& _event)
	{
		Component::mouseMove(_event);
		RmlInterfaces::ScopedAccess access(*this);

		releaseLostMouseButtons(_event);

		const auto pos = toRmlPosition(_event);
		m_rmlContext->ProcessMouseMove(pos.x, pos.y, toRmlModifiers(_event));
		enqueueUpdate();
	}

	void RmlComponent::mouseDrag(const juce::MouseEvent& _event)
	{
		if (m_pressSwallowed)
			return;

		Component::mouseDrag(_event);
		RmlInterfaces::ScopedAccess access(*this);

		const auto pos = toRmlPosition(_event);

		m_rmlContext->ProcessMouseMove(pos.x, pos.y, toRmlModifiers(_event));

		// forward out-of-bounds drag events to the drag handler to allow it to convert to a juce drag if the drag source can export files
		if (pos.x < 0 || pos.y < 0 || pos.x >= m_rmlContext->GetDimensions().x || pos.y >= m_rmlContext->GetDimensions().y)
			m_drag.processOutOfBoundsDrag(pos);

		enqueueUpdate();
	}

	void RmlComponent::mouseExit(const juce::MouseEvent& _event)
	{
		Component::mouseExit(_event);
		RmlInterfaces::ScopedAccess access(*this);
		if (m_rmlContext)
			m_rmlContext->ProcessMouseLeave();

		enqueueUpdate();
	}

	void RmlComponent::mouseEnter(const juce::MouseEvent& _event)
	{
		Component::mouseEnter(_event);
		RmlInterfaces::ScopedAccess access(*this);

		releaseLostMouseButtons(_event);

		const auto pos = toRmlPosition(_event);
		m_rmlContext->ProcessMouseMove(pos.x, pos.y, toRmlModifiers(_event));
		enqueueUpdate();
	}

	namespace
	{
		// RmlUi wants the wheel delta in NOTCHES: it scrolls UNIT_SCROLL_LENGTH
		// (80dp) per unit, the same convention its SDL/GLFW backends use. JUCE
		// instead reports a platform-scaled fraction, so passing its value
		// through unchanged moved a notch by a couple of pixels on macOS and a
		// trackpad flick by nothing at all.
		//
		// One detent, as the platform peers produce it:
#if JUCE_MAC
		constexpr float g_wheelDeltaPerNotch = 10.0f / 256.0f;
#elif JUCE_WINDOWS
		constexpr float g_wheelDeltaPerNotch = 60.0f / 256.0f;
#else
		constexpr float g_wheelDeltaPerNotch = 50.0f / 256.0f;
#endif
		// Pixel-precise (trackpad) deltas arrive divided by this, so multiplying
		// it back gives the pixel count the OS computed - which already carries
		// the system's own scroll acceleration.
		constexpr float g_wheelDeltaPerPixel = 0.5f / 256.0f;

		// RmlUi's UNIT_SCROLL_LENGTH. Dividing the pixel count by it turns a
		// gesture into units, i.e. tracks the fingers roughly 1:1.
		constexpr float g_rmlUnitScrollLength = 80.0f;

		// A single event should never fling the view across the document; the
		// OS emits many small ones instead.
		constexpr float g_maxWheelUnitsPerEvent = 10.0f;

		float toRmlWheelUnits(const float _delta, const bool _isSmooth)
		{
			if (_delta == 0.0f)
				return 0.0f;

			const auto units = _isSmooth
				? _delta / g_wheelDeltaPerPixel / g_rmlUnitScrollLength
				: _delta / g_wheelDeltaPerNotch;

			return juce::jlimit(-g_maxWheelUnitsPerEvent, g_maxWheelUnitsPerEvent, units);
		}
	}

	void RmlComponent::mouseWheelMove(const juce::MouseEvent& _event, const juce::MouseWheelDetails& _wheel)
	{
		Component::mouseWheelMove(_event, _wheel);

		RmlInterfaces::ScopedAccess access(*this);

		// wheel direction is right/down for positive values, in juce its the other way around, thats why we flip.
		// Note that _wheel.isReversed must NOT be applied on top: the platform
		// deltas already have the system's natural-scrolling preference baked in,
		// the flag only reports that they do. Inverting again would ignore it.
		const auto deltaX = -toRmlWheelUnits(_wheel.deltaX, _wheel.isSmooth);
		const auto deltaY = -toRmlWheelUnits(_wheel.deltaY, _wheel.isSmooth);

		m_rmlContext->ProcessMouseWheel(Rml::Vector2f(deltaX, deltaY), toRmlModifiers(_event));
		enqueueUpdate();
	}

	void RmlComponent::mouseDoubleClick(const juce::MouseEvent& _event)
	{
		Component::mouseDoubleClick(_event);
		// this confuses rml as it has its own double click handling. This causes a double click plus another single click to be triggered
/*
		RmlInterfaces::ScopedAccess access(*this);

		m_rmlContext->ProcessMouseButtonDown(helper::toRmlMouseButton(_event), toRmlModifiers(_event));
		enqueueUpdate();
*/	}

	bool RmlComponent::keyPressed(const juce::KeyPress& _key)
	{
		RmlInterfaces::ScopedAccess access(*this);

		// Auto-repeat calls us again for a key that is still held. Recording it twice means two
		// ProcessKeyUp for one physical release, and on a platform where the vector is only drained
		// by a real key-up it grows for as long as the key is down.
		if (std::find(m_pressedKeys.begin(), m_pressedKeys.end(), _key) == m_pressedKeys.end())
			m_pressedKeys.push_back(_key);

		bool res = false;

		auto juceChar = _key.getTextCharacter();

		// Return types a line break into a text area, RmlUi takes it as the text '\n'. JUCE gives it as '\r'. Not into an
		// input of one line: that drops it, but deletes its selection first
		const auto* focus = m_rmlContext->GetFocusElement();
		if (juceChar == '\r' && focus && focus->GetTagName() == "textarea")
			juceChar = '\n';

		if (juce::CharacterFunctions::isPrintable(juceChar) || juceChar == '\n')
		{
			auto string = juce::String::charToString(juceChar);
			if (consumed(m_rmlContext->ProcessTextInput(string.toStdString())))
				res = true;
		}

		const Rml::Input::KeyIdentifier key = helper::toRmlKey(_key);

		if (key != Rml::Input::KI_UNKNOWN)
		{
			auto modifiers = toRmlModifiers(_key);

#if JUCE_MAC
			// RmlUi's text fields only know Ctrl for select all, copy, cut and paste. On a Mac those are
			// Cmd, so Cmd is passed as Ctrl too for just these four - not for every key, or Cmd+Left
			// would jump a word instead of to the start of the line.
			if (_key.getModifiers().isCommandDown() &&
				(key == Rml::Input::KI_A || key == Rml::Input::KI_C || key == Rml::Input::KI_X || key == Rml::Input::KI_V))
			{
				modifiers |= Rml::Input::KeyModifier::KM_CTRL;
			}
#endif

			if (consumed(m_rmlContext->ProcessKeyDown(key, modifiers)))
				res = true;
		}
		if (res)
			enqueueUpdate();
		return res;
	}

	bool RmlComponent::keyStateChanged(const bool _isKeyDown)
	{
		// this API is so WTF...

		bool res = false;

		if (!_isKeyDown)
		{
			RmlInterfaces::ScopedAccess access(*this);

			if (m_rmlContext)
			{
				// Two phases so we never hold an iterator into m_pressedKeys across ProcessKeyUp:
				// a key handler can pump the message loop (a modal or native menu), during which a
				// new keystroke re-enters keyPressed() and push_back()s here, reallocating the
				// vector - erasing through the now-stale iterator would be a use-after-free.
				std::vector<juce::KeyPress> released;
				for (auto it = m_pressedKeys.begin(); it != m_pressedKeys.end();)
				{
					if (it->isCurrentlyDown())
					{
						++it;
						continue;
					}
					released.push_back(*it);
					it = m_pressedKeys.erase(it);
				}

				for (const auto& key : released)
				{
					if (consumed(m_rmlContext->ProcessKeyUp(helper::toRmlKey(key), toRmlModifiers(key))))
						res = true;
				}

				if (res)
					enqueueUpdate();
			}
		}
		if (res)
			return res;
		return Component::keyStateChanged(_isKeyDown);
	}

	void RmlComponent::modifierKeysChanged(const juce::ModifierKeys& _modifiers)
	{
		Component::modifierKeysChanged(_modifiers);

		const auto changes = _modifiers.getRawFlags() - m_currentModifierKeys.getRawFlags();

		if (!changes)
			return;

		const bool shiftChanged = _modifiers.isShiftDown() != m_currentModifierKeys.isShiftDown();
		const bool ctrlChanged = _modifiers.isCtrlDown() != m_currentModifierKeys.isCtrlDown();
		m_currentModifierKeys = _modifiers;

		RmlInterfaces::ScopedAccess access(*this);

		// Generate a key event to carry the modifier change. JUCE reports Shift and Ctrl only this way,
		// never as a key press, and can't tell the left key from the right, so a change goes out as the
		// left key, which a listener can bind like any other. Ctrl is the Control key on macOS too, not
		// Command.
		const auto send = [&](const Rml::Input::KeyIdentifier _key, const bool _down)
		{
			if (_down)
				m_rmlContext->ProcessKeyDown(_key, toRmlModifiers(_modifiers));
			else
				m_rmlContext->ProcessKeyUp(_key, toRmlModifiers(_modifiers));
		};
		if (shiftChanged)
			send(Rml::Input::KI_LSHIFT, _modifiers.isShiftDown());
		if (ctrlChanged)
			send(Rml::Input::KI_LCONTROL, _modifiers.isCtrlDown());
		if (!shiftChanged && !ctrlChanged)
			send(Rml::Input::KI_UNKNOWN, changes > 0);
		enqueueUpdate();
	}

	void RmlComponent::focusLost(FocusChangeType _cause)
	{
		Component::focusLost(_cause);

		{
			RmlInterfaces::ScopedAccess access(*this);

			if (m_rmlContext)
			{
				// We skip the mouse leave on Linux because apparently focusLost is called when the mouse button
				// is released?! https://tus.youtrack.cloud/tickets/BUG-10084/
				// The key release below is not part of that quirk and has to happen on every platform.
#if JUCE_WINDOWS || JUCE_MAC
				m_rmlContext->ProcessMouseLeave();
#endif
				// Key-ups only reach the focused component, so a key held across a focus change never gets its
				// release inferred in keyStateChanged() and stays down in RmlUi - and in every listener that mirrors
				// the key state - until the next unrelated key-up. Release everything we still consider held.
				std::vector<juce::KeyPress> released;
				released.swap(m_pressedKeys);
				for (const auto& key : released)
					m_rmlContext->ProcessKeyUp(helper::toRmlKey(key), toRmlModifiers(key));
			}
			evFocusLost(this);
		}

		enqueueUpdate();
	}

	void RmlComponent::focusGained(const FocusChangeType _cause)
	{
		Component::focusGained(_cause);

		enqueueUpdate();
	}

	void RmlComponent::parentHierarchyChanged()
	{
#ifdef RMLUI_METAL_RENDERER
		// Retry Metal attachment now that we have a parent hierarchy (and likely a native peer)
		if (m_metalContext)
			m_metalContext->attachTo(*this);
#endif
		if (auto* peer = getPeer())
			setBlackWindowBackground(peer->getNativeHandle());

		updateOpenGLAttachment();

		Component::parentHierarchyChanged();
	}

	void RmlComponent::timerCallback()
	{
		{
			std::scoped_lock lock(m_timerMutex);
			stopTimer();
		}

		// do not update again while still rendering
		if (m_renderDone)
		{
			// do not update if not yet time
			const auto t = m_rmlInterfaces.getSystemInterface().GetElapsedTime();
			if (t >= m_nextFrameTime)
			{
				update();
				return;
			}
		}

		// continue waiting
		startNextFrameTimer();
	}

	juce::Point<int> RmlComponent::toRmlPosition(const juce::MouseEvent& _e) const
	{
		return toRmlPosition(_e.x, _e.y);
	}

	juce::Point<int> RmlComponent::toRmlPosition(int _x, int _y) const
	{
		return {
			juce::roundToInt(static_cast<float>(_x) * getOpenGLRenderingScale()),
			juce::roundToInt(static_cast<float>(_y) * getOpenGLRenderingScale())
		};
	}

	float RmlComponent::getOpenGLRenderingScale() const
	{
		if (m_openGLContext)
			return static_cast<float>(m_openGLContext->getRenderingScale());

#ifdef RMLUI_METAL_RENDERER
		if (m_metalContext)
			return static_cast<float>(m_metalContext->getRenderingScale());
#endif

		// The component transform chain only carries scaling this code applied
		// itself. The platform's own DPI scaling never appears in it, so the
		// factor observed while painting has to be folded back in here - without
		// it the render target is sized in logical pixels while the image juce
		// hands the software renderer is sized in physical ones, and the UI ends
		// up drawn into a corner of the window.
		float scale = m_softwareRenderScale.load(std::memory_order_relaxed);
		const Component* t = this;
		while (t)
		{
			scale *= std::sqrt (std::abs (t->getTransform().getDeterminant()));
			t = t->getParentComponent();
		}
		return scale;
	}

	void RmlComponent::resize(const int _width, const int _height)
	{
		setSize(_width, _height);
		m_renderDone = true;
		m_updating = false;
		update();
	}

	void RmlComponent::requestUpdate(const Rml::Element* _elem)
	{
		if (!_elem)
			return;
		auto* comp = fromElement(_elem);
		if (comp)
			comp->enqueueUpdate();
		else if (auto* context = _elem->GetContext())
			context->RequestNextUpdate(0.0f);
	}

	RmlComponent* RmlComponent::fromElement(const Rml::Element* _element)
	{
		if (!_element)
			return nullptr;
		auto* doc = _element->GetOwnerDocument();
		if (!doc)
			return nullptr;
		auto* p = doc->GetAttribute<void*>("rmlComponent", nullptr);
		if (!p)
		{
			// this can fail if the document is the temporary drag & drop document, so we search all documents in the context
			auto* context = _element->GetContext();

			if (!context)
				return nullptr;

			for (int i=0; i<context->GetNumDocuments(); ++i)
			{
				doc = _element->GetContext()->GetDocument(i);
				p = doc->GetAttribute<void*>("rmlComponent", nullptr);
				if(p)
					break;
			}
		}
		return static_cast<RmlComponent*>(p);
	}

	bool RmlComponent::isOnScreen() const
	{
		if (!isShowing())
			return false;

		const auto* peer = getPeer();
		return peer == nullptr || !peer->isMinimised();
	}

	void RmlComponent::update()
	{
		// Offline frames come from renderOffline() alone, on the caller's clock.
		if (m_config.offlineRendering)
			return;

		RmlInterfaces::ScopedAccess access(*this);

		if (m_screenshotState == ScreenshotState::ScreenshotReady)
		{
			if (m_screenshotCallback)
				m_screenshotCallback(m_screenshot);
			m_screenshotState = ScreenshotState::NoScreenshot;
		}

		if (m_updating || !m_renderDone)
			return;

		if (m_renderType == Renderer::Software && !m_renderInterface)
		{
			m_renderInterface.reset(new RendererJuce(m_coreInstance));
			m_renderProxy->setRenderer(m_renderInterface.get(), g_renderConfigSoftware);
			onRendererChanged();
		}
		else if (!m_renderInterface)
			return;

		{
			std::scoped_lock lockTimer(m_timerMutex);
			stopTimer();
		}

		// There is no point in producing frames that nobody can see. On macOS this is not just a waste but a real
		// problem: an off-screen CAMetalLayer keeps handing out drawables immediately instead of blocking on vsync,
		// so the render pipeline loses its pacing and burns the GPU while the editor is hidden or minimized.
		// The software and OpenGL renderers get this for free from juce, the Metal renderer drives its own thread.
		const bool onScreen = isOnScreen();

		// A pending screenshot forces a frame, but the software renderer cannot serve it off screen: it draws in
		// paint(), which juce does not call then. The frame would hold m_renderDone until the editor is painted
		// again, and the request would refuse every other one until then, so drop it instead.
		if (!onScreen && m_renderType == Renderer::Software && m_screenshotState == ScreenshotState::RequestScreenshot)
			m_screenshotState = ScreenshotState::NoScreenshot;

		const bool visible = onScreen || m_screenshotState == ScreenshotState::RequestScreenshot;

		if (!visible)
		{
			m_lastFrameEventTime = 0.0;
			m_pendingUpdates = 0;

			std::swap(m_postFrameCallbacks, m_tempPostFrameCallbacks);
			for (const auto& postFrameCallback : m_tempPostFrameCallbacks)
				postFrameCallback();
			m_tempPostFrameCallbacks.clear();

			const auto t = m_rmlInterfaces.getSystemInterface().GetElapsedTime();
			m_nextFrameTime = t + 0.5;
			m_renderDone = true;
			startNextFrameTimer();
			return;
		}

		m_updating = true;
		m_renderDone = false;

		auto frameEventActive = false;

		// set when this frame is not drawn, see below
		bool holdFrame = false;

		{
			std::scoped_lock lock(m_contextRenderMutex);

			updateRmlContextDimensions();

			if (m_openGLversion != m_lastOpenGLversion)
			{
				m_lastOpenGLversion = m_openGLversion;

				const bool isAdvanced = m_lastOpenGLversion >= g_advancedRendererMinimumGLversion
#ifdef RMLUI_METAL_RENDERER
				|| m_renderType == Renderer::Metal
#endif
				;
			m_rmlContext->ActivateTheme("advancedrenderer", isAdvanced);
			}

			evPreUpdate(this);

			if (visible)
				frameEventActive = dispatchFrameEvent();
			else
				m_lastFrameEventTime = 0.0;	// an editor that is not on screen animates nothing, do not report the gap as one frame

			m_rmlContext->Update();

			if (updateDocumentSize())
			{
				juce::MessageManager::callAsync([safe = juce::Component::SafePointer<RmlComponent>(this)]
				{
					if (safe)
						safe->evDocumentSizeChanged(safe.getComponent());
				});

				// A skin that changed its own size in the fixed window mode gets the matching window size from
				// the message thread, a frame or more later. Drawn now, the new layout would land in the old
				// size - cut off, or with an empty band - so this frame is skipped and the last one stays until
				// the window has its new size (or the next idle tick, should the host refuse it).
				holdFrame = !m_freeWindowMode;
			}

			if (visible && !holdFrame)
			{
				auto* canvasFrame = m_renderProxy->canvasFrame();
				if (canvasFrame) canvasFrame->begin();
				m_rmlContext->Render();
#ifdef RMLUI_METAL_RENDERER
				if (canvasFrame && m_renderType == Renderer::Metal)
					holdFrame = presentCachedCanvas(*canvasFrame);
#endif
				if (!holdFrame) m_renderProxy->finishFrame();
			}

			evPostUpdate(this);
		}


		const auto t = m_rmlInterfaces.getSystemInterface().GetElapsedTime();
		const auto dt = static_cast<float>(t - m_time);
		m_time = t;

		auto fps = (dt > 0) ? (1.0f / dt) : 0.0f;
		m_fps += (fps - m_fps) * 0.1f;

//		LOG("FPS: " << m_fps << " avg, " << fps << " current, next update delay " << m_rmlContext->GetNextUpdateDelay());

		// we get a more stable timing by doing increments, but if we are too far off, we just set the next frame time to now + delta instead
		if (std::abs(m_nextFrameTime - t) > 0.5)
			m_nextFrameTime = t;

		if (m_targetFPS > 0)
			m_nextFrameTime += 1.0f / m_targetFPS;

		if (m_pendingUpdates > 0)
		{
			// immediate update
			--m_pendingUpdates;
		}
		else if (!frameEventActive)
		{
			// render every 0.5 seconds if there is no update pending
			m_rmlContext->RequestNextUpdate(0.5f);
			m_nextFrameTime = std::max(m_nextFrameTime, t + m_rmlContext->GetNextUpdateDelay());
		}
		else if (m_targetFPS <= 0)
		{
			// A skin is animating, so the idle tick above is skipped to keep the loop running. Without a
			// configured refresh rate limit nothing else paces it and the animation would run as fast as
			// the message loop allows, so cap it here. A configured limit takes precedence and is already
			// applied above.
			m_nextFrameTime = std::max(m_nextFrameTime, t + 1.0f / g_defaultFrameEventFPS);
		}

		// ensure that new post frame callbacks that are added by other post frame callbacks are executed in the next frame
		std::swap(m_postFrameCallbacks, m_tempPostFrameCallbacks);

		for (const auto& postFrameCallback : m_tempPostFrameCallbacks)
			postFrameCallback();
		m_tempPostFrameCallbacks.clear();

		m_updating = false;

		// trigger a repaint and wait for OpenGL to be done with it
		if (!visible || holdFrame)
		{
			// no frame was produced, unblock the next update
			m_renderDone = true;
		}
		else if (m_renderType == Renderer::Software)
		{
			// The GL context turned out to be a software rasterizer (newOpenGLContextCreated), so we
			// draw with our own software renderer and drop it. Detaching joins the GL thread, whose
			// renderOpenGL() takes the access lock we hold right now, so it has to wait until the
			// lock is gone. Rendering stays blocked (m_renderDone) until then; the detach restarts it.
			if (m_openGLContext)
			{
				juce::MessageManager::callAsync([safe = juce::Component::SafePointer<RmlComponent>(this)]
				{
					if (!safe || !safe->m_openGLContext)
						return;
					safe->m_openGLContext->detach();
					safe->m_openGLContext.reset();
					safe->m_renderDone = true;
					safe->enqueueUpdate();
				});
				return;
			}

			repaint();
		}
		else if (m_openGLContext)
			m_openGLContext->triggerRepaint();
#ifdef RMLUI_METAL_RENDERER
		else if (m_metalContext)
		{
			// The layer geometry comes from AppKit objects, which only the message thread may read.
			m_metalContext->updateDrawableSize();
			if (!m_synchronousFrame)
				m_metalContext->triggerRepaint();
		}
#endif

		std::scoped_lock lock(m_timerMutex);
		// we make the timer run a bit faster to prevent that we miss the next frame time by a too large margin
		startNextFrameTimer();
	}

	void RmlComponent::onRendererChanged() const
	{
		if (!m_rmlContext)
			return;

		// Dropping the textures makes RmlUi regenerate them through a proper render pass, which
		// is the only way a box shadow - a CallbackTexture built with SaveLayerAsTexture - can
		// come back correctly. Without this it keeps the handle it already has, that handle no
		// longer resolves on the new renderer, and the element silently draws nothing forever.
		Rml::ReleaseTextures(m_coreInstance);
	}

	CanvasFrame* RmlComponent::getMetalCanvasFrame() const
	{
#ifdef RMLUI_METAL_RENDERER
		if (m_renderType == Renderer::Metal) return &m_renderProxy->enableCanvasFrame();
#endif
		return nullptr;
	}

	bool RmlComponent::presentCanvasPhase(const uintptr_t _texture)
	{
#ifdef RMLUI_METAL_RENDERER
		if (!_texture || !juce::MessageManager::getInstance()->isThisTheMessageThread()) return false;
		RmlInterfaces::ScopedAccess access(*this);
		if (m_screenshotState != ScreenshotState::NoScreenshot || m_renderType != Renderer::Metal ||
			m_pendingUpdates || !m_renderDone || m_updating || !isOnScreen()) return false;
		auto* f = m_renderProxy->canvasFrame();
		if (!f || !f->presented || f->previous.empty()) return false;
		auto it = f->images.find(_texture);
		if (it == f->images.end()) return false;
		if (f->presented != _texture) m_metalContext->showCanvasImage(it->second, f->previousBounds);
		f->presented = _texture;
		return true;
#else
		return false;
#endif
	}

	void RmlComponent::enqueueUpdate(const uint32_t _followUpFrames)
	{
		// Layout and style changes can need follow-up frames. A canvas texture change only needs its first frame.
		m_pendingUpdates = std::max(m_pendingUpdates, _followUpFrames);

		const auto t = m_rmlInterfaces.getSystemInterface().GetElapsedTime();
		auto minTime = t;

		if (m_targetFPS > 0)
			minTime += 1.0f / m_targetFPS;

		m_nextFrameTime = std::min(m_nextFrameTime, minTime);

		startNextFrameTimer();
	}

	void RmlComponent::enableDebugger(const bool _enable)
	{
		if (_enable == m_debuggerActive)
			return;

		m_debuggerActive = _enable;

		if (_enable)
		{
			Rml::Debugger::Initialise(m_rmlContext);
			Rml::Debugger::SetVisible(true);
		}
		else
		{
			Rml::Debugger::Shutdown();
		}
	}

	bool RmlComponent::takeScreenshot(const ScreenshotCallback& _callback)
	{
		if (!_callback)
			return false;

		RmlInterfaces::ScopedAccess access(*this);

		if (!m_rmlContext || !m_renderInterface)
			return false;

		if (m_screenshotState != ScreenshotState::NoScreenshot)
			return false;

		m_screenshotState = ScreenshotState::RequestScreenshot;
		m_screenshotCallback = _callback;

		enqueueUpdate();

		return true;
	}

	bool RmlComponent::supportsPowerOfTwo() const
	{
		return m_renderProxy->supportsNpotTextures();
	}

	uint32_t RmlComponent::getMaximumTextureSize() const
	{
		return m_renderProxy->getMaximumTextureSize();
	}

	uint32_t RmlComponent::getValidTextureSize(const uint32_t _size) const
	{
		if (m_renderProxy)
			return m_renderProxy->getValidTextureSize(_size);
		return _size;
	}

	void RmlComponent::updateOpenGLAttachment()
	{
		if (!m_openGLContext)
			return;

		// A plugin editor keeps this component while the host closes its window and opens a new one. juce would attach
		// the context again by itself as soon as this is in the new window, before anything painted there, see paint()
		if (!isVisible() || !getPeer())
		{
			if (m_openGLContext->getTargetComponent())
				m_openGLContext->detach();
			return;
		}

		if (m_openGLContext->getTargetComponent())
			return;

		// The context is attached by paint(), after the component has been painted once. A window that is never
		// painted, for example in a hidden host, gets it a little later
		repaint();
		juce::Timer::callAfterDelay(500, [safe = juce::Component::SafePointer<RmlComponent>(this)]
		{
			if (safe)
				safe->attachOpenGLContext();
		});
	}

	void RmlComponent::attachOpenGLContext()
	{
		if (!m_openGLContext || m_openGLContext->getTargetComponent() || !isVisible() || !getPeer())
			return;

		m_openGLContext->attachTo(*this);

		// update() may already have handed over a frame, its repaint request went nowhere
		m_openGLContext->triggerRepaint();
	}

	void RmlComponent::paint(juce::Graphics& _g)
	{
		auto* r = m_openGLContext ? nullptr : dynamic_cast<RendererJuce*>(m_renderInterface.get());

		if (!r)
		{
			// OpenGL and Metal draw into a surface of their own on top of this component. Until it is attached and
			// has presented its first frame, the window shows what is painted here, or else the host's background:
			// a white flash on Windows, a red one in Bitwig on macOS
			_g.fillAll(juce::Colours::black);

			// Attach only once this has been painted. juce shows the window of the context first and then creates
			// the context on the message thread, which takes a few hundred ms (the driver is loaded). Nothing can
			// paint in that time, so attached right away, the host's background showed through instead of this.
			if (m_openGLContext && !m_openGLContext->getTargetComponent())
			{
				juce::MessageManager::callAsync([safe = juce::Component::SafePointer<RmlComponent>(this)]
				{
					if (safe)
						safe->attachOpenGLContext();
				});
			}
			return;
		}

		// Always hand the frame to juce through _g. An earlier shortcut wrote it straight into the
		// bitmap the window peer paints into, at that bitmap's origin - which is the window's
		// top-left corner, not this component's, so in a standalone the panel landed on top of
		// the title bar and lost its bottom rows.
		const auto size = getRenderSize();

		r->beginFrame(_g, size);

		m_renderProxy->executeRenderFunctions();

		r->endFrame(getOpenGLRenderingScale());

		// Serve a screenshot from the frame just drawn. Copy it, the next frame is drawn into the same image. It is
		// sized in render pixels, so above a render scale of 1 it is larger than the component, like the OpenGL
		// viewport that renderOpenGL() reads back.
		if (m_screenshotState == ScreenshotState::RequestScreenshot)
		{
			m_screenshot = r->getRenderImage()->createCopy();
			m_screenshotState = ScreenshotState::ScreenshotReady;
		}

		m_renderDone = true;

		// This is the only place the device-pixel scale is observable without a
		// GL or Metal context: juce composes the platform DPI scale into the
		// graphics context it paints with. Adopt it *after* the frame, so the
		// render target size and the scale endFrame was given stay consistent,
		// and let the next update() resize the RmlUi context to match.
		const auto physicalScale = _g.getInternalContext().getPhysicalPixelScaleFactor();

		if (physicalScale > 0.0f && physicalScale != m_softwareRenderScale.load(std::memory_order_relaxed))
		{
			m_softwareRenderScale.store(physicalScale, std::memory_order_relaxed);
			enqueueUpdate();
		}
	}

	bool RmlComponent::renderOffline(juce::Image& _target, const double _time)
	{
		auto* renderer = dynamic_cast<RendererJuce*>(m_renderInterface.get());

		if (!m_config.offlineRendering || !renderer || !m_rmlContext || !_target.isValid())
			return false;

		RmlInterfaces::ScopedAccess access(*this);

		// Everything RmlUi asks the time for during this frame - animations, transitions, the
		// frame event a skin may listen for - has to see the frame's own time, not the wall clock.
		auto& systemInterface = m_rmlInterfaces.getSystemInterface();
		systemInterface.setTimeOverride(_time);

		{
			std::scoped_lock lock(m_contextRenderMutex);

			updateRmlContextDimensions();

			evPreUpdate(this);

			dispatchFrameEvent();

			m_rmlContext->Update();
			m_rmlContext->Render();

			m_renderProxy->finishFrame();

			evPostUpdate(this);
		}

		{
			juce::Graphics g(_target);
			renderer->beginFrame(g, getRenderSize());
			m_renderProxy->executeRenderFunctions();
			renderer->endFrame();
		}

		// Post frame callbacks queue work that the next frame has to see, the same way update()
		// runs them once the frame is out.
		std::swap(m_postFrameCallbacks, m_tempPostFrameCallbacks);

		for (const auto& postFrameCallback : m_tempPostFrameCallbacks)
			postFrameCallback();
		m_tempPostFrameCallbacks.clear();

		m_time = _time;

		return true;
	}

	juce::Component* RmlComponent::getComponentAt(const juce::Point<float> _position)
	{
		if (auto* elem = m_rmlContext->GetElementAtPoint(Rml::Vector2f(_position.x, _position.y)))
			m_lastGetComponentAt = elem->GetObserverPtr(elem->GetCoreInstance());
		else
			m_lastGetComponentAt.reset();

		return Component::getComponentAt(_position);
	}

	void RmlComponent::createRmlContext(const ContextCreatedCallback& _contextCreatedCallback)
	{
		const auto size = getScreenBounds();

		if (size.isEmpty())
			return;

		{
			RmlInterfaces::ScopedAccess access(*this);

			if (m_rmlContext)
				return;

			m_rmlContext = CreateContext(m_coreInstance, getName().toStdString(), {size.getWidth(), size.getHeight()}, m_renderProxy.get(), nullptr);

			m_rmlContext->SetDensityIndependentPixelRatio(getOpenGLRenderingScale() * m_contentScale);

			m_rmlContext->SetDefaultScrollBehavior(Rml::ScrollBehavior::Smooth, 5.0f);

			if (_contextCreatedCallback)
				_contextCreatedCallback(*this, *m_rmlContext);

			auto& sys = m_rmlInterfaces.getSystemInterface();
			sys.beginLogRecording();

			// On Linux, some hosts (for example Carla) like to set the locale to the current user language, this breaks float number parsing, so we force the "C" locale here
			(void)setlocale(LC_NUMERIC, "C");

			Rml::String rmlString;
			m_coreInstance.file_interface->LoadFile(m_rootRmlFilename, rmlString);

			// inject more templates to prevent that each GUI has to add them
			const std::string key = "<head>";
			auto pos = rmlString.find(key);
			if (pos != Rml::String::npos)
			{
				auto addTemplate = [&](const std::string& _name)
				{
					const Rml::String templates = R"(<link type="text/template" href=")" + _name + "\"/>";
					rmlString.insert(pos + key.length(), templates);
				};

				if (m_config.includeDefaultTemplates)
				{
					addTemplate("tus_patchmanager.rml");
					addTemplate("tus_colorpicker.rml");
					addTemplate("tus_settings.rml");
				}

				for (const auto& templateName : m_config.additionalTemplateFiles)
					addTemplate(templateName);
			}

			m_document = m_rmlContext->LoadDocumentFromMemory(rmlString, m_rootRmlFilename);

			if (m_document)
			{
				m_document->SetAttribute("rmlComponent", static_cast<void*>(this));

				m_documentDpRatio = m_rmlContext->GetDensityIndependentPixelRatio();
				m_freeWindowMode = m_document->GetAttribute<Rml::String>("windowMode", "") == "free";

				// in the free window mode the body follows the window, its size says nothing yet
				const Rml::Vector2f s = m_freeWindowMode
					? Rml::Vector2f(m_document->GetAttribute("windowWidth", 0.0f), m_document->GetAttribute("windowHeight", 0.0f)) * m_documentDpRatio
					: m_document->GetBox().GetSize(Rml::BoxArea::Margin);

				if (s.x > 0 && s.y > 0)
				{
					m_documentSize.x = static_cast<int>(s.x);
					m_documentSize.y = static_cast<int>(s.y);
					m_documentSizeDp = s / m_documentDpRatio;
					if (m_freeWindowMode)
						updateDocumentLimits();
				}
				else if (m_freeWindowMode)
					throw std::runtime_error("RMLUI document '" + m_rootRmlFilename + "' uses windowMode=\"free\", its default size needs to be specified in dp with the windowWidth and windowHeight attributes of the <body> element.");
				else
					throw std::runtime_error("RMLUI document '" + m_rootRmlFilename + "' has no valid size, explicit default size needs to be specified on the <body> element.");
				m_document->Show();
			}
			else
			{
				throw std::runtime_error("Failed to load RMLUI document: " + m_rootRmlFilename);
			}

			sys.endLogRecording();

			auto logs = sys.getRecordedLogEntries();
			SystemInterface::filterLogEntries(logs, {Rml::Log::LT_ERROR, Rml::Log::LT_ASSERT, Rml::Log::LT_WARNING});

			if (!logs.empty())
			{
				std::stringstream ss;
				ss << "Errors while loading RMLUI document '" << m_rootRmlFilename << "':\n\n";
				for (const auto& log : logs)
					ss << '[' << SystemInterface::logTypeToString(log.first) << "]: " << log.second << '\n';
				LOG(ss.str());
				genericUI::MessageBox::showOk(genericUI::MessageBox::Icon::Warning, "Error loading RMLUI document", ss.str(), this);
			}
		}

		setSize(m_documentSize.x, m_documentSize.y);
	}

	void RmlComponent::destroyRmlContext()
	{
		{
			std::scoped_lock lock(m_timerMutex);
			stopTimer();
		}

		RmlInterfaces::ScopedAccess access(*this);

		m_rmlContext->UnloadAllDocuments();
		Rml::RemoveContext(m_coreInstance, m_rmlContext->GetName());
		m_rmlContext = nullptr;

		// Cached stylesheets share spritesheet TextureSources, whose texture views are keyed by
		// RenderManager address. Drop them before releasing the manager: a later component can
		// reuse that address and otherwise inherit indices into the old texture database.
		m_coreInstance.factory->ClearStyleSheetCache();
		Rml::ReleaseRenderManagers(m_coreInstance);
	}

	void RmlComponent::updateRmlContextDimensions()
	{
		if (!m_rmlContext)
			return;

		auto contextDims = m_rmlContext->GetDimensions();

		const auto size = getRenderSize();

		// the free window mode ends up with the ratio the fixed one has at the same scale, where the window width is the scale
		const float renderScale = m_freeWindowMode
			? m_freeWindowScale * getOpenGLRenderingScale()
			: static_cast<float>(size.x) / static_cast<float>(m_documentSize.x);

		if (contextDims.x != size.x || contextDims.y != size.y || m_currentRenderScale != renderScale)
		{
			// RmlUi reports a new window size to the document as a resize event, but not a new dp ratio, which in the
			// free window mode changes the room the document has just the same
			const bool zoomed = m_freeWindowMode && m_currentRenderScale != renderScale && contextDims.x == size.x && contextDims.y == size.y;

			m_currentRenderScale = renderScale;
			m_rmlContext->SetDensityIndependentPixelRatio(renderScale * m_contentScale);
			m_rmlContext->SetDimensions({ size.x, size.y });

			if (zoomed && m_document)
				m_document->DispatchEvent(Rml::EventId::Resize, Rml::Dictionary());
		}
	}

	void RmlComponent::setFreeWindowScale(const float _scale)
	{
		if (m_freeWindowScale == _scale)
			return;
		m_freeWindowScale = _scale;
		enqueueUpdate();
	}

	namespace
	{
		// px at the current dp ratio to the units of the document size, a percentage counts as not given
		float toDocumentUnits(const Rml::Style::LengthPercentage& _value, const float _unset, const float _pxToDocument)
		{
			if (_value.type != Rml::Style::LengthPercentage::Length || _value.value >= FLT_MAX)
				return _unset;
			return _value.value * _pxToDocument;
		}
	}

	// Computed values are px at the dp ratio they were computed with, which is the current one only after a layout, so
	// this runs then and the result is kept for whoever asks later
	bool RmlComponent::updateDocumentLimits()
	{
		const auto& v = m_document->GetComputedValues();
		const auto f = m_documentDpRatio / m_rmlContext->GetDensityIndependentPixelRatio();

		const Rml::Vector2f minSize{ toDocumentUnits(v.min_width(), 0.0f, f), toDocumentUnits(v.min_height(), 0.0f, f) };
		const Rml::Vector2f maxSize{ toDocumentUnits(v.max_width(), FLT_MAX, f), toDocumentUnits(v.max_height(), FLT_MAX, f) };

		auto differs = [](const float _a, const float _b)
		{
			return (_a >= FLT_MAX) != (_b >= FLT_MAX) || std::abs(_a - _b) >= 0.5f;
		};

		if (!differs(minSize.x, m_minimumDocumentSize.x) && !differs(minSize.y, m_minimumDocumentSize.y) &&
			!differs(maxSize.x, m_maximumDocumentSize.x) && !differs(maxSize.y, m_maximumDocumentSize.y))
			return false;

		m_minimumDocumentSize = minSize;
		m_maximumDocumentSize = maxSize;
		return true;
	}

	// A skin can change the size of its <body> at runtime, to fold away part of the editor for example. Only an
	// explicit size counts: an auto or percentage one follows the context, which follows the window, and reacting
	// to that would resize the window in response to its own resize.
	// In the free window mode the body follows the window on purpose, and a new size is the room the skin has, which
	// changes with the window and with the zoom. The window then only clamps itself to the limits of the body.
	bool RmlComponent::updateDocumentSize()
	{
		if (!m_document)
			return false;

		const bool limitsChanged = m_freeWindowMode && updateDocumentLimits();

		const auto& values = m_document->GetComputedValues();
		if (!m_freeWindowMode && (values.width().type != Rml::Style::LengthPercentageAuto::Length || values.height().type != Rml::Style::LengthPercentageAuto::Length))
			return false;

		const auto sizeDp = m_document->GetBox().GetSize(Rml::BoxArea::Margin) / m_rmlContext->GetDensityIndependentPixelRatio();

		// the box is in px, converting it back to dp is not exact
		if (std::abs(sizeDp.x - m_documentSizeDp.x) < 0.5f && std::abs(sizeDp.y - m_documentSizeDp.y) < 0.5f)
			return limitsChanged;

		m_documentSizeDp = sizeDp;

		if (m_freeWindowMode)
			return true;

		m_documentSize.x = static_cast<int>(std::lround(sizeDp.x * m_documentDpRatio));
		m_documentSize.y = static_cast<int>(std::lround(sizeDp.y * m_documentDpRatio));
		return true;
	}

	// A skin that needs to animate on its own clock - an oscilloscope, a VU meter, anything that
	// has to move without a parameter changing - declares an onframe handler on its body and gets
	// a 'frame' event once per rendered frame, carrying the elapsed time and the time since the
	// previous frame. A skin that does not declare one pays nothing but an attribute lookup, and
	// because this rides the normal update tick it is throttled by the frame rate limit and stops
	// entirely while the editor is off screen. Returns whether anything listened - while something
	// does, the caller has to keep the update loop at the frame rate instead of dropping to the
	// idle tick, or the skin would be animating at two frames per second.
	bool RmlComponent::dispatchFrameEvent()
	{
		const auto numDocuments = m_rmlContext->GetNumDocuments();

		Rml::Dictionary parameters;
		auto haveParameters = false;

		for (int i=0; i<numDocuments; ++i)
		{
			auto* document = m_rmlContext->GetDocument(i);

			if (!document || !document->HasAttribute(g_frameEventHandler))
				continue;

			if (!haveParameters)
			{
				const auto time = m_rmlInterfaces.getSystemInterface().GetElapsedTime();

				// nothing listened on the previous frame, so there is no interval to report yet
				const auto delta = m_lastFrameEventTime > 0.0 ? time - m_lastFrameEventTime : 0.0;

				parameters["time"] = time;
				parameters["delta"] = delta;

				m_lastFrameEventTime = time;
				haveParameters = true;
			}

			document->DispatchEvent(g_frameEvent, parameters, false, false);
		}

		if (!haveParameters)
			m_lastFrameEventTime = 0.0;

		return haveParameters;
	}

	void RmlComponent::startNextFrameTimer()
	{
		// Offline frames are produced by renderOffline() on the caller's clock. A timer would
		// only fire into a message loop that an offline render does not run.
		if (m_config.offlineRendering)
			return;

		const auto now = m_rmlInterfaces.getSystemInterface().GetElapsedTime();
		const auto remainingMs = static_cast<int>(std::ceil((m_nextFrameTime - now) * 1000.0));
		startTimer(std::max(1, remainingMs));
	}

	Rml::Vector2i RmlComponent::getRenderSize() const
	{
		const auto s = static_cast<double>(getOpenGLRenderingScale());
		const auto b = getLocalBounds();
		return { static_cast<int>(b.getWidth() * s), static_cast<int>(b.getHeight() * s) };
	}

	int RmlComponent::toRmlModifiers(const juce::MouseEvent& _event)
	{
		return toRmlModifiers(_event.mods);
	}

	int RmlComponent::toRmlModifiers(const juce::KeyPress& _event)
	{
		return toRmlModifiers(_event.getModifiers());
	}

	int RmlComponent::toRmlModifiers(const juce::ModifierKeys& _mods)
	{
		m_currentModifierKeys = _mods;
		return helper::toRmlModifiers(_mods);
	}

	void RmlComponent::resized()
	{
		{
			RmlInterfaces::ScopedAccess access(*this);
			updateRmlContextDimensions();

			// enqueueUpdate might cause rendering immediately, we want the update to happen *after* the resize so we queue a timer to do the update
			std::scoped_lock lock(m_timerMutex);
			m_nextFrameTime = m_rmlInterfaces.getSystemInterface().GetElapsedTime();
			startNextFrameTimer();
		}
		Component::resized();
	}

	void RmlComponent::parentSizeChanged()
	{
		Component::parentSizeChanged();
	}

	Rml::ElementDocument* RmlComponent::getDocument() const
	{
		return m_document;
	}

	Rml::Context* RmlComponent::getContext() const
	{
		return m_rmlContext;
	}

	bool RmlComponent::isInterestedInFileDrag(const juce::StringArray& _files)
	{
		RmlInterfaces::ScopedAccess access(*this);
		return m_drag.isInterestedInFileDrag(_files);
	}

	void RmlComponent::fileDragEnter(const juce::StringArray& _files, const int _x, const int _y)
	{
		RmlInterfaces::ScopedAccess access(*this);
		m_drag.fileDragEnter(_files, _x, _y);
	}

	void RmlComponent::fileDragMove(const juce::StringArray& _files, const int _x, const int _y)
	{
		RmlInterfaces::ScopedAccess access(*this);
		m_drag.fileDragMove(_files, _x, _y);
	}

	void RmlComponent::fileDragExit(const juce::StringArray& _files)
	{
		RmlInterfaces::ScopedAccess access(*this);
		m_drag.fileDragExit(_files);
	}

	void RmlComponent::filesDropped(const juce::StringArray& _files, int _x, int _y)
	{
		RmlInterfaces::ScopedAccess access(*this);
		m_drag.filesDropped(_files, _x, _y);
	}

	bool RmlComponent::isInterestedInDragSource(const SourceDetails& _dragSourceDetails)
	{
		RmlInterfaces::ScopedAccess access(*this);
		return m_drag.isInterestedInDragSource(_dragSourceDetails);
	}

	void RmlComponent::itemDragEnter(const SourceDetails& _dragSourceDetails)
	{
		RmlInterfaces::ScopedAccess access(*this);
		m_drag.itemDragEnter(_dragSourceDetails);
	}

	void RmlComponent::itemDragMove(const SourceDetails& _dragSourceDetails)
	{
		RmlInterfaces::ScopedAccess access(*this);
		m_drag.itemDragMove(_dragSourceDetails);
	}

	void RmlComponent::itemDragExit(const SourceDetails& _dragSourceDetails)
	{
		RmlInterfaces::ScopedAccess access(*this);
		m_drag.itemDragExit(_dragSourceDetails);
	}

	void RmlComponent::itemDropped(const SourceDetails& _dragSourceDetails)
	{
		RmlInterfaces::ScopedAccess access(*this);
		m_drag.itemDropped(_dragSourceDetails);
	}

	bool RmlComponent::shouldDropFilesWhenDraggedExternally(const SourceDetails& _sourceDetails, juce::StringArray& _files, bool& _canMoveFiles)
	{
		return m_drag.shouldDropFilesWhenDraggedExternally(_sourceDetails, _files, _canMoveFiles);
	}

	void RmlComponent::dragOperationEnded(const SourceDetails& _sourceDetails)
	{
		DragAndDropContainer::dragOperationEnded(_sourceDetails);
		RmlInterfaces::ScopedAccess access(*this);
		if (m_drag.dragOperationEnded())
			m_pressedMouseButtons = 0;
		enqueueUpdate();
	}
}
