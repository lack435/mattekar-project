#include "AcVegetationWind.h"
#include "AcBridgeLog.h"
#include "AcSeasonAssets.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "MaterialShared.h"
#include "Misc/PackageName.h"
#include "SceneInterface.h"
#include "StaticMeshResources.h"
#include "UnrealEngine.h"
#include "UObject/UObjectIterator.h"
#include "Util/AcWindWake.h"

namespace AcVegetationWind
{
// Beyond 150 m a crown's sway is not readable. Virtual shadow maps apply the instance distance
// per clipmap level, shifted by r.Shadow.Virtual.Clipmap.WPODisableDistance.LodBias
// (DefaultEngine.ini, issue #1596), so shadows stop swaying much closer than the crowns do.
static TAutoConsoleVariable<float> CVarTreeWindRadius(
	TEXT("ac.vegetation.TreeWindRadiusM"), 150.0f,
	TEXT("Radius in metres within which tree crowns sway. 0 disables tree wind. Applies live."),
	ECVF_Scalability);
// Hill fern (0.02) is the only authored strength under this; the weakest visible sway is 0.08.
static constexpr float MinimumVisibleMotionStrength = 0.05f;

static TAutoConsoleVariable<float> CVarGroundCoverWindRadius(
	TEXT("ac.vegetation.GroundCoverWindRadiusM"), 80.0f,
	TEXT("Radius in metres within which grass, ferns, shrubs and other ground cover sway. ")
	TEXT("0 = no ground-cover wind; -1 = the pre-#1604 baseline (ground cover sways to its draw ")
	TEXT("distance and trees keep only their per-instance 150 m range). Applies live. 80 was ")
	TEXT("judged live in Holtburg on 2026-09-24."), ECVF_Scalability);

// A crown this tall reads as a tree whatever its family or name. Nothing authored as ground cover comes
// near it (giant mushrooms, the tallest, are 7.9 m), while small trees start at about 4 m, so below it
// only the family or the name can say "tree".
static constexpr double TreeHeightCm = 800.0;

struct FWindFamily
{
	const TCHAR* Root = nullptr;
	/** Every mesh in the family is a tree, however short (the 5 m desert thicket, the 7.9 m wind broadleaf). */
	bool bTrees = false;
};

// The authored WorldArt setup families whose wind this budget owns. Regional kits and dressing placed by
// their own streams budget their wind there, and Winter's bare trees swap onto components tracked here.
// Mattekar.SurfaceResponse.VegetationWindCoverage checks both biome motion and hanging cloth.
static const FWindFamily WindFamilies[] = {
	{TEXT("/Game/Mattekar/Rendition/WorldArt/RailFurnishings/wind-")},
	{TEXT("/Game/Mattekar/Rendition/WorldArt/SilkWebs/")},
	{TEXT("/Game/Mattekar/Rendition/WorldArt/SceneryAssemblies/ivy-shaft/")},
	{TEXT("/Game/Mattekar/Rendition/WorldArt/SceneryAssemblies/azure-chain-lamp/")},
	{TEXT("/Game/Mattekar/Rendition/WorldArt/SceneryAssemblies/bound-monument/")},
	{TEXT("/Game/Mattekar/Rendition/WorldArt/TemperateCorner/")},
	{TEXT("/Game/Mattekar/Rendition/WorldArt/BankPlants/")},
	{TEXT("/Game/Mattekar/Rendition/WorldArt/DesertPans/SM_DesertCushion_")},
	{TEXT("/Game/Mattekar/Rendition/WorldArt/DesertPans/SM_DesertSucculent_")},
	{TEXT("/Game/Mattekar/Rendition/WorldArt/CloudScenery/Plants/")},
	{TEXT("/Game/Mattekar/Rendition/WorldArt/SpottedFans/Plants/")},
	{TEXT("/Game/Mattekar/Rendition/WorldArt/MossBlooms/Plants/")},
	{TEXT("/Game/Mattekar/Rendition/WorldArt/MarshRushes/Plants/")},
	{TEXT("/Game/Mattekar/Rendition/WorldArt/MarshParasols/Plants/")},
	{TEXT("/Game/Mattekar/Rendition/WorldArt/MarshSnags/Plants/")},
	{TEXT("/Game/Mattekar/Rendition/WorldArt/FlowerStalks/Plants/")},
	{TEXT("/Game/Mattekar/Rendition/WorldArt/AcademyFern/")},
	{TEXT("/Game/Mattekar/Rendition/WorldArt/UprightFern/")},
	{TEXT("/Game/Mattekar/Rendition/WorldArt/BeachPalm/"), true},
	{TEXT("/Game/Mattekar/Rendition/WorldArt/VolcanicLichenConifer/"), true},
	{TEXT("/Game/Mattekar/Rendition/WorldArt/TemperateBroadleaf/"), true},
	{TEXT("/Game/Mattekar/Rendition/WorldArt/TallForks/"), true},
	{TEXT("/Game/Mattekar/Rendition/WorldArt/JungleCanopy/"), true},
	{TEXT("/Game/Mattekar/Rendition/WorldArt/RedGiants/"), true},
	{TEXT("/Game/Mattekar/Rendition/WorldArt/SnowTrees/"), true},
	{TEXT("/Game/Mattekar/Rendition/WorldArt/GiantFlowers/"), true},
	{TEXT("/Game/Mattekar/Rendition/WorldArt/CandethKeep/ThreeMakersTree/"), true},
	{TEXT("/Game/Mattekar/Rendition/WorldArt/TemperateWind/"), true},
	{TEXT("/Game/Mattekar/Rendition/WorldArt/DesertShrubs/"), true},
};

static const FWindFamily* FindWindFamily(const FString& MeshPath)
{
	for (const FWindFamily& Family : WindFamilies)
	{
		if (MeshPath.StartsWith(Family.Root))
		{
			return &Family;
		}
	}
	return nullptr;
}

static bool IsNamedTree(const FString& Name)
{
	TArray<FString> Words;
	Name.ParseIntoArray(Words, TEXT("-"));
	return Words.Contains(TEXT("tree")) || Words.Contains(TEXT("fir")) || Words.Contains(TEXT("sapling"));
}

bool IsHangingCloth(const FString& MeshPath)
{
	return MeshPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/TornHangings/")) ||
		MeshPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/AcademyBanner/")) ||
		MeshPath.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Coverings/scarlet-panel/"));
}

bool IsWindFamily(const FString& MeshPath)
{
	return MeshPath == AcSeasonAssets::AppleBlossomMesh || FindWindFamily(MeshPath) != nullptr || IsHangingCloth(MeshPath);
}

EClass ClassifyWorldArt(const FString& MeshPath, double MeshHeightCm)
{
	const FWindFamily* Family = FindWindFamily(MeshPath);
	const FString Name = FPackageName::ObjectPathToObjectName(MeshPath);
	// The fitted blossom shares its apple's ground-cover wind radius and seasonal shadow refresh.
	if (MeshPath == AcSeasonAssets::AppleBlossomMesh || (Family && Name == TEXT("yaraq-apple-tree")) ||
		(!Family && IsHangingCloth(MeshPath)))
	{
		return EClass::GroundCover;
	}
	if (!Family)
	{
		return EClass::None;
	}
	return Family->bTrees || MeshHeightCm >= TreeHeightCm || IsNamedTree(Name) ? EClass::Tree : EClass::GroundCover;
}

double AuthoredHeightCm(const UStaticMesh& Mesh)
{
	// The mesh's own bounds, before any bounds extension the wind asks for.
	const FStaticMeshRenderData* RenderData = Mesh.GetRenderData();
	const FBoxSphereBounds Bounds = RenderData ? RenderData->Bounds : Mesh.GetBounds();
	return Bounds.BoxExtent.Z * 2.0;
}

EClass ClassifyWorldArt(const UStaticMesh& Mesh)
{
	const FString Path = Mesh.GetPathName();
	return IsWindFamily(Path) ? ClassifyWorldArt(Path, AuthoredHeightCm(Mesh)) : EClass::None;
}

bool HasVisibleMotion(float MotionStrength)
{
	return MotionStrength >= MinimumVisibleMotionStrength;
}

float GroundCoverRadiusCm()
{
	return CVarGroundCoverWindRadius.GetValueOnGameThread() * 100.0f;
}

float TreeRadiusCm()
{
	return FMath::Max(0.0f, CVarTreeWindRadius.GetValueOnGameThread()) * 100.0f;
}

FSetting Resolve(EClass Class, bool bVisibleMotion, float TreeRadius, float GroundCoverRadius, double BoundsDistanceCm,
	bool bEvaluating, bool bWinterPose)
{
	if (Class == EClass::None)
	{
		return FSetting{};
	}
	if (GroundCoverRadius < 0.0f)
	{
		if (bWinterPose && Class == EClass::Tree)
		{
			// The legacy baseline limits trees to 150 m even with unlimited ground cover.
			const double OnRadiusCm = 15000.0 + (bEvaluating ? HysteresisCm : 0.0);
			return FSetting{true, 0, 15000.0f, BoundsDistanceCm < OnRadiusCm};
		}
		return FSetting{true, Class == EClass::Tree ? 15000 : 0};
	}
	const float RadiusCm = Class == EClass::Tree ? TreeRadius
		: (bVisibleMotion ? GroundCoverRadius : 0.0f);
	// Keep burial and branch lift independent of motion. MF_AcBiomeMotion
	// fades sway at the class radius even when UE must evaluate the pose.
	// Beyond the sway radius the offset is a static Winter pose, so stop writing
	// per-frame velocity and invalidating cached shadow pages.
	if (bWinterPose)
	{
		const double OnRadiusCm = RadiusCm + (bEvaluating ? HysteresisCm : 0.0);
		const bool bSwaying = RadiusCm > 0.0f && BoundsDistanceCm < OnRadiusCm;
		return FSetting{true, 0, RadiusCm > 0.0f ? RadiusCm : -1.0f, bSwaying};
	}
	if (RadiusCm <= 0.0f)
	{
		return FSetting{false, 0};
	}
	// Never 0 here: UE reads a zero disable distance as "no limit".
	const int32 DisableDistanceCm = FMath::Max(1, FMath::RoundToInt(RadiusCm));
	const double OnRadiusCm = RadiusCm + (bEvaluating ? HysteresisCm : 0.0);
	return FSetting{BoundsDistanceCm < OnRadiusCm, DisableDistanceCm};
}

FSetting ResolveRegional(int32 CutoffCm, float EngineScale, bool bWinterBurial,
	double BoundsDistanceCm, bool bEvaluating)
{
	if (!bWinterBurial)
	{
		return FSetting{true, CutoffCm};
	}
	const float SwayRadiusCm = CutoffCm * EngineScale;
	const double OnRadiusCm = SwayRadiusCm + (bEvaluating ? HysteresisCm : 0.0);
	const bool bSwaying = SwayRadiusCm > 0.0f && BoundsDistanceCm < OnRadiusCm;
	return FSetting{true, 0, SwayRadiusCm > 0.0f ? SwayRadiusCm : -1.0f, bSwaying};
}

float EngineDistanceScale()
{
	// The engine clamps it only to zero, so any positive scale is real and must be undone exactly.
	const float Scale = GetCachedScalabilityCVars().ViewDistanceScale;
	return FMath::IsFinite(Scale) ? FMath::Max(Scale, 0.0f) : 1.0f;
}

int32 EngineDisableDistance(int32 DisableDistanceCm, float EngineScale)
{
	// A zero scale leaves no distance to undo: whatever is set, the engine multiplies it to nothing.
	if (DisableDistanceCm <= 0 || !(EngineScale > 0.0f))
	{
		return DisableDistanceCm;
	}
	// Never 0 (no limit), and well inside int32 however small the scale.
	return FMath::Max(1, static_cast<int32>(FMath::Min(FMath::RoundToDouble(DisableDistanceCm / EngineScale), 1.0e9)));
}

// MF_AcBiomeMotion's camera fade starts at this share of the disable distance.
static constexpr double WakeFadeStart = 0.55;
// A wake reaches a plant this far above or below its path as if level with it (AC_WIND_WAKE_LOW_CM).
static constexpr double WakeLowCm = 200.0;

// Clip Start..End to Box: false when it misses, else the stretch's share inside it, OutFirst..OutLast (0 to 1).
static bool ClipToBox(const FBox& Box, const FVector& Start, const FVector& End, double& OutFirst, double& OutLast)
{
	OutFirst = 0.0;
	OutLast = 1.0;
	const FVector Path = End - Start;
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		if (FMath::Abs(Path[Axis]) < UE_SMALL_NUMBER)
		{
			if (Start[Axis] < Box.Min[Axis] || Start[Axis] > Box.Max[Axis])
			{
				return false;
			}
			continue;
		}
		double Near = (Box.Min[Axis] - Start[Axis]) / Path[Axis];
		double Far = (Box.Max[Axis] - Start[Axis]) / Path[Axis];
		if (Near > Far)
		{
			Swap(Near, Far);
		}
		OutFirst = FMath::Max(OutFirst, Near);
		OutLast = FMath::Min(OutLast, Far);
		if (OutFirst > OutLast)
		{
			return false;
		}
	}
	return true;
}

bool IsNearWakes(const FBox2D& Bounds, const AcWindWake::FState& Wakes)
{
	const FVector2D Center(FMath::Clamp(Wakes.BoundsCenter.X, Bounds.Min.X, Bounds.Max.X),
		FMath::Clamp(Wakes.BoundsCenter.Y, Bounds.Min.Y, Bounds.Max.Y));
	return FVector2D::DistSquared(Center, Wakes.BoundsCenter) <= FMath::Square(static_cast<double>(Wakes.BoundsRadius));
}

float WakeRadiusCm(const FBox& Bounds, const FVector& Camera, const AcWindWake::FState& Wakes)
{
	if (!Bounds.IsValid || Wakes.Slots.IsEmpty() || Camera.ContainsNaN())
	{
		return 0.0f;
	}
	if (!IsNearWakes(FBox2D(FVector2D(Bounds.Min), FVector2D(Bounds.Max)), Wakes))
	{
		return 0.0f;
	}
	double Needed = 0.0;
	for (const AcWindWake::FSlot& Slot : Wakes.Slots)
	{
		if (!(Slot.Strength > 0.0f) || !(Slot.ReachCm > 0.0f))
		{
			continue;
		}
		// The bounds grown by the wake's reach (and, upright, the height it ignores): the stretch inside them is
		// what stirs this component's plants.
		const FBox Reach = Bounds.ExpandBy(FVector(Slot.ReachCm, Slot.ReachCm, Slot.ReachCm + WakeLowCm));
		double First = 0.0;
		double Last = 0.0;
		if (!ClipToBox(Reach, Slot.Start, Slot.End, First, Last))
		{
			continue;
		}
		// A stirred plant stands within the reach of the stretch and up to WakeLowCm above or below it: the camera
		// may be on the other side.
		const FVector Path = Slot.End - Slot.Start;
		const double Farthest = FMath::Max(FVector::Dist(Camera, Slot.Start + Path * First),
			FVector::Dist(Camera, Slot.Start + Path * Last)) + Slot.ReachCm + WakeLowCm;
		Needed = FMath::Max(Needed, Farthest / WakeFadeStart);
	}
	return static_cast<float>(FMath::Min(Needed, static_cast<double>(WakeRadiusLimitCm)));
}

// ---- ac.WindCensus -----------------------------------------------------------------------------

struct FCensusRow
{
	FString Material;
	int32 Components = 0;
	int32 EvaluatingComponents = 0;
	int32 VelocityComponents = 0;
	int64 Instances = 0;
	int64 AnimatedInstances = 0;
	int64 AnimatedNear = 0;
	int64 AnimatedVertices = 0;
	int32 Vertices = 0;
	int32 RadiusMeters = -1;
	bool bShadow = false;
};

static const UMaterialInterface* FindWorldPositionOffsetMaterial(const UStaticMeshComponent& Mesh,
	EShaderPlatform Platform)
{
	for (int32 Slot = 0; Slot < Mesh.GetNumMaterials(); ++Slot)
	{
		if (const UMaterialInterface* Material = Mesh.GetMaterial(Slot))
		{
			if (Material->GetRelevance_Concurrent(Platform).bUsesWorldPositionOffset)
			{
				return Material;
			}
		}
	}
	return nullptr;
}

static void RunWindCensus(const TArray<FString>& Args, UWorld* World)
{
	if (!World)
	{
		return;
	}
	const APlayerController* Controller = World->GetFirstPlayerController();
	if (!Controller || !Controller->PlayerCameraManager)
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("[wind] census needs a player camera (PIE or game)"));
		return;
	}
	const FVector Camera = Controller->PlayerCameraManager->GetCameraLocation();
	const double NearCm = (Args.Num() > 0 ? FCString::Atod(*Args[0]) : 50.0) * 100.0;
	const EShaderPlatform Platform = World->Scene ? World->Scene->GetShaderPlatform() : GMaxRHIShaderPlatform;
	TMap<FString, FCensusRow> Rows;
	for (TObjectIterator<UStaticMeshComponent> It; It; ++It)
	{
		const UStaticMeshComponent* Mesh = *It;
		const UStaticMesh* Asset = Mesh->GetStaticMesh();
		const AActor* Owner = Mesh->GetOwner();
		if (Mesh->GetWorld() != World || !Mesh->IsRegistered() || !Mesh->IsVisible() || !Asset ||
			(Owner && Owner->IsHidden()))
		{
			continue;
		}
		const UMaterialInterface* WindMaterial = FindWorldPositionOffsetMaterial(*Mesh, Platform);
		if (!WindMaterial)
		{
			continue;
		}
		FCensusRow& Row = Rows.FindOrAdd(Asset->GetName());
		if (const UMaterial* Base = WindMaterial->GetMaterial_Concurrent())
		{
			Row.Material = Base->GetName();
		}
		const FStaticMeshRenderData* RenderData = Asset->GetRenderData();
		Row.Vertices = RenderData && RenderData->LODResources.Num() > 0
			? RenderData->LODResources[0].GetNumVertices() : 0;
		Row.bShadow |= Mesh->CastShadow;
		// Cull distance bounds wind for anything drawn at all; 0 means the component has none. The engine scales the
		// disable distance by the view distance before the GPU sees it, so that is where the wind ends.
		double RadiusCm = Mesh->bEvaluateWorldPositionOffset
			? static_cast<double>(Mesh->WorldPositionOffsetDisableDistance) * EngineDistanceScale() : 0.0;
		if (Mesh->bEvaluateWorldPositionOffset && RadiusCm <= 0.0)
		{
			RadiusCm = TNumericLimits<double>::Max();
		}
		if (Mesh->bEvaluateWorldPositionOffset)
		{
			Row.RadiusMeters = RadiusCm == TNumericLimits<double>::Max()
				? -1 : FMath::RoundToInt(RadiusCm / 100.0);
			++Row.EvaluatingComponents;
			Row.VelocityComponents += Mesh->bWorldPositionOffsetWritesVelocity ? 1 : 0;
		}
		else if (Row.EvaluatingComponents == 0)
		{
			Row.RadiusMeters = 0;
		}
		++Row.Components;
		const auto Count = [&Row, &Camera, RadiusCm, NearCm](const FVector& Location, double CullCm)
		{
			++Row.Instances;
			const double Distance = FVector::Distance(Camera, Location);
			if (Distance < RadiusCm && (CullCm <= 0.0 || Distance < CullCm))
			{
				++Row.AnimatedInstances;
				Row.AnimatedVertices += Row.Vertices;
				Row.AnimatedNear += Distance < NearCm ? 1 : 0;
			}
		};
		if (const UInstancedStaticMeshComponent* Instanced = Cast<UInstancedStaticMeshComponent>(Mesh))
		{
			int32 StartCull = 0;
			int32 EndCull = 0;
			Instanced->GetCullDistances(StartCull, EndCull);
			for (int32 Index = 0; Index < Instanced->GetInstanceCount(); ++Index)
			{
				FTransform Transform;
				if (Instanced->GetInstanceTransform(Index, Transform, true))
				{
					Count(Transform.GetLocation(), EndCull);
				}
			}
		}
		else
		{
			Count(Mesh->GetComponentLocation(), Mesh->CachedMaxDrawDistance);
		}
	}
	Rows.ValueStableSort([](const FCensusRow& A, const FCensusRow& B)
	{
		return A.AnimatedVertices > B.AnimatedVertices;
	});
	int64 TotalAnimated = 0;
	int64 TotalVertices = 0;
	UE_LOG(LogAcWorldStream, Log,
		TEXT("[wind] census at %s: mesh | base material | comps (evaluating WPO, writing velocity) | instances | animated | animated<%.0fm | LOD0 verts | animated verts (LOD0 bound) | wind radius m (-1 unlimited, 0 off) | shadow"),
		*Camera.ToCompactString(), NearCm / 100.0);
	for (const TPair<FString, FCensusRow>& Pair : Rows)
	{
		const FCensusRow& Row = Pair.Value;
		TotalAnimated += Row.AnimatedInstances;
		TotalVertices += Row.AnimatedVertices;
		UE_LOG(LogAcWorldStream, Log, TEXT("[wind] %s | %s | %d (%d, %d) | %lld | %lld | %lld | %d | %lld | %d | %d"),
			*Pair.Key, *Row.Material, Row.Components, Row.EvaluatingComponents, Row.VelocityComponents, Row.Instances, Row.AnimatedInstances, Row.AnimatedNear,
			Row.Vertices, Row.AnimatedVertices, Row.RadiusMeters, Row.bShadow ? 1 : 0);
	}
	UE_LOG(LogAcWorldStream, Log, TEXT("[wind] census total: %d meshes, %lld animated instances, %lld animated vertices"),
		Rows.Num(), TotalAnimated, TotalVertices);
}

static FAutoConsoleCommandWithWorldAndArgs WindCensusCommand(
	TEXT("ac.WindCensus"),
	TEXT("Logs every visible WPO mesh around the player camera: instances, instances within the wind ")
	TEXT("radius, and their LOD0 vertices. Optional arg: near radius in metres (default 50)."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&RunWindCensus));
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Scalability.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcVegetationWindTest, "Mattekar.WorldArt.VegetationWind",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcVegetationWindTest::RunTest(const FString&)
{
	using namespace AcVegetationWind;
	const auto Corner = [](const TCHAR* Name)
	{
		return FString::Printf(TEXT("/Game/Mattekar/Rendition/WorldArt/TemperateCorner/%s/StaticMeshes/%s.%s"),
			Name, Name, Name);
	};
	// Real meshes, so each class comes from the authored height the game reads.
	const auto Classify = [this](const FString& Path)
	{
		const UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, *Path);
		return TestNotNull(*Path, Mesh) ? ClassifyWorldArt(*Mesh) : EClass::None;
	};
	// #8917: tall TemperateCorner crowns whose names say nothing of trees sway as far as any tree.
	for (const TCHAR* Name : {TEXT("temperate-twin-trunk-broadleaf"), TEXT("temperate-small-twin-broadleaf"),
		TEXT("temperate-marae-broadleaf"), TEXT("temperate-autumn-birch"), TEXT("temperate-swamp-large-green-tree"),
		TEXT("forked-water-tree"), TEXT("temperate-forked-weeping-tree"), TEXT("temperate-forked-weeping-tree-v1")})
	{
		TestTrue(FString::Printf(TEXT("%s uses the canopy wind budget"), Name), Classify(Corner(Name)) == EClass::Tree);
	}
	// #8890 pinned the 42 m spotted crowns to ground cover only because their folder was ground cover.
	const EClass Crown = Classify(TEXT("/Game/Mattekar/Rendition/WorldArt/SpottedFans/Plants/SM_MintCrown.SM_MintCrown"));
	TestTrue(TEXT("giant spotted crowns use the canopy wind budget"), Crown == EClass::Tree);
	TestTrue(TEXT("small broadleaf trees keep the canopy budget below the height rule"),
		Classify(Corner(TEXT("temperate-open-broadleaf-tree"))) == EClass::Tree);
	TestTrue(TEXT("fir"), Classify(Corner(TEXT("temperate-green-fir"))) == EClass::Tree);
	TestTrue(TEXT("any sapling"), Classify(Corner(TEXT("snow-laden-large-sapling"))) == EClass::Tree);
	const EClass GiantShrub = Classify(TEXT(
		"/Game/Mattekar/Rendition/WorldArt/DesertShrubs/giant-desert-shrub/StaticMeshes/giant-desert-shrub.giant-desert-shrub"));
	TestTrue(TEXT("the giant desert thicket uses the canopy wind budget"), GiantShrub == EClass::Tree);
	const EClass GiantFlower = Classify(TEXT(
		"/Game/Mattekar/Rendition/WorldArt/GiantFlowers/giant-ruby/StaticMeshes/giant-ruby.giant-ruby"));
	TestTrue(TEXT("tree-height flower heads use the canopy cutoff"),
		GiantFlower == EClass::Tree && Resolve(GiantFlower, true, 15000.0f, 8000.0f, 10000.0, false).DisableDistanceCm == 15000);
	TestFalse(TEXT("distant giant flowers stop swaying"),
		Resolve(GiantFlower, true, 15000.0f, 8000.0f, 20000.0, true).bEvaluate);
	const FSetting NearShrub = Resolve(GiantShrub, true, 15000.0f, 8000.0f, 1000.0, false);
	TestTrue(TEXT("near giant shrub sways with a finite instance range"),
		NearShrub.bEvaluate && NearShrub.DisableDistanceCm == 15000);
	TestFalse(TEXT("distant giant shrub stops evaluating wind"),
		Resolve(GiantShrub, true, 15000.0f, 8000.0f, 20000.0, true).bEvaluate);

	// Ground cover and flowers stay on the ground-cover budget, the tallest of them included.
	for (const TCHAR* Name : {TEXT("temperate-low-bush"), TEXT("temperate-fern-stones"),
		TEXT("academy-yellow-wildflower"), TEXT("giant-mushroom-parasol")})
	{
		TestTrue(FString::Printf(TEXT("%s uses the ground-cover wind budget"), Name),
			Classify(Corner(Name)) == EClass::GroundCover);
	}
	const EClass Apple = Classify(Corner(TEXT("yaraq-apple-tree")));
	TestTrue(TEXT("the apple keeps its blossom's ground-cover wind budget"),
		Apple == EClass::GroundCover && ClassifyWorldArt(AcSeasonAssets::AppleBlossomMesh, 0.0) == Apple);
	// #8897: the folded Moss blooms were untracked, so they evaluated wind at any distance.
	const EClass Moss = Classify(TEXT("/Game/Mattekar/Rendition/WorldArt/MossBlooms/Plants/SM_MossAmber.SM_MossAmber"));
	TestTrue(TEXT("Moss blooms use the ground-cover wind budget"), Moss == EClass::GroundCover);
	TestFalse(TEXT("Moss blooms stop evaluating beyond the radius"),
		Resolve(Moss, true, 15000.0f, 8000.0f, 9000.0, true).bEvaluate);
	const EClass BankPlant = ClassifyWorldArt(TEXT(
		"/Game/Mattekar/Rendition/WorldArt/BankPlants/bank-turf/StaticMeshes/bank-turf.bank-turf"), 40.0);
	TestTrue(TEXT("bank plants use the short wind budget"), BankPlant == EClass::GroundCover &&
		Resolve(BankPlant, true, 15000.0f, 8000.0f, 1000.0, false).DisableDistanceCm == 8000);
	TestFalse(TEXT("distant bank plants stop swaying"),
		Resolve(BankPlant, true, 15000.0f, 8000.0f, 11000.0, true).bEvaluate);
	const EClass CloudPlant = Classify(TEXT("/Game/Mattekar/Rendition/WorldArt/CloudScenery/Plants/SM_UprightTuft.SM_UprightTuft"));
	TestTrue(TEXT("cloud plants use the ground-cover wind budget"), CloudPlant == EClass::GroundCover);
	TestTrue(TEXT("marsh rushes share the finite ground-cover wind budget"), Classify(TEXT(
		"/Game/Mattekar/Rendition/WorldArt/MarshRushes/Plants/SM_CrimsonRush.SM_CrimsonRush")) == EClass::GroundCover);
	TestTrue(TEXT("marsh parasols use the ground-cover wind budget"), Classify(TEXT(
		"/Game/Mattekar/Rendition/WorldArt/MarshParasols/Plants/SM_MarshParasol.SM_MarshParasol")) == EClass::GroundCover);
	TestTrue(TEXT("the low snag uses its visible height despite its taller collision cylinder"), Classify(TEXT(
		"/Game/Mattekar/Rendition/WorldArt/MarshSnags/Plants/SM_LowWeepingSnag.SM_LowWeepingSnag")) == EClass::GroundCover);
	TestTrue(TEXT("the raised crown reaches the tree wind budget"), Classify(TEXT(
		"/Game/Mattekar/Rendition/WorldArt/MarshSnags/Plants/SM_WeepingSnag.SM_WeepingSnag")) == EClass::Tree);
	const FSetting NearCloudPlant = Resolve(CloudPlant, true, 15000.0f, 8000.0f, 1000.0, false);
	TestTrue(TEXT("cloud plants have a finite instance range"),
		NearCloudPlant.bEvaluate && NearCloudPlant.DisableDistanceCm == 8000);
	TestFalse(TEXT("cloud plants stop evaluating well beyond the radius"),
		Resolve(CloudPlant, true, 15000.0f, 8000.0f, 9000.0, true).bEvaluate);
	const EClass Rosette = Classify(TEXT("/Game/Mattekar/Rendition/WorldArt/SpottedFans/Plants/SM_CoralRosette.SM_CoralRosette"));
	TestTrue(TEXT("spotted rosettes use the ground-cover wind budget"), Rosette == EClass::GroundCover);
	TestTrue(TEXT("near spotted fans have a finite instance range"),
		Resolve(Rosette, true, 15000.0f, 8000.0f, 1000.0, false).DisableDistanceCm == 8000);

	TestTrue(TEXT("cloud rocks remain rigid"),
		Classify(TEXT("/Game/Mattekar/Rendition/WorldArt/CloudScenery/Rocks/SM_DarkMound.SM_DarkMound")) == EClass::None);
	TestTrue(TEXT("a tall mesh outside the wind families stays rigid"), ClassifyWorldArt(TEXT(
		"/Game/Mattekar/Rendition/WorldArt/CloudScenery/Rocks/SM_DarkMound.SM_DarkMound"), 5000.0) == EClass::None);
	TestTrue(TEXT("biome dressing"), ClassifyWorldArt(TEXT(
		"/Game/Mattekar/Rendition/Biome/P2/SM_HoltburgFineGrass.SM_HoltburgFineGrass"), 0.0) == EClass::None);

	TestFalse(TEXT("rigid dressing"), HasVisibleMotion(0.0f));
	TestFalse(TEXT("hill fern"), HasVisibleMotion(0.02f));
	TestTrue(TEXT("spear rosette"), HasVisibleMotion(0.08f));

	const FSetting Near = Resolve(EClass::GroundCover, true, 15000.0f, 6000.0f, 1000.0, false);
	TestTrue(TEXT("near cover sways to the radius"), Near.bEvaluate && Near.DisableDistanceCm == 6000);
	TestFalse(TEXT("cover wholly past the radius stops evaluating"),
		Resolve(EClass::GroundCover, true, 15000.0f, 6000.0f, 6100.0, false).bEvaluate);
	TestTrue(TEXT("hysteresis keeps an evaluating component on just past the edge"),
		Resolve(EClass::GroundCover, true, 15000.0f, 6000.0f, 6100.0, true).bEvaluate);
	TestFalse(TEXT("...but not well past it"), Resolve(EClass::GroundCover, true, 15000.0f, 6000.0f, 7000.0, true).bEvaluate);
	TestFalse(TEXT("still cover never winds"), Resolve(EClass::GroundCover, false, 15000.0f, 6000.0f, 0.0, true).bEvaluate);
	TestFalse(TEXT("zero radius disables"), Resolve(EClass::GroundCover, true, 15000.0f, 0.0f, 0.0, true).bEvaluate);
	const FSetting Buried = Resolve(EClass::GroundCover, true, 15000.0f, 6000.0f, 12000.0, false, true);
	TestTrue(TEXT("Winter shape survives without extending the wind radius or writing velocity"),
		Buried.bEvaluate && Buried.DisableDistanceCm == 0 && Buried.WinterWindRadiusCm == 6000.0f && !Buried.bWritesVelocity);
	const FSetting NearBuried = Resolve(EClass::GroundCover, true, 15000.0f, 6000.0f, 1000.0, false, true);
	TestTrue(TEXT("near buried cover still writes velocity while swaying"),
		NearBuried.bEvaluate && NearBuried.bWritesVelocity);
	TestTrue(TEXT("winter sway hysteresis holds velocity just past the edge"),
		Resolve(EClass::GroundCover, true, 15000.0f, 6000.0f, 6100.0, true, true).bWritesVelocity);
	TestFalse(TEXT("winter sway drops velocity well past the edge"),
		Resolve(EClass::GroundCover, true, 15000.0f, 6000.0f, 7000.0, true, true).bWritesVelocity);
	const FSetting Still = Resolve(EClass::GroundCover, true, 15000.0f, 0.0f, 12000.0, false, true);
	TestTrue(TEXT("turning off wind keeps burial without granting unlimited sway"),
		Still.bEvaluate && Still.DisableDistanceCm == 0 && Still.WinterWindRadiusCm < 0.0f && !Still.bWritesVelocity);
	const FSetting Restored = Resolve(EClass::GroundCover, true, 15000.0f, 6000.0f, 12000.0, Buried.bWritesVelocity, false);
	TestTrue(TEXT("leaving Winter restores both UE cutoffs and clears the sway override"),
		!Restored.bEvaluate && Restored.DisableDistanceCm == Near.DisableDistanceCm && Restored.WinterWindRadiusCm == 0.0f &&
		Restored.bWritesVelocity);
	const FSetting MountainWinter = ResolveRegional(10000, 0.4f, true);
	TestTrue(TEXT("mountain burial keeps the scaled regional sway distance"),
		MountainWinter.DisableDistanceCm == 0 && MountainWinter.WinterWindRadiusCm == 4000.0f &&
		MountainWinter.bWritesVelocity);
	const FSetting FarMountainWinter = ResolveRegional(10000, 0.4f, true, 8000.0, false);
	TestTrue(TEXT("distant mountain burial drops velocity beyond its scaled sway distance"),
		FarMountainWinter.bEvaluate && FarMountainWinter.DisableDistanceCm == 0 && !FarMountainWinter.bWritesVelocity);
	const FSetting MountainDefault = ResolveRegional(10000, 0.4f, false);
	TestTrue(TEXT("leaving Winter returns the authored regional cutoff to UE"),
		MountainDefault.DisableDistanceCm == 10000 && MountainDefault.WinterWindRadiusCm == 0.0f &&
		MountainDefault.bWritesVelocity);
	TestEqual(TEXT("tiny radius is still a limit"),
		Resolve(EClass::GroundCover, true, 15000.0f, 0.1f, 0.0, false).DisableDistanceCm, 1);
	// #4968: the engine multiplies the disable distance by r.ViewDistanceScale (0.4 at Low view distance), which put
	// a 20 m ground-cover radius at 8 m and the shader's fade within about 5 m of the camera.
	TestEqual(TEXT("the edge stays at the radius under a low view distance"), EngineDisableDistance(2000, 0.4f), 5000);
	TestEqual(TEXT("...and is unchanged at full view distance"), EngineDisableDistance(2000, 1.0f), 2000);
	TestEqual(TEXT("no limit stays no limit"), EngineDisableDistance(0, 0.4f), 0);
	TestEqual(TEXT("a very low custom scale is undone exactly"), EngineDisableDistance(2000, 0.005f), 400000);
	TestTrue(TEXT("a vanishing scale never overflows"), EngineDisableDistance(15000, 1.0e-12f) > 0);
	TestEqual(TEXT("a zero scale leaves nothing to undo"), EngineDisableDistance(2000, 0.0f), 2000);

	// #4951: a spell flies from the caster, 10 m in front of the camera, to a target 25 m on; a 48 m wind cell of
	// grass lies under the far part of its path.
	AcWindWake::FState Wakes;
	const FVector Camera(0.0, 0.0, 300.0);
	const FBox Cell(FVector(2000.0, -2400.0, 0.0), FVector(6800.0, 2400.0, 100.0));
	TestEqual(TEXT("no wake asks for nothing"), WakeRadiusCm(Cell, Camera, Wakes), 0.0f);
	AcWindWake::FSlot& Bolt = Wakes.Slots.AddDefaulted_GetRef();
	Bolt.Start = FVector(1000.0, 0.0, 150.0);
	Bolt.End = FVector(3500.0, 0.0, 150.0);
	Bolt.Strength = 3.0f;
	Bolt.ReachCm = 400.0f;
	AcWindWake::UpdateBounds(Wakes);
	const float Raised = WakeRadiusCm(Cell, Camera, Wakes);
	TestTrue(TEXT("the first check keeps a cell the wake reaches"),
		IsNearWakes(FBox2D(FVector2D(Cell.Min), FVector2D(Cell.Max)), Wakes));
	TestFalse(TEXT("and drops one far from every wake"),
		IsNearWakes(FBox2D(FVector2D(20000.0, 0.0), FVector2D(24800.0, 4800.0)), Wakes));
	TestTrue(TEXT("the grass under the bolt's far end is inside the unfaded radius"),
		Raised * 0.55f >= FVector::Dist(Camera, Bolt.End) + Bolt.ReachCm - 1.0f && Raised <= WakeRadiusLimitCm);
	TestEqual(TEXT("a cell the wake misses asks for nothing"),
		WakeRadiusCm(Cell.ShiftBy(FVector(0.0, 6000.0, 0.0)), Camera, Wakes), 0.0f);
	TestEqual(TEXT("a bolt high overhead asks for nothing"),
		WakeRadiusCm(Cell.ShiftBy(FVector(0.0, 0.0, -1200.0)), Camera, Wakes), 0.0f);
	Bolt.End = FVector(20000.0, 0.0, 150.0);
	AcWindWake::UpdateBounds(Wakes);
	TestEqual(TEXT("never past the limit"),
		WakeRadiusCm(FBox(FVector(15000.0, -500.0, 0.0), FVector(19000.0, 500.0, 100.0)), Camera, Wakes),
		WakeRadiusLimitCm);
	const FSetting Tree = Resolve(EClass::Tree, false, 15000.0f, 0.0f, 12000.0, false);
	TestTrue(TEXT("trees keep 150 m whatever the ground-cover dial"), Tree.bEvaluate && Tree.DisableDistanceCm == 15000);
	TestFalse(TEXT("far tree blocks stop evaluating"), Resolve(EClass::Tree, true, 15000.0f, 6000.0f, 20000.0, false).bEvaluate);
	const FSetting NearTree = Resolve(EClass::Tree, true, 3000.0f, 2000.0f, 1000.0, false);
	TestTrue(TEXT("tree budget controls instance distance"), NearTree.bEvaluate && NearTree.DisableDistanceCm == 3000);
	TestFalse(TEXT("tree wholly outside the smaller budget stops evaluating"),
		Resolve(EClass::Tree, true, 3000.0f, 2000.0f, 3100.0, false).bEvaluate);
	TestTrue(TEXT("tree budget retains hysteresis"),
		Resolve(EClass::Tree, true, 3000.0f, 2000.0f, 3100.0, true).bEvaluate);
	TestFalse(TEXT("zero tree budget disables wind"),
		Resolve(EClass::Tree, true, 0.0f, 2000.0f, 0.0, true).bEvaluate);
	const FSetting Lifted = Resolve(EClass::Tree, true, 3000.0f, 2000.0f, 9000.0, false, true);
	TestTrue(TEXT("distant branches keep their pose but only sway within the tree budget"),
		Lifted.bEvaluate && Lifted.DisableDistanceCm == 0 && Lifted.WinterWindRadiusCm == 3000.0f && !Lifted.bWritesVelocity);
	const FSetting StillTree = Resolve(EClass::Tree, true, 0.0f, 2000.0f, 0.0, true, true);
	TestTrue(TEXT("a zero tree radius keeps lifted branches still even up close"),
		StillTree.bEvaluate && StillTree.DisableDistanceCm == 0 && StillTree.WinterWindRadiusCm < 0.0f && !StillTree.bWritesVelocity);
	const FSetting LiftedApple = Resolve(Apple, true, 3000.0f, 0.0f, 0.0, true, true);
	TestTrue(TEXT("an apple keeps the blossom's zero wind budget during lift"),
		LiftedApple.bEvaluate && LiftedApple.WinterWindRadiusCm < 0.0f && !LiftedApple.bWritesVelocity);

	const FSetting BaselineCover = Resolve(EClass::GroundCover, false, 15000.0f, -100.0f, 90000.0, false);
	TestTrue(TEXT("baseline cover sways everywhere"), BaselineCover.bEvaluate && BaselineCover.DisableDistanceCm == 0);
	const FSetting BaselineTree = Resolve(EClass::Tree, true, 3000.0f, -100.0f, 90000.0, false);
	TestTrue(TEXT("baseline trees keep only the instance range"),
		BaselineTree.bEvaluate && BaselineTree.DisableDistanceCm == 15000);
	TestEqual(TEXT("lift preserves the legacy tree sway limit"),
		Resolve(EClass::Tree, true, 3000.0f, -100.0f, 90000.0, false, true).WinterWindRadiusCm, 15000.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcVegetationWindScalabilityTest,
	"Mattekar.WorldArt.VegetationWindScalability",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcVegetationWindScalabilityTest::RunTest(const FString&)
{
	IConsoleVariable* FoliageDistance = IConsoleManager::Get().FindConsoleVariable(TEXT("foliage.LODDistanceScale"));
	if (!TestNotNull(TEXT("foliage LOD control exists"), FoliageDistance))
	{
		return false;
	}
	const Scalability::FQualityLevels Original = Scalability::GetQualityLevels();
	Scalability::FQualityLevels Quality = Original;
	Quality.FoliageQuality = 1;
	Scalability::SetQualityLevels(Quality, true);
	const float MediumTreeRadius = AcVegetationWind::TreeRadiusCm();
	const float MediumCoverRadius = AcVegetationWind::GroundCoverRadiusCm();
	const float MediumLodDistance = FoliageDistance->GetFloat();
	TestTrue(TEXT("Medium retains nearby wind and geometry"),
		MediumTreeRadius > 0.0f && MediumCoverRadius > 0.0f && MediumLodDistance > 0.0f);
	Quality.FoliageQuality = 3;
	Scalability::SetQualityLevels(Quality, true);
	TestTrue(TEXT("Ultra restores wider tree wind"), AcVegetationWind::TreeRadiusCm() > MediumTreeRadius);
	TestTrue(TEXT("Ultra restores wider ground-cover wind"), AcVegetationWind::GroundCoverRadiusCm() > MediumCoverRadius);
	TestTrue(TEXT("Ultra restores later foliage LODs"), FoliageDistance->GetFloat() > MediumLodDistance);
	Quality.FoliageQuality = 1;
	Scalability::SetQualityLevels(Quality, true);
	TestEqual(TEXT("switching back restores Medium tree wind"), AcVegetationWind::TreeRadiusCm(), MediumTreeRadius);
	TestEqual(TEXT("switching back restores Medium cover wind"), AcVegetationWind::GroundCoverRadiusCm(), MediumCoverRadius);
	TestEqual(TEXT("switching back restores Medium LODs"), FoliageDistance->GetFloat(), MediumLodDistance);
	Scalability::SetQualityLevels(Original, true);
	return true;
}
#endif
