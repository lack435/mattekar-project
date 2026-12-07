#include "AcServerObjectOwner.h"
#include "AcAuthoredPropPolicy.h"
#include "AcBronzeDoorComponent.h"
#include "AcDrudgeSecretDoor.h"
#include "AcFortGateComponent.h"
#include "AcFurnishedChamberDoorComponent.h"
#include "AcGharundimTerracePropComponent.h"
#include "AcHoltburgDoorComponent.h"
#include "AcHoltburgLifeStoneComponent.h"
#include "AcLifeStoneMotion.h"
#include "AcShoSmith.h"
#include "AcShoSmithPropComponent.h"
#include "AcWorldPortalComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

namespace
{
	/** An owner the mirror attaches to an animated fixture by its Setup alone. */
	struct FSkeletalOwner
	{
		const TCHAR* Name = nullptr;
		bool (*Supports)(const UWorld& World, uint32 SetupId) = nullptr;
		void (*Attach)(AActor& Actor, uint32 SetupId) = nullptr;
	};
}

static const FSkeletalOwner SkeletalOwners[] = {
	{TEXT("LifeStone"), [](const UWorld&, uint32 SetupId) { return AcLifeStone::Supports(SetupId); },
		&UAcHoltburgLifeStoneComponent::AttachIfSupported},
	{TEXT("WorldPortal"), &UAcWorldPortalComponent::Supports, &UAcWorldPortalComponent::AttachIfSupported},
	{TEXT("OakDoor"), [](const UWorld&, uint32 SetupId) { return UAcHoltburgDoorComponent::Supports(SetupId); },
		&UAcHoltburgDoorComponent::AttachIfSupported},
	{TEXT("BronzeDoor"), [](const UWorld&, uint32 SetupId) { return UAcBronzeDoorComponent::Supports(SetupId); },
		&UAcBronzeDoorComponent::AttachIfSupported},
	{TEXT("FurnishedChamberDoor"), [](const UWorld&, uint32 SetupId) { return UAcFurnishedChamberDoorComponent::Supports(SetupId); },
		&UAcFurnishedChamberDoorComponent::AttachIfSupported},
	{TEXT("GharundimDoor"), [](const UWorld&, uint32 SetupId) { return UAcGharundimTerracePropComponent::IsDoor(SetupId); },
		&UAcGharundimTerracePropComponent::AttachDoor},
	{TEXT("ShoSmithDoor"), [](const UWorld&, uint32 SetupId) { return AcShoSmith::IsDoor(SetupId); },
		&UAcShoSmithPropComponent::AttachDoor},
	{TEXT("FortGate"), [](const UWorld&, uint32 SetupId) { return UAcFortGateComponent::Supports(SetupId); },
		&UAcFortGateComponent::AttachIfSupported},
};

void AcServerObjectOwner::AttachSkeletal(AActor& Actor, uint32 SetupId)
{
	for (const FSkeletalOwner& Owner : SkeletalOwners)
	{
		Owner.Attach(Actor, SetupId);
	}
}

const TCHAR* AcServerObjectOwner::Find(const UWorld& World, uint32 SetupId, uint32 CellId, const FVector& Location,
	const UAcWorldStreamer& Streamer)
{
	for (const FSkeletalOwner& Owner : SkeletalOwners)
	{
		if (Owner.Supports(World, SetupId))
		{
			return Owner.Name;
		}
	}
	if (AcDrudgeSecretDoor::IsSecretDoor(SetupId))
	{
		return AcDrudgeSecretDoor::ClosesFittedMouth(CellId, Location, Streamer) ? TEXT("DrudgeSecretDoor") : nullptr;
	}
	return AcAuthoredProp::Role(SetupId) != AcAuthoredProp::ERole::None ? TEXT("AuthoredProp") : nullptr;
}
