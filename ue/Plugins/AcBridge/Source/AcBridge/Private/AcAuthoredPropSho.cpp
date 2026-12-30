#include "AcAuthoredPropComponent.h"

#include "AcAuthoredPropPolicy.h"
#include "AcPrimitiveDataSlots.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Math/NumericLimits.h"
#include "Math/Rotator.h"
#include "UObject/UObjectIterator.h"

void UAcAuthoredPropComponent::UpdateShoLantern()
{
	const AcAuthoredProp::ERole Role = AcAuthoredProp::Role(Identity);
	if (Role != AcAuthoredProp::ERole::ShoLantern && Role != AcAuthoredProp::ERole::ShoLanternVariant)
	{
		return;
	}
	bool bLit = false;
	TInlineComponentArray<UPointLightComponent*> SourceLights(GetOwner());
	for (UPointLightComponent* Light : SourceLights)
	{
		if (Role == AcAuthoredProp::ERole::ShoLanternVariant && !Parts.IsEmpty() && Light->GetAttachParent())
		{
			const FVector* Saved = NativeLightLocations.Find(Light);
			const FVector NativeRelative = Saved ? *Saved : Light->GetRelativeLocation();
			const FVector NativePoint = Light->GetAttachParent()->GetComponentTransform().TransformPosition(NativeRelative);
			FTransform Native = Source->GetComponentTransform();
			FTransform Authored = Parts[0]->GetComponentTransform();
			if (const UInstancedStaticMeshComponent* NativeInstances = Cast<UInstancedStaticMeshComponent>(Source))
			{
				const UInstancedStaticMeshComponent* Instances = Cast<UInstancedStaticMeshComponent>(Parts[0]);
				double Nearest = TNumericLimits<double>::Max();
				for (int32 Index = 0; Instances && Index < NativeInstances->GetInstanceCount(); ++Index)
				{
					FTransform Placement = FTransform::Identity;
					NativeInstances->GetInstanceTransform(Index, Placement, true);
					const double Distance = FVector::DistSquared(NativePoint, Placement.GetLocation());
					if (Distance < Nearest)
					{
						Nearest = Distance;
						Native = Placement;
						Instances->GetInstanceTransform(Index, Authored, true);
					}
				}
			}
			if (!Native.Equals(Authored))
			{
				NativeLightLocations.FindOrAdd(Light, NativeRelative);
				const FVector Emitter = Authored.TransformPosition(Native.InverseTransformPosition(NativePoint));
				if (!Light->GetComponentLocation().Equals(Emitter, .1)) { Light->SetWorldLocation(Emitter); }
			}
		}
		bLit |= Light->IsVisible() && !Light->bHiddenInGame && Light->Intensity > 0.f;
	}
	for (UStaticMeshComponent* Part : Parts)
	{
		Part->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::HeatEnabled, bLit ? 1.f : 0.f);
	}
}

static bool FindShoLanternMount(const FVector& Local, FTransform& OutMount)
{
	// Wall mounts beside openings or toward a deep room's back corner, in the smith's frame.
	if (Local.Equals(FVector(-912, 907, 96), 1.))
	{
		OutMount = FTransform(FQuat::Identity, FVector(-430, 460.6, -65));
	}
	else if (Local.Equals(FVector(-193, -905, 100), 1.))
	{
		OutMount = FTransform(FQuat(FVector::UpVector, UE_PI), FVector(-665, -460.6, -65));
	}
	else if (Local.Equals(FVector(-368, -378, 373), 1.))
	{
		OutMount = FTransform(FQuat::Identity, FVector(-410, -389.4, 340));
	}
	else if (Local.Equals(FVector(-70, -1003, 373), 1.))
	{
		OutMount = FTransform(FQuat::Identity, FVector(-175, -1014.4, 340));
	}
	else if (Local.Equals(FVector(-984, 1001, 368), 1.))
	{
		OutMount = FTransform(FQuat(FVector::UpVector, UE_PI), FVector(-900, 1014.4, 340));
	}
	else { return false; }
	return true;
}

static bool FindFletcherLanternMount(const FVector& Local, FTransform& OutMount)
{
	// The retained corner lamps move down beside the lower openings and upper gallery links.
	if (Local.Equals(FVector(827.5, 567.5, 197.5), 1.))
	{
		OutMount = FTransform(FRotator(0, -90, 0), FVector(310.6, 235, 85));
	}
	else if (Local.Equals(FVector(-830, -580, 197.5), 1.))
	{
		OutMount = FTransform(FRotator(0, 90, 0), FVector(-310.6, -235, 85));
	}
	else if (Local.Equals(FVector(-833.5, 579.5, 498.5), 1.))
	{
		OutMount = FTransform(FRotator(0, 90, 0), FVector(-310.6, -330, 455));
	}
	else if (Local.Equals(FVector(835.5, -580.5, 498.5), 1.))
	{
		OutMount = FTransform(FRotator(0, -90, 0), FVector(310.6, 330, 455));
	}
	else { return false; }
	return true;
}

static bool FindScribeLanternMount(const FVector& Local, FTransform& OutMount)
{
	// Keep the six source lamps, fitted beside entries, stair landings and the rear work bays.
	if (Local.Equals(FVector(-932.5, -625, 405), 1.))
	{
		OutMount = FTransform(FRotator(0, 90, 0), FVector(-360.6, -150, 370));
	}
	else if (Local.Equals(FVector(-932, 626.5, 405), 1.))
	{
		OutMount = FTransform(FRotator(0, 180, 0), FVector(-755, 633.8, 370));
	}
	else if (Local.Equals(FVector(-933.5, -628.5, 634), 1.))
	{
		OutMount = FTransform(FRotator(0, 90, 0), FVector(-366.2, -335, 630));
	}
	else if (Local.Equals(FVector(-366, 626.5, 634), 1.))
	{
		OutMount = FTransform(FRotator(0, 180, 0), FVector(-755, 633.8, 630));
	}
	else if (Local.Equals(FVector(931.5, -628.5, 634), 1.))
	{
		OutMount = FTransform(FRotator(0, 90, 0), FVector(933.8, -305, 630));
	}
	else if (Local.Equals(FVector(366, 626.5, 634), 1.))
	{
		OutMount = FTransform(FRotator(0, 180, 0), FVector(650, 633.8, 630));
	}
	else { return false; }
	return true;
}

static bool FindTraderLanternMount(const FVector& Local, FTransform& OutMount)
{
	// Keep the source lamps, with their emitters, beside arches, counters and attic stairs.
	if (Local.Equals(FVector(-430, -425, 375), 1.))
	{
		OutMount = FTransform(FRotator(0, 0, 0), FVector(-300, -439.4, 320));
	}
	else if (Local.Equals(FVector(430, 425, 375), 1.))
	{
		OutMount = FTransform(FRotator(0, 180, 0), FVector(300, 439.4, 320));
	}
	else if (Local.Equals(FVector(517, 403, 244), 1.))
	{
		OutMount = FTransform(FRotator(0, 90, 0), FVector(689.4, -200, 220));
	}
	else if (Local.Equals(FVector(-680, -376, 244), 1.))
	{
		OutMount = FTransform(FRotator(0, -90, 0), FVector(-689.4, 200, 220));
	}
	else if (Local.Equals(FVector(-682, -679, 1051), 1.))
	{
		OutMount = FTransform(FRotator(0, 0, 0), FVector(-260, -689.4, 1045));
	}
	else if (Local.Equals(FVector(682, 675, 1051), 1.))
	{
		OutMount = FTransform(FRotator(0, 180, 0), FVector(260, 689.4, 1045));
	}
	else { return false; }
	return true;
}

static bool FindArchmageLanternMount(const FVector& Local, FTransform& OutMount)
{
	// Reuse the three native emitters beside the counter and connecting-room work walls.
	if (Local.Equals(FVector(-432.5, -5, 327.5), 1.))
	{
		OutMount = FTransform(FRotator(0, 0, 0), FVector(-170, -457.69, 270));
	}
	else if (Local.Equals(FVector(-2.5, -432.5, 327.5), 1.))
	{
		OutMount = FTransform(FRotator(0, -90, 0), FVector(-452.22, 117.5, 275));
	}
	else if (Local.Equals(FVector(-45, -42.5, 327.5), 1.))
	{
		OutMount = FTransform(FRotator(0, 180, 0), FVector(275, -47.97, 275));
	}
	else { return false; }
	return true;
}

static bool FindInnLanternMount(const FVector& Local, FTransform& OutMount)
{
	// Keep the five native emitters beside seating, the entrance and the upper landing.
	if (Local.Equals(FVector(-831, -681, 292), 1.))
	{
		OutMount = FTransform(FRotator(0, -90, 0), FVector(-833.8, -300, 280));
	}
	else if (Local.Equals(FVector(-640, 635, 495), 1.))
	{
		OutMount = FTransform(FRotator(0, 180, 0), FVector(-480, 833.8, 280));
	}
	else if (Local.Equals(FVector(630, -679, 492), 1.))
	{
		OutMount = FTransform(FRotator(0, 90, 0), FVector(833.8, -420, 280));
	}
	else if (Local.Equals(FVector(-284, -331, 987), 1.))
	{
		OutMount = FTransform(FRotator(0, -90, 0), FVector(-633.8, -300, 735));
	}
	else if (Local.Equals(FVector(287, 289, 990), 1.))
	{
		OutMount = FTransform(FRotator(0, 90, 0), FVector(633.8, 250, 735));
	}
	else { return false; }
	return true;
}

static bool FindTowerLanternMount(const FVector& Local, FTransform& OutMount)
{
	// Retain the native height rows and seat the rear spacers on the tower walls.
	if (Local.Equals(FVector(680, 330, 745), 1.))
	{
		OutMount = FTransform(FRotator(0, 90, 0), FVector(689.1, 330, 745));
	}
	else if (Local.Equals(FVector(-685, -320, 745), 1.))
	{
		OutMount = FTransform(FRotator(0, -90, 0), FVector(-689.1, -320, 745));
	}
	else if (Local.Equals(FVector(570, 275, 1295), 1.))
	{
		OutMount = FTransform(FRotator(0, 90, 0), FVector(589.1, 275, 1295));
	}
	else if (Local.Equals(FVector(430, -200, 1745), 1.))
	{
		OutMount = FTransform(FRotator(0, 90, 0), FVector(438.7, -200, 1745));
	}
	else
	{
		return false;
	}
	return true;
}

// The Sho building shells in World whose authored geometry is bound, in object order. One pass over every static
// mesh component: callers that fit many lanterns share its result (#9512).
static TArray<UStaticMeshComponent*> FindShoBuildings(const UWorld& World)
{
	static const FName BoundTags[] = {TEXT("ShoArchmageBound"), TEXT("ShoTraderBound"), TEXT("ShoScribeBound"),
		TEXT("ShoInnBound"), TEXT("ShoTowerBound"), TEXT("ShoGrocerBound"), TEXT("ShoSmithBound"), TEXT("ShoFletcherBound")};
	TArray<UStaticMeshComponent*> Buildings;
	for (TObjectIterator<UStaticMeshComponent> It; It; ++It)
	{
		// The tags first: nearly every component has none of these.
		if (It->ComponentTags.ContainsByPredicate([](const FName& Tag) { return MakeArrayView(BoundTags).Contains(Tag); }) &&
			IsValid(*It) && It->GetWorld() == &World)
		{
			Buildings.Add(*It);
		}
	}
	return Buildings;
}

namespace
{
	/** The frame's one search for Sho buildings, for the lanterns of a town that retry in the same frames. */
	struct FShoBuildingSearch
	{
		uint64 Frame = MAX_uint64;
		TWeakObjectPtr<const UWorld> World;
		TArray<TWeakObjectPtr<UStaticMeshComponent>> Found;

		void Refresh(const UWorld& InWorld, TConstArrayView<UStaticMeshComponent*> Buildings)
		{
			Frame = GFrameCounter;
			World = &InWorld;
			Found.Reset();
			for (UStaticMeshComponent* Building : Buildings)
			{
				Found.Add(Building);
			}
		}
	};
}

static FShoBuildingSearch GShoBuildingSearch;

void UAcAuthoredPropComponent::RefreshShoLanternMounts(UWorld& World)
{
	const TArray<UStaticMeshComponent*> Buildings = FindShoBuildings(World);
	// A building was just bound: a retry later this frame must see it too.
	GShoBuildingSearch.Refresh(World, Buildings);
	for (TObjectIterator<UAcAuthoredPropComponent> Lamp; Lamp; ++Lamp)
	{
		if (Lamp->GetWorld() == &World && IsValid(Lamp->Source) &&
			AcAuthoredProp::Role(Lamp->Identity) == AcAuthoredProp::ERole::ShoLanternVariant)
		{
			Lamp->FitShoLantern(Buildings);
		}
	}
}

void UAcAuthoredPropComponent::FitShoLantern()
{
	if (AcAuthoredProp::Role(Identity) == AcAuthoredProp::ERole::ShoLanternVariant && GetWorld())
	{
		FitShoLantern(FindShoBuildings(*GetWorld()));
	}
}

void UAcAuthoredPropComponent::RetryShoLantern()
{
	if (AcAuthoredProp::Role(Identity) != AcAuthoredProp::ERole::ShoLanternVariant || !GetWorld())
	{
		return;
	}
	if (GShoBuildingSearch.Frame != GFrameCounter || GShoBuildingSearch.World != GetWorld())
	{
		GShoBuildingSearch.Refresh(*GetWorld(), FindShoBuildings(*GetWorld()));
	}
	TArray<UStaticMeshComponent*> Buildings;
	for (const TWeakObjectPtr<UStaticMeshComponent>& Building : GShoBuildingSearch.Found)
	{
		if (Building.IsValid())
		{
			Buildings.Add(Building.Get());
		}
	}
	FitShoLantern(Buildings);
}

void UAcAuthoredPropComponent::FitShoLantern(TConstArrayView<UStaticMeshComponent*> Buildings)
{
	bHideShoLanternHousing = false;
	if (AcAuthoredProp::Role(Identity) != AcAuthoredProp::ERole::ShoLanternVariant)
	{
		return;
	}
	const UInstancedStaticMeshComponent* NativeInstances = Cast<UInstancedStaticMeshComponent>(Source);
	const int32 Count = NativeInstances ? NativeInstances->GetInstanceCount() : 1;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		FTransform Native = Source->GetComponentTransform();
		if (NativeInstances)
		{
			NativeInstances->GetInstanceTransform(Index, Native, true);
		}
		for (const UStaticMeshComponent* Building : Buildings)
		{
			if (!IsValid(Building) || !Building->IsRegistered() || !IsValid(Building->GetOwner()) ||
				Building->GetOwner()->IsActorBeingDestroyed() || Building->GetOwner()->IsHidden())
			{
				continue;
			}
			const bool bArchmage = Building->ComponentHasTag(TEXT("ShoArchmageBound"));
			const bool bTrader = Building->ComponentHasTag(TEXT("ShoTraderBound"));
			const bool bScribe = Building->ComponentHasTag(TEXT("ShoScribeBound"));
			const bool bInn = Building->ComponentHasTag(TEXT("ShoInnBound"));
			const bool bTower = Building->ComponentHasTag(TEXT("ShoTowerBound"));
			const bool bGrocer = Building->ComponentHasTag(TEXT("ShoGrocerBound"));
			if ((bArchmage ? Identity != 0x02000337u : Identity == 0x02000337u) ||
				(!Building->ComponentHasTag(TEXT("ShoSmithBound")) && !Building->ComponentHasTag(TEXT("ShoFletcherBound")) && !bTrader && !bScribe && !bArchmage && !bInn && !bTower && !bGrocer))
			{
				continue;
			}
			const FVector Local = Building->GetComponentTransform().InverseTransformPosition(Native.GetLocation());
			const double MaximumHeight = bTower ? 1800. : (bTrader ? 1400. : 1000.);
			if (FMath::Abs(Local.X) > 1175. || FMath::Abs(Local.Y) > 1175. || Local.Z < -500. || Local.Z > MaximumHeight)
			{
				continue;
			}
			FTransform LocalMount = FTransform::Identity;
			bool bFound = false;
			if (bGrocer)
			{
				// These individually owned upper fixtures have no visible housing in the
				// accepted grocer view. Keep their native emitters, poses and query bodies.
				// Never hide a mixed instance batch along with an unrelated fixture.
				if (Identity == 0x02000338u && Count == 1 &&
					(Local.Equals(FVector(-387.5, -385, 747.5), 1.) ||
					 Local.Equals(FVector(162.5, 160, 747.5), 1.)))
				{
					bHideShoLanternHousing = true;
					break;
				}
				continue;
			}
			else if (bTower)
			{
				bFound = FindTowerLanternMount(Local, LocalMount);
			}
			else if (bInn) { bFound = FindInnLanternMount(Local, LocalMount); }
			else if (bArchmage) { bFound = FindArchmageLanternMount(Local, LocalMount); }
			else if (bTrader) { bFound = FindTraderLanternMount(Local, LocalMount); }
			else if (bScribe) { bFound = FindScribeLanternMount(Local, LocalMount); }
			else if (Building->ComponentHasTag(TEXT("ShoFletcherBound"))) { bFound = FindFletcherLanternMount(Local, LocalMount); }
			else { bFound = FindShoLanternMount(Local, LocalMount); }
			if (!bFound) { continue; }
			const FTransform Mount = (LocalMount * Building->GetComponentTransform()).GetRelativeTransform(Source->GetComponentTransform());
			for (UStaticMeshComponent* Part : Parts)
			{
				if (UInstancedStaticMeshComponent* Instances = Cast<UInstancedStaticMeshComponent>(Part))
				{
					Instances->UpdateInstanceTransform(Index, Mount, false, true, true);
				}
				else
				{
					Part->SetRelativeTransform(Mount);
				}
			}
			break;
		}
	}
}
