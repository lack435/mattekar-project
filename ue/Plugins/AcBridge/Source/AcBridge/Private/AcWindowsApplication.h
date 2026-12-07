#pragma once

#include "Templates/SharedPointer.h"

class FWindowsApplication;

/**
 * The process's native FWindowsApplication, for registering IWindowsMessageHandlers.
 *
 * FSlateApplication::GetPlatformApplication() is not safe to downcast: a plugin may swap in its own
 * GenericApplication with OverridePlatformApplication (Pixel Streaming 2 installs a wrapper while a
 * browser's pointer is over the stream), and -RenderOffScreen makes the native one an FNullApplication.
 * A blind StaticCastSharedPtr<FWindowsApplication> then calls into the wrong object and crashes. So the
 * native application is captured once, at module startup, before any plugin can have overridden it.
 */
namespace AcWindowsApplication
{
	/** Capture Slate's platform application now, or once the engine is up if Slate is not yet initialized. */
	void CaptureAtStartup();

	/** The native Windows application, or null when there is none (non-Windows, -RenderOffScreen, no Slate). */
	TSharedPtr<FWindowsApplication> Find();

	/** Whether another GenericApplication stands in front of the native one now (a Pixel Streaming viewer driving). */
	bool IsOverridden();

	/** Drop the capture and any pending startup hook; call from module shutdown. */
	void Shutdown();
}
