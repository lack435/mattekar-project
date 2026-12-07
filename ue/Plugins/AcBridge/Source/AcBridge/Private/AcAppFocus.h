#pragma once

#include "AcWindowsApplication.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/App.h"

namespace AcAppFocus
{
	/**
	 * Whether input should be treated as focused. FApp::HasFocus() alone asks whether this process owns the OS
	 * foreground window, which is never true while the editor is driven remotely through Pixel Streaming. Its input
	 * arrives only while its wrapper stands in front of the native application (from the viewer's pointer entering the
	 * stream until it leaves or the stream stops), and entering also marks Slate active. Both must hold: the wrapper
	 * going ends remote focus when the viewer leaves, and Slate going inactive ends it on a local alt-tab, so a key
	 * whose release never arrives is still dropped either way.
	 */
	inline bool HasInputFocus()
	{
		return FApp::HasFocus() || (AcWindowsApplication::IsOverridden() && FSlateApplication::Get().IsActive());
	}
}
