#pragma once

#include "Containers/UnrealString.h"

namespace AcBridgeInstance
{
	/**
	 * This game's bridge instance (#4238): AC_BRIDGE_INSTANCE from the environment MattekarHost
	 * started it with; else, in an editor build, the checkout's [Mattekar.DevCheckout]
	 * BridgeInstance (a second checkout on the machine, #4718); else 0. Read once per process.
	 */
	uint32 Get();

	/**
	 * One of the protocol's AC_BRIDGE_* / AC_LEGACY_FRAME_* object names for this game's instance
	 * (unchanged for instance 0, ".i<n>" appended otherwise); empty if it does not fit.
	 */
	FString Name(const char* Base);
}
