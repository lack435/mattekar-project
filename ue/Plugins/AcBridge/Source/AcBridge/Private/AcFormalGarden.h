#pragma once

#include "Containers/Array.h"
#include "Math/Transform.h"

struct FAcScenePlacement;
struct FAcGardenForms;
struct FAcActorMirrorState;
struct AcBridgeFrame;
struct AcObject;
class UStaticMeshComponent;
class UAcAssetLibrary;
class UAcBridgeSubsystem;

namespace AcFormalGarden
{
	constexpr uint32 Hedge = 0x010043CA;
	constexpr uint32 Corner = 0x010043DB;
	constexpr uint32 Tulip = 0x02001965;

	bool IsTrialEnabled();
	bool HasVariants(uint32 ModelId);
	void ChooseRow(const TArray<FAcScenePlacement>& Placements, uint32 ModelId, uint32 Count, TArray<FAcGardenForms>& InOutVariants);
	FTransform HedgeSection(bool bCorner, int32 Section);
	void ReconcileTulip(UStaticMeshComponent& Native, const AcObject& Object, const AcBridgeFrame* Frame,
		UAcAssetLibrary& Assets, UAcBridgeSubsystem& Subsystem, FAcActorMirrorState& State);
}
