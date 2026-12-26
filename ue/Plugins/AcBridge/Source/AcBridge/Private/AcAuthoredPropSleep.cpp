#include "AcAuthoredPropComponent.h"

#include "AcAuthoredPropPolicy.h"
#include "AcDungeonFrame.h"
#include "AcPropFireProfiles.h"
#include "Components/StaticMeshComponent.h"

bool UAcAuthoredPropComponent::IsSettled() const
{
	const AcAuthoredProp::ERole Role = AcAuthoredProp::Role(Identity);
	// A skeletal source is composed every frame, and its rebuilt followers are hidden again each tick.
	if (!IsValid(Source) || !Source->IsA<UStaticMeshComponent>() || AcAuthoredProp::IsAnimatedSilk(Role)) { return false; }
	// Still loading, or still looking for what it stands on.
	const bool bWanted = bArtInEffect && bRestingPose && !bSourceNoDraw;
	if ((bWanted && !bLoadAttempted) || (bApplied && SupportRetrySeconds > 0.f)) { return false; }
	// A room's own fixtures and timbers follow the room's shell, which binds in its own time.
	return !AcAuthoredProp::IsOlthoiRoomFixture(Role) && !FrameFinish &&
		!(RoomShell.IsValid() && AcDungeonFrame::IsTimber(Identity));
}

bool UAcAuthoredPropComponent::IsIdle() const
{
	if (!IsSettled()) { return false; }
	const AcAuthoredProp::ERole Role = AcAuthoredProp::Role(Identity);
	// Everything that burns, glows, sways or drips follows its light, the camera or the clock.
	if (AcidMotion || GeyserMotion || FlameCups || LampHaze || HearthFire || !Lights.IsEmpty() || !Fires.IsEmpty() ||
		!FireLights.IsEmpty() || !HeatMaterials.IsEmpty() || !BurningGameFires.IsEmpty()) { return false; }
	if (AcAuthoredProp::IsHearth(Role) || AcAuthoredProp::HasForgeHeat(Role) || AcAuthoredProp::IsFortFixture(Role) ||
		AcFire::FindPropFire(Role).Profile) { return false; }
	switch (Role)
	{
	case AcAuthoredProp::ERole::WallLantern:
	case AcAuthoredProp::ERole::StandingLantern:
	case AcAuthoredProp::ERole::StoneBrazier:
	case AcAuthoredProp::ERole::GharundimHangingLantern:
	case AcAuthoredProp::ERole::GharundimSmithFurnace:
	case AcAuthoredProp::ERole::ShoForge:
	case AcAuthoredProp::ERole::ShoLantern:
	case AcAuthoredProp::ERole::ShoLanternVariant:
	case AcAuthoredProp::ERole::ViamontianStreetLamp:
	case AcAuthoredProp::ERole::Chandelier:
	case AcAuthoredProp::ERole::FlamePillar:
	case AcAuthoredProp::ERole::CookingTripod:
	case AcAuthoredProp::ERole::OlthoiAcidBasin:
		return false;
	default:
		return true;
	}
}

void UAcAuthoredPropComponent::Settle()
{
	if (bApplied && AcAuthoredProp::Role(Identity) == AcAuthoredProp::ERole::WallLantern) { Remember(*this, IsSettled()); }
	else { SleepWhenIdle(*this, IsIdle()); }
}

bool UAcAuthoredPropComponent::FollowLampAlone()
{
	if (!bApplied || AcAuthoredProp::Role(Identity) != AcAuthoredProp::ERole::WallLantern || !IsUnchanged(*this)) { return false; }
	UpdateLamp(true);
	return true;
}

uint32 UAcAuthoredPropComponent::GetSleepSignature() const
{
	using namespace AcPlacedSleep;
	uint32 Hash = Combine(0, Identity);
	Hash = Combine(Hash, SignWeenieClassId);
	Hash = Combine(Hash, GetTypeHash(ChestFinish));
	Hash = Combine(Hash, RoomShell.Get());
	Hash = Combine(Hash, (bRestingPose ? 1u : 0u) | (bSourceNoDraw ? 2u : 0u) | (bSourceVisible ? 4u : 0u) |
		(bSourceHidden ? 8u : 0u) | (bApplied ? 16u : 0u) | (bLoadAttempted ? 32u : 0u) |
		(SupportRetrySeconds > 0.f ? 64u : 0u) | (bHideShoLanternHousing ? 128u : 0u));
	return IsValid(Source) ? Combine(Hash, HashSource(*Source)) : 0u;
}
