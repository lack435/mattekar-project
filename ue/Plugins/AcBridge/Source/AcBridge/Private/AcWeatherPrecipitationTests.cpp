#include "AcWeatherDomainInternal.h"

#if WITH_DEV_AUTOMATION_TESTS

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

#endif
