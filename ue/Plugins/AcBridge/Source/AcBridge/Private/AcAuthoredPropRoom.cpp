#include "AcAuthoredPropComponent.h"
#include "AcPlacedContent.h"

#include "AcAuthoredPropPolicy.h"
#include "AcDungeonFrame.h"
#include "AcOlthoiWholeRoom.h"
#include "AcOlthoiTunnel.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Materials/MaterialInterface.h"

bool UAcAuthoredPropComponent::IsRoomAllowed() const
{
	const AcAuthoredProp::ERole Role = AcAuthoredProp::Role(Identity);
	if (!AcAuthoredProp::IsOlthoiRoomFixture(Role)) { return true; }
	// Recomputed every update: the kit binds its room asynchronously, and World Art Classic or a
	// cell streaming out hands the room, and so this fixture, back to retail.
	const UMeshComponent* Shell = RoomShell.Get();
	if (!Shell || !AcOlthoiWholeRoom::OwnsLighting(*Shell)) { return false; }
	if (AcAuthoredProp::RequiresOlthoiCellPlacement(Role))
	{
		return Source->IsA<UStaticMeshComponent>() && !Source->IsA<UInstancedStaticMeshComponent>();
	}
	if (Role == AcAuthoredProp::ERole::OlthoiFlowstonePair) { return Shell->ComponentHasTag(AcOlthoiTunnel::BendTag); }
	if (Role == AcAuthoredProp::ERole::OlthoiCeilingFan)
	{
		return Shell->ComponentHasTag(AcOlthoiTunnel::JunctionTag) || Shell->ComponentHasTag(AcOlthoiTunnel::SingleArmYTag);
	}
	return true;
}

void UAcAuthoredPropComponent::CountPlaced(FAcPlacedContentCount& OutCount) const
{
	const AcAuthoredProp::ERole Role = AcAuthoredProp::Role(Identity);
	const AActor* Owner = GetOwner();
	if (Role == AcAuthoredProp::ERole::None || !IsValid(Source) || !Owner)
	{
		return;
	}
	if (!bArtInEffect)
	{
		OutCount.AddLeftOut(TEXT("World Art is not Remastered"));
	}
	else if (Owner->IsHidden() || !bRestingPose || bSourceNoDraw || !IsRoomAllowed())
	{
		OutCount.AddLeftOut(TEXT("not shown here"));
	}
	else if (KeepsSourceReason)
	{
		OutCount.AddLeftOut(KeepsSourceReason);
	}
	else if (Role == AcAuthoredProp::ERole::RoadArrowSign && SignWeenieClassId == 0)
	{
		OutCount.AddLeftOut(TEXT("road sign without a destination"));
	}
	else if (!Parts.IsEmpty())
	{
		OutCount.AddStanding();
	}
	else
	{
		OutCount.AddMissing([this]()
		{
			return FString::Printf(TEXT("prop for model 0x%08X: its art %s"), Identity,
				bLoadAttempted ? TEXT("did not load") : TEXT("is still loading"));
		});
	}
}

void UAcAuthoredPropComponent::RefreshFrameFinish()
{
	// Generation can finish after the post streams in. Rebuild on a change so
	// the normal material tier and weather bindings wrap the room's finish.
	const UMeshComponent* Shell = RoomShell.Get();
	UMaterialInterface* Finish = Shell && AcDungeonFrame::IsTimber(Identity) ? UAcDungeonFrameFinish::Find(*Shell) : nullptr;
	if (FrameFinish == Finish) { return; }
	if (!Parts.IsEmpty())
	{
		Restore();
		ClearParts();
		bLoadAttempted = false;
	}
	FrameFinish = Finish;
}
