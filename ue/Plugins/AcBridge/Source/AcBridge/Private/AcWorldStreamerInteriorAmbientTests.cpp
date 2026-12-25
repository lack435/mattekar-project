#if WITH_DEV_AUTOMATION_TESTS
#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"
#include "AcGlowSphere.h"
#include "AcParticlePresentation.h"
#include "AcPrimitiveDataSlots.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Math/Color.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWorldStreamerInteriorAmbientTest,
	"Mattekar.Streaming.WorldStreamer.InteriorAmbientExcludesOwnData",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWorldStreamerInteriorAmbientTest::RunTest(const FString&)
{
	IConsoleVariable* Ambient = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.InteriorCellAmbient"));
	if (!TestNotNull(TEXT("interior ambient setting"), Ambient)) { return false; }
	const float PreviousAmbient = Ambient->GetFloat();
	const EConsoleVariableFlags SetBy = static_cast<EConsoleVariableFlags>(Ambient->GetFlags() & ECVF_SetByMask);
	ON_SCOPE_EXIT { Ambient->Set(PreviousAmbient, SetBy); };

	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("world"), World)) { return false; }
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UAcWorldStreamer* Streamer = NewObject<UAcWorldStreamer>();
	TArray<UStaticMeshComponent*> Geometry;
	TArray<UAcParticlePrimitive*> Particles;
	// A glow card stand-in's sphere in a building: its custom data is its colour, and the ambient once
	// landed in its green (MATTEKAR-11).
	TArray<UStaticMeshComponent*> Glows;
	for (int32 Index = 0; Index < 2; ++Index)
	{
		const uint32 CellId = 0xC88C0184 + Index;
		FAcEnvCell& Cell = Streamer->State().EnvCellsByCell.FindOrAdd(CellId);
		Cell.bSeenOutsideKnown = true;
		Cell.bSeenOutside = true;
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Mesh);
		Actor->AddInstanceComponent(Mesh);
		Geometry.Add(Mesh);
		UAcParticlePrimitive* Particle = NewObject<UAcParticlePrimitive>(Actor);
		Actor->AddInstanceComponent(Particle);
		Particle->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::ParticleOpacity, 0.4f);
		Particles.Add(Particle);
		UStaticMeshComponent* Glow = AcGlowSphere::Create(*Actor, *Mesh);
		if (!TestNotNull(TEXT("glow sphere"), Glow)) { return false; }
		AcGlowSphere::SetShape(*Glow, 200.f, FLinearColor(.06f, .05f, .03f), 1.f);
		Glows.Add(Glow);
		if (Index == 0)
		{
			Streamer->State().EnvCellActors.FindOrAdd(CellId).Add(Actor);
		}
		else
		{
			Streamer->State().PendingEnvCellBuilds.FindOrAdd(CellId).Actors.Add(Actor);
		}
	}
	const TArray<float> ParticleData = Particles[0]->GetCustomPrimitiveData().Data;
	const TArray<float> GlowData = Glows[0]->GetCustomPrimitiveData().Data;
	float PreviousGeometryAmbient = 0.0f;
	for (const float Setting : { 1.0f, 2.0f, 0.0f })
	{
		Ambient->Set(Setting, SetBy);
		Streamer->ReapplyEnvCellInteriorAmbient();
		for (int32 Index = 0; Index < Geometry.Num(); ++Index)
		{
			const TArray<float>& Data = Geometry[Index]->GetCustomPrimitiveData().Data;
			if (!TestTrue(TEXT("room geometry receives ambient data"), Data.IsValidIndex(AcPrimitiveDataSlots::InteriorAmbient)))
			{
				return false;
			}
			TestTrue(TEXT("room geometry responds to each ambient change"),
				Setting > 0.0f ? Data[AcPrimitiveDataSlots::InteriorAmbient] > PreviousGeometryAmbient : Data[AcPrimitiveDataSlots::InteriorAmbient] == 0.0f);
			TestTrue(TEXT("ambient refresh preserves particle emission and opacity"),
				Particles[Index]->GetCustomPrimitiveData().Data == ParticleData);
			TestTrue(TEXT("ambient refresh preserves a glow sphere's colour and shape"),
				Glows[Index]->GetCustomPrimitiveData().Data == GlowData);
		}
		PreviousGeometryAmbient = Geometry[0]->GetCustomPrimitiveData().Data[AcPrimitiveDataSlots::InteriorAmbient];
	}
	return true;
}
#endif
