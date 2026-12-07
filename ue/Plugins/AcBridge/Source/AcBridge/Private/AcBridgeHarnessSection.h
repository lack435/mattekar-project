#pragma once

#include "Containers/UnrealString.h"

namespace AcBridgeHarnessSection
{
	/**
	 * The synthetic Harness section this process is pointed at (AC_BRIDGE_TEST_SECTION), or empty.
	 * Honored in editor builds only; a packaged game always reads the production section. While it
	 * is set the reader opens only that section and the input writer opens nothing, so a UI gallery
	 * PIE showing synthetic data can never submit to a live client's mailboxes (#2110). Both sides
	 * read it here so they cannot disagree about which world UE is attached to.
	 */
	FString GetOverride();
}
