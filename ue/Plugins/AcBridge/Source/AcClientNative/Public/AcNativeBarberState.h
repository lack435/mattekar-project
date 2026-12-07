#pragma once

#include "AcCore/AcBarberAppearance.h"
#include "HAL/Platform.h"
#include "ac_bridge_protocol.h"

struct FAcNativeBarberState
{
	AcBarberSession Session{};
	AcCore::FBarberChoiceCounts Choices;
	AcCore::FBarberLook Look;
	AcCore::FBarberPreview Preview;
	uint32 SetupId = 0;
	bool bReady = false;
};
