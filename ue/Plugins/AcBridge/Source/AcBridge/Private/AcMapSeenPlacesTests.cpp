#include "AcMapSeenPlaces.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcMapCoordinates.h"
#include "AcUiModelTestAccess.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "MattekarMapSubsystem.h"

static FAcSeenPlace MakeSighting(EAcSeenPlaceKind Kind, uint32 Landblock, double X, double Y, const TCHAR* Name,
	const TCHAR* Destination = TEXT(""))
{
	FAcSeenPlace Place;
	Place.Kind = Kind;
	Place.Landblock = Landblock;
	Place.Local = FVector2D(X, Y);
	Place.Name = Name;
	Place.Destination = Destination;
	return Place;
}

// ADR 0026: one sighting of a known place updates it, a new one is added; a vendor's small steps do not save; a
// damaged file is left alone.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapSeenPlaceStoreTest,
	"Mattekar.UI.Map.SeenPlaces.Store",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapSeenPlaceStoreTest::RunTest(const FString&)
{
	const FString ScratchDir = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("SeenPlacesTests"),
		FGuid::NewGuid().ToString());
	ON_SCOPE_EXIT
	{
		IFileManager::Get().DeleteDirectory(*ScratchDir, false, true);
	};
	const FString Path = FPaths::Combine(ScratchDir, TEXT("5000000A.json"));
	constexpr uint32 Player = 0x5000000Au;
	FAcSeenPlaceStore Store;
	FString Diagnostic;
	Store.LoadFromPath(Player, Path, Diagnostic);
	TestTrue(TEXT("a character with no file starts writable"), Store.IsWritable());
	TestEqual(TEXT("and with no places"), Store.GetPlaces().Num(), 0);

	TestTrue(TEXT("a lifestone seen is added"),
		Store.Observe(MakeSighting(EAcSeenPlaceKind::Lifestone, 0xA9B4, 100.0, 50.0, TEXT("Life Stone"))));
	TestFalse(TEXT("seen again where it stands, nothing changes"),
		Store.Observe(MakeSighting(EAcSeenPlaceKind::Lifestone, 0xA9B4, 100.04, 50.0, TEXT("Life Stone"))));
	TestTrue(TEXT("an unnamed portal is added"),
		Store.Observe(MakeSighting(EAcSeenPlaceKind::Portal, 0xA9B4, 10.0, 10.0, TEXT(""))));
	TestTrue(TEXT("its name, once the client has it, is learned"),
		Store.Observe(MakeSighting(EAcSeenPlaceKind::Portal, 0xA9B4, 10.0, 10.0, TEXT("Portal to Glenden Wood"))));
	TestTrue(TEXT("and its destination, once examined"),
		Store.Observe(MakeSighting(EAcSeenPlaceKind::Portal, 0xA9B4, 10.0, 10.0, TEXT("Portal to Glenden Wood"),
			TEXT("Glenden Wood"))));
	TestTrue(TEXT("a vendor is added"),
		Store.Observe(MakeSighting(EAcSeenPlaceKind::Vendor, 0xA9B4, 60.0, 60.0, TEXT("Renald the Grocer"))));
	TestFalse(TEXT("a vendor's small step does not move it"),
		Store.Observe(MakeSighting(EAcSeenPlaceKind::Vendor, 0xA9B4, 61.0, 60.5, TEXT("Renald the Grocer"))));
	TestTrue(TEXT("a vendor across the shop with another name is another vendor"),
		Store.Observe(MakeSighting(EAcSeenPlaceKind::Vendor, 0xA9B4, 64.0, 60.0, TEXT("Thomas the Armorer"))));
	TestTrue(TEXT("a vendor seen 6 m on is the same one, moved"),
		Store.Observe(MakeSighting(EAcSeenPlaceKind::Vendor, 0xA9B4, 54.0, 60.0, TEXT("Renald the Grocer"))));
	// The client has not named this one yet: it may be anyone in the shop, so it moves no named vendor and adds nothing.
	TestFalse(TEXT("an unnamed sighting beside a named vendor changes nothing"),
		Store.Observe(MakeSighting(EAcSeenPlaceKind::Vendor, 0xA9B4, 58.0, 60.0, TEXT(""))));
	const FAcSeenPlace* Renald = Store.GetPlaces().FindByPredicate(
		[](const FAcSeenPlace& Place) { return Place.Name == TEXT("Renald the Grocer"); });
	TestTrue(TEXT("Renald stays where he was seen"), Renald && Renald->Local.Equals(FVector2D(54.0, 60.0), 1e-9));
	// Across a landblock edge: (191, y) in 0xA9B4 and (1, y) in 0xAAB4, the next landblock east, are 2 m apart.
	TestTrue(TEXT("a lifestone by its landblock's east edge is added"),
		Store.Observe(MakeSighting(EAcSeenPlaceKind::Lifestone, 0xA9B4, 191.0, 120.0, TEXT("Edge Stone"))));
	TestFalse(TEXT("seen from the next landblock, it is the same one"),
		Store.Observe(MakeSighting(EAcSeenPlaceKind::Lifestone, 0xAAB4, 1.0, 120.0, TEXT("Edge Stone"))));
	TestEqual(TEXT("five places in all"), Store.GetPlaces().Num(), 5);
	TestFalse(TEXT("a point outside its landblock is refused"),
		Store.Observe(MakeSighting(EAcSeenPlaceKind::Portal, 0xA9B4, 192.0, 10.0, TEXT("Edge"))));
	TestFalse(TEXT("a landblock off the map is refused"),
		Store.Observe(MakeSighting(EAcSeenPlaceKind::Portal, 0xFFB4, 10.0, 10.0, TEXT("Off"))));

	const TArray<FAcSeenPlace> Seen = Store.GetPlaces();
	TestTrue(TEXT("the places save"), Store.SaveIfDirty(Diagnostic));
	FAcSeenPlaceStore Reloaded;
	Reloaded.LoadFromPath(Player, Path, Diagnostic);
	TestEqual(TEXT("the reload's diagnostic"), Diagnostic, FString());
	TestEqual(TEXT("every place reloads"), Reloaded.GetPlaces().Num(), Seen.Num());
	for (int32 Index = 0; Index < FMath::Min(Seen.Num(), Reloaded.GetPlaces().Num()); ++Index)
	{
		const FAcSeenPlace& Before = Seen[Index];
		const FAcSeenPlace& After = Reloaded.GetPlaces()[Index];
		TestTrue(*FString::Printf(TEXT("place %d reloads as it was"), Index),
			Before.Kind == After.Kind && Before.Landblock == After.Landblock && Before.Local.Equals(After.Local, 1e-9) &&
			Before.Name == After.Name && Before.Destination == After.Destination);
	}
	const FAcSeenPlace* Portal = Reloaded.GetPlaces().FindByPredicate(
		[](const FAcSeenPlace& Place) { return Place.Kind == EAcSeenPlaceKind::Portal; });
	if (TestNotNull(TEXT("the portal reloads"), Portal))
	{
		TestEqual(TEXT("with its name"), Portal->Name, FString(TEXT("Portal to Glenden Wood")));
		TestEqual(TEXT("and its destination"), Portal->Destination, FString(TEXT("Glenden Wood")));
	}

	FAcSeenPlaceStore Other;
	Other.LoadFromPath(0x5000000Bu, Path, Diagnostic);
	TestFalse(TEXT("another character's file is not read as this one's"), Other.IsWritable());
	TestEqual(TEXT("and shows none of its places"), Other.GetPlaces().Num(), 0);

	const FString Damaged = TEXT("{\"schema\":1,\"player_iid\":\"0x5000000A\",\"places\":[{\"kind\":\"tower\"}]}");
	TestTrue(TEXT("a damaged file writes"), FFileHelper::SaveStringToFile(Damaged, *Path));
	FAcSeenPlaceStore Broken;
	Broken.LoadFromPath(Player, Path, Diagnostic);
	TestFalse(TEXT("a damaged file is read-only"), Broken.IsWritable());
	TestFalse(TEXT("and says why"), Diagnostic.IsEmpty());
	TestTrue(TEXT("this session still remembers what it sees"),
		Broken.Observe(MakeSighting(EAcSeenPlaceKind::Lifestone, 0xA9B4, 100.0, 50.0, TEXT("Life Stone"))));
	TestFalse(TEXT("but writes nothing"), Broken.SaveIfDirty(Diagnostic));
	FString OnDisk;
	FFileHelper::LoadFileToString(OnDisk, *Path);
	TestEqual(TEXT("the damaged file is left as it was"), OnDisk, Damaged);
	return true;
}

// ADR 0026: what the character has seen shows with the Map's locations, each kind under its own filter and closer in than
// the game's own locations, and a forget clears them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapSeenPlacesShowTest,
	"Mattekar.UI.Map.SeenPlaces.ShowOnTheMap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapSeenPlacesShowTest::RunTest(const FString&)
{
	const FString ScratchDir = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("SeenPlacesTests"),
		FGuid::NewGuid().ToString());
	ON_SCOPE_EXIT
	{
		IFileManager::Get().DeleteDirectory(*ScratchDir, false, true);
	};
	UGameInstance* GameInstance = NewObject<UGameInstance>(GEngine);
	UMattekarMapSubsystem* Map = NewObject<UMattekarMapSubsystem>(GameInstance);
	FAcUiModelTestAccess::PrepareMapSubsystem(*Map, ScratchDir);
	constexpr uint32 Player = 0x5000000Au;
	const FAcSeenPlace Sightings[] = {
		MakeSighting(EAcSeenPlaceKind::Portal, 0xA9B4, 10.0, 10.0, TEXT("Portal to Glenden Wood"), TEXT("Glenden Wood")),
		MakeSighting(EAcSeenPlaceKind::Lifestone, 0xA9B4, 100.0, 50.0, TEXT("Life Stone")),
		MakeSighting(EAcSeenPlaceKind::Vendor, 0xA9B4, 150.0, 150.0, TEXT("Renald the Grocer")),
	};
	Map->ObserveSeenPlaces(Player, Sightings, 100.0);
	TestEqual(TEXT("the three places are remembered"), Map->GetSeenPlaceCount(), 3);

	const FBox2D World(FVector2D(0.0, 0.0), FVector2D(1.0, 1.0));
	const auto Find = [Map, &World](int32 Level, const TCHAR* Name)
	{
		TArray<FMattekarMapPoiFeature> Features;
		Map->QueryPoiFeatures(Level, World, Features);
		const FMattekarMapPoiFeature* Found = Features.FindByPredicate(
			[Name](const FMattekarMapPoiFeature& Feature) { return Feature.Name == Name; });
		return Found ? TOptional<FMattekarMapPoiFeature>(*Found) : TOptional<FMattekarMapPoiFeature>();
	};
	const TOptional<FMattekarMapPoiFeature> Portal = Find(0, TEXT("Portal to Glenden Wood"));
	if (TestTrue(TEXT("the portal shows close in"), Portal.IsSet()))
	{
		TestEqual(TEXT("as a portal"), Portal->Category, FString(TEXT("portal_hub")));
		TestEqual(TEXT("seen"), Portal->Origin, EAcMapPoiOrigin::Seen);
		TestEqual(TEXT("its destination its description"), Portal->Description, FString(TEXT("Destination: Glenden Wood")));
		FVector2D Expected;
		double EastWest = 0.0;
		double NorthSouth = 0.0;
		AcMapCoordinates::FromLandblockLocal(0xA9B4, 10.0, 10.0, Expected, EastWest, NorthSouth);
		TestTrue(TEXT("where it stands"), Portal->Normalized.Equals(Expected, 1e-9));
	}
	const TOptional<FMattekarMapPoiFeature> Lifestone = Find(0, TEXT("Life Stone"));
	TestTrue(TEXT("the lifestone shows with its own symbol"), Lifestone.IsSet() && Lifestone->IconKey == TEXT("lifestone"));
	TestTrue(TEXT("the vendor shows close in"), Find(0, TEXT("Renald the Grocer")).IsSet());
	TestFalse(TEXT("the vendor is not drawn at a town's scale"), Find(4, TEXT("Renald the Grocer")).IsSet());
	TestFalse(TEXT("nor the lifestone at the overview"), Find(6, TEXT("Life Stone")).IsSet());

	Map->SetPoiCategoryVisible(TEXT("vendor"), false);
	TestFalse(TEXT("the Vendors filter hides the vendor"), Find(0, TEXT("Renald the Grocer")).IsSet());
	TestTrue(TEXT("and only the vendor"), Find(0, TEXT("Life Stone")).IsSet());
	Map->SetPoiCategoryVisible(TEXT("vendor"), true);

	// Another character has seen none of them; this one's come back when it returns.
	Map->ObserveSeenPlaces(0x5000000Bu, {}, 101.0);
	TestEqual(TEXT("another character has seen nothing"), Map->GetSeenPlaceCount(), 0);
	TestFalse(TEXT("so nothing shows"), Find(0, TEXT("Life Stone")).IsSet());
	Map->ObserveSeenPlaces(Player, {}, 102.0);
	TestEqual(TEXT("the first character's places reload"), Map->GetSeenPlaceCount(), 3);

	TestEqual(TEXT("a forget forgets every place"), Map->ForgetSeenPlaces(), 3);
	TestFalse(TEXT("and the map draws none"), Find(0, TEXT("Life Stone")).IsSet());
	Map->ObserveSeenPlaces(0x5000000Bu, {}, 103.0);
	Map->ObserveSeenPlaces(Player, {}, 104.0);
	TestEqual(TEXT("the forget is saved"), Map->GetSeenPlaceCount(), 0);

	// A pinned place is the character's own: another character's map does not keep it pinned. (A click pins only with
	// "Zoom in when I click a location" off.)
	FConfigFile Options;
	Map->SetOptionsConfigForTesting(&Options);
	Map->SetClickZoomEnabled(false);
	Map->ObserveSeenPlaces(Player, Sightings, 104.5);
	TArray<FMattekarMapPoiFeature> Close;
	Map->QueryPoiFeatures(0, World, Close);
	if (const FMattekarMapPoiFeature* Seen = Close.FindByPredicate(
		[](const FMattekarMapPoiFeature& Feature) { return Feature.Origin == EAcMapPoiOrigin::Seen; }))
	{
		Map->ActivatePoiFeature(*Seen);
		TestTrue(TEXT("a seen place pins"), Map->IsPoiPinned(Seen->Id));
		Map->ObserveSeenPlaces(0x5000000Bu, Sightings, 104.6);
		TestFalse(TEXT("another character's same-numbered place is not pinned"), Map->IsPoiPinned(Seen->Id));
		Map->ObserveSeenPlaces(Player, {}, 104.7);
		Map->ForgetSeenPlaces();
		Map->ObserveSeenPlaces(0x5000000Bu, {}, 104.8);
		Map->ForgetSeenPlaces();
		Map->ObserveSeenPlaces(Player, {}, 104.9);
	}
	else
	{
		AddError(TEXT("no seen place to pin"));
	}

	// A portal the game's locations already mark (Holtburg's Town Network hub, 33.3E 42.3N, and the wiki's Holtburg
	// Meeting Hall entrance, 33.9E 42.2N) is not drawn twice.
	FString Error;
	TestTrue(TEXT("the shipped catalog loads"), FAcUiModelTestAccess::LoadMapCanonicalPois(*Map, Error));
	const FAcSeenPlace AtTheHub[] = {
		MakeSighting(EAcSeenPlaceKind::Portal, 0xA9B4, 14.4, 55.6, TEXT("Holtburg Town Portal")),
		MakeSighting(EAcSeenPlaceKind::Portal, 0xA9B4, 159.2, 39.0, TEXT("Holtburg Meeting Hall Portal")),
		MakeSighting(EAcSeenPlaceKind::Portal, 0xA9B4, 100.0, 100.0, TEXT("Portal to Glenden Wood")),
	};
	Map->ObserveSeenPlaces(Player, AtTheHub, 105.0);
	TestFalse(TEXT("the portal at the town's hub is the hub's"), Find(0, TEXT("Holtburg Town Portal")).IsSet());
	TestTrue(TEXT("the hub still shows"), Find(0, TEXT("Holtburg Town Network")).IsSet());
	TestFalse(TEXT("the portal at a dungeon's entrance is the dungeon's"),
		Find(0, TEXT("Holtburg Meeting Hall Portal")).IsSet());
	TestTrue(TEXT("the dungeon shows"), Find(0, TEXT("Holtburg Meeting Hall")).IsSet());
	TestTrue(TEXT("a portal nothing else marks shows"), Find(0, TEXT("Portal to Glenden Wood")).IsSet());
	return true;
}

// ADR 0026: a character's places whose save fails at a character switch are kept, not lost to the switch.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapSeenPlacesUnsavedTest,
	"Mattekar.UI.Map.SeenPlaces.KeptWhenASaveFails",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapSeenPlacesUnsavedTest::RunTest(const FString&)
{
	const FString ScratchDir = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("SeenPlacesTests"),
		FGuid::NewGuid().ToString());
	ON_SCOPE_EXIT
	{
		IFileManager::Get().DeleteDirectory(*ScratchDir, false, true);
	};
	UGameInstance* GameInstance = NewObject<UGameInstance>(GEngine);
	UMattekarMapSubsystem* Map = NewObject<UMattekarMapSubsystem>(GameInstance);
	FAcUiModelTestAccess::PrepareMapSubsystem(*Map, ScratchDir);
	// SeenPlaces is a file, so no file under it can be written.
	TestTrue(TEXT("a file where the directory goes writes"),
		FFileHelper::SaveStringToFile(FString(TEXT("x")), *FPaths::Combine(ScratchDir, TEXT("SeenPlaces"))));
	constexpr uint32 Player = 0x5000000Au;
	const FAcSeenPlace Sightings[] = {MakeSighting(EAcSeenPlaceKind::Lifestone, 0xA9B4, 100.0, 50.0, TEXT("Life Stone"))};
	Map->ObserveSeenPlaces(Player, Sightings, 100.0);
	Map->ObserveSeenPlaces(0x5000000Bu, {}, 101.0);
	TestEqual(TEXT("the other character has its own places"), Map->GetSeenPlaceCount(), 0);
	Map->ObserveSeenPlaces(Player, {}, 102.0);
	TestEqual(TEXT("the first character's unsaved place is still remembered"), Map->GetSeenPlaceCount(), 1);

	// Set aside again, the write still failing; once it can be written, leaving the world writes it.
	Map->ObserveSeenPlaces(0x5000000Bu, {}, 103.0);
	IFileManager::Get().Delete(*FPaths::Combine(ScratchDir, TEXT("SeenPlaces")));
	Map->FlushSeenPlaces();
	FAcSeenPlaceStore OnDisk;
	FString Diagnostic;
	OnDisk.LoadFromPath(Player, FPaths::Combine(ScratchDir, TEXT("SeenPlaces"), TEXT("5000000A.json")), Diagnostic);
	TestEqual(TEXT("the set-aside character's place is written at the flush"), OnDisk.GetPlaces().Num(), 1);
	return true;
}

#endif
