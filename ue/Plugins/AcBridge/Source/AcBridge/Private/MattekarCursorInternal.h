#pragma once

// Definitions shared across the UMattekarCursorSubsystem translation units. The class is declared
// once in the public header (MattekarCursorSubsystem.h) and implemented across
// MattekarCursorSubsystem.cpp (core), MattekarCursorCatalog.cpp (pixel catalog / hardware handles),
// and MattekarCursorWin32.cpp (Win32 observation / ownership / message hook). The viewport-pointer
// ownership predicates below are used by both the core TU and the Win32 TU, so they live in a named
// namespace with a single definition (in MattekarCursorSubsystem.cpp) rather than an anonymous one
// (a per-TU anonymous copy would not be visible across TUs, and a monolithic/packaged link would not
// resolve the cross-TU reference the way the modular unity build happens to).

#include "CoreMinimal.h"

#if PLATFORM_WINDOWS
// HWND is `struct HWND__ *`; forward-declared here so this header need not drag <Windows.h> into
// every includer. The .cpp files that include this header include <Windows.h>, where the same
// incomplete type is defined -- the declarations below use the raw pointer to stay compatible.
struct HWND__;

namespace MattekarCursorPrivate
{
	// True when the OS pointer is over the given viewport window, owned by this process. The exact
	// variant additionally requires the pointer's immediate window to be the viewport HWND itself.
	bool IsViewportPointerClaim(HWND__* ViewportHwnd, bool bRequireExactHwnd);
	bool IsOwnedViewportPointer(HWND__* ViewportHwnd);
}
#endif
