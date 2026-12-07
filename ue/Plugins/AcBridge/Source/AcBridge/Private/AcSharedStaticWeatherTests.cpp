// A split composite's parts wear the weather their placed static wears (#4476): the static's landblock
// coverage and response, and its placement's snow history, across a tier refresh and for a part that joins
// late. A mirrored or unwrapped source leaves its parts to their other owners.

#include "AcAssetLibrary.h"
#include "AcWorldStreamer.h"
#include "AcBakedTerrainReader.h"
#include "Util/AcFrameMath.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSharedStaticWeatherTest,
	"Mattekar.SurfaceResponse.SharedStaticWeather",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

static float SharedWeatherScalar(const UMaterialInterface* Material, const TCHAR* Name)
{
	float Value = -1.0f;
	if (Material) { Material->GetScalarParameterValue(FName(Name), Value); }
	return Value;
}

static UStaticMeshComponent* SharedWeatherPart(AActor& Actor, UMaterialInterface& Finish)
{
	UStaticMesh* Mesh = NewObject<UStaticMesh>(&Actor);
	Mesh->GetStaticMaterials().Add(FStaticMaterial(&Finish));
	UStaticMeshComponent* Part = NewObject<UStaticMeshComponent>(&Actor);
	Actor.AddInstanceComponent(Part);
	Part->SetupAttachment(Actor.GetRootComponent());
	Part->SetStaticMesh(Mesh);
	Part->RegisterComponent();
	return Part;
}

bool FAcSharedStaticWeatherTest::RunTest(const FString&)
{
	UMaterialInterface* RuntimeOpaque = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeContentOpaque.M_RuntimeContentOpaque"));
	if (!TestNotNull(TEXT("runtime content master"), RuntimeOpaque))
	{
		return false;
	}
	UWorld::InitializationValues Initialization;
	Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false)
		.SetTransactional(false).CreateFXSystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr,
		true, ERHIFeatureLevel::Num, &Initialization);
	GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(World);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };

	TStrongObjectPtr<UAcAssetLibrary> Assets(NewObject<UAcAssetLibrary>());
	Assets->LoadSurfaceShaderVariants();
	Assets->SetSurfaceShaderTier(2);
	TStrongObjectPtr<UAcWorldStreamer> Streamer(NewObject<UAcWorldStreamer>());
	Streamer->Assets = Assets.Get();
	constexpr uint32 Word = 0x49B8;
	constexpr uint32 Placement = 7;
	FAcBakedTerrainReader::FAcCoverageEntry Coverage;
	Coverage.RoofBaseM = 237.0f;
	Coverage.bHasHeight = true;
	Streamer->BakedTerrain->WorldCoverageV3.Add(Word, Coverage);
	Streamer->CoverageTextureCache.Add(Word, UTexture2D::CreateTransient(4, 4));
	Streamer->BakedTerrain->bCoverageWorldValid = true;

	// An outdoor landblock object as AdvanceSceneObjects places it: wrapped, then snow-bound.
	const float BlockCm = AcUtil::AcLandblockMeters * AcUtil::AcToUe;
	AStaticMeshActor* Table = World->SpawnActor<AStaticMeshActor>(
		FVector(0x49 * BlockCm + 100.0f, -(0xB8 * BlockCm + 100.0f), 0.0f), FRotator::ZeroRotator);
	UStaticMeshComponent* Source = Table->GetStaticMeshComponent();
	UStaticMesh* Merged = NewObject<UStaticMesh>(Table);
	Merged->GetStaticMaterials().Add(FStaticMaterial(UMaterialInstanceDynamic::Create(RuntimeOpaque, Table)));
	Source->SetStaticMesh(Merged);
	Streamer->ApplySurfaceWeatherMaterials(Source, Word);
	Streamer->BindStaticSurfaceSnow(Source, Word, Placement);
	UMaterialInstanceDynamic* PartFinish = UMaterialInstanceDynamic::Create(RuntimeOpaque, Table);
	UStaticMeshComponent* Part = SharedWeatherPart(*Table, *PartFinish);

	Streamer->ShareStaticSurfaceWeather(*Source, *Part);
	UMaterialInterface* Worn = Part->GetMaterial(0);
	TestEqual(TEXT("the part wears a wrapper of its own finish"),
		Streamer->GetSurfaceWeatherSource(Worn), static_cast<UMaterialInterface*>(PartFinish));
	TestEqual(TEXT("the wrapper carries the static's landblock coverage"),
		SharedWeatherScalar(Worn, TEXT("CoverageRoofBaseM")), 237.0f);
	TestEqual(TEXT("the part responds as the static does"),
		SharedWeatherScalar(Worn, TEXT("SurfaceResponseStrength")),
		SharedWeatherScalar(Source->GetMaterial(0), TEXT("SurfaceResponseStrength")));

	TestTrue(TEXT("snow reaches the placement"),
		Streamer->SetStaticSurfaceSnowHistory(Word, Placement, 0.5f, 1));
	TestEqual(TEXT("the part takes the placement's snow"),
		SharedWeatherScalar(Part->GetMaterial(0), TEXT("SurfaceSnowHistory")), 0.5f);
	// A tier change rebuilds the binding's instances from the components: the part stays in it.
	Streamer->RefreshStaticSnowBindingMaterialInstances();
	Streamer->SetStaticSurfaceSnowHistory(Word, Placement, 0.75f, 1);
	TestEqual(TEXT("the part keeps the placement's snow after a tier refresh"),
		SharedWeatherScalar(Part->GetMaterial(0), TEXT("SurfaceSnowHistory")), 0.75f);
	// A split rebuilt later joins with the snow already lying there.
	UStaticMeshComponent* Late = SharedWeatherPart(*Table, *UMaterialInstanceDynamic::Create(RuntimeOpaque, Table));
	Streamer->ShareStaticSurfaceWeather(*Source, *Late);
	TestEqual(TEXT("a late part starts with the current snow"),
		SharedWeatherScalar(Late->GetMaterial(0), TEXT("SurfaceSnowHistory")), 0.75f);

	// A mirrored object's wrapper carries its object id; its own weather pass wraps its parts.
	AStaticMeshActor* Mirrored = World->SpawnActor<AStaticMeshActor>(FVector::ZeroVector, FRotator::ZeroRotator);
	UStaticMeshComponent* MirroredSource = Mirrored->GetStaticMeshComponent();
	UStaticMesh* MirroredMesh = NewObject<UStaticMesh>(Mirrored);
	MirroredMesh->GetStaticMaterials().Add(FStaticMaterial(UMaterialInstanceDynamic::Create(RuntimeOpaque, Mirrored)));
	MirroredSource->SetStaticMesh(MirroredMesh);
	Streamer->ApplySurfaceWeatherMaterials(MirroredSource, Word, 166.0f / 255.0f, 0, 0, 0, 0, 0x8000A001);
	UMaterialInstanceDynamic* Untouched = UMaterialInstanceDynamic::Create(RuntimeOpaque, Mirrored);
	UStaticMeshComponent* MirroredPart = SharedWeatherPart(*Mirrored, *Untouched);
	Streamer->ShareStaticSurfaceWeather(*MirroredSource, *MirroredPart);
	TestEqual(TEXT("a mirrored source leaves its part to the mirror"),
		MirroredPart->GetMaterial(0), static_cast<UMaterialInterface*>(Untouched));

	// A source with no wrapper (none was bound) is dry, and so is its part.
	AStaticMeshActor* Dry = World->SpawnActor<AStaticMeshActor>(FVector::ZeroVector, FRotator::ZeroRotator);
	UStaticMesh* DryMesh = NewObject<UStaticMesh>(Dry);
	DryMesh->GetStaticMaterials().Add(FStaticMaterial(RuntimeOpaque));
	Dry->GetStaticMeshComponent()->SetStaticMesh(DryMesh);
	UMaterialInstanceDynamic* Bare = UMaterialInstanceDynamic::Create(RuntimeOpaque, Dry);
	UStaticMeshComponent* DryPart = SharedWeatherPart(*Dry, *Bare);
	Streamer->ShareStaticSurfaceWeather(*Dry->GetStaticMeshComponent(), *DryPart);
	TestEqual(TEXT("an unwrapped source leaves its part as it is"),
		DryPart->GetMaterial(0), static_cast<UMaterialInterface*>(Bare));
	return true;
}
#endif
