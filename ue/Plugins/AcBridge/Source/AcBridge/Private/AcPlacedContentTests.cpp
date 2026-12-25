#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeSubsystem.h"
#include "AcPlacedContent.h"
#include "AcWinterFestiveDomain.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerHelpers.h"
#include "AcWorldStreamerState.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPlacedContentWarningTest, "Mattekar.PlacedContent.Warning",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPlacedContentWarningTest::RunTest(const FString&)
{
	constexpr uint32 Block = 0xDA55;
	UAcPlacedContentDomain* Domain = NewObject<UAcPlacedContentDomain>();
	FAcPlacedContentCensus Census;
	FAcPlacedContentCount& Festive = Census.Systems[static_cast<int32>(EAcPlacedSystem::SeasonalDecorations)];
	int32 Described = 0;
	const auto Describe = [&Described]() { ++Described; return FString(TEXT("the host has no part Shell")); };

	// Rows kept back on purpose are not missing.
	Festive.AddLeftOut(TEXT("another season"));
	Domain->Judge(Block, 0, Census);
	TestFalse(TEXT("nothing left out makes a block suspect"), Domain->Suspect.Contains(Block));

	Festive.AddMissing(Describe);
	Festive.AddMissing(Describe);
	TestEqual(TEXT("only the first missing row is described"), Described, 1);

	AddExpectedMessagePlain(TEXT("none of the 2 seasonal_decorations rows stand in landblock 0xDA55. First: the host has no part Shell"),
		ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	Domain->Judge(Block, 0, Census);
	TestTrue(TEXT("the first count only marks the block"), Domain->Suspect.Contains(Block) && Domain->Warned.IsEmpty());
	Domain->Judge(Block, 0, Census);
	TestEqual(TEXT("the second count warns"), Domain->Warned.Num(), 1);
	// The block streams out and in again: it is said once.
	Domain->Judge(Block, 0, Census);
	Domain->Judge(Block, 0, Census);

	// One row standing is enough: the comparison between builds finds partial losses.
	Festive.AddStanding();
	Domain->Judge(Block + 1, 0, Census);
	Domain->Judge(Block + 1, 0, Census);
	TestEqual(TEXT("a block with something standing is silent"), Domain->Warned.Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPlacedContentFestiveTest, "Mattekar.PlacedContent.Festive",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPlacedContentFestiveTest::RunTest(const FString&)
{
	// #9531: the hosts stood, and no row could name their part.
	constexpr uint32 Block = 0xDA55;
	constexpr uint32 Model = 0x01000D15;
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	UStaticMesh* Art = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/SM_iron.SM_iron"));
	if (!TestNotNull(TEXT("test world"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UAcWorldStreamer* Streamer = NewObject<UAcWorldStreamer>();
	UAcWinterFestiveDomain* Domain = NewObject<UAcWinterFestiveDomain>();
	Domain->Subsystem = NewObject<UAcBridgeSubsystem>(World);
	Domain->Streamer = Streamer;
	ON_SCOPE_EXIT { Domain->Subsystem = nullptr; Domain->Streamer = nullptr; };

	AActor* Host = World->SpawnActor<AActor>();
	UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(Host);
	Mesh->SetStaticMesh(Art);
	Host->SetRootComponent(Mesh);
	Mesh->RegisterComponent();
	AcWorldStreamerPrivate::TagSourceModel(*Mesh, Model);
	AcWinterFestive::FPlacement Row;
	Row.Landblock = Block;
	Row.bHosted = true;
	Row.Host.ModelId = Model;
	Row.Host.WithinM = 1.0e9f;
	Row.Host.Part = TEXT("SM_Gone");
	Row.Meshes = {TEXT("/Game/StandIn/SM_Lantern.SM_Lantern")};
	Domain->Placements = {Row};
	Domain->Standing.SetNum(1);
	Domain->PlacedSeason = EAcSeason::Winter;
	Domain->PlacedWeight = 1.0f;
	const auto Count = [Domain](uint32 InBlock)
	{
		FAcPlacedContentCount Result;
		Domain->CountPlaced(InBlock, nullptr, Result);
		return Result;
	};
	TestEqual(TEXT("without its host a row is left out"), Count(Block).LeftOut.FindRef(TEXT("host not drawn")), 1);
	Streamer->State().SceneActors.Add(Block, {Host});
	Streamer->MarkResidencyChanged();
	const FAcPlacedContentCount Missing = Count(Block);
	TestTrue(TEXT("the host is there and nothing hangs on it"), Missing.IsNothingStanding());
	TestTrue(TEXT("the reason names the part"), Missing.FirstMissing.Contains(TEXT("SM_Lantern on host 0x01000D15: the host has no part SM_Gone")));
	Domain->Placements[0].Host.Part = AcWinterFestive::ShellPart;
	Mesh->SetVisibility(false);
	TestEqual(TEXT("a row whose host part is hidden is left out"), Count(Block).LeftOut.FindRef(TEXT("host part hidden")), 1);
	Mesh->SetVisibility(true);
	Domain->Placements[0].Host.Part = TEXT("SM_Gone");
	TestEqual(TEXT("another block has no rows"), Count(Block + 1).Expected, 0);
	Domain->Standing[0] = World->SpawnActor<AActor>();
	TestEqual(TEXT("a standing piece counts"), Count(Block).Standing, 1);
	Domain->PlacedSeason = EAcSeason::Default;
	const FAcPlacedContentCount OutOfSeason = Count(Block);
	TestTrue(TEXT("another season's row is left out"), OutOfSeason.Expected == 0 &&
		OutOfSeason.LeftOut.FindRef(TEXT("another season")) == 1);
	return true;
}

#endif
