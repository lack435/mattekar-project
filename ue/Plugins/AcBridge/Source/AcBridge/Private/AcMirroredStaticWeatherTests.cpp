// Mirrored static objects get the mirror's surface-weather pass (issue #2785): a keg or a sign on an
// AStaticMeshActor mirror wears coverage-bound wrappers with the dynamic response, a gated authored
// part opens its gate, a re-resolved mesh is wrapped again, and a component's own MID stays its own.

#include "AcCharacterPresentationDomain.h"
#include "AcAssetLibrary.h"
#include "AcObjectMirror.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"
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
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMirroredStaticWeatherTest,
	"Mattekar.SurfaceResponse.MirroredStaticWeather",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

static float MirroredScalar(const UMaterialInterface* Material, const TCHAR* Name)
{
	float Value = -1.0f;
	if (Material) { Material->GetScalarParameterValue(FName(Name), Value); }
	return Value;
}

static UStaticMesh* MeshWearing(UObject& Outer, const TArray<UMaterialInterface*>& Finishes)
{
	UStaticMesh* Mesh = NewObject<UStaticMesh>(&Outer);
	for (UMaterialInterface* Finish : Finishes)
	{
		Mesh->GetStaticMaterials().Add(FStaticMaterial(Finish));
	}
	return Mesh;
}

bool FAcMirroredStaticWeatherTest::RunTest(const FString&)
{
	UMaterialInterface* Cooperage = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/M_cooperage_oak.M_cooperage_oak"));
	UMaterialInterface* RuntimeOpaque = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeContentOpaque.M_RuntimeContentOpaque"));
	if (!TestNotNull(TEXT("gated cooperage finish"), Cooperage) ||
		!TestNotNull(TEXT("runtime content master"), RuntimeOpaque))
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
	FAcBakedTerrainReader::FAcCoverageEntry Coverage;
	Coverage.RoofBaseM = 237.0f;
	Coverage.bHasHeight = true;
	Streamer->BakedTerrain->WorldCoverageV3.Add(Word, Coverage);
	Streamer->State().CoverageTextureCache.Add(Word, UTexture2D::CreateTransient(4, 4));
	Streamer->BakedTerrain->bCoverageWorldValid = true;

	TStrongObjectPtr<UAcObjectMirror> Mirror(NewObject<UAcObjectMirror>());
	TStrongObjectPtr<UAcCharacterPresentationDomain> Domain(NewObject<UAcCharacterPresentationDomain>());
	Domain->Mirror = Mirror.Get();

	// A keg: an authored cooperage finish beside a native runtime-content MID, plus a heat part whose
	// own MID its owner animates.
	const float BlockCm = AcUtil::AcLandblockMeters * AcUtil::AcToUe;
	AStaticMeshActor* Keg = World->SpawnActor<AStaticMeshActor>(
		FVector(0x49 * BlockCm + 100.0f, -(0xB8 * BlockCm + 100.0f), 0.0f), FRotator::ZeroRotator);
	UStaticMeshComponent* Root = Keg->GetStaticMeshComponent();
	Root->SetMobility(EComponentMobility::Movable);
	UMaterialInstanceDynamic* Native = UMaterialInstanceDynamic::Create(RuntimeOpaque, GetTransientPackage());
	Root->SetStaticMesh(MeshWearing(*Keg, {Cooperage, Native}));
	UStaticMeshComponent* Heat = NewObject<UStaticMeshComponent>(Keg);
	Keg->AddInstanceComponent(Heat);
	Heat->SetupAttachment(Root);
	Heat->SetStaticMesh(MeshWearing(*Keg, {Cooperage}));
	Heat->RegisterComponent();
	UMaterialInstanceDynamic* Owned = Heat->CreateAndSetMaterialInstanceDynamic(0);
	Owned->SetScalarParameterValue(TEXT("SurfaceResponseStrength"), 0.25f);
	constexpr uint32 KegId = 0x8000A001;
	Mirror->Actors.Add(KegId, Keg);

	FAcCoherentPresentationFrameV1 Presentation;
	FAcAnimatedObjectPresentationFrameV1 Published{};
	Published.Object.object_id = KegId;
	Published.Object.cell_id = (Word << 16) | 0x0001u;
	Presentation.Objects.Add(Published);
	Domain->TrackStaticSurfaceWeather(Presentation);
	Domain->RefreshSurfaceWeatherMaterials(*Streamer);

	UMaterialInterface* Authored = Root->GetMaterial(0);
	TestEqual(TEXT("the authored part wears a wrapper of its finish"),
		Streamer->GetSurfaceWeatherSource(Authored), Cooperage);
	TestEqual(TEXT("the authored part's gate opens"), MirroredScalar(Authored, TEXT("AuthoredExterior")), 1.0f);
	TestEqual(TEXT("the wrapper carries the landblock coverage"),
		MirroredScalar(Authored, TEXT("CoverageRoofBaseM")), 237.0f);
	TestTrue(TEXT("the static takes the dynamic response"),
		FMath::IsNearlyEqual(MirroredScalar(Authored, TEXT("SurfaceResponseStrength")), 166.0f / 255.0f, 1e-4f));
	TestEqual(TEXT("the native runtime MID is wrapped too"),
		Streamer->GetSurfaceWeatherSource(Root->GetMaterial(1)), static_cast<UMaterialInterface*>(Native));
	TestEqual(TEXT("a component's own MID stays on its slot"), Heat->GetMaterial(0), static_cast<UMaterialInterface*>(Owned));

	// Indoors (the overworld suppressed) the dynamic response goes to zero; the owner's MID keeps its own.
	Domain->SetDynamicSurfaceWeatherEnabled(false);
	TestEqual(TEXT("indoors the static is dry"), MirroredScalar(Root->GetMaterial(0), TEXT("SurfaceResponseStrength")), 0.0f);
	TestEqual(TEXT("the owner's response is untouched"), MirroredScalar(Owned, TEXT("SurfaceResponseStrength")), 0.25f);
	Domain->SetDynamicSurfaceWeatherEnabled(true);

	// The mirror re-resolves the mesh and drops the old overrides; the next pass wraps the new finish.
	UMaterialInstanceDynamic* Reresolved = UMaterialInstanceDynamic::Create(RuntimeOpaque, GetTransientPackage());
	Root->SetStaticMesh(MeshWearing(*Keg, {Reresolved}));
	Root->EmptyOverrideMaterials();
	Domain->RefreshSurfaceWeatherMaterials(*Streamer);
	TestEqual(TEXT("a re-resolved mesh is wrapped again"),
		Streamer->GetSurfaceWeatherSource(Root->GetMaterial(0)), static_cast<UMaterialInterface*>(Reresolved));

	// An object that leaves the published set is no longer tracked.
	Domain->TrackStaticSurfaceWeather(FAcCoherentPresentationFrameV1{});
	TestFalse(TEXT("a departed static is forgotten"), Domain->StaticSurfaceWeatherStates.Contains(KegId));
	return true;
}
#endif
