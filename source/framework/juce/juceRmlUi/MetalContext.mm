#ifdef __APPLE__

// for juce::ObjCClass, see MetalViewClass
#define JUCE_CORE_INCLUDE_OBJC_HELPERS 1

#include "MetalContext.h"

#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>
#import <AppKit/AppKit.h>
#import <objc/message.h>
#import <objc/runtime.h>

#include "juce_gui_basics/juce_gui_basics.h"
#include "juce_gui_extra/juce_gui_extra.h"

// Bridging helpers for void* <-> ObjC id stored in header
#define MTL_DEVICE       ((__bridge id<MTLDevice>)m_device)
#define MTL_CMD_QUEUE    ((__bridge id<MTLCommandQueue>)m_commandQueue)
#define MTL_LAYER        ((__bridge CAMetalLayer*)m_metalLayer)

namespace juceRmlUi
{
	namespace
	{
		// The view that holds the Metal layer sits on top of JUCE's own view. As a plain NSView it received
		// the mouse events, and it refuses the first click into an inactive window (acceptsFirstMouse: is NO),
		// so that click only activated the window and never reached the editor. JUCE's views accept it, and
		// so does JUCE's own OpenGL overlay. This one only displays, so it takes no part in hit-testing at
		// all: every mouse event goes to JUCE's view underneath. A runtime class, as JUCE registers its own,
		// so that several plugins in one host do not define the same Objective-C class name.
		struct MetalViewClass : juce::ObjCClass<NSView>
		{
			MetalViewClass() : ObjCClass("TUSMetalView_")
			{
				addIvar<MetalContext*>("owner");
				addMethod(@selector(hitTest:), [](id, SEL, NSPoint) -> NSView* { return nil; });
				// setFrame: ends up here as well. JUCE sets the frame after the component's resized(), so
				// this is the first point at which the view has its new size.
				addMethod(@selector(setFrameSize:), [](id _self, SEL _sel, NSSize _size)
				{
					const NSSize previous = static_cast<NSView*>(_self).frame.size;
					sendSuperclassMessage<void>(_self, _sel, _size);
					if (NSEqualSizes(previous, _size))
						return;
					if (auto* owner = juce::getIvar<MetalContext*>(_self, "owner"))
						owner->viewResized();
				});
				registerClass();
			}
		};
	}

	MetalContext::MetalContext()
	{
		id<MTLDevice> device = MTLCreateSystemDefaultDevice();
		m_device = (void*)device;
		if (m_device)
		{
			id<MTLCommandQueue> queue = [MTL_DEVICE newCommandQueue];
			m_commandQueue = (void*)queue; // newCommandQueue returns +1 retained
		}
	}

	MetalContext::~MetalContext()
	{
		detach();

		if (m_commandQueue) { [(id)m_commandQueue release]; m_commandQueue = nullptr; }
		if (m_device) { [(id)m_device release]; m_device = nullptr; }
	}

	void MetalContext::setListener(Listener* _listener)
	{
		m_listener = _listener;
	}

	void MetalContext::attachTo(juce::Component& _component)
	{
		if (m_attached)
			return; // Already attached, don't re-attach

		m_component = &_component;

		if (!m_device)
		{
			NSLog(@"MetalContext::attachTo: no device");
			return;
		}

		createMetalLayer();

		if (!m_attached)
		{
			NSLog(@"MetalContext::attachTo: createMetalLayer failed, peer=%p",
				_component.getPeer() ? _component.getPeer()->getNativeHandle() : nullptr);
			return;
		}

		NSLog(@"MetalContext::attachTo: success, starting render thread");
		m_shouldExit = false;
		m_renderThread = std::make_unique<std::thread>([this] { renderLoop(); });
	}

	void MetalContext::detach()
	{
		if (!m_attached)
			return;

		m_shouldExit = true;
		m_renderCV.notify_all();

		if (m_renderThread && m_renderThread->joinable())
			m_renderThread->join();

		m_renderThread.reset();

		destroyMetalLayer();

		m_component = nullptr;
		m_attached = false;
	}

	void MetalContext::triggerRepaint()
	{
		m_repaintRequested = true;
		m_renderCV.notify_one();
	}

	void MetalContext::setContinuousRepainting(bool _enabled)
	{
		m_continuousRepainting = _enabled;
		if (_enabled)
			m_renderCV.notify_one();
	}

	double MetalContext::getRenderingScale() const
	{
		return m_renderingScale;
	}

	int MetalContext::getViewportWidth() const
	{
		return m_viewportWidth;
	}

	int MetalContext::getViewportHeight() const
	{
		return m_viewportHeight;
	}

	void* MetalContext::getDevice() const
	{
		return m_device;
	}

	void* MetalContext::nextDrawable()
	{
		if (!m_metalLayer)
			return nullptr;

		id<CAMetalDrawable> drawable = [MTL_LAYER nextDrawable];
		return (__bridge void*)drawable;
	}

	unsigned long MetalContext::getPixelFormat() const
	{
		if (m_metalLayer)
			return MTL_LAYER.pixelFormat;

		return MTLPixelFormatBGRA8Unorm;
	}

	void MetalContext::renderLoop()
	{
		@autoreleasepool
		{
			if (m_listener)
				m_listener->metalContextCreated(*this);

			m_contextCreated = true;
		}

		while (!m_shouldExit)
		{
			{
				std::unique_lock<std::mutex> lock(m_renderMutex);
				m_renderCV.wait_for(lock, std::chrono::milliseconds(16), [this]
				{
					return m_shouldExit.load() || m_repaintRequested.load() || m_continuousRepainting.load();
				});
			}

			if (m_shouldExit)
				break;

			m_repaintRequested = false;

			@autoreleasepool
			{
				// The drawable size is kept current by the message thread (updateDrawableSize), which
				// is the only thread allowed to look at the view and window it is derived from. Do
				// not gate the call on it being valid: renderMetal() is the only thing that hands
				// the frame back to update(), and it already drops a frame it cannot draw. Skipping
				// it left m_renderDone false with nothing to clear it, and the editor never updated
				// again - a plain host-driven resize does not re-arm it.
				std::lock_guard frameLock(m_frameMutex);
				if (m_listener)
					m_listener->renderMetal(*this);
			}
		}

		@autoreleasepool
		{
			if (m_listener && m_contextCreated)
				m_listener->metalContextClosing(*this);

			m_contextCreated = false;
		}
	}

	void MetalContext::createMetalLayer()
	{
		if (!m_component || !m_device)
			return;

		auto* peer = m_component->getPeer();
		if (!peer)
			return;

		NSView* nativeView = (__bridge NSView*)peer->getNativeHandle();
		if (!nativeView)
			return;

		CAMetalLayer* layer = [CAMetalLayer layer];
		layer.device = MTL_DEVICE;
		layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
		layer.framebufferOnly = NO; // We need to read back for screenshots
		layer.opaque = YES;
		// Shown until the first frame is presented. Without it the host's background shows through, red in Bitwig
		layer.backgroundColor = CGColorGetConstantColor(kCGColorBlack);

		// Create an NSView backed by the Metal layer.
		static MetalViewClass metalViewClass;
		NSView* metalView = [metalViewClass.createInstance() initWithFrame:NSMakeRect(0, 0, 100, 100)];
		metalView.wantsLayer = YES;
		metalView.layer = layer;
		object_setInstanceVariable(metalView, "owner", this);

		// Use JUCE's NSViewComponent::attachViewToComponent to embed the view.
		// This handles plugin host view hierarchies correctly (AU, VST3, etc.),
		// including peer changes when the editor is closed and reopened.
		// attachViewToComponent returns a ref-counted object that manages the view lifecycle
		auto* attachment = juce::NSViewComponent::attachViewToComponent(*m_component, metalView);
		if (attachment) attachment->incReferenceCount();
		m_viewAttachment = attachment;

		m_metalView = (void*)metalView;
		m_metalLayer = (void*)[layer retain];

		m_attached = true;

		updateDrawableSize();
	}

	void MetalContext::showCanvasImage(const juce::Image& _image, const juce::Rectangle<int>& _bounds)
	{
		jassert([NSThread isMainThread]);
		auto* parent = MTL_LAYER;
		if (!parent) return;

		const juce::Image::BitmapData pixels(_image, juce::Image::BitmapData::readOnly);
		NSData* bytes = [NSData dataWithBytes:pixels.data length:pixels.lineStride * pixels.height];
		auto provider = CGDataProviderCreateWithCFData((CFDataRef)bytes);
		auto colorSpace = CGColorSpaceCreateDeviceRGB();
		auto image = CGImageCreate(pixels.width, pixels.height, 8, 32, pixels.lineStride, colorSpace,
			kCGBitmapByteOrder32Little | kCGImageAlphaPremultipliedFirst, provider, nullptr, false, kCGRenderingIntentDefault);
		CGDataProviderRelease(provider);
		CGColorSpaceRelease(colorSpace);

		[CATransaction begin];
		[CATransaction setDisableActions:YES];
		auto* layer = (CALayer*)m_canvasLayer;
		if (!layer)
		{
			layer = [CALayer layer];
			[parent addSublayer:layer];
			m_canvasLayer = layer;
		}
		const auto scale = parent.contentsScale;
		// The backing layer uses the view’s coordinate system. Metal readback starts at the top.
		const auto y = [(NSView*)m_metalView isFlipped] ? _bounds.getY() : getViewportHeight() - _bounds.getBottom();
		layer.frame = CGRectMake(_bounds.getX() / scale, y / scale, _bounds.getWidth() / scale, _bounds.getHeight() / scale);
		layer.contents = (id)image;
		[CATransaction commit];
		CGImageRelease(image);
	}

	void MetalContext::hideCanvasImage()
	{
		if (!m_canvasLayer) return;
		[CATransaction begin];
		[CATransaction setDisableActions:YES];
		[(CALayer*)m_canvasLayer removeFromSuperlayer];
		m_canvasLayer = nullptr;
		[CATransaction commit];
	}

	void MetalContext::destroyMetalLayer()
	{
		hideCanvasImage();
		if (m_viewAttachment)
		{
			auto* attachment = static_cast<juce::ReferenceCountedObject*>(m_viewAttachment);
			attachment->decReferenceCount();
			m_viewAttachment = nullptr;
		}
		if (m_metalView)
		{
			object_setInstanceVariable((id)m_metalView, "owner", nullptr);
			[(id)m_metalView release];
			m_metalView = nullptr;
		}
		if (m_metalLayer)
		{
			[(id)m_metalLayer release];
			m_metalLayer = nullptr;
		}
	}

	void MetalContext::viewResized()
	{
		if (m_attached && m_contextCreated && m_listener)
			m_listener->metalViewResized(*this);
	}

	bool MetalContext::renderSynchronously(const std::function<bool()>& _prepareFrame)
	{
		jassert(juce::MessageManager::getInstance()->isThisTheMessageThread());

		if (!m_metalLayer || !m_listener || !m_contextCreated)
			return false;

		// The render thread may be drawing a frame, or be blocked in nextDrawable while the window is covered.
		// Waiting longer than this would stall the resize, the frame then comes from the render thread.
		std::unique_lock frameLock(m_frameMutex, std::defer_lock);
		if (!frameLock.try_lock_for(std::chrono::milliseconds(20)))
			return false;

		if (!_prepareFrame())
			return false;

		updateDrawableSize();

		// this frame is drawn here, the render thread has nothing to do for it
		m_repaintRequested = false;

		// With presentsWithTransaction, the drawable is presented by the transaction of the thread that calls
		// present, here the one in which AppKit resizes the view, instead of on its own a frame or more later.
		// Only for this frame: the render thread has no transaction to join.
		CAMetalLayer* layer = MTL_LAYER;
		layer.presentsWithTransaction = YES;

		@autoreleasepool
		{
			m_listener->renderMetal(*this);
		}

		layer.presentsWithTransaction = NO;
		return true;
	}

	void MetalContext::updateDrawableSize()
	{
		// Message thread only: NSView and NSWindow are not thread-safe, and changing layer geometry
		// while AppKit is rearranging the view hierarchy on the other thread - a window being
		// hidden, the view being re-parented - corrupts state that only surfaces much later, in an
		// unrelated CoreAnimation commit.
		jassert(juce::MessageManager::getInstance()->isThisTheMessageThread());

		if (!m_metalLayer || !m_metalView)
			return;

		NSView* metalView = (__bridge NSView*)m_metalView;
		NSWindow* window = metalView.window;
		if (!window)
			return;

		CAMetalLayer* layer = MTL_LAYER;

		const auto scale = window.backingScaleFactor;
		m_renderingScale = scale;
		layer.contentsScale = scale;

		// NSView owns the geometry of its backing layer. In particular, the layer
		// frame is expressed in the superview's coordinate system, while bounds are
		// local to the view. Overwriting the frame with the local bounds moves the
		// rendered surface to the top-left of a standalone window after a resize,
		// even though JUCE's mouse target remains below the title bar.
		const CGRect viewBounds = metalView.bounds;

		const auto drawableWidth = static_cast<int>(viewBounds.size.width * scale);
		const auto drawableHeight = static_cast<int>(viewBounds.size.height * scale);

		if (drawableWidth != m_viewportWidth || drawableHeight != m_viewportHeight)
		{
			layer.drawableSize = CGSizeMake(drawableWidth, drawableHeight);
			m_viewportWidth = drawableWidth;
			m_viewportHeight = drawableHeight;
		}
	}
}

#endif // __APPLE__
