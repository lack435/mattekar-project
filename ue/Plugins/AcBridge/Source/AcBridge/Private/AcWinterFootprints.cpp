#include "AcWinterFootprints.h"

#include "AcBiomeDressingArtifact.h"
#include "AcEffectsDomain.h"
#include "AcSeasonAssets.h"
#include "AcWaterDomain.h"
#include "AcWorldStreamer.h"
#include "Components/DecalComponent.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Math/Float16Color.h"
#include "Util/AcFrameMath.h"

static constexpr int32 GridCells = 128;
static constexpr float GridCellCm = 20.0f;
static constexpr float GridSpanCm = GridCells * GridCellCm;
static constexpr double PrintLifeSeconds = 45.0;
static constexpr double PrintRangeCm = 1150.0;
static constexpr double LateralSoleOffsetCm = 11.0;
// Match AcEffectsFootsteps::StructureClearanceCm so downhill body lag on slopes passes while jumps stay rejected.
static constexpr double MaxPrintAirborneClearanceCm = 45.0;
static constexpr double FallbackBilinearToleranceCm = 32.0;
// Shore ground must clear the waterline by this much, so the wet margin of a bank stays unprinted.
static constexpr float WaterlineClearanceCm = 10.0f;
// Leave two cells around every centre, including the lateral step and anchor snap.
static_assert(PrintRangeCm + LateralSoleOffsetCm + 3 * GridCellCm < GridSpanCm / 2);

bool UAcWinterFootprints::ResolvePrintGround(const UWorld& World, const FVector& SoleAbsoluteCm,
	TFunctionRef<bool(float&)> BilinearFallbackFn, float& OutGroundZ)
{
	bool bTerrain = false;
	if (const TOptional<double> TracedGround =
			UAcEffectsDomain::TraceEnvironmentalContactGround(World, SoleAbsoluteCm, bTerrain);
		TracedGround.IsSet())
	{
		if (!bTerrain)
		{
			return false; // Bridge deck, porch, stairs or building floor, not open snow terrain.
		}
		const double GroundZ = TracedGround.GetValue();
		if (SoleAbsoluteCm.Z - GroundZ > MaxPrintAirborneClearanceCm)
		{
			return false; // Airborne jump/fall above the drawn terrain.
		}
		OutGroundZ = static_cast<float>(GroundZ);
		return true;
	}
	float BilinearGround = 0.0f;
	if (!BilinearFallbackFn(BilinearGround) ||
		FMath::Abs(SoleAbsoluteCm.Z - BilinearGround) > FallbackBilinearToleranceCm)
	{
		return false;
	}
	OutGroundZ = BilinearGround;
	return true;
}

bool UAcWinterFootprints::IsAboveWaterline(float GroundZ, TFunctionRef<bool(float&)> WaterSurfaceFn)
{
	float SurfaceZ = 0.0f;
	return !WaterSurfaceFn(SurfaceZ) || GroundZ - SurfaceZ >= WaterlineClearanceCm;
}

void FAcWinterStride::Advance(const FVector& Start, const FVector& End, float SpeedCmPerSecond,
	TFunctionRef<void(const FVector&, const FVector2D&, bool)> Emit)
{
	const FVector2D Travel(End.X - Start.X, End.Y - Start.Y);
	const double Length = Travel.Size();
	if (Length < 0.01)
	{
		return;
	}
	const FVector2D Direction = Travel / Length;
	const float Step = FMath::GetMappedRangeValueClamped(FVector2D(200, 900), FVector2D(70, 155), SpeedCmPerSecond);
	// Carry distance across frames, including a speed change without stepping backwards.
	double Along = FMath::Max(0.0f, Step - DistanceCm);
	while (Along <= Length)
	{
		Emit(FMath::Lerp(Start, End, Along / Length), Direction, bRight);
		bRight = !bRight;
		Along += Step;
	}
	DistanceCm = static_cast<float>(Length + Step - Along);
}

void UAcWinterFootprints::Clear()
{
	if (Projection)
	{
		Projection->DestroyComponent();
		Projection = nullptr;
	}
	Material = nullptr;
	Grid = nullptr;
	Strides.Reset();
	Grass.Reset();
	for (FPrint& Print : Prints)
	{
		Print = FPrint{};
	}
	LastUploadSeconds = -1.0;
	Generation = 0;
}

void UAcWinterFootprints::Update(UWorld& World, UAcWorldStreamer& Streamer,
	const FAcEnvironmentContactFrame& Contacts, const FVector& Player, double Seconds, float Winter,
	bool bPlayerInEnvCell, const UAcWaterDomain* Water)
{
	if (Generation && !(Epoch == Contacts.SourceEpoch))
	{
		Clear();
	}
	if (Generation == Contacts.ContactGeneration)
	{
		return;
	}
	if (Generation + 1 != Contacts.ContactGeneration)
	{
		Strides.Reset();
	}
	Generation = Contacts.ContactGeneration;
	Epoch = Contacts.SourceEpoch;

	// ADR 0016 already caps and sorts these sweeps nearest first. Never scan the object mirror.
	int32 Players = 0;
	int32 Creatures = 0;
	TMap<uint32, FAcWinterStride> Active;
	for (const FAcEnvironmentMoverContactV1& Mover : Contacts.Movers)
	{
		const bool bLocal = Mover.MoverClass == EAcEnvironmentMoverClassV1::PlayerBody;
		const bool bCreature = !bLocal && (Mover.SourceObjectId & 0xf0000000u) != 0x50000000u;
		if (!Mover.bHasSweep || (bLocal && (bPlayerInEnvCell || Contacts.PlayerFeet.Num() != 2)) ||
			(!bLocal && (!Mover.bSourceMoving || FVector::DistSquared2D(Player, Mover.EndAbsoluteCm) >
				FMath::Square(bCreature ? 500.0 : 950.0))))
		{
			continue;
		}
		if (!bLocal && (bCreature ? ++Creatures > 2 : ++Players > 4))
		{
			continue;
		}
		FAcWinterStride& Stride = Active.Add(Mover.SourceObjectId, Strides.FindRef(Mover.SourceObjectId));
		Stride.Advance(Mover.StartAbsoluteCm, Mover.EndAbsoluteCm, Mover.VelocityCmPerSecond.Size2D(),
			[&](const FVector& Center, const FVector2D& Forward, bool bRight)
			{
				const float Side = bRight ? 1.0f : -1.0f;
				const FVector SoleCenter = Center + FVector(-Forward.Y, Forward.X, 0.0) * (LateralSoleOffsetCm * Side);
				if (Streamer.IsInAnyEnvCell(SoleCenter - FVector(World.OriginLocation)))
				{
					return; // Never lay snow footprints inside any building or EnvCell (#8228).
				}
				float Ground = 0.0f;
				if (!ResolvePrintGround(World, SoleCenter,
					[&Streamer, &SoleCenter](float& OutHeight)
					{
						return Streamer.GetTerrainHeightAtAcCm(SoleCenter.X, -SoleCenter.Y, OutHeight);
					}, Ground))
				{
					return; // No airborne, bridge or elevated floor contacts.
				}
				if (!IsAboveWaterline(Ground,
					[&Streamer, Water, &SoleCenter](float& OutSurface)
					{
						// Terrain water corners first, then a dedicated pond tiled over dry terrain corners.
						return Streamer.GetWaterSurfaceHeightAtAcCm(SoleCenter.X, -SoleCenter.Y, OutSurface) ||
							(Water && Water->TryGetCoveredWaterHeight(FVector2D(SoleCenter), OutSurface));
					}))
				{
					return; // Wading, swimming or the water surface itself.
				}
				constexpr double Block = AcUtil::AcLandblockMeters * AcUtil::AcToUe;
				const int32 X = FMath::FloorToInt(SoleCenter.X / Block);
				const int32 Y = FMath::FloorToInt(-SoleCenter.Y / Block);
				const FVector Local((SoleCenter.X - X * Block) / AcUtil::AcToUe,
					(-SoleCenter.Y - Y * Block) / AcUtil::AcToUe, Ground / AcUtil::AcToUe);
				const float Cover = Streamer.SampleWinterGroundCover(X * 256 + Y, Local);
				if (Cover <= 0.05f)
				{
					return;
				}
				const int32 Index = bLocal ? NextLocal : bCreature ? LocalCount + PlayerCount + NextCreature
					: LocalCount + NextPlayer;
				int32& Next = bLocal ? NextLocal : bCreature ? NextCreature : NextPlayer;
				Next = (Next + 1) % (bLocal ? LocalCount : bCreature ? CreatureCount : PlayerCount);
				Prints[Index] = {FVector(Center.X, Center.Y, Ground), Forward, Seconds, Cover, bRight};
			});
	}
	Strides = MoveTemp(Active);
	if (Seconds - LastUploadSeconds >= 0.095)
	{
		LastUploadSeconds = Seconds;
		Upload(World, Player, Seconds, Winter);
	}
}

bool UAcWinterFootprints::EnsureProjection(UWorld& World)
{
	if (Projection)
	{
		return true;
	}
	UMaterialInterface* Parent = LoadObject<UMaterialInterface>(nullptr, AcSeasonAssets::WinterFootprintsMaterial);
	if (!Parent)
	{
		return false;
	}
	Grid = UTexture2D::CreateTransient(2 * GridCells, GridCells, PF_FloatRGBA);
	Grid->SRGB = false;
	Grid->Filter = TF_Nearest;
	Grid->NeverStream = true;
	Grid->UpdateResource();
	Material = UMaterialInstanceDynamic::Create(Parent, this);
	Material->SetTextureParameterValue(TEXT("PrintGrid"), Grid);
	Material->SetScalarParameterValue(TEXT("PrintScale"), 1.0f / GridSpanCm);
	Projection = NewObject<UDecalComponent>(&World, NAME_None, RF_Transient);
	Projection->DecalSize = FVector(600, GridSpanCm * 0.5, GridSpanCm * 0.5);
	Projection->SetWorldRotation(FRotator(-90, 0, 0));
	Projection->SetDecalMaterial(Material);
	Projection->SetFadeScreenSize(0.0f);
	Projection->RegisterComponentWithWorld(&World);
	return true;
}

void UAcWinterFootprints::Upload(UWorld& World, const FVector& Player, double Seconds, float Winter)
{
	// Snap the lookup cells to the world so they stay fixed while the camera moves.
	const FVector Origin = Player.GridSnap(GridCellCm);
	constexpr int32 Width = 2 * GridCells;
	FFloat16Color* Pixels = nullptr;
	Grass.Reset();
	for (int32 Index = 0; Index < Capacity; ++Index)
	{
		const FPrint& Print = Prints[Index];
		const double Age = Seconds - Print.StartSeconds;
		const double Distance = FVector::Dist2D(Print.Center, Player);
		if (Age >= PrintLifeSeconds || Distance >= PrintRangeCm || FMath::Abs(Print.Center.Z - Origin.Z) > 550)
		{
			continue;
		}
		if (!Pixels)
		{
			if (!EnsureProjection(World))
			{
				return;
			}
			Pixels = new FFloat16Color[GridCells * Width];
			FMemory::Memzero(Pixels, GridCells * Width * sizeof(FFloat16Color));
		}
		const float Fade = Print.Cover * (1 - Age / PrintLifeSeconds) *
			FMath::Clamp((PrintRangeCm - Distance) / 180.0, 0.0, 1.0);
		const FVector2D& Forward = Print.Forward;
		const float Side = Print.bRight ? 1.0f : -1.0f;
		const FVector Position = Print.Center - Origin + FVector(-Forward.Y, Forward.X, 0) * (LateralSoleOffsetCm * Side);
		const int32 X = GridCells / 2 + FMath::FloorToInt(Position.X / GridCellCm);
		const int32 Y = GridCells / 2 + FMath::FloorToInt(Position.Y / GridCellCm);
		const bool bCreature = Index >= LocalCount + PlayerCount;
		if (!bCreature)
		{
			FAcBiomeRestingPressV1::FStamp& Press = Grass.AddDefaulted_GetRef();
			Press.Priority = Index < LocalCount ? FAcBiomeRestingPressV1::EPriority::LocalPlayer
				: FAcBiomeRestingPressV1::EPriority::RemotePlayer;
			// Match the offset sole. Biome motion already adds a 20 cm falloff outside the box.
			Press.Footprint.CenterAbsoluteCm = Origin + Position;
			Press.Footprint.HalfExtentCm = FVector2f(15, 7);
			Press.Footprint.YawRadians = FMath::Atan2(Forward.Y, Forward.X);
			Press.Strength01 = FMath::Min(1.0f, Fade * 1.6f) * Winter;
		}
		const FFloat16Color Stamp(FLinearColor(Position.X, Position.Y, Position.Z, Fade));
		const FFloat16Color Axis(FLinearColor(Forward.X, Forward.Y, Side, bCreature ? 1.0f : 0.0f));
		// Each tile references the nearest sole. The shader evaluates its outline at pixel resolution.
		for (int32 Row = Y - 2; Row <= Y + 2; ++Row)
		{
			for (int32 Column = X - 2; Column <= X + 2; ++Column)
			{
				const int32 Cell = Row * Width + Column;
				const FVector2D Middle((Column + 0.5 - GridCells / 2) * GridCellCm,
					(Row + 0.5 - GridCells / 2) * GridCellCm);
				const FFloat16Color& Previous = Pixels[Cell];
				if (Previous.A.GetFloat() > 0 && FVector2D::DistSquared(Middle,
					FVector2D(Previous.R.GetFloat(), Previous.G.GetFloat())) <=
					FVector2D::DistSquared(Middle, FVector2D(Position)))
				{
					continue;
				}
				Pixels[Cell] = Stamp;
				Pixels[Cell + GridCells] = Axis;
			}
		}
	}
	Grass.Sort([&Player](const FAcBiomeRestingPressV1::FStamp& A, const FAcBiomeRestingPressV1::FStamp& B)
	{
		return A.Priority != B.Priority ? A.Priority < B.Priority :
			FVector::DistSquared2D(A.Footprint.CenterAbsoluteCm, Player) <
			FVector::DistSquared2D(B.Footprint.CenterAbsoluteCm, Player);
	});
	if (!Pixels)
	{
		if (Projection)
		{
			Projection->SetVisibility(false);
		}
		return;
	}
	FUpdateTextureRegion2D* Region = new FUpdateTextureRegion2D(0, 0, 0, 0, Width, GridCells);
	Grid->UpdateTextureRegions(0, 1, Region, Width * sizeof(FFloat16Color), sizeof(FFloat16Color),
		reinterpret_cast<uint8*>(Pixels), [](uint8* Data, const FUpdateTextureRegion2D* Regions)
		{
			delete[] reinterpret_cast<FFloat16Color*>(Data);
			delete Regions;
		});
	// Publish the origin with every grid, including the first upload after an epoch change.
	Material->SetVectorParameterValue(TEXT("PrintAnchor"), FLinearColor(Origin.X, Origin.Y, Origin.Z));
	Projection->SetWorldLocation(Origin - FVector(World.OriginLocation));
	Projection->SetVisibility(true);
}

void UAcWinterFootprints::AddGrassPresses(TArray<FAcBiomeRestingPressV1::FStamp>& Presses) const
{
	// Live contacts and dropped objects always keep their slots, even in a crowd.
	const int32 Count = FMath::Min3(Grass.Num(), 16, FAcBiomeRestingPressV1::MaxShaderStamps - Presses.Num());
	if (Count > 0)
	{
		Presses.Append(Grass.GetData(), Count);
	}
}
