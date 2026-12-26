#include "AcBiomeMotionResolver.h"

#include "AcBiomeDressingDomain.h"
#include "AcBiomeRestingPress.h"
#include "AcBiomeSurfaceResponse.h"
#include "AcSpellGroundDomain.h"
#include "AcWorldStreamer.h"
#include "AcWinterFootprints.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Math/Box2D.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"

void UAcBiomeMotionResolver::RebuildCertifiedMotionMeshes(
	const FAcBiomeDressingArtifact* Artifact,
	const TArray<FAcBiomeSpeciesBinding>& SpeciesBindings)
{
	CertifiedMotionMeshes.Reset();
	OriginalMotionBindingsRevision = 0;
	if (!Artifact) { return; }
	TMap<FString, UStaticMesh*> MeshBySpecies;
	for (const FAcBiomeSpeciesBinding& Binding : SpeciesBindings)
	{
		if (Binding.Mesh) { MeshBySpecies.Add(Binding.SpeciesKey, Binding.Mesh); }
	}
	TArray<uint32> Landblocks;
	Artifact->GetLandblocks(Landblocks);
	Landblocks.Sort();
	for (uint32 Landblock : Landblocks)
	{
		const FAcBiomeDressingBlock* Block = Artifact->FindBlock(Landblock);
		if (!Block) { continue; }
		for (const FAcBiomeDressingPlacement& Placement : Block->Placements)
		{
			if (Placement.ResponseClass == EAcBiomeResponseClass::Rigid) { continue; }
			if (UStaticMesh* const* Mesh = MeshBySpecies.Find(Placement.SpeciesKey))
			{
				EAcBiomeResponseClass& Existing = CertifiedMotionMeshes.FindOrAdd(*Mesh);
				if (static_cast<uint8>(Placement.ResponseClass) > static_cast<uint8>(Existing))
				{
					Existing = Placement.ResponseClass;
				}
			}
		}
	}
}

void UAcBiomeMotionResolver::ResetCertifiedMotion()
{
	CertifiedMotionMeshes.Reset();
	OriginalMotionBindingsRevision = 0;
}

void UAcBiomeMotionResolver::ReleaseOriginalMotionBindings(UAcWorldStreamer* Streamer)
{
	if (Streamer)
	{
		for (const FBiomeOriginalMotionBindingV1& Binding : ActiveOriginalMotionBindings)
		{
			Streamer->SetBiomeOriginalMotion(Binding, 0.0f, 0.0f);
		}
	}
	ActiveOriginalMotionBindings.Reset();
}

void UAcBiomeMotionResolver::RefreshOriginalMotionBindings(
	UAcWorldStreamer* Streamer,
	const FAcBiomeDressingArtifact* Artifact,
	EAcBiomeDressingQuality Quality)
{
	if (!Streamer || !Artifact || Quality == EAcBiomeDressingQuality::Off)
	{
		ReleaseOriginalMotionBindings(Streamer);
		return;
	}
	TArray<FBiomeOriginalMotionBindingV1> Published;
	if (!Streamer->GetBiomeOriginalMotionBindings(OriginalMotionBindingsRevision, Published))
	{
		return;
	}
	ReleaseOriginalMotionBindings(Streamer);
	for (const FBiomeOriginalMotionBindingV1& Binding : Published)
	{
		const EAcBiomeResponseClass* ResponseClass =
			CertifiedMotionMeshes.Find(Binding.Mesh.Get());
		if (!ResponseClass || *ResponseClass == EAcBiomeResponseClass::Rigid) { continue; }
		const float Strength = *ResponseClass == EAcBiomeResponseClass::MicroAggregate
			? 0.45f : 0.70f;
		const float Archetype = *ResponseClass == EAcBiomeResponseClass::MicroAggregate
			? 0.25f : 0.75f;
		if (Streamer->SetBiomeOriginalMotion(Binding, Strength, Archetype))
		{
			ActiveOriginalMotionBindings.Add(Binding);
		}
	}
}

void UAcBiomeMotionResolver::WriteBiomeMotionDrivers(
	UWorld* World,
	UMaterialParameterCollection* MotionMPC,
	const FAcBiomeDeformationFieldV1& DeformationField,
	const FAcBiomeRestingPressV1& RestingPress,
	const FVector& ViewAbsoluteCm,
	bool bContactStamps, const UAcWinterFootprints* WinterFootprints,
	const UAcSpellGroundDomain* SpellGround)
{
	if (!World || !MotionMPC) { return; }
	UMaterialParameterCollectionInstance* Instance =
		World->GetParameterCollectionInstance(MotionMPC);
	if (!Instance) { return; }
	if (DriverInstance != Instance)
	{
		DriverInstance = Instance;
		DriverValues.Reset();
	}
	// Most slots repeat their value, mostly zero: only a changed one is worth its name lookups in the collection.
	int32 Slot = 0;
	const auto SetSlot = [this, Instance, &Slot](const TCHAR* Name, int32 Number, const FLinearColor& Value)
	{
		if (!DriverValues.IsValidIndex(Slot))
		{
			DriverValues.Add({FName(*FString::Printf(TEXT("%s%d"), Name, Number)), Value});
		}
		else if (DriverValues[Slot].Value == Value)
		{
			++Slot;
			return;
		}
		DriverValues[Slot].Value = Value;
		Instance->SetVectorParameterValue(DriverValues[Slot].Key, Value);
		++Slot;
	};
	const FVector2D Wind = DeformationField.GetWind();
	Instance->SetVectorParameterValue(TEXT("BiomeWind"),
		FLinearColor(Wind.X, Wind.Y, Wind.Size(), 0.0f));
	Instance->SetScalarParameterValue(TEXT("BiomeReducedMotion"),
		DeformationField.IsReducedMotion() ? 1.0f : 0.0f);
	TArray<FAcBiomeDeformationStampV1> Stamps;
	if (bContactStamps)
	{
		DeformationField.GetShaderStamps(Stamps);
	}
	for (int32 Index = 0; Index < static_cast<int32>(
		FAcBiomeDeformationFieldV1::MaxShaderStamps); ++Index)
	{
		FLinearColor Position = FLinearColor::Transparent;
		FLinearColor Direction = FLinearColor::Transparent;
		if (Stamps.IsValidIndex(Index))
		{
			const FAcBiomeDeformationStampV1& Stamp = Stamps[Index];
			const FVector Relative = Stamp.CenterAbsoluteCm - FVector(World->OriginLocation);
			Position = FLinearColor(Relative.X, Relative.Y, Relative.Z, Stamp.RadiusCm);
			Direction = FLinearColor(Stamp.Direction.X, Stamp.Direction.Y,
				Stamp.Strength01, Stamp.bPlayer ? 1.0f : 0.0f);
		}
		SetSlot(TEXT("BiomeContact"), Index, Position);
		SetSlot(TEXT("BiomeContactDirection"), Index, Direction);
	}
	// Resting presses (#2827): BiomeRest = centre (rebased) + yaw in radians; BiomeRestExtent = the
	// footprint half extents + ease strength + kind. A zero strength leaves the slot inert in the shader.
	// For a character's path segment (#2833) the strength is its head's (newer end's) and the kind (w)
	// is 1 + its tail's strength as a fraction of that, so the shader fades the parting along it; a
	// resting object's kind is 0.
	// The shader parts grass this far beyond a box (RestMarginCm), with room to spare.
	constexpr double PressMarginCm = 25.0;
	TArray<FAcBiomeRestingPressV1::FStamp> Presses;
	RestingPress.GetShaderStamps(ViewAbsoluteCm, Presses);
	if (SpellGround && !DeformationField.IsReducedMotion())
	{
		SpellGround->AddGrassPresses(Presses);
	}
	if (WinterFootprints && !bContactStamps && !DeformationField.IsReducedMotion())
	{
		WinterFootprints->AddGrassPresses(Presses);
	}
	FBox2D Reach(ForceInit);
	for (int32 Index = 0; Index < FAcBiomeRestingPressV1::MaxShaderStamps; ++Index)
	{
		FLinearColor Center = FLinearColor::Transparent;
		FLinearColor Extent = FLinearColor::Transparent;
		FLinearColor Spring = FLinearColor::Transparent;
		if (Presses.IsValidIndex(Index))
		{
			const FAcBiomeRestingPressV1::FStamp& Press = Presses[Index];
			const FVector Relative = Press.Footprint.CenterAbsoluteCm - FVector(World->OriginLocation);
			Center = FLinearColor(Relative.X, Relative.Y, Relative.Z, Press.Footprint.YawRadians);
			// The box's half extents summed bound its half diagonal at any yaw.
			const double Radius = Press.Footprint.HalfExtentCm.X + Press.Footprint.HalfExtentCm.Y + PressMarginCm;
			Reach += FBox2D(FVector2D(Relative.X - Radius, Relative.Y - Radius),
				FVector2D(Relative.X + Radius, Relative.Y + Radius));
			const float TailFraction = Press.HeadStrength > 0.0f
				? FMath::Clamp(Press.TailStrength / Press.HeadStrength, 0.0f, 1.0f) : 0.0f;
			Extent = FLinearColor(Press.Footprint.HalfExtentCm.X, Press.Footprint.HalfExtentCm.Y,
				Press.Strength01 * (Press.bCharacter ? Press.HeadStrength : 1.0f),
				Press.bCharacter ? 1.0f + TailFraction : 0.0f);
			Spring = FLinearColor(Press.HeadAgeSeconds, Press.TailAgeSeconds,
				Press.Strength01, Press.bCharacter && Press.bMoving ? 1.0f : 0.0f);
		}
		SetSlot(TEXT("BiomeRest"), Index, Center);
		SetSlot(TEXT("BiomeRestExtent"), Index, Extent);
		SetSlot(TEXT("BiomeRestSpring"), Index, Spring);
	}
	// One circle around every live slot (centre, radius, live): grass outside it skips the presses
	// with one distance check instead of testing each slot.
	FLinearColor Bounds = FLinearColor::Transparent;
	if (Reach.bIsValid)
	{
		const FVector2D Middle = Reach.GetCenter();
		Bounds = FLinearColor(Middle.X, Middle.Y, Reach.GetExtent().Size(), 1.0f);
	}
	Instance->SetVectorParameterValue(TEXT("BiomeRestBounds"), Bounds);
}
