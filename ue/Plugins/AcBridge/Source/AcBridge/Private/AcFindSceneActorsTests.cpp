#if WITH_DEV_AUTOMATION_TESTS

#include "AcWorldStreamer.h"
#include "AcWorldStreamerHelpers.h"
#include "AcWorldStreamerState.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// The answers are kept while nothing streams (#9386), so every way one can change has to show on the next call.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFindSceneActorsTest, "Mattekar.Streaming.FindSceneActors",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFindSceneActorsTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UAcWorldStreamer* Streamer = NewObject<UAcWorldStreamer>();
	constexpr uint32 Block = 0xDA55;
	constexpr uint32 Model = 0x01000D15;
	const auto Spawn = [World]()
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Mesh);
		Mesh->RegisterComponent();
		return Actor;
	};
	const auto Find = [Streamer](uint32 InBlock, uint32 InModel)
	{
		TArray<AActor*> Found;
		Streamer->FindSceneActors(InBlock, InModel, Found);
		return Found;
	};
	TestEqual(TEXT("an unbuilt block holds nothing"), Find(Block, Model).Num(), 0);

	AActor* First = Spawn();
	AcWorldStreamerPrivate::TagSourceModel(*First->GetRootComponent(), Model);
	Streamer->State().SceneActors.Add(Block, {First});
	Streamer->MarkResidencyChanged();
	TestEqual(TEXT("a block that streams in answers at once"), Find(Block, Model), TArray<AActor*>{First});
	TestEqual(TEXT("and again"), Find(Block, Model), TArray<AActor*>{First});
	TestEqual(TEXT("another model is not it"), Find(Block, Model + 1).Num(), 0);
	TestEqual(TEXT("another block is not it"), Find(Block + 1, Model).Num(), 0);

	AActor* Second = Spawn();
	Streamer->State().SceneActors[Block].Add(Second);
	Streamer->MarkResidencyChanged();
	TestEqual(TEXT("an unstamped actor is not it"), Find(Block, Model), TArray<AActor*>{First});
	AcWorldStreamerPrivate::TagSourceModel(*Second->GetRootComponent(), Model);
	TestEqual(TEXT("one stamped later is, with no residency change"), Find(Block, Model), TArray<AActor*>({First, Second}));

	First->GetRootComponent()->DestroyComponent();
	TestEqual(TEXT("one whose stamped part went is not"), Find(Block, Model), TArray<AActor*>{Second});
	Second->Destroy();
	TestEqual(TEXT("nor one that was destroyed"), Find(Block, Model).Num(), 0);
	return true;
}

#endif
