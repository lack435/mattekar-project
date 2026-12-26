#include "AcTownDecorationAssets.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcGeneralStore.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"
#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTownDecorationAssetsTest,
	"Mattekar.Rendering.TownDecorationAssets",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTownDecorationAssetsTest::RunTest(const FString&)
{
	using AcTownDecorationAssets::ESet;
	UAcWorldStreamer* Streamer = NewObject<UAcWorldStreamer>();
	TestTrue(TEXT("unrelated geometry is immediately ready"), Streamer->EnsureTownDecorationAssets(0xBA8A, 0));
	TestTrue(TEXT("unrelated geometry requests nothing"), Streamer->State().TownDecorationLoads.IsEmpty());
	const TArray<ESet> DeckSets = AcTownDecorationAssets::RequiredSets(0xAEAD, 0x01000C17);
	TestTrue(TEXT("shared tavern requests its complete prefab"), DeckSets.Contains(ESet::Tavern));
	TestFalse(TEXT("shared tavern does not load local pilot props"), DeckSets.Contains(ESet::Holtburg));
	// A trade prop requests its own kit wherever it stands, in a room or a dungeon (#7845).
	for (uint32 Prop : {0x01000075u, 0x01000E0Eu, 0x0200022Du})
	{
		TestTrue(TEXT("a trade prop prepares its kit anywhere"),
			AcTownDecorationAssets::RequiredSets(0x0119, Prop).Contains(ESet::TradeProps));
	}
	TestFalse(TEXT("a shared exterior does not load the room props"),
		AcTownDecorationAssets::RequiredSets(0xB0C6, 0x0100081C).Contains(ESet::TradeProps));
	TestTrue(TEXT("store rooms outside the pilot prepare their dressing"),
		AcTownDecorationAssets::RequiredSets(0xAEAD, 0x033D0004).Contains(ESet::GeneralStore));
	for (uint32 Stair : {0x020001B4u, 0x02000278u})
	{
		const TArray<ESet> Sets = AcTownDecorationAssets::RequiredSets(0xBA8A, Stair);
		TestTrue(TEXT("Shared stairs prepare their finish outside Holtburg"), Sets.Contains(ESet::Stairs));
		TestFalse(TEXT("Shared stairs do not load the whole town kit"), Sets.Contains(ESet::Holtburg));
	}

	// Exercise the actual nonblocking request and residency gate. Only the test
	// waits synchronously; production returns to the normal streaming tick. It waits on
	// every set each demand requires (#2782): Holtburg also needs its tree crowns, and when
	// an earlier test left the other sets resident, waiting on them no longer flushes that load.
	struct FDemand
	{
		uint32 Landblock = 0;
		uint32 ModelOrShape = 0;
	};
	const FDemand Demands[] = {{0xA9B4, AcGeneralStore::ExteriorId}, {0xBA8A, 0x02000278}};
	const TArray<ESet> StoreSets = AcTownDecorationAssets::RequiredSets(0xA9B4, AcGeneralStore::ExteriorId);
	TestTrue(TEXT("the store demand covers the town kit, its prefab and the tree crowns"),
		StoreSets.Contains(ESet::Holtburg) && StoreSets.Contains(ESet::GeneralStore)
		&& StoreSets.Contains(ESet::TreeCrowns));
	for (const FDemand& Demand : Demands)
	{
		Streamer->EnsureTownDecorationAssets(Demand.Landblock, Demand.ModelOrShape);
	}
	for (const FDemand& Demand : Demands)
	{
		for (const ESet Set : AcTownDecorationAssets::RequiredSets(Demand.Landblock, Demand.ModelOrShape))
		{
			const TSharedPtr<FAcTownDecorationLoad> Load = Streamer->State().TownDecorationLoads.FindRef(static_cast<uint8>(Set));
			const TSharedPtr<FStreamableHandle> Handle = Load ? Load->Handle : nullptr;
			if (!TestTrue(TEXT("demand creates an async handle"), Handle.IsValid())) { return false; }
			if (!Handle->HasLoadCompleted())
			{
				TestFalse(TEXT("pending decoration holds realization"),
					Streamer->EnsureTownDecorationAssets(Demand.Landblock, Demand.ModelOrShape));
			}
			Handle->WaitUntilComplete(10.0f);
			TestTrue(TEXT("async asset request completes"), Handle->HasLoadCompleted());
			for (const FSoftObjectPath& Path : AcTownDecorationAssets::Paths(Set))
			{
				TestNotNull(*FString::Printf(TEXT("prepared dependency resolves: %s"), *Path.ToString()), Path.ResolveObject());
			}
		}
		TestTrue(TEXT("prepared decoration no longer holds realization"),
			Streamer->EnsureTownDecorationAssets(Demand.Landblock, Demand.ModelOrShape));
	}
	const TSharedPtr<FStreamableHandle> Resident = Streamer->State().TownDecorationLoads.FindRef(static_cast<uint8>(ESet::Holtburg))->Handle;
	Streamer->ResetHoltburgDetail(true);
	TestTrue(TEXT("bridge loss retains the same bounded decoration cache"),
		Resident == Streamer->State().TownDecorationLoads.FindRef(static_cast<uint8>(ESet::Holtburg))->Handle);
	Streamer->ResetHoltburgDetail(false);
	TestTrue(TEXT("shutdown releases decoration residency"), Streamer->State().TownDecorationLoads.IsEmpty());
	TestFalse(TEXT("released handles are no longer active"), Resident->IsActive());

	// #4807: a landblock-requested set is released once none of the landblocks that asked for it has been
	// resident for the grace period. A resident landblock keeps it, a dungeon by its rooms alone (#9608).
	{
		const uint8 TownKit = static_cast<uint8>(ESet::Holtburg);   // only the store landblock asks for it
		const uint8 Stairs = static_cast<uint8>(ESet::Stairs);
		const uint8 Chamber = static_cast<uint8>(ESet::FurnishedChamber);
		const uint8 Entrance = static_cast<uint8>(ESet::SandEntrance);
		Streamer->EnsureTownDecorationAssets(0xA9B4, AcGeneralStore::ExteriorId);
		Streamer->EnsureTownDecorationAssets(0xBA8A, 0x02000278);
		Streamer->EnsureTownDecorationSet(ESet::FurnishedChamber, 0x8C04);
		Streamer->EnsureTownDecorationSet(ESet::SandEntrance, 0xA9B4);
		Streamer->SandEntranceDressing = NewObject<UStaticMesh>();
		Streamer->State().SceneryActors.Add(0xBA8A, nullptr); // the stairs' landblock stays resident
		Streamer->State().EnvCellActors.Add(0x8C040100u); // one room of the dungeon stands
		Streamer->ReleaseUnusedTownDecorationSets(1000.0);
		Streamer->ReleaseUnusedTownDecorationSets(1029.0);
		TestTrue(TEXT("a set is kept through the grace period"), Streamer->State().TownDecorationLoads.Contains(TownKit));
		Streamer->ReleaseUnusedTownDecorationSets(1031.0);
		TestFalse(TEXT("a set no resident landblock needs is released after the grace period"),
			Streamer->State().TownDecorationLoads.Contains(TownKit));
		TestTrue(TEXT("a resident landblock keeps its set"), Streamer->State().TownDecorationLoads.Contains(Stairs));
		TestTrue(TEXT("a standing room keeps its dungeon set"), Streamer->State().TownDecorationLoads.Contains(Chamber));
		TestFalse(TEXT("the desert entrance set goes like a town's"), Streamer->State().TownDecorationLoads.Contains(Entrance));
		TestNull(TEXT("its fitted bank goes with it"), Streamer->SandEntranceDressing.Get());
		Streamer->State().EnvCellActors.Reset();
		Streamer->ReleaseUnusedTownDecorationSets(1040.0);
		TestTrue(TEXT("a dungeon set is kept through the grace period"), Streamer->State().TownDecorationLoads.Contains(Chamber));
		Streamer->ReleaseUnusedTownDecorationSets(1071.0);
		TestFalse(TEXT("a dungeon set goes once its last room has"), Streamer->State().TownDecorationLoads.Contains(Chamber));
		Streamer->EnsureTownDecorationAssets(0xA9B4, AcGeneralStore::ExteriorId);
		TestTrue(TEXT("a released set is requested again when a landblock needs it"),
			Streamer->State().TownDecorationLoads.Contains(TownKit));
		Streamer->State().SceneryActors.Reset();
		Streamer->ResetTownDecorationAssets();
	}

	// The asset manager may refuse a request. Its null handle is a terminal
	// optional-content failure, not an endless retry or a synchronous fallback.
	Streamer->State().TownDecorationLoads.Add(static_cast<uint8>(ESet::Tavern), MakeShared<FAcTownDecorationLoad>());
	Streamer->State().TownDecorationLoads.Add(static_cast<uint8>(ESet::SharedBuildings), MakeShared<FAcTownDecorationLoad>());
	TestTrue(TEXT("failed optional set does not hold the portal"), Streamer->EnsureTownDecorationAssets(0xAEAD, 0x01000C17));
	TestNull(TEXT("missing decoration keeps original visuals without loading"),
		AcTownDecorationAssets::Resolve<UStaticMesh>(TEXT("/Game/Mattekar/Tests/MissingTownDecoration")));
	Streamer->ResetTownDecorationAssets();
	return true;
}
#endif
