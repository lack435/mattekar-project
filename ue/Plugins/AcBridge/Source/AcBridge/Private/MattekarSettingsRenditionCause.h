#pragma once

#include "AcSettingsModel.h"
#include "MattekarRenditionSubsystem.h"

EMattekarRenditionCause AcClassifyRenditionCause(
	const FMattekarLocalSettingsValues& PreviousLocal,
	const FMattekarLocalSettingsValues& DesiredLocal,
	const FMattekarEngineSettingsValues& PreviousEngine,
	const FMattekarEngineSettingsValues& DesiredEngine);
