#include "AcAuthoredPropComponent.h"

#include "AcAuthoredPropPolicy.h"
#include "AcGroundItemSettle.h"
#include "CollisionQueryParams.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "UObject/UObjectIterator.h"
#include "Util/AcMeshGeometry.h"

// How far a table's planks sit below its bounding box top where tableware rests (kit units), measured from the
// accepted payloads. The rectangular table carries a batten across each end, 3.3 above its planks (the tavern
// steins in 0x7ACA0110 sat on the battens' height, floating over the boards); the large and round tops are
// a little uneven.
static double TableSurfaceDrop(AcAuthoredProp::ERole TableRole, const FVector& Local, const FBox& Box)
{
	using namespace AcAuthoredProp;
	if (TableRole == ERole::RectangularTable)
	{
		const double Margin = .12 * Box.GetSize().X;
		return Local.X > Box.Min.X + Margin && Local.X < Box.Max.X - Margin ? 3.3 : 0.;
	}
	return TableRole == ERole::LargeTable ? 1.6 : TableRole == ERole::RoundTable ? .8 : 0.;
}

void UAcAuthoredPropComponent::ApplyWorldOffset(const FVector& InOffset, bool bWorldShift)
{
	Super::ApplyWorldOffset(InOffset, bWorldShift);
	// An origin rebase moves the prop and what it stands on alike: nothing to look for again (#9476).
	LastSupportTransform.AddToTranslation(InOffset);
}

void UAcAuthoredPropComponent::SettleOnTable()
{
	// Small presentation-only corrections. Never move authoritative source geometry.
	bSupportSettled = false;
	using namespace AcAuthoredProp;
	const ERole Value = Role(Identity);
	// A dropped one the mirror already draws on the surface under it (#10202).
	if (GetOwner()->ActorHasTag(AcGroundItemSettle::LoweredItemTag)) { return; }
	// Offsets add to the parts' mount; measurements use the kit's own (setup) frame.
	const FTransform Mount = PartMount();
	// A prone corpse's baked mesh rests on Z=0 so it does not sink into flat dungeon floors (placed 0.5 cm up),
	// and settles down onto slabs (CultistAltar top, ~3.4 cm down) or floors along its spine. Handles both
	// single-component sources and instanced sources expanded into plain per-instance static mesh parts.
	if (Value == ERole::UndeadSlab)
	{
		const auto* Instances = Cast<UInstancedStaticMeshComponent>(Source);
		if (Parts.IsEmpty()) { return; }
		FCollisionQueryParams Query(SCENE_QUERY_STAT(AuthoredPropSupport), true);
		Query.AddIgnoredComponent(Source.Get());
		bool bAllSettled = true;
		for (int32 Copy = 0; Copy < Parts.Num(); ++Copy)
		{
			UStaticMeshComponent* Part = Parts[Copy];
			if (!IsValid(Part) || !Part->GetStaticMesh()) { bAllSettled = false; continue; }
			FTransform BaseRel = Mount;
			if (Instances)
			{
				if (Copy >= Instances->GetInstanceCount()) { bAllSettled = false; continue; }
				FTransform InstTransform;
				Instances->GetInstanceTransform(Copy, InstTransform, false);
				BaseRel = Mount * InstTransform;
			}
			const double MeshMinZ = AcUtil::Lod0GeometryBox(*Part->GetStaticMesh()).Min.Z;
			const FTransform WorldXform = BaseRel * Source->GetComponentTransform();
			const double OriginBottomZ = WorldXform.TransformPosition(FVector(0., 0., MeshMinZ)).Z;
			bool bFound = false;
			double HighestZ = -TNumericLimits<double>::Max();
			const double SampleYs[3] = {-40., 0., 40.};
			for (double LocalY : SampleYs)
			{
				const FVector Base = WorldXform.TransformPosition(FVector(0., LocalY, MeshMinZ));
				TArray<FHitResult> Hits;
				if (!GetWorld()->LineTraceMultiByChannel(Hits, Base + FVector(0, 0, 5.), Base - FVector(0, 0, 10.),
					ECC_Camera, Query)) { continue; }
				for (const FHitResult& Hit : Hits)
				{
					const UPrimitiveComponent* Comp = Hit.GetComponent();
					if (!Comp || Hit.bStartPenetrating) { continue; }
					double SurfaceZ = Hit.ImpactPoint.Z;
					if (!Comp->IsVisible())
					{
						const UAcAuthoredPropComponent* Support = nullptr;
						TInlineComponentArray<UAcAuthoredPropComponent*> Overlays(Comp->GetOwner());
						for (const UAcAuthoredPropComponent* Overlay : Overlays)
						{
							if (Overlay->Source == Comp && IsSupportSurface(Role(Overlay->Identity))) { Support = Overlay; break; }
						}
						if (!Support) { continue; }
						double DrawnTop = -TNumericLimits<double>::Max();
						for (const UStaticMeshComponent* SupportPart : Support->Parts)
						{
							if (IsValid(SupportPart) && SupportPart->IsVisible() && AcUtil::DrawnGeometryBox(*SupportPart).IsInsideXY(Base))
							{
								DrawnTop = FMath::Max(DrawnTop, AcUtil::DrawnGeometryBox(*SupportPart).Max.Z);
							}
						}
						if (DrawnTop <= Base.Z - 10. || DrawnTop > Base.Z + 4.) { continue; }
						SurfaceZ = DrawnTop;
					}
					else if (Hit.ImpactNormal.Z < 0.85) { continue; }
					HighestZ = FMath::Max(HighestZ, SurfaceZ);
					bFound = true;
					break;
				}
			}
			double CopyOffset = 0.;
			if (bFound)
			{
				const double Gap = HighestZ + 0.05 - OriginBottomZ;
				if (Gap >= -10. && Gap <= 4.)
				{
					CopyOffset = Gap;
				}
				else { bAllSettled = false; }
			}
			else { bAllSettled = false; }
			const FVector LocalOffset = Source->GetComponentTransform().InverseTransformVector(FVector(0., 0., CopyOffset));
			Part->SetRelativeLocation(BaseRel.GetLocation() + LocalOffset);
		}
		bSupportSettled = bAllSettled;
		return;
	}
	if (Cast<UInstancedStaticMeshComponent>(Source)) { return; }
	// The smith's upstairs alcove (room 0x034F0005, in Holtburg and Glenden Wood) stands its basin about a metre
	// over a small table and up to half a metre beside it, past the table's edge (#7845). It centres over that
	// table with sub-millimetre foot clearance, wherever the alcove stands; other basins keep their placement.
	const FVector Absolute = Source->GetComponentLocation() + FVector(GetWorld()->OriginLocation);
	if (Value == ERole::Basin && Cast<UStaticMeshComponent>(Source))
	{
		const FVector Position = Source->GetComponentLocation();
		for (TObjectIterator<UAcAuthoredPropComponent> It; It; ++It)
		{
			if (It->GetWorld() != GetWorld() || !IsValid(It->Source) || Role(It->Identity) != ERole::SmallTable) { continue; }
			const FVector Table = It->Source->GetComponentLocation();
			const FVector Rise = Position - Table;
			if (Rise.Z < 100. || Rise.Z > 108. || Rise.Size2D() > 60.) { continue; }
			const FVector LocalOffset = Source->GetComponentTransform().InverseTransformVector(
				Table + FVector(0, 0, 91.78) - Position);
			for (UStaticMeshComponent* Part : Parts) { Part->SetRelativeLocation(Mount.GetLocation() + LocalOffset); }
			bSupportSettled = true;
			return;
		}
	}
	float Offset = 0.f;
	// Glenden Wood pavilion, cell A1A40165: one retail jar floats above the
	// groundcloth. Match its absolute placement; table jars keep their support.
	// It is a bare GfxObj jar, whose mount already lowers it 9.5 of the 29 units.
	if (Value == ERole::PavilionJar && Cast<UStaticMeshComponent>(Source) &&
		Absolute.Equals(FVector(3099955.45, -3157142.25, 5600.0), 1.0))
	{
		Offset = -29.f - static_cast<float>(Mount.GetLocation().Z);
		bSupportSettled = true;
	}
	// The candelabra stands on remastered daises, tables and bookcase tops that sit up to 3 cm lower than retail's
	// (the stone dais in 0x01D20104): it lands on the drawn surface under its foot.
	else if (Value == ERole::LooseLog || Value == ERole::LogStack || Value == ERole::TallVase || Value == ERole::PavilionLog ||
		Value == ERole::Candelabra)
	{
		const auto* Static = Cast<UStaticMeshComponent>(Source);
		if (!Static || !Static->GetStaticMesh()) { return; }
		const FBox Box = AcUtil::Lod0GeometryBox(*Static->GetStaticMesh());
		const bool bVase = Value == ERole::TallVase;
		const double Reach = bVase ? 12. : (Value == ERole::PavilionLog ? 35. : 6.);
		const FVector Bottom = Source->GetComponentTransform().TransformPosition(bVase ?
			Mount.TransformPosition(FVector(0, 0, .18)) : FVector(Box.GetCenter().X, Box.GetCenter().Y, Box.Min.Z));
		const bool bCandelabra = Value == ERole::Candelabra;
		FHitResult Hit;
		FCollisionQueryParams Query(SCENE_QUERY_STAT(AuthoredPropSupport), true, GetOwner());
		bool bHit = GetWorld()->LineTraceSingleByChannel(Hit, Bottom + FVector(0, 0, .75),
			Bottom - FVector(0, 0, Reach), ECC_Camera, Query);
		// A remastered support collides only through its hidden retail source, whose top can stand above the drawn
		// one (the stone dais, 0.8 cm): the candelabra lands on the drawn parts' top under its foot, and never on a
		// hidden surface that nothing drawn covers.
		const UPrimitiveComponent* HitSource = bHit ? Hit.GetComponent() : nullptr;
		if (bCandelabra && HitSource && !HitSource->IsVisible())
		{
			const UAcAuthoredPropComponent* Support = nullptr;
			TInlineComponentArray<UAcAuthoredPropComponent*> Overlays(HitSource->GetOwner());
			for (const UAcAuthoredPropComponent* Overlay : Overlays)
			{
				if (Overlay->Source == HitSource) { Support = Overlay; break; }
			}
			double DrawnTop = -TNumericLimits<double>::Max();
			for (const UStaticMeshComponent* Part : Support ? Support->Parts : TArray<TObjectPtr<UStaticMeshComponent>>())
			{
				const FBox PartBox = AcUtil::DrawnGeometryBox(*Part);
				if (Part->IsVisible() && PartBox.IsInsideXY(Bottom)) { DrawnTop = FMath::Max(DrawnTop, PartBox.Max.Z); }
			}
			bHit = DrawnTop > Bottom.Z - Reach && DrawnTop <= Hit.ImpactPoint.Z + .5;
			if (bHit) { Hit.ImpactPoint.Z = DrawnTop; }
		}
		if (bHit && !Hit.bStartPenetrating && Hit.ImpactNormal.Z >= (bVase || bCandelabra ? .9 : .75))
		{
			const double Gap = Hit.ImpactPoint.Z + (bVase || bCandelabra ? .03 : .2) - Bottom.Z;
			if (Gap >= -Reach && Gap <= 0)
			{
				Offset = static_cast<float>(Gap);
				bSupportSettled = true;
			}
		}
	}
	else if (IsTableware(Value))
	{
		// The setup's origin, where its kit rests: a bare GfxObj's own origin can sit well above it.
		const FVector Position = Source->GetComponentTransform().TransformPosition(Mount.GetLocation());
		const bool bVessel = Value == ERole::Goblet || Value == ERole::Basin || Value == ERole::PewterCup || Value == ERole::PewterPlate;
		const bool bStoreItem = bVessel || Value == ERole::ClosedBook || Value == ERole::Paper;
		// Batch-13 kitchen goods: retail hangs them up to about 10 cm over a table (the steins in the
		// tavern 0x7ACA0110 float 9.8 cm above the 92 cm top), so they reach further and land by their mesh.
		const bool bKitchenGoods = Value == ERole::BeerStein || Value == ERole::HoneyJar ||
			Value == ERole::RennetJar || Value == ERole::BakingPan || Value == ERole::Steak ||
			Value == ERole::FishFilet || Value == ERole::Carrot || Value == ERole::Pie ||
			Value == ERole::StuddedTankard || IsBatch15Food(Value);
		const bool bMeshBottom = Value == ERole::Bottle || Value == ERole::Grapes || Value == ERole::PavilionPan ||
			bKitchenGoods;
		const double Reach = bVessel ? 24. : bKitchenGoods ? 12. : 6.;
		// Retail lays some food on a plate (the fried egg 3 above its pewter plate in 0x8A0301A3): it keeps its retail
		// height there, on the plate, rather than landing on the table under it.
		bool bOnPlate = false;
		for (TObjectIterator<UAcAuthoredPropComponent> It; It && bKitchenGoods && !bOnPlate; ++It)
		{
			const ERole Dish = Role(It->Identity);
			if (!IsValid(*It) || It->GetWorld() != GetWorld() || !IsValid(It->Source) || It->Parts.IsEmpty() ||
				!IsValid(It->Parts[0]) || !It->Parts[0]->IsVisible() || (It->GetOwner() && It->GetOwner()->IsHidden()) ||
				(Dish != ERole::PewterPlate && Dish != ERole::Platter)) { continue; }
			const FBox Plate = AcUtil::DrawnGeometryBox(*It->Parts[0]);
			bOnPlate = Plate.IsInsideXY(Position) && Position.Z > Plate.Min.Z - 2 && Position.Z < Plate.Max.Z + 5;
		}
		bool bFoundSupport = false;
		for (TObjectIterator<UAcAuthoredPropComponent> It; It && !bOnPlate; ++It)
		{
			if (!IsValid(*It) || It->GetWorld() != GetWorld() || !IsValid(It->Source) ||
				!IsTable(Role(It->Identity)) || It->Parts.IsEmpty() || !IsValid(It->Parts[0]) ||
				!It->Parts[0]->IsVisible() || (It->GetOwner() && It->GetOwner()->IsHidden()) ||
				!It->bRestingPose) { continue; }
			const FTransform Transform = It->Source->GetComponentTransform();
			const FVector Local = Transform.InverseTransformPosition(Position);
			const FBox Box = AcUtil::Lod0GeometryBox(*It->Parts[0]->GetStaticMesh()).TransformBy(It->PartMount());
			if (Local.X <= Box.Min.X + 2 || Local.X >= Box.Max.X - 2 ||
				Local.Y <= Box.Min.Y + 2 || Local.Y >= Box.Max.Y - 2) { continue; }
			// The gate and the reach measure from the box top, where retail's placements sit; the prop lands on the
			// planks below it.
			const double BoxTop = Transform.TransformPosition(FVector(Local.X, Local.Y, Box.Max.Z)).Z;
			const double Top = Transform.TransformPosition(
				FVector(Local.X, Local.Y, Box.Max.Z - TableSurfaceDrop(Role(It->Identity), Local, Box))).Z;
			// Preserve the existing tavern origin gate and six-unit mesh-bottom lift. Retail sets the studded
			// tankard 5 into a round table (0x7202032B) and the umbrella drinks 6 into a large one (0x005F0164):
			// they alone pass the gate that far below the top, and their mesh bottom lifts them onto the table.
			// Other goods below a top rest on something lower (a shelf).
			const double OriginBelow = Value == ERole::StuddedTankard || Value == ERole::UmbrellaDrink ? 7. : .5;
			if (!bStoreItem && (Position.Z < BoxTop - OriginBelow ||
				Position.Z > BoxTop + (bKitchenGoods ? Reach : 6.))) { continue; }
			double Low = Position.Z;
			const double Bottom = Value == ERole::ClosedBook ? .275 : Value == ERole::Paper ? .015 : bVessel ? .2 : 0.;
			Low += Bottom * Source->GetComponentScale().Z;
			if (bMeshBottom)
			{
				Low = TNumericLimits<double>::Max();
				for (UStaticMeshComponent* Part : Parts)
				{
					Low = FMath::Min(Low, AcUtil::Lod0GeometryBox(*Part->GetStaticMesh()).TransformBy(Mount * Source->GetComponentTransform()).Min.Z);
				}
			}
			const double Gap = Low - Top;
			const double Below = bMeshBottom ? 6. : .5;
			if (Gap < -Below || Gap > Reach + (BoxTop - Top)) { continue; }
			const float Candidate = static_cast<float>(-Gap + (bVessel ? .03 : 0.));
			if (!bFoundSupport || Candidate > Offset) { Offset = Candidate; bFoundSupport = true; }
		}
		bSupportSettled = bFoundSupport;
	}
	else { return; }
	const FVector LocalOffset = Source->GetComponentTransform().InverseTransformVector(FVector(0, 0, Offset));
	for (UStaticMeshComponent* Part : Parts) { Part->SetRelativeLocation(Mount.GetLocation() + LocalOffset); }
}
