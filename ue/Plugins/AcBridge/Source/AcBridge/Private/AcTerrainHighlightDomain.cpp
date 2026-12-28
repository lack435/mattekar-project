#include "AcTerrainHighlightDomain.h"

#include "AcBridgeInput.h"
#include "AcBridgeSubsystem.h"
#include "AcPresentationFrame.h"
#include "AcTeleportGate.h"
#include "AcTerrainHighlights.h"
#include "AcUiModel.h"
#include "AcWorldStreamer.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "MattekarPlayerSettings.h"
#include "ProceduralMeshComponent.h"
#include "Util/AcFrameMath.h"

/** Unlit and see-through, hidden by what stands in front of it (ue/Tools/build_terrain_highlight_material.py). */
static const TCHAR* HighlightMaterialPath = TEXT("/Game/Mattekar/RuntimeContent/M_TerrainHighlight.M_TerrainHighlight");
/** Over the ground it marks: the terrain mesh shares these heights, and the sea's swell stays under it. */
static constexpr float SlopeLiftCentimeters = 8.0f;
static constexpr float WaterLiftCentimeters = 25.0f;
static constexpr int32 TranslucentSortPriority = 10;
static const FName HighlightRangeParameter(TEXT("HighlightRange"));

static_assert(UMattekarPlayerSettings::MaxTerrainHighlightDistance < AcUtil::AcLandblockMeters);

void UAcTerrainHighlightDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	Streamer = Owner.GetDomain<UAcWorldStreamer>();
	TeleportGate = Owner.GetDomain<UAcTeleportGate>();
}

void UAcTerrainHighlightDomain::Deinitialize()
{
	Clear();
	if (Mesh)
	{
		Mesh->DestroyComponent();
		Mesh = nullptr;
	}
	Material = nullptr;
	TeleportGate = nullptr;
	Streamer = nullptr;
	Subsystem = nullptr;
}

void UAcTerrainHighlightDomain::OnBridgeLost()
{
	Clear();
}

void UAcTerrainHighlightDomain::TickDomain(const FAcFrameContextV2& Context, float)
{
	if (!Context.bInWorld || !Context.World || !Streamer)
	{
		Clear();
		return;
	}
	HandleToggleKey();
	const FAcCoherentPresentationFrameV1& Presentation = Context.PresentationFrame();
	const UMattekarPlayerSettings& Settings = *UMattekarPlayerSettings::Get();
	const bool bSlopes = !bHiddenByKey && Settings.GetHighlightUnclimbableSlopes();
	const bool bWater = !bHiddenByKey && Settings.GetHighlightImpassableWater();
	// Portal space draws its own tunnel over the world: no tint over it.
	const bool bInPortalSpace = TeleportGate && TeleportGate->IsHolding();
	if ((!bSlopes && !bWater) || !Presentation.bHavePlayerLandblock || !Presentation.bHavePlayerPose ||
		Context.WorldPresentation().bSuppressOverworld || bInPortalSpace)
	{
		Clear();
		return;
	}
	const uint32 Landblock = Presentation.PlayerLandblock & 0xFFFFu;
	const FColor SlopeTint = AcTerrainHighlights::GetSlopeTint(Settings);
	const FColor WaterTint = AcTerrainHighlights::GetWaterTint(Settings);
	if (!bDrawn || SlopeTint != DrawnSlopeTint || WaterTint != DrawnWaterTint || bSlopes != bDrawnSlopes || bWater != bDrawnWater || Landblock != DrawnLandblock ||
		Streamer->GetResidencyRevision() != DrawnResidency || Context.World->OriginLocation != DrawnOrigin ||
		(Mesh && Mesh->GetWorld() != Context.World))
	{
		DrawnSlopeTint = SlopeTint;
		DrawnWaterTint = WaterTint;
		Rebuild(*Context.World, Landblock, bSlopes, bWater);
	}
	HighlightRange.Center = FVector2D(Presentation.PlayerUeLocation.X, Presentation.PlayerUeLocation.Y);
	HighlightRange.InverseRadius = 1.0f / (Settings.GetTerrainHighlightDistance() * AcUtil::AcToUe);
	if (Material)
	{
		Material->SetVectorParameterValue(HighlightRangeParameter, FLinearColor(
			static_cast<float>(HighlightRange.Center.X), static_cast<float>(HighlightRange.Center.Y),
			HighlightRange.InverseRadius, 0.0f));
	}
}

void UAcTerrainHighlightDomain::HandleToggleKey()
{
	UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	if (!Input || !Input->ConsumeActionPressed(TEXT("view.terrain_highlights")))
	{
		return;
	}
	const UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
	UAcUiModel* Model = Subsystem->GetUiModel();
	if (!Settings->GetHighlightUnclimbableSlopes() && !Settings->GetHighlightImpassableWater())
	{
		if (Model)
		{
			Model->ShowLocalNotice(TEXT("Turn on a terrain highlight in Settings > Accessibility first."));
		}
		return;
	}
	bHiddenByKey = !bHiddenByKey;
	if (Model)
	{
		Model->ShowLocalNotice(bHiddenByKey ? TEXT("Terrain highlights hidden.") : TEXT("Terrain highlights shown."));
	}
}

void UAcTerrainHighlightDomain::Rebuild(UWorld& World, uint32 PlayerLandblock, bool bSlopes, bool bWater)
{
	if (Mesh && Mesh->GetWorld() != &World)
	{
		Mesh->DestroyComponent();
		Mesh = nullptr;
		Material = nullptr;
	}
	if (!Mesh)
	{
		Mesh = NewObject<UProceduralMeshComponent>(&World, NAME_None, RF_Transient);
		Mesh->SetMobility(EComponentMobility::Movable);
		Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Mesh->SetCastShadow(false);
		Mesh->RegisterComponentWithWorld(&World);
	}
	// The corners are in the world's current frame; a rebase of the world origin moved the component with the rest.
	Mesh->SetWorldTransform(FTransform::Identity);
	// After the sea: translucent too, it would otherwise cover the water tint wherever it sorts later.
	Mesh->SetTranslucentSortPriority(TranslucentSortPriority);
	DrawnBlocks.Reset();
	AcTerrainHighlights::FBuildOptions Options;
	Options.bSlopes = bSlopes;
	Options.bWater = bWater;
	Options.SlopeLiftCentimeters = SlopeLiftCentimeters;
	Options.WaterLiftCentimeters = WaterLiftCentimeters;
	const int32 PlayerX = static_cast<int32>((PlayerLandblock >> 8) & 0xFFu);
	const int32 PlayerY = static_cast<int32>(PlayerLandblock & 0xFFu);
	for (int32 X = FMath::Max(0, PlayerX - BlockRadius); X <= FMath::Min(255, PlayerX + BlockRadius); ++X)
	{
		for (int32 Y = FMath::Max(0, PlayerY - BlockRadius); Y <= FMath::Min(255, PlayerY + BlockRadius); ++Y)
		{
			const uint32 Block = static_cast<uint32>((X << 8) | Y);
			AcTerrainHighlights::FBlockTriangles Triangles;
			if (!AcTerrainHighlights::BuildBlock(*Streamer, Block, Options, Triangles))
			{
				continue;
			}
			const FVector Origin = AcUtil::AcWorldToUe(
				FVector(X * AcUtil::AcLandblockMeters, Y * AcUtil::AcLandblockMeters, 0.0), World.OriginLocation);
			FDrawnBlock& Drawn = DrawnBlocks.AddDefaulted_GetRef();
			Drawn.Distance = FMath::Max(FMath::Abs(X - PlayerX), FMath::Abs(Y - PlayerY));
			for (const FVector3f& Corner : Triangles.Slope)
			{
				Drawn.SlopeCorners.Add(Origin + FVector(Corner));
			}
			for (const FVector3f& Corner : Triangles.Water)
			{
				Drawn.WaterCorners.Add(Origin + FVector(Corner));
			}
		}
	}
	TArray<FVector> Positions;
	TArray<int32> Indices;
	TArray<FColor> Colors;
	const auto Append = [&](const TArray<FVector>& Corners, const FColor& Color)
	{
		for (int32 First = 0; First + 2 < Corners.Num(); First += 3)
		{
			const int32 Base = Positions.Num();
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				Positions.Add(Corners[First + Corner]);
				Colors.Add(Color);
			}
			// Both windings: the material is one-sided, and the grid's handedness flips in UE's frame.
			Indices.Append({Base, Base + 1, Base + 2, Base, Base + 2, Base + 1});
		}
	};
	for (const FDrawnBlock& Drawn : DrawnBlocks)
	{
		Append(Drawn.SlopeCorners, DrawnSlopeTint);
		Append(Drawn.WaterCorners, DrawnWaterTint);
	}
	Mesh->ClearAllMeshSections();
	if (!Positions.IsEmpty())
	{
		Mesh->CreateMeshSection(0, Positions, Indices, {}, {}, Colors, {}, false);
		if (!Material)
		{
			if (UMaterialInterface* Master = LoadObject<UMaterialInterface>(nullptr, HighlightMaterialPath))
			{
				Material = UMaterialInstanceDynamic::Create(Master, Mesh);
			}
		}
		Mesh->SetMaterial(0, Material);
	}
	bDrawn = true;
	bDrawnSlopes = bSlopes;
	bDrawnWater = bWater;
	DrawnLandblock = PlayerLandblock;
	DrawnResidency = Streamer->GetResidencyRevision();
	DrawnOrigin = World.OriginLocation;
}

void UAcTerrainHighlightDomain::Clear()
{
	if (bDrawn && Mesh)
	{
		Mesh->ClearAllMeshSections();
	}
	DrawnBlocks.Reset();
	bDrawn = false;
}

void UAcTerrainHighlightDomain::VisitTriangles(int32 MaxBlockDistance,
	TFunctionRef<void(TConstArrayView<FVector> Corners, const FColor& Color, const FRange& Range)> Visitor) const
{
	if (!bDrawn)
	{
		return;
	}
	for (const FDrawnBlock& Drawn : DrawnBlocks)
	{
		if (Drawn.Distance > MaxBlockDistance)
		{
			continue;
		}
		if (!Drawn.SlopeCorners.IsEmpty())
		{
			Visitor(Drawn.SlopeCorners, DrawnSlopeTint, HighlightRange);
		}
		if (!Drawn.WaterCorners.IsEmpty())
		{
			Visitor(Drawn.WaterCorners, DrawnWaterTint, HighlightRange);
		}
	}
}
