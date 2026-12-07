#pragma once

#include "AcCore/AcPhysicsDat.h"
#include "HAL/Platform.h"

#include <functional>
#include <optional>

namespace AcCore
{
	class FShadowState;
}
struct AcSelectionIndicator;

/** Retail's VividTargetIndicator inputs from the native world (#5672; re/offsets/selection-indicator.md):
 *  DISPLAY_ON is player option 14; the selection is a target unless it is the player, is owned by the
 *  player or sits in a container, or has no physics object; the color is the radar pip's; the sphere
 *  is the Setup's selection sphere (FindSphere) times the object's scale, else retail's 0.1 m sphere. */
AcSelectionIndicator AcBuildNativeSelectionIndicator(const AcCore::FShadowState& World, uint32 SelectedId,
	bool bDisplayOn, const std::function<std::optional<AcCore::FDatSphere>(uint32)>& FindSphere);
