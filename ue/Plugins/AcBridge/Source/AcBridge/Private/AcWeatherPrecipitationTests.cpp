#include "AcWeatherCanopies.h"
#include "AcWeatherDomainInternal.h"
#include "Util/AcRainMath.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CollisionQueryParams.h"
#include "Components/BoxComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "NiagaraComponent.h"
#include "NiagaraEmitterInstance.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemInstance.h"
#include "NiagaraSystemInstanceController.h"

static int32 CountPrecipitationParticles(const UNiagaraComponent& Layer)
{
	const FNiagaraSystemInstanceControllerConstPtr Controller = Layer.GetSystemInstanceController();
	const FNiagaraSystemInstance* const Instance = Controller.IsValid() ? Controller->GetSystemInstance_Unsafe() : nullptr;
	int32 Particles = 0;
	if (Instance)
	{
		for (const FNiagaraEmitterInstanceRef& Emitter : Instance->GetEmitters())
		{
			Particles += Emitter->GetNumParticles();
		}
	}
	return Particles;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPrecipitationRestartTest, "Mattekar.Weather.PrecipitationRestart",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A teleport stops the field at once, and travel lets a layer finish and soon reuses it. Started again, snow, rain and
// ash must fall as thick as they first did (#9502).
bool FAcPrecipitationRestartTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: Niagara starts no system, so the restarts are skipped"));
		return true;
	}
	UWorld* const World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("a world"), World)) { return false; }
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};
	World->InitializeActorsForPlay(FURL());
	World->BeginPlay();
	AActor* const Owner = World->SpawnActor<AActor>();
	for (const TCHAR* const Family : {TEXT("Rain"), TEXT("Snow"), TEXT("Ash")})
	{
		UNiagaraSystem* const System = LoadObject<UNiagaraSystem>(nullptr,
			*FString::Printf(TEXT("/Game/Mattekar/Weather/NS_AcWeather%s.NS_AcWeather%s"), Family, Family));
		if (!TestNotNull(FString::Printf(TEXT("%s system"), Family), System)) { continue; }
		UNiagaraComponent* const Layer = NewObject<UNiagaraComponent>(Owner);
		Layer->SetAutoActivate(false);
		Layer->SetAsset(System);
		Layer->SetForceSolo(true);
		Layer->RegisterComponent();
		const auto CountAfterStart = [Layer]()
		{
			AcWeatherDomainInternal::StartPrecipitationLayer(*Layer, FVector::ZeroVector);
			Layer->AdvanceSimulation(10, 0.1f);
			return CountPrecipitationParticles(*Layer);
		};
		const int32 First = CountAfterStart();
		TestTrue(FString::Printf(TEXT("%s falls"), Family), First > 0);
		for (int32 Restart = 0; Restart < 4; ++Restart)
		{
			Layer->DeactivateImmediate();
			TestEqual(FString::Printf(TEXT("%s after teleport %d"), Family, Restart + 1), CountAfterStart(), First);
		}
		for (int32 Reuse = 0; Reuse < 4; ++Reuse)
		{
			Layer->Deactivate();
			Layer->AdvanceSimulation(10, 0.1f);
			TestEqual(FString::Printf(TEXT("%s after reuse %d"), Family, Reuse + 1), CountAfterStart(), First);
		}
		Layer->DestroyComponent();
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRainDropHighRoofTest, "Mattekar.Weather.RainDropHighRoof",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Impact rain drops spawn 14 m above the player, so a ceiling or dome higher than that (such as
// Sanamar's Royal Hall, 22.6 m ceiling and 69 m dome) sat above the old trace start and let drops
// spawn inside the room (#9894). Tracing from sky height blocks high roofs while keeping open
// courtyards, doorways, and low exterior roofs working.
bool FAcRainDropHighRoofTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UWorld* const World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Preview world"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
	};

	auto AddBlocker = [World](const FVector& Center, const FVector& HalfExtent)
	{
		AActor* const Actor = World->SpawnActor<AActor>();
		UBoxComponent* const Box = NewObject<UBoxComponent>(Actor);
		Box->InitBoxExtent(HalfExtent);
		Box->SetWorldLocation(Center);
		Box->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Box->SetCollisionResponseToAllChannels(ECR_Ignore);
		Box->SetCollisionResponseToChannel(ECC_GameTraceChannel1, ECR_Block);
		Actor->SetRootComponent(Box);
		Box->RegisterComponent();
		return Box;
	};

	// Floor across X in [-3000, 3000], Y in [-1000, 1000], top surface at Z = 0.
	AddBlocker(FVector(0.0, 0.0, -50.0), FVector(3000.0, 1000.0, 50.0));
	// Tall hall roof (bottom 2450, top 2550 cm, well above 1400 cm spawn height) over X in [-1000, 1000].
	AddBlocker(FVector(0.0, 0.0, 2500.0), FVector(1000.0, 1000.0, 50.0));
	// High dome cap (top 6900 cm, matching Sanamar Royal Hall) over X in [-400, 400].
	AddBlocker(FVector(0.0, 0.0, 6850.0), FVector(400.0, 400.0, 50.0));
	// Ordinary low house roof (top 500 cm, below 1400 cm spawn height) over X in [-2600, -1400].
	AddBlocker(FVector(-2000.0, 0.0, 450.0), FVector(600.0, 600.0, 50.0));

	const float AnchorZ = 0.0f;
	const float SpawnZ = AnchorZ + AcWeatherDomainInternal::RainImpactSpawnHeight;
	const FCollisionQueryParams WorldQuery(SCENE_QUERY_STAT(AcRainDropHighRoofTest), false);
	const FCollisionQueryParams CanopyQuery(SCENE_QUERY_STAT(AcRainDropHighRoofCanopyTest), false);
	FAcWeatherCanopies Canopies;
	const FVector VerticalVelocity(0.0, 0.0, -AcRainMath::FallSpeed);
	const FVector EastWindVelocity(1200.0, 0.0, -AcRainMath::FallSpeed);
	const FVector WestWindVelocity(-1200.0, 0.0, -AcRainMath::FallSpeed);

	FVector Landing = FVector::ZeroVector;
	float FallSeconds = 0.0f;

	TestFalse(TEXT("High roof blocks vertical drop inside the hall"),
		AcWeatherDomainInternal::TraceRainDropLanding(*World, FVector(0.0, 0.0, SpawnZ),
			VerticalVelocity, AnchorZ, AcWeatherDomainInternal::RainDropTraceDepth,
			WorldQuery, Canopies, CanopyQuery, Landing, FallSeconds));

	TestFalse(TEXT("High roof blocks wind-slanted drop inside the hall"),
		AcWeatherDomainInternal::TraceRainDropLanding(*World, FVector(0.0, 0.0, SpawnZ),
			EastWindVelocity, AnchorZ, AcWeatherDomainInternal::RainDropTraceDepth,
			WorldQuery, Canopies, CanopyQuery, Landing, FallSeconds));

	TestTrue(TEXT("Open courtyard outside the roof receives vertical rain"),
		AcWeatherDomainInternal::TraceRainDropLanding(*World, FVector(1800.0, 0.0, SpawnZ),
			VerticalVelocity, AnchorZ, AcWeatherDomainInternal::RainDropTraceDepth,
			WorldQuery, Canopies, CanopyQuery, Landing, FallSeconds));
	TestEqual(TEXT("Courtyard drop lands on the floor"), Landing.Z, 0.0, 1.0);
	TestEqual(TEXT("Courtyard flight matches spawn height"), FallSeconds,
		AcRainMath::FallSeconds(SpawnZ, 0.0f), 0.005f);

	// Just past the hall's east wall (X = 1200): vertically clear of the roof (X <= 1000),
	// but eastbound wind (+1200 cm/s) comes from upwind X = 625 at roof top Z = 2550 (blocked),
	// whereas westbound wind (-1200 cm/s) comes from open sky to the east (lands outside).
	TestFalse(TEXT("Wind shadow downwind of a tall roof blocks slanted rain"),
		AcWeatherDomainInternal::TraceRainDropLanding(*World, FVector(1200.0, 0.0, SpawnZ),
			EastWindVelocity, AnchorZ, AcWeatherDomainInternal::RainDropTraceDepth,
			WorldQuery, Canopies, CanopyQuery, Landing, FallSeconds));
	TestTrue(TEXT("Upwind open sky beside the tall roof still receives slanted rain"),
		AcWeatherDomainInternal::TraceRainDropLanding(*World, FVector(1800.0, 0.0, SpawnZ),
			WestWindVelocity, AnchorZ, AcWeatherDomainInternal::RainDropTraceDepth,
			WorldQuery, Canopies, CanopyQuery, Landing, FallSeconds));
	TestEqual(TEXT("Slanted outdoor drop lands on the floor"), Landing.Z, 0.0, 1.0);

	// Ordinary low house roof (5 m < 14 m spawn height): drop lands on the exterior roof, not indoors.
	TestTrue(TEXT("Low house roof receives exterior roof impacts"),
		AcWeatherDomainInternal::TraceRainDropLanding(*World, FVector(-2000.0, 0.0, SpawnZ),
			VerticalVelocity, AnchorZ, AcWeatherDomainInternal::RainDropTraceDepth,
			WorldQuery, Canopies, CanopyQuery, Landing, FallSeconds));
	TestEqual(TEXT("Low house drop lands on top of the 5 m roof"), Landing.Z, 500.0, 1.0);

	return true;
}

#endif
