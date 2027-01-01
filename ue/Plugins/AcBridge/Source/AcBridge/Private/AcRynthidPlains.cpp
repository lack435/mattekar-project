#include "AcRynthidPlains.h"

#include "AcDungeonAmbientChannels.h"
#include "AcRuntimeRigidAnimation.h"
#include "AcSetupPartTable.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerTypes.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Math/RotationMatrix.h"
#include "Util/AcFrameMath.h"
#include "Util/AcMeshCollision.h"

static TAutoConsoleVariable<int32> RynthidTrial(
	TEXT("ac.RynthidTrial"), 0, TEXT("Try the reworked Rynthid Infested Plains on the next world load."));

static constexpr const TCHAR* TrialRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/RynthidPlains/");
static constexpr uint32 TrialBlock = 0x2C31;

static UStaticMesh* LoadPiece(const TCHAR* Name)
{
	return LoadObject<UStaticMesh>(nullptr, *FString::Printf(
		TEXT("%srynthid-%s/StaticMeshes/rynthid-%s.rynthid-%s"), TrialRoot, Name, Name, Name), nullptr, LOAD_NoWarn | LOAD_Quiet);
}

/** The original model, or the Setup that is nothing but that model, and the piece that stands in for it. */
static const TCHAR* FindPiece(uint32 ModelId)
{
	switch (ModelId)
	{
	case 0x01004D1D: return TEXT("tuft-1d");
	case 0x01004D20: return TEXT("burst-20");
	case 0x01004D22: return TEXT("tuft-22");
	case 0x01004D26: return TEXT("burst-26");
	case 0x01004D2E: return TEXT("fan-2e");
	case 0x01004D2F: return TEXT("fan-2f");
	case 0x01004D30: return TEXT("tuft-30");
	case 0x01004D31: return TEXT("tuft-31");
	case 0x01004D33: return TEXT("rim-33");
	case 0x01004D34: return TEXT("rim-34");
	case 0x01004D35: return TEXT("rim-35");
	case 0x01004D36: return TEXT("spur-36");
	case 0x01004D37: return TEXT("spur-37");
	case 0x01004D38: return TEXT("spur-38");
	case 0x01004D39: return TEXT("spur-39");
	case 0x01004D3A: return TEXT("horn-edge");
	case 0x01004D3B: return TEXT("cone-3b");
	case 0x01004D3C: return TEXT("ramp-3c");
	case 0x02001BF0: return TEXT("floor-3d");
	default: return nullptr;
	}
}

bool AcRynthidPlains::IsTrialBlock(uint32 LandblockWord)
{
	return LandblockWord == TrialBlock && RynthidTrial.GetValueOnGameThread() != 0;
}

static const TCHAR* PlacedPiece(const UAcWorldStreamer& Streamer, uint32 LandblockWord, const FAcScenePlacement& Placement)
{
	if (Placement.ModelId == 0x01004D3A)
	{
		const double EastCm = (((LandblockWord >> 8) & 0xFF) * 192.0 + Placement.AcPos.X) * 100.0;
		const double NorthCm = ((LandblockWord & 0xFF) * 192.0 + Placement.AcPos.Y) * 100.0;
		float GroundCm = 0.0f;
		if (Streamer.GetTerrainHeightAtAcCm(EastCm, NorthCm, GroundCm) && FMath::Abs(GroundCm - Placement.AcPos.Z * 100.0) < 80.0)
		{
			// The two roots are handed. The glass slopes into the soil on the outside of each turn.
			return Placement.AcRot.GetAxisX().Y > 0.0 ? TEXT("horn-a") : TEXT("horn-b");
		}
	}
	return FindPiece(Placement.ModelId);
}

static void DrawPiece(UAcWorldStreamer& Streamer, UStaticMeshComponent& Source, UStaticMesh& Mesh, const FTransform& Frame)
{
	UStaticMeshComponent* Part = NewObject<UStaticMeshComponent>(Source.GetOwner());
	Part->SetupAttachment(&Source);
	Part->SetMobility(Source.Mobility);
	Part->SetRelativeTransform(Frame);
	Part->SetStaticMesh(&Mesh);
	Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Part->SetGenerateOverlapEvents(false);
	Part->SetCanEverAffectNavigation(false);
	Part->ComponentTags.Add(AcUtil::NoCameraCollisionTag);
	Part->LightingChannels = Source.LightingChannels;
	AcDungeonAmbientChannels::SelectPropIfAuthored(*Part, Mesh);
	Part->bCastShadowAsTwoSided = Source.bCastShadowAsTwoSided;
	Part->RegisterComponent();
	Streamer.ShareStaticSurfaceWeather(Source, *Part);
}

bool AcRynthidPlains::TryPresent(UAcWorldStreamer& Streamer, uint32 LandblockWord,
	const FAcScenePlacement& Placement, UStaticMeshComponent& Source)
{
	if (Placement.ModelId == 0x02001BEE || Placement.ModelId == 0x02001BE6)
	{
		// The two platform cones and three bursts share parts with other Setups.
		// Resolve the complete group before retiring the merged draw.
		const FAcRuntimeRigidRigData* Table = AcSetupPartTable::Find(Placement.ModelId);
		if (!Table || Table->Parts.IsEmpty())
		{
			return false;
		}
		TArray<UStaticMesh*, TInlineAllocator<16>> Meshes;
		for (const FAcRuntimeRigidPart& Part : Table->Parts)
		{
			const TCHAR* Name = FindPiece(Part.GfxId);
			UStaticMesh* Mesh = Name ? LoadPiece(Name) : nullptr;
			if (!Mesh)
			{
				return false;
			}
			Meshes.Add(Mesh);
		}
		for (int32 Index = 0; Index < Meshes.Num(); ++Index)
		{
			DrawPiece(Streamer, Source, *Meshes[Index], AcSetupPartTable::PartTransform(Table->Parts[Index]));
		}
	}
	else
	{
		const TCHAR* Name = PlacedPiece(Streamer, LandblockWord, Placement);
		UStaticMesh* Mesh = Name ? LoadPiece(Name) : nullptr;
		if (!Mesh)
		{
			return false;
		}
		DrawPiece(Streamer, Source, *Mesh, FTransform::Identity);
	}
	// Keep the original body for weather and camera queries, just as for a split Setup.
	Source.SetVisibility(false);
	Source.ComponentTags.AddUnique(AcUtil::CameraProxyTag);
	return true;
}

namespace
{
	struct FCrust
	{
		const TCHAR* Piece = nullptr;
		double East = 0.0;
		double North = 0.0;
		double Turn = 0.0;
		double Size = 1.0;
	};
}

/** Metres within 0x2C31, turn in degrees. Gathered where the horns, the ramp's foot and the great crystals broke the soil. */
static constexpr FCrust Crusts[] =
{
	{ TEXT("ash-a"), 186.41, 127.28, -82.0, 1.0 },
	{ TEXT("ash-b"), 171.8, 112.6, 20.0, 1.0 }, { TEXT("ash-a"), 175.4, 111.9, 140.0, .9 }, { TEXT("ash-c"), 174.9, 109.2, 75.0, 1.0 },
	{ TEXT("ash-a"), 171.5, 103.6, 250.0, 1.05 }, { TEXT("ash-c"), 173.7, 105.4, 10.0, 1.1 },
	{ TEXT("ash-c"), 173.4, 107.6, 200.0, .8 },
	{ TEXT("crust-c"), 179.6, 117.4, 160.0, .9 },
};

void AcRynthidPlains::DressGround(UAcWorldStreamer& Streamer, uint32 LandblockWord, TArray<TWeakObjectPtr<AActor>>& OutActors)
{
	UWorld* World = Streamer.GetWorld();
	if (!World)
	{
		return;
	}
	for (const FCrust& Crust : Crusts)
	{
		UStaticMesh* Mesh = LoadPiece(Crust.Piece);
		const double East = ((LandblockWord >> 8) & 0xFF) * 192.0 + Crust.East;
		const double North = (LandblockWord & 0xFF) * 192.0 + Crust.North;
		constexpr double Reach = 1.2;
		float Middle = 0.0f;
		float West = 0.0f;
		float Eastward = 0.0f;
		float South = 0.0f;
		float Northward = 0.0f;
		if (!Mesh || !Streamer.GetTerrainHeightAtAcCm(East * 100.0, North * 100.0, Middle) ||
			!Streamer.GetTerrainHeightAtAcCm((East - Reach) * 100.0, North * 100.0, West) ||
			!Streamer.GetTerrainHeightAtAcCm((East + Reach) * 100.0, North * 100.0, Eastward) ||
			!Streamer.GetTerrainHeightAtAcCm(East * 100.0, (North - Reach) * 100.0, South) ||
			!Streamer.GetTerrainHeightAtAcCm(East * 100.0, (North + Reach) * 100.0, Northward))
		{
			continue;
		}
		// The mirrored axis: north is -Y in the scene.
		const FVector Normal = FVector(West - Eastward, Northward - South, 2.0 * Reach * 100.0).GetSafeNormal();
		const FQuat Rotation = FRotationMatrix::MakeFromZX(Normal, FRotator(0.0, Crust.Turn, 0.0).Vector()).ToQuat();
		const FTransform Transform(Rotation, AcUtil::AcWorldToUe(FVector(East, North, Middle / 100.0), World), FVector(Crust.Size));
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		AActor* Actor = World->SpawnActor<AActor>(AActor::StaticClass(), Transform, Params);
		if (!Actor)
		{
			continue;
		}
		UStaticMeshComponent* Part = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Part);
		Actor->SetActorTransform(Transform);
		Part->SetMobility(EComponentMobility::Static);
		Part->SetStaticMesh(Mesh);
		Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Part->SetCanEverAffectNavigation(false);
		Part->ComponentTags.Add(AcUtil::NoCameraCollisionTag);
		AcDungeonAmbientChannels::SelectPropIfAuthored(*Part, *Mesh);
		Streamer.ApplySurfaceWeatherMaterials(Part, LandblockWord);
		Part->RegisterComponent();
		OutActors.Add(Actor);
	}
}
