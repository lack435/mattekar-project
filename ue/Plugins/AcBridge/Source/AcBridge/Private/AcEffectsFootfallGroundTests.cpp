#include "AcEffectsDomain.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "AcAssetLibrary.h"
#include "AcEnvironmentPresentationState.h"
#include "AcEnvironmentSpatialService.h"
#include "AcRuntimeStaticMesh.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "Util/AcMeshCollision.h"

// #8391: a footstep burst sits on the drawn ground under the foot, wherever the foot bone is mid-stride.

/** A flat slab Size cm square whose top is at Z = 0 in its own space, Depth cm thick. */
static UStaticMesh* CreateFootfallTestSlab(float Size, float Depth)
{
	FAcRuntimeStaticMeshData Data;
	FAcRuntimeStaticMeshSection& Section = Data.Sections.AddDefaulted_GetRef();
	Section.SurfaceId = 0x08000001u;
	const auto AddQuad = [&Data](const FVector3f& A, const FVector3f& B, const FVector3f& C, const FVector3f& D)
	{
		const uint32 First = Data.Vertices.Num();
		for (const FVector3f& Corner : {A, B, C, D})
		{
			FAcRuntimeStaticMeshVertex& Vertex = Data.Vertices.AddDefaulted_GetRef();
			Vertex.Position = Corner;
			Vertex.Normal = FVector3f(0.0f, 0.0f, 1.0f);
			Vertex.Uv = FVector2f(0.0f, 0.0f);
		}
		Data.Indices.Append({First, First + 1, First + 2, First, First + 2, First + 3});
	};
	const float Half = Size * 0.5f;
	AddQuad({-Half, -Half, 0.0f}, {Half, -Half, 0.0f}, {Half, Half, 0.0f}, {-Half, Half, 0.0f});
	AddQuad({-Half, -Half, -Depth}, {-Half, Half, -Depth}, {Half, Half, -Depth}, {Half, -Half, -Depth});
	Section.IndexCount = Data.Indices.Num();
	FString Error;
	return FAcRuntimeStaticMesh::CreateTransient(nullptr, Data, UMaterial::GetDefaultMaterial(MD_Surface), Error);
}

static UStaticMeshComponent* SpawnFootfallTestSlab(UWorld& World, UStaticMesh& Mesh, const FVector& Location)
{
	AActor* Actor = World.SpawnActor<AActor>();
	UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Component);
	Component->SetMobility(EComponentMobility::Static);
	Component->SetWorldLocation(Location);
	Component->SetStaticMesh(&Mesh);
	AcUtil::EnableCameraCollision(Component);
	Component->RegisterComponent();
	return Component;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEffectsFootfallGroundTest,
	"Mattekar.Environment.P3C.FootfallGround",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEffectsFootfallGroundTest::RunTest(const FString&)
{
	UStaticMesh* SlabMesh = CreateFootfallTestSlab(400.0f, 10.0f);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("The slab builds"), SlabMesh) || !TestNotNull(TEXT("Preview world"), World))
	{
		return false;
	}
	// Snow-covered terrain with its top at Z = 1000, a stone bridge deck 150 cm over the terrain beside it.
	UStaticMeshComponent* Terrain = SpawnFootfallTestSlab(*World, *SlabMesh, FVector(0, 0, 1000));
	Terrain->GetOwner()->Tags.Add(TEXT("AcTerrainSurface"));
	SpawnFootfallTestSlab(*World, *SlabMesh, FVector(1000, 0, 1150));

	FAcEnvironmentPresentationState Environment;
	Environment.EnvironmentStateGeneration = 5;
	Environment.bValid = true;
	Environment.bWeatherValid = true;
	Environment.bSpatialServicesValid = true;
	FAcEnvironmentSpatialSampleV1 Snowfield;
	Snowfield.EnvironmentStateGeneration = Environment.EnvironmentStateGeneration;
	Snowfield.bValid = true;
	Snowfield.SkyExposure = 1.0f;
	Snowfield.VisibleSnowCover = 1.0f;
	Snowfield.bTerrainHeightValid = true;
	using EClass = EAcEnvironmentalContactParticleClassV1;

	// A running foot caught 40 cm up mid-swing, where the bilinear heightfield stands 90 cm below the drawn
	// slope (measured live): read at the foot it was a structure and threw nothing, or a puff in mid-air.
	const FVector Swing(0.0, 0.0, 1040.0);
	FAcEnvironmentSpatialSampleV1 Spatial = Snowfield;
	Spatial.TerrainHeightAbsoluteCm = 910.0f;
	TestEqual(TEXT("at the swinging foot the classifier sees a structure"),
		UAcEffectsDomain::ClassifyEnvironmentalContactForTesting(
			Environment, Spatial, EAcTerrainFootingV1::Grass, static_cast<float>(Swing.Z)).Class, EClass::None);
	bool bTerrain = false;
	const TOptional<double> Ground = UAcEffectsDomain::TraceEnvironmentalContactGroundForTesting(*World, Swing, bTerrain);
	TestNearlyEqual(TEXT("the trace finds the drawn terrain under the foot"), Ground.Get(-1.0), 1000.0, 0.05);
	TestTrue(TEXT("and knows it for terrain"), bTerrain);
	const FVector Settled = UAcEffectsDomain::SettleEnvironmentalContactOnGroundForTesting(Swing, Ground, bTerrain, Spatial);
	TestNearlyEqual(TEXT("the burst sits on the ground, not at the foot"), Settled.Z, 1000.0, 0.05);
	TestNearlyEqual(TEXT("the drawn terrain replaces the bilinear height"), Spatial.TerrainHeightAbsoluteCm, 1000.0f, 0.05f);
	TestEqual(TEXT("on the ground it is a snow footfall"),
		UAcEffectsDomain::ClassifyEnvironmentalContactForTesting(
			Environment, Spatial, EAcTerrainFootingV1::Grass, static_cast<float>(Settled.Z)).Class, EClass::Snow);

	// A foot below the drawn surface (the client sinks a walker on a slope) still finds it from above.
	TestNearlyEqual(TEXT("a sunk foot finds the surface over it"),
		UAcEffectsDomain::TraceEnvironmentalContactGroundForTesting(*World, FVector(0, 0, 955), bTerrain).Get(-1.0),
		1000.0, 0.05);

	// On the bridge the deck is the ground, and it stays a structure: paved stone throws no snow.
	Spatial = Snowfield;
	Spatial.TerrainHeightAbsoluteCm = 1000.0f;
	const FVector OnDeck(1000.0, 0.0, 1185.0);
	const TOptional<double> Deck = UAcEffectsDomain::TraceEnvironmentalContactGroundForTesting(*World, OnDeck, bTerrain);
	TestNearlyEqual(TEXT("the trace finds the bridge deck"), Deck.Get(-1.0), 1150.0, 0.05);
	TestFalse(TEXT("which is not terrain"), bTerrain);
	const FVector DeckContact = UAcEffectsDomain::SettleEnvironmentalContactOnGroundForTesting(OnDeck, Deck, bTerrain, Spatial);
	TestNearlyEqual(TEXT("a structure keeps the heightfield"), Spatial.TerrainHeightAbsoluteCm, 1000.0f, 0.05f);
	TestEqual(TEXT("the deck is paved"),
		UAcEffectsDomain::ClassifyEnvironmentalContactForTesting(
			Environment, Spatial, EAcTerrainFootingV1::Grass, static_cast<float>(DeckContact.Z)).Class, EClass::None);

	// An undrawn stand-in over the terrain is not the ground.
	UStaticMeshComponent* StandIn = SpawnFootfallTestSlab(*World, *SlabMesh, FVector(0, 0, 1020));
	StandIn->SetVisibility(false);
	TestNearlyEqual(TEXT("a hidden surface is passed through"),
		UAcEffectsDomain::TraceEnvironmentalContactGroundForTesting(*World, Swing, bTerrain).Get(-1.0), 1000.0, 0.05);
	TestTrue(TEXT("to the terrain under it"), bTerrain);
	// So is one whose actor the streamer hid (a staged scene keeps its collision for the camera).
	UStaticMeshComponent* Staged = SpawnFootfallTestSlab(*World, *SlabMesh, FVector(0, 0, 1030));
	Staged->GetOwner()->SetActorHiddenInGame(true);
	TestNearlyEqual(TEXT("a hidden actor is passed through"),
		UAcEffectsDomain::TraceEnvironmentalContactGroundForTesting(*World, Swing, bTerrain).Get(-1.0), 1000.0, 0.05);
	TestTrue(TEXT("to the terrain under that"), bTerrain);

	// A foot swinging 40 cm up beside a table: from the foot the trace would reach the table top, so the
	// step is held at the body's feet on the floor first.
	UStaticMeshComponent* Floor = SpawnFootfallTestSlab(*World, *SlabMesh, FVector(-1000, 0, 1000));
	Floor->GetOwner()->Tags.Add(TEXT("AcTerrainSurface"));
	SpawnFootfallTestSlab(*World, *SlabMesh, FVector(-1000, 0, 1075));
	const FVector SwingByTable(-1000.0, 0.0, 1040.0);
	TestNearlyEqual(TEXT("traced from the swinging foot the table top is in reach"),
		UAcEffectsDomain::TraceEnvironmentalContactGroundForTesting(*World, SwingByTable, bTerrain).Get(-1.0),
		1075.0, 0.05);
	const FVector Held = UAcEffectsDomain::HoldFootfallAtBodyFeetForTesting(SwingByTable, TOptional<double>(1000.0));
	TestNearlyEqual(TEXT("the step is held at the body's feet"), Held.Z, 1000.0, 0.05);
	TestNearlyEqual(TEXT("so the ground is the floor, not the table top"),
		UAcEffectsDomain::TraceEnvironmentalContactGroundForTesting(*World, Held, bTerrain).Get(-1.0), 1000.0, 0.05);
	TestTrue(TEXT("the floor is terrain"), bTerrain);
	TestNearlyEqual(TEXT("a foot below the body keeps its own height"),
		UAcEffectsDomain::HoldFootfallAtBodyFeetForTesting(FVector(0, 0, 980), TOptional<double>(1000.0)).Z, 980.0, 0.05);
	TestNearlyEqual(TEXT("without a body the step is unchanged"),
		UAcEffectsDomain::HoldFootfallAtBodyFeetForTesting(SwingByTable, TOptional<double>()).Z, 1040.0, 0.05);

	// Nothing within reach: the contact keeps its own height and the sample its own terrain.
	const FVector Void(3000.0, 0.0, 1000.0);
	const TOptional<double> None = UAcEffectsDomain::TraceEnvironmentalContactGroundForTesting(*World, Void, bTerrain);
	TestFalse(TEXT("no ground under the void"), None.IsSet());
	Spatial = Snowfield;
	Spatial.TerrainHeightAbsoluteCm = 990.0f;
	TestNearlyEqual(TEXT("an untraced contact stays where it was"),
		UAcEffectsDomain::SettleEnvironmentalContactOnGroundForTesting(Void, None, bTerrain, Spatial).Z, 1000.0, 0.05);
	TestNearlyEqual(TEXT("and leaves the sample alone"), Spatial.TerrainHeightAbsoluteCm, 990.0f, 0.05f);

	World->DestroyWorld(false);
	return !HasAnyErrors();
}
#endif
