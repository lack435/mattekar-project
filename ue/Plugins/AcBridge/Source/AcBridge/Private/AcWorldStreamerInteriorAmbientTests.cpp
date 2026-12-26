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
#include "Util/AcConsoleVariableOverride.h"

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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWorldStreamerInteriorAmbientDriftTest,
	"Mattekar.Streaming.WorldStreamer.InteriorAmbientDriftsByBuilding",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWorldStreamerInteriorAmbientDriftTest::RunTest(const FString&)
{
	// Dawn and dusk move the glow a hair every frame (#9691): it reaches a few buildings a tick, never part of one.
	FAcConsoleVariableOverride Ambient;
	ON_SCOPE_EXIT { Ambient.Restore(); };
	Ambient.Apply(TEXT("ac.InteriorCellAmbient"), TEXT("10"));
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("world"), World)) { return false; }
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UAcWorldStreamer* Streamer = NewObject<UAcWorldStreamer>();
	constexpr int32 BuildingCount = 4;
	constexpr int32 MeshesPerRoom = 150;
	// One mesh of each building's two rooms, which a portal joins.
	TArray<TPair<UStaticMeshComponent*, UStaticMeshComponent*>> Buildings;
	for (int32 Building = 0; Building < BuildingCount; ++Building)
	{
		UStaticMeshComponent* Rooms[2] = {};
		for (int32 Room = 0; Room < 2; ++Room)
		{
			// The rooms of a building are not next to each other in the ids.
			const uint32 CellId = 0xC88C0100 + Building + Room * BuildingCount;
			FAcEnvCell& Cell = Streamer->State().EnvCellsByCell.FindOrAdd(CellId);
			Cell.bSeenOutsideKnown = true;
			Cell.bSeenOutside = true;
			Cell.Portals.AddDefaulted_GetRef().OtherCell = static_cast<uint16>(0x0100 + Building + (1 - Room) * BuildingCount);
			AActor* Actor = World->SpawnActor<AActor>();
			for (int32 Index = 0; Index < MeshesPerRoom; ++Index)
			{
				Rooms[Room] = NewObject<UStaticMeshComponent>(Actor);
				Actor->AddInstanceComponent(Rooms[Room]);
			}
			Streamer->State().EnvCellActors.FindOrAdd(CellId).Add(Actor);
		}
		Buildings.Emplace(Rooms[0], Rooms[1]);
	}
	const auto Glow = [](const UStaticMeshComponent* Mesh)
	{
		const TArray<float>& Data = Mesh->GetCustomPrimitiveData().Data;
		return Data.IsValidIndex(AcPrimitiveDataSlots::InteriorAmbient) ? Data[AcPrimitiveDataSlots::InteriorAmbient] : -1.f;
	};
	const auto CountAt = [&](float Value)
	{
		int32 Count = 0;
		for (const TPair<UStaticMeshComponent*, UStaticMeshComponent*>& Building : Buildings)
		{
			TestEqual(TEXT("both rooms of a building hold one value"), Glow(Building.Key), Glow(Building.Value));
			Count += Glow(Building.Key) == Value ? 1 : 0;
		}
		return Count;
	};
	Streamer->ReapplyEnvCellInteriorAmbient();
	const float Before = Glow(Buildings[0].Key);
	TestTrue(TEXT("the first pass lights every building"), Before > 0.f && CountAt(Before) == BuildingCount);

	Ambient.Set(TEXT("10.01"));
	Streamer->ReapplyEnvCellInteriorAmbient();
	const int32 Untouched = CountAt(Before);
	TestTrue(TEXT("a drift reaches some buildings on the first tick"), Untouched > 0 && Untouched < BuildingCount);
	for (int32 Tick = 0; Tick < BuildingCount; ++Tick) { Streamer->ReapplyEnvCellInteriorAmbient(); }
	const float Drifted = Glow(Buildings[0].Key);
	TestTrue(TEXT("and all of them exactly within a few"), Drifted > Before && CountAt(Drifted) == BuildingCount);

	// A value that moves again mid-pass still ends exact everywhere.
	Ambient.Set(TEXT("10.02"));
	Streamer->ReapplyEnvCellInteriorAmbient();
	Ambient.Set(TEXT("10.03"));
	for (int32 Tick = 0; Tick < 2 * BuildingCount; ++Tick) { Streamer->ReapplyEnvCellInteriorAmbient(); }
	TestTrue(TEXT("a moving value settles"), Glow(Buildings[0].Key) > Drifted && CountAt(Glow(Buildings[0].Key)) == BuildingCount);

	// A room that joins mid-pass has the value of that tick: the rest of its building takes it in the same tick.
	Ambient.Set(TEXT("10.04"));
	Streamer->ReapplyEnvCellInteriorAmbient();
	const TArray<TArray<uint32>>& Waiting = Streamer->State().RoomAmbient.Buildings;
	if (TestTrue(TEXT("a building still waits for its turn"), !Waiting.IsEmpty() && Waiting[0].Num() == 2))
	{
		const uint32 Joined = Waiting[0][0];
		const int32 Building = static_cast<int32>(Joined - 0xC88C0100) % BuildingCount;
		const float Held = Glow(Buildings[Building].Key);
		Streamer->State().RoomAmbient.Joined.Add(Joined);
		Streamer->MatchJoinedRoomGlow();
		TestTrue(TEXT("the joined room's building moves on whole"), Glow(Buildings[Building].Key) > Held &&
			Glow(Buildings[Building].Key) == Glow(Buildings[Building].Value));
	}

	Ambient.Set(TEXT("20"));
	Streamer->ReapplyEnvCellInteriorAmbient();
	TestEqual(TEXT("a jump reaches every building at once"), CountAt(Glow(Buildings[0].Key)), BuildingCount);
	TestTrue(TEXT("at the new value"), Glow(Buildings[0].Key) > 1.9f * Before);
	return true;
}
#endif
