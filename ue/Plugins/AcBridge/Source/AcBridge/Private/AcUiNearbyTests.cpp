#include "AcUiNearbyTestListener.h"

#include "AcUiNearby.h"

void UAcUiNearbyTestListener::HandleAppeared(const FAcUiNearbyObject& Object)
{
	FEventRecord Record;
	Record.Kind = TEXT("Appeared");
	Record.Object = Object;
	if (ObservedNearby)
	{
		FAcUiNearbyObject Found;
		Record.bLoadedAtCallback = ObservedNearby->IsLoaded();
		Record.bFoundAtCallback = ObservedNearby->FindObject(Object.Iid, Found);
	}
	Events.Add(MoveTemp(Record));
}

void UAcUiNearbyTestListener::HandleLeft(const FAcUiNearbyObject& Object)
{
	FEventRecord Record;
	Record.Kind = TEXT("Left");
	Record.Object = Object;
	if (ObservedNearby)
	{
		FAcUiNearbyObject Found;
		Record.bLoadedAtCallback = ObservedNearby->IsLoaded();
		Record.bFoundAtCallback = ObservedNearby->FindObject(Object.Iid, Found);
	}
	Events.Add(MoveTemp(Record));
}

void UAcUiNearbyTestListener::HandleChanged(const FAcUiNearbyObject& Object)
{
	FEventRecord Record;
	Record.Kind = TEXT("Changed");
	Record.Object = Object;
	if (ObservedNearby)
	{
		FAcUiNearbyObject Found;
		Record.bLoadedAtCallback = ObservedNearby->IsLoaded();
		Record.bFoundAtCallback = ObservedNearby->FindObject(Object.Iid, Found);
	}
	Events.Add(MoveTemp(Record));
}

void UAcUiNearbyTestListener::HandleLoaded(bool bLoaded)
{
	FEventRecord Record;
	Record.Kind = TEXT("Loaded");
	Record.bLoaded = bLoaded;
	Record.bLoadedAtCallback = ObservedNearby ? ObservedNearby->IsLoaded() : false;
	Events.Add(MoveTemp(Record));
}

#if WITH_DEV_AUTOMATION_TESTS

#include "AcNativeSessionTypes.h"
#include "AcUiModelTestAccess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"

static FAcNativeNearbyObject MakeNativeNearby(uint32 Id, const TCHAR* Name, float East, float North,
	uint32 ItemType = 0, uint32 DescFlags = 0, uint32 Wcid = 1, uint16 Instance = 1,
	bool bAttackable = false, bool bFellow = false, uint32 PetOwnerId = 0, uint32 StackSize = 0, bool bHook = false)
{
	FAcNativeNearbyObject Object;
	Object.ObjectId = Id;
	Object.Name = Name;
	Object.East = East;
	Object.North = North;
	Object.Up = 0.0f;
	Object.Distance = FVector3f(East, North, 0.0f).Size();
	Object.ItemType = ItemType;
	Object.DescriptionFlags = DescFlags;
	Object.Wcid = Wcid;
	Object.StackSize = StackSize;
	Object.Instance = Instance;
	Object.bAttackable = bAttackable;
	Object.bFellow = bFellow;
	Object.PetOwnerId = PetOwnerId;
	Object.bHook = bHook;
	return Object;
}

static void BindAll(UAcUiNearby& Nearby, UAcUiNearbyTestListener& Listener)
{
	Listener.ObservedNearby = &Nearby;
	Nearby.OnObjectAppeared.AddDynamic(&Listener, &UAcUiNearbyTestListener::HandleAppeared);
	Nearby.OnObjectLeft.AddDynamic(&Listener, &UAcUiNearbyTestListener::HandleLeft);
	Nearby.OnObjectChanged.AddDynamic(&Listener, &UAcUiNearbyTestListener::HandleChanged);
	Nearby.OnLoadedChanged.AddDynamic(&Listener, &UAcUiNearbyTestListener::HandleLoaded);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiNearbyKindsTest,
	"Mattekar.UI.Nearby.Kinds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiNearbyKindsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const auto Make = [](uint32 ItemType, uint32 DescFlags, bool bAttackable = false, bool bFellow = false,
		uint32 IconId = 0)
	{
		AcFindTarget::FNearbyObject Object;
		Object.ObjectIid = 1;
		Object.Name = TEXT("Test");
		Object.ItemType = ItemType;
		Object.DescriptionFlags = DescFlags;
		Object.bAttackable = bAttackable;
		Object.bFellow = bFellow;
		Object.IconId = IconId;
		return Object;
	};

	// Fellow is published as Player with bFellow=true (no separate Fellow kind).
	TestEqual(TEXT("fellow maps to Player"), UAcUiNearby::ClassifyObject(Make(0x10, 0x8, false, true)),
		EAcUiNearbyKind::Player);
	TestEqual(TEXT("player maps to Player"), UAcUiNearby::ClassifyObject(Make(0x10, 0x8, true, false)),
		EAcUiNearbyKind::Player);
	// Corpse stays Corpse even when its item type is Container and BF_STUCK is set.
	TestEqual(TEXT("corpse before container"), UAcUiNearby::ClassifyObject(Make(0x200, 0x2000 | 0x4)),
		EAcUiNearbyKind::Corpse);
	TestEqual(TEXT("portal by item type"), UAcUiNearby::ClassifyObject(Make(0x10000, 0)),
		EAcUiNearbyKind::Portal);
	TestEqual(TEXT("portal by flag"), UAcUiNearby::ClassifyObject(Make(0, 0x40000)),
		EAcUiNearbyKind::Portal);
	TestEqual(TEXT("lifestone by item type"), UAcUiNearby::ClassifyObject(Make(0x10000000, 0x4000)),
		EAcUiNearbyKind::Lifestone);
	TestEqual(TEXT("lifestone by flag"), UAcUiNearby::ClassifyObject(Make(0, 0x4000)),
		EAcUiNearbyKind::Lifestone);
	TestEqual(TEXT("vendor before npc"), UAcUiNearby::ClassifyObject(Make(0x10, 0x200)),
		EAcUiNearbyKind::Vendor);
	TestEqual(TEXT("attackable creature is monster"), UAcUiNearby::ClassifyObject(Make(0x10, 0x10, true)),
		EAcUiNearbyKind::Monster);
	TestEqual(TEXT("non-attackable creature is npc"), UAcUiNearby::ClassifyObject(Make(0x10, 0, false)),
		EAcUiNearbyKind::Npc);
	TestEqual(TEXT("door"), UAcUiNearby::ClassifyObject(Make(0x80, 0x1000)),
		EAcUiNearbyKind::Door);
	TestEqual(TEXT("sign by icon 1"), UAcUiNearby::ClassifyObject(Make(0x80, 0x4, false, false, 0x060012D3)),
		EAcUiNearbyKind::Sign);
	TestEqual(TEXT("sign by icon 2"), UAcUiNearby::ClassifyObject(Make(0x80, 0x4, false, false, 0x06002356)),
		EAcUiNearbyKind::Sign);
	// Placed container (chest/vault: Container + Stuck, not corpse).
	TestEqual(TEXT("stuck container is Container"), UAcUiNearby::ClassifyObject(Make(0x200, 0x1 | 0x4)),
		EAcUiNearbyKind::Container);
	// Loose ground items (not stuck, not creature, not corpse, not hook).
	TestEqual(TEXT("melee weapon on ground is Item"), UAcUiNearby::ClassifyObject(Make(0x1, 0)),
		EAcUiNearbyKind::Item);
	TestEqual(TEXT("pyreal stack on ground is Item"), UAcUiNearby::ClassifyObject(Make(0x40000, 0)),
		EAcUiNearbyKind::Item);
	TestEqual(TEXT("dropped backpack on ground is Item"), UAcUiNearby::ClassifyObject(Make(0x200, 0x1)),
		EAcUiNearbyKind::Item);
	// House hooks, stuck scenery/levers, and unknown retail contacts stay Other.
	TestEqual(TEXT("house hook is Other"), UAcUiNearby::ClassifyObject(Make(0x1, 0), true),
		EAcUiNearbyKind::Other);
	TestEqual(TEXT("stuck lever is Other"), UAcUiNearby::ClassifyObject(Make(0x80, 0x4)),
		EAcUiNearbyKind::Other);
	TestEqual(TEXT("unknown retail contact is Other"), UAcUiNearby::ClassifyObject(Make(0, 0)),
		EAcUiNearbyKind::Other);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiNearbyUnloadedAndEmptyTest,
	"Mattekar.UI.Nearby.UnloadedAndEmpty",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiNearbyUnloadedAndEmptyTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcUiNearby* Nearby = NewObject<UAcUiNearby>();
	UAcUiNearbyTestListener* Listener = NewObject<UAcUiNearbyTestListener>();
	BindAll(*Nearby, *Listener);

	TArray<FAcUiNearbyObject> List;
	FAcUiNearbyObject Found;
	TestFalse(TEXT("unloaded before first gather"), Nearby->IsLoaded());
	TestFalse(TEXT("GetObjects returns false while unloaded"), Nearby->GetObjects(List));
	TestTrue(TEXT("out list stays empty while unloaded"), List.IsEmpty());
	TestFalse(TEXT("FindObject returns false while unloaded"), Nearby->FindObject(1, Found));

	// First gather returns an empty list: loaded and empty is distinct from unloaded.
	FAcUiModelTestAccess::IngestNativeNearby(*Nearby, {});
	TestTrue(TEXT("loaded after empty gather"), Nearby->IsLoaded());
	TestTrue(TEXT("GetObjects returns true when loaded and empty"), Nearby->GetObjects(List));
	TestTrue(TEXT("out list is empty"), List.IsEmpty());
	TestEqual(TEXT("only Loaded(true) fired"), Listener->Events.Num(), 1);
	if (Listener->Events.Num() == 1)
	{
		TestEqual(TEXT("event kind"), Listener->Events[0].Kind, FString(TEXT("Loaded")));
		TestTrue(TEXT("loaded true"), Listener->Events[0].bLoaded);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiNearbyLifecycleTest,
	"Mattekar.UI.Nearby.AppearChangeLeaveAndGap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiNearbyLifecycleTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcUiNearby* Nearby = NewObject<UAcUiNearby>();
	UAcUiNearbyTestListener* Listener = NewObject<UAcUiNearbyTestListener>();
	BindAll(*Nearby, *Listener);

	const FAcNativeNearbyObject Drudge = MakeNativeNearby(0x80000001u, TEXT("Drudge Skulker"), 10.0f, 0.0f,
		0x10u, 0x10u, 193u, 7u, true, false, 0u, 0u);
	const FAcNativeNearbyObject Ally = MakeNativeNearby(0x50000002u, TEXT("Ann"), 0.0f, 20.0f,
		0x10u, 0x8u, 1u, 3u, false, false, 0u, 0u);
	const FAcNativeNearbyObject Pyreals = MakeNativeNearby(0x80000003u, TEXT("Pyreal"), 0.0f, 5.0f,
		0x40000u, 0u, 273u, 4u, false, false, 0u, 250u);

	// Initial gather facing North (heading 0): +X east -> right, +Y north -> ahead.
	FAcUiModelTestAccess::IngestNativeNearby(*Nearby, {Drudge, Ally, Pyreals}, 0.0f);
	TestTrue(TEXT("loaded"), Nearby->IsLoaded());
	TestEqual(TEXT("3 Appeared + 1 Loaded"), Listener->Events.Num(), 4);
	TestEqual(TEXT("Loaded fires last"), Listener->Events.Last().Kind, FString(TEXT("Loaded")));

	TArray<FAcUiNearbyObject> List;
	TestTrue(TEXT("GetObjects succeeds"), Nearby->GetObjects(List));
	if (TestEqual(TEXT("three objects returned"), List.Num(), 3))
	{
		TestEqual(TEXT("nearest first: Pyreals (5m)"), List[0].Iid, int64(0x80000003u));
		TestEqual(TEXT("pyreals are Item"), List[0].Kind, EAcUiNearbyKind::Item);
		TestEqual(TEXT("pyreals stack size"), List[0].StackSize, 250);
		TestEqual(TEXT("pyreals wcid"), List[0].Wcid, int64(273));

		TestEqual(TEXT("second: Drudge (10m)"), List[1].Iid, int64(0x80000001u));
		TestEqual(TEXT("drudge is Monster"), List[1].Kind, EAcUiNearbyKind::Monster);
		TestTrue(TEXT("drudge is attackable"), List[1].bAttackable);
		TestEqual(TEXT("non-stackable defaults to 1"), List[1].StackSize, 1);
		TestTrue(TEXT("drudge relative east -> +X right"), List[1].Relative.Equals(FVector(10.0, 0.0, 0.0), 0.01));
		TestTrue(TEXT("drudge distance"), FMath::IsNearlyEqual(List[1].Distance, 10.0f, 0.01f));

		TestEqual(TEXT("third: Ann (20m)"), List[2].Iid, int64(0x50000002u));
		TestEqual(TEXT("ann is Player"), List[2].Kind, EAcUiNearbyKind::Player);
		TestFalse(TEXT("ann not fellow yet"), List[2].bFellow);
	}

	// Movement + heading turn alone (facing East = 90 deg) must NOT fire any event, but updates Distance/Relative.
	Listener->Events.Reset();
	FAcNativeNearbyObject MovedDrudge = Drudge;
	MovedDrudge.East = 6.0f;
	MovedDrudge.North = 0.0f;
	MovedDrudge.Distance = 6.0f;
	FAcUiModelTestAccess::IngestNativeNearby(*Nearby, {MovedDrudge, Ally, Pyreals}, 90.0f);
	TestEqual(TEXT("movement alone broadcasts nothing"), Listener->Events.Num(), 0);
	FAcUiNearbyObject Found;
	TestTrue(TEXT("FindObject finds moved drudge"), Nearby->FindObject(0x80000001u, Found));
	TestTrue(TEXT("updated distance"), FMath::IsNearlyEqual(Found.Distance, 6.0f, 0.01f));
	TestTrue(TEXT("facing east, 6m east is +Y ahead"), Found.Relative.Equals(FVector(0.0, 6.0, 0.0), 0.01));

	// Fellowship join and stack split on the same identity update in place and fire OnObjectChanged (NOT Left/Appeared).
	FAcNativeNearbyObject FellowAnn = Ally;
	FellowAnn.bFellow = true;
	FAcNativeNearbyObject SplitPyreals = Pyreals;
	SplitPyreals.StackSize = 100u;
	FAcUiModelTestAccess::IngestNativeNearby(*Nearby, {MovedDrudge, FellowAnn, SplitPyreals}, 90.0f);
	TestEqual(TEXT("two metadata changes fired"), Listener->Events.Num(), 2);
	for (const UAcUiNearbyTestListener::FEventRecord& Record : Listener->Events)
	{
		TestEqual(TEXT("only Changed events"), Record.Kind, FString(TEXT("Changed")));
	}
	TestTrue(TEXT("FindObject Ann"), Nearby->FindObject(0x50000002u, Found));
	TestEqual(TEXT("fellow stays Kind Player"), Found.Kind, EAcUiNearbyKind::Player);
	TestTrue(TEXT("fellow flag set"), Found.bFellow);
	TestTrue(TEXT("FindObject Pyreals"), Nearby->FindObject(0x80000003u, Found));
	TestEqual(TEXT("updated stack size"), Found.StackSize, 100);

	// Brief gap (1 missed gather < ForgetAfterMisses = 2): Drudge stays live, no Left/Appeared.
	Listener->Events.Reset();
	FAcUiModelTestAccess::IngestNativeNearby(*Nearby, {FellowAnn, SplitPyreals}, 90.0f);
	TestEqual(TEXT("1 missed gather does not fire Left"), Listener->Events.Num(), 0);
	TestTrue(TEXT("still findable during brief gap"), Nearby->FindObject(0x80000001u, Found));

	// Drudge returns on next gather with same identity: still no Left/Appeared.
	FAcUiModelTestAccess::IngestNativeNearby(*Nearby, {MovedDrudge, FellowAnn, SplitPyreals}, 90.0f);
	TestEqual(TEXT("returning after brief gap fires nothing"), Listener->Events.Num(), 0);

	// Drudge absent for ForgetAfterMisses (2) consecutive gathers: fires Left and is removed.
	FAcUiModelTestAccess::IngestNativeNearby(*Nearby, {FellowAnn, SplitPyreals}, 90.0f);
	TestEqual(TEXT("miss 1 silent"), Listener->Events.Num(), 0);
	FAcUiModelTestAccess::IngestNativeNearby(*Nearby, {FellowAnn, SplitPyreals}, 90.0f);
	TestEqual(TEXT("miss 2 fires Left"), Listener->Events.Num(), 1);
	if (Listener->Events.Num() == 1)
	{
		TestEqual(TEXT("Left event"), Listener->Events[0].Kind, FString(TEXT("Left")));
		TestEqual(TEXT("left iid"), Listener->Events[0].Object.Iid, int64(0x80000001u));
		TestFalse(TEXT("already removed when Left fires"), Listener->Events[0].bFoundAtCallback);
	}
	TestFalse(TEXT("FindObject false after leaving"), Nearby->FindObject(0x80000001u, Found));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiNearbyIdReuseTest,
	"Mattekar.UI.Nearby.IdReuse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiNearbyIdReuseTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcUiNearby* Nearby = NewObject<UAcUiNearby>();
	UAcUiNearbyTestListener* Listener = NewObject<UAcUiNearbyTestListener>();
	BindAll(*Nearby, *Listener);

	// Same Iid, same Wcid, same Name, DIFFERENT Instance -> old leaves before new appears.
	const FAcNativeNearbyObject First = MakeNativeNearby(0x80000100u, TEXT("Drudge"), 10.0f, 0.0f,
		0x10u, 0x10u, 50u, 1u, true);
	FAcUiModelTestAccess::IngestNativeNearby(*Nearby, {First});
	Listener->Events.Reset();

	const FAcNativeNearbyObject ReusedImmediate = MakeNativeNearby(0x80000100u, TEXT("Drudge"), 12.0f, 0.0f,
		0x10u, 0x10u, 50u, 2u, true);
	FAcUiModelTestAccess::IngestNativeNearby(*Nearby, {ReusedImmediate});
	if (TestEqual(TEXT("Left then Appeared on new instance"), Listener->Events.Num(), 2))
	{
		TestEqual(TEXT("first Left"), Listener->Events[0].Kind, FString(TEXT("Left")));
		TestEqual(TEXT("then Appeared"), Listener->Events[1].Kind, FString(TEXT("Appeared")));
		TestTrue(TEXT("new object visible during Appeared"), Listener->Events[1].bFoundAtCallback);
	}

	// Reused during a 1-gather brief gap with new Instance and Wcid: never resurrects old object.
	Listener->Events.Reset();
	FAcUiModelTestAccess::IngestNativeNearby(*Nearby, {});
	TestEqual(TEXT("miss 1 silent"), Listener->Events.Num(), 0);
	const FAcNativeNearbyObject ReusedInGap = MakeNativeNearby(0x80000100u, TEXT("Mite"), 8.0f, 0.0f,
		0x10u, 0x10u, 51u, 3u, true);
	FAcUiModelTestAccess::IngestNativeNearby(*Nearby, {ReusedInGap});
	if (TestEqual(TEXT("Left then Appeared on gap reuse"), Listener->Events.Num(), 2))
	{
		TestEqual(TEXT("old Drudge Left"), Listener->Events[0].Kind, FString(TEXT("Left")));
		TestEqual(TEXT("old name"), Listener->Events[0].Object.Name, FString(TEXT("Drudge")));
		TestEqual(TEXT("new Mite Appeared"), Listener->Events[1].Kind, FString(TEXT("Appeared")));
		TestEqual(TEXT("new name"), Listener->Events[1].Object.Name, FString(TEXT("Mite")));
	}
	FAcUiNearbyObject Found;
	TestTrue(TEXT("FindObject returns new object"), Nearby->FindObject(0x80000100u, Found));
	TestEqual(TEXT("new wcid"), Found.Wcid, int64(51));

	// Reused after leaving cleanly (2 misses -> Left, then new object with same Iid -> Appeared).
	Listener->Events.Reset();
	FAcUiModelTestAccess::IngestNativeNearby(*Nearby, {});
	FAcUiModelTestAccess::IngestNativeNearby(*Nearby, {});
	TestEqual(TEXT("left after 2 misses"), Listener->Events.Num(), 1);
	TestFalse(TEXT("gone after leave"), Nearby->FindObject(0x80000100u, Found));

	Listener->Events.Reset();
	const FAcNativeNearbyObject ReusedAfterLeave = MakeNativeNearby(0x80000100u, TEXT("Sword"), 4.0f, 0.0f,
		0x1u, 0u, 99u, 4u, false);
	FAcUiModelTestAccess::IngestNativeNearby(*Nearby, {ReusedAfterLeave});
	if (TestEqual(TEXT("reused id appears fresh"), Listener->Events.Num(), 1))
	{
		TestEqual(TEXT("Appeared"), Listener->Events[0].Kind, FString(TEXT("Appeared")));
		TestEqual(TEXT("new kind is Item"), Listener->Events[0].Object.Kind, EAcUiNearbyKind::Item);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiNearbyPortalAndLogoffTest,
	"Mattekar.UI.Nearby.PortalAndLogoffClear",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiNearbyPortalAndLogoffTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcUiNearby* Nearby = NewObject<UAcUiNearby>();
	UAcUiNearbyTestListener* Listener = NewObject<UAcUiNearbyTestListener>();
	BindAll(*Nearby, *Listener);

	const FAcNativeNearbyObject OldPlace = MakeNativeNearby(0x80000201u, TEXT("Holtburg Portal"), 15.0f, 0.0f,
		0x10000u, 0x40000u, 10u, 1u);
	FAcUiModelTestAccess::IngestNativeNearby(*Nearby, {OldPlace});
	Listener->Events.Reset();

	// Portal clear: old objects leave, Loaded(false) fires, state is already unloaded during callbacks.
	FAcUiModelTestAccess::ClearNearby(*Nearby, true);
	TestFalse(TEXT("unloaded during/after portal clear"), Nearby->IsLoaded());
	TArray<FAcUiNearbyObject> List;
	TestFalse(TEXT("GetObjects false after portal clear"), Nearby->GetObjects(List));
	if (TestEqual(TEXT("Left + Loaded(false)"), Listener->Events.Num(), 2))
	{
		TestEqual(TEXT("old object Left"), Listener->Events[0].Kind, FString(TEXT("Left")));
		TestFalse(TEXT("already unloaded during Left"), Listener->Events[0].bLoadedAtCallback);
		TestFalse(TEXT("already gone during Left"), Listener->Events[0].bFoundAtCallback);
		TestEqual(TEXT("Loaded(false)"), Listener->Events[1].Kind, FString(TEXT("Loaded")));
		TestFalse(TEXT("loaded is false"), Listener->Events[1].bLoaded);
	}

	// Destination gather: only new place objects exist.
	Listener->Events.Reset();
	const FAcNativeNearbyObject NewPlace = MakeNativeNearby(0x80000202u, TEXT("Shoushi Lifestone"), 8.0f, 0.0f,
		0u, 0x4000u, 20u, 1u);
	FAcUiModelTestAccess::IngestNativeNearby(*Nearby, {NewPlace});
	TestTrue(TEXT("loaded at destination"), Nearby->IsLoaded());
	TestTrue(TEXT("GetObjects succeeds at destination"), Nearby->GetObjects(List));
	if (TestEqual(TEXT("only destination object present"), List.Num(), 1))
	{
		TestEqual(TEXT("destination iid"), List[0].Iid, int64(0x80000202u));
		TestEqual(TEXT("destination kind"), List[0].Kind, EAcUiNearbyKind::Lifestone);
	}

	// Logoff / bridge lost clears everything and notifies.
	Listener->Events.Reset();
	Nearby->OnBridgeLost();
	TestFalse(TEXT("unloaded after OnBridgeLost"), Nearby->IsLoaded());
	TestFalse(TEXT("GetObjects false after OnBridgeLost"), Nearby->GetObjects(List));
	if (TestEqual(TEXT("Left + Loaded(false) on logoff"), Listener->Events.Num(), 2))
	{
		TestEqual(TEXT("Left"), Listener->Events[0].Kind, FString(TEXT("Left")));
		TestEqual(TEXT("Loaded(false)"), Listener->Events[1].Kind, FString(TEXT("Loaded")));
		TestFalse(TEXT("loaded false"), Listener->Events[1].bLoaded);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiNearbyDemandTest,
	"Mattekar.UI.Nearby.DemandAndUnsubscribe",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiNearbyDemandTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcUiNearby* Nearby = NewObject<UAcUiNearby>();
	const double Now = FPlatformTime::Seconds();

	// No mod asking: zero demand.
	TestFalse(TEXT("no bound listener initially"), FAcUiModelTestAccess::HasNearbyLiveBoundListener(*Nearby));
	TestFalse(TEXT("not wanted when no mod asks"), FAcUiModelTestAccess::IsNearbyModWanted(*Nearby, Now));

	// Event-only mod (binds OnObjectAppeared, never calls IsLoaded/GetObjects/FindObject).
	UAcUiNearbyTestListener* EventOnly = NewObject<UAcUiNearbyTestListener>();
	Nearby->OnObjectAppeared.AddDynamic(EventOnly, &UAcUiNearbyTestListener::HandleAppeared);
	TestTrue(TEXT("event-only listener detected"), FAcUiModelTestAccess::HasNearbyLiveBoundListener(*Nearby));
	TestTrue(TEXT("event-only listener activates gather"), FAcUiModelTestAccess::IsNearbyModWanted(*Nearby, Now));

	FAcUiModelTestAccess::IngestNativeNearby(*Nearby, {MakeNativeNearby(0x80000301u, TEXT("Drudge"), 5.0f, 0.0f,
		0x10u, 0x10u, 10u, 1u, true)});
	TestEqual(TEXT("event-only mod received Appeared without polling"), EventOnly->Events.Num(), 1);

	// Panel removed (UAcHudPanel::NativeDestruct calls UnbindObject): gather stops immediately.
	Nearby->UnbindObject(EventOnly);
	TestFalse(TEXT("unbound after panel removal"), FAcUiModelTestAccess::HasNearbyLiveBoundListener(*Nearby));
	TestFalse(TEXT("gather stops immediately after panel removal"),
		FAcUiModelTestAccess::IsNearbyModWanted(*Nearby, Now));

	// Destroyed/GC'd listener without explicit unbind: stale entry is pruned and gather stops.
	UAcUiNearbyTestListener* Destroyed = NewObject<UAcUiNearbyTestListener>();
	Nearby->OnObjectLeft.AddDynamic(Destroyed, &UAcUiNearbyTestListener::HandleLeft);
	TestTrue(TEXT("bound before destroy"), FAcUiModelTestAccess::HasNearbyLiveBoundListener(*Nearby));
	Destroyed->MarkAsGarbage();
	TestFalse(TEXT("stale listener pruned"), FAcUiModelTestAccess::HasNearbyLiveBoundListener(*Nearby));
	TestFalse(TEXT("gather stops after listener destroyed"), FAcUiModelTestAccess::IsNearbyModWanted(*Nearby, Now));

	// Polling-only mod: calling GetObjects arms the poll lease, which expires once polling stops.
	TArray<FAcUiNearbyObject> List;
	Nearby->GetObjects(List);
	TestTrue(TEXT("poll arms gather"), FAcUiModelTestAccess::IsNearbyModWanted(*Nearby, FPlatformTime::Seconds()));
	TestFalse(TEXT("poll lease expires after silence"),
		FAcUiModelTestAccess::IsNearbyModWanted(*Nearby, FPlatformTime::Seconds() + UAcUiNearby::ModPollLeaseSeconds + 1.0));

	// Find Target consumer demand stays separate from mod demand.
	FAcUiModelTestAccess::SetNearbyPollLease(*Nearby, -1.0);
	Nearby->RequestConsumerGather(123.0);
	TestEqual(TEXT("consumer gather due recorded"), FAcUiModelTestAccess::GetNearbyConsumerGatherDue(*Nearby), 123.0);
	TestFalse(TEXT("consumer demand does not look like mod demand"),
		FAcUiModelTestAccess::IsNearbyModWanted(*Nearby, FPlatformTime::Seconds()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiNearbyWorldEdgeTest,
	"Mattekar.UI.Nearby.WorldEdgeTransitions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiNearbyWorldEdgeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcUiNearby* Nearby = NewObject<UAcUiNearby>();
	UAcUiNearbyTestListener* Listener = NewObject<UAcUiNearbyTestListener>();
	BindAll(*Nearby, *Listener);

	const FAcNativeNearbyObject Obj = MakeNativeNearby(0x80000401u, TEXT("Town Crier"), 5.0f, 0.0f,
		0x10u, 0u, 5u, 1u);
	// Baseline world edge.
	TestFalse(TEXT("initial non-teleport edge does not block gather"),
		FAcUiModelTestAccess::ObserveNearbyWorldEdge(*Nearby, 1u, 0x50000001, true, false, 10u, 1u));
	FAcUiModelTestAccess::IngestNativeNearby(*Nearby, {Obj});
	Listener->Events.Reset();

	// Active portal clears immediately and blocks gathering until it ends.
	TestTrue(TEXT("active portal blocks gather"),
		FAcUiModelTestAccess::ObserveNearbyWorldEdge(*Nearby, 1u, 0x50000001, true, true, 11u, 1u));
	TestFalse(TEXT("unloaded during active portal"), Nearby->IsLoaded());
	TestEqual(TEXT("Left + Loaded(false) on portal"), Listener->Events.Num(), 2);

	// Fast teleport where TeleportSeq advances without a lingering bActive frame still clears.
	TestFalse(TEXT("portal ended"),
		FAcUiModelTestAccess::ObserveNearbyWorldEdge(*Nearby, 1u, 0x50000001, true, false, 11u, 2u));
	FAcUiModelTestAccess::IngestNativeNearby(*Nearby, {Obj});
	Listener->Events.Reset();
	TestFalse(TEXT("fast teleport seq bump does not hold"),
		FAcUiModelTestAccess::ObserveNearbyWorldEdge(*Nearby, 1u, 0x50000001, true, false, 12u, 2u));
	TestFalse(TEXT("cleared on TeleportSeq change"), Nearby->IsLoaded());
	TestEqual(TEXT("Left + Loaded(false) on TeleportSeq change"), Listener->Events.Num(), 2);

	// NativeTeleportSeq bump clears too.
	FAcUiModelTestAccess::IngestNativeNearby(*Nearby, {Obj});
	Listener->Events.Reset();
	FAcUiModelTestAccess::ObserveNearbyWorldEdge(*Nearby, 1u, 0x50000001, true, false, 12u, 3u);
	TestFalse(TEXT("cleared on NativeTeleportSeq change"), Nearby->IsLoaded());

	// Character switch clears too.
	FAcUiModelTestAccess::IngestNativeNearby(*Nearby, {Obj});
	Listener->Events.Reset();
	FAcUiModelTestAccess::ObserveNearbyWorldEdge(*Nearby, 1u, 0x50000002, true, false, 12u, 3u);
	TestFalse(TEXT("cleared on character change"), Nearby->IsLoaded());

	// Bridge epoch change clears tracked objects and invalidates the live-pose frame cache so a new producer's
	// frame index cannot reuse an index map from the prior epoch.
	FAcUiModelTestAccess::IngestNativeNearby(*Nearby, {Obj});
	FAcUiModelTestAccess::SeedNearbyFrameCache(*Nearby, 42ull, 0xA9B40019u, 0x80000401u, 1u);
	TestTrue(TEXT("frame cache seeded before epoch change"), FAcUiModelTestAccess::IsNearbyFrameCacheValid(*Nearby));
	Listener->Events.Reset();
	FAcUiModelTestAccess::ObserveNearbyWorldEdge(*Nearby, 2u, 0x50000002, true, false, 12u, 3u);
	TestFalse(TEXT("cleared on bridge epoch change"), Nearby->IsLoaded());
	TestFalse(TEXT("frame cache invalidated on bridge epoch change"),
		FAcUiModelTestAccess::IsNearbyFrameCacheValid(*Nearby));

	// Even when no objects were tracked, an epoch change still invalidates a cached frame index.
	FAcUiModelTestAccess::SeedNearbyFrameCache(*Nearby, 1ull, 0xA9B40019u, 0x80000401u, 1u);
	FAcUiModelTestAccess::ObserveNearbyWorldEdge(*Nearby, 3u, 0x50000002, true, false, 12u, 3u);
	TestFalse(TEXT("frame cache invalidated on epoch change while empty"),
		FAcUiModelTestAccess::IsNearbyFrameCacheValid(*Nearby));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiNearbyLiveFramePoseTest,
	"Mattekar.UI.Nearby.LiveFramePose",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiNearbyLiveFramePoseTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	TUniquePtr<AcBridgeFrame> Frame = MakeUnique<AcBridgeFrame>();
	FMemory::Memzero(*Frame);
	Frame->header.flags = AC_FRAME_IN_WORLD;
	Frame->header.object_count = 3;
	Frame->objects[0].object_id = 0x50000001u;
	Frame->objects[0].cell_id = 0xA9B40019u;
	Frame->objects[0].origin = {10.0f, 20.0f, 0.0f};
	Frame->objects[1].object_id = 0x80000501u;
	Frame->objects[1].cell_id = 0xAAB40019u; // 1 landblock east (+192 m)
	Frame->objects[1].origin = {18.0f, 20.0f, 0.0f}; // +200 m east total
	Frame->objects[2].object_id = 0x80000502u;
	Frame->objects[2].cell_id = 0x01010100u; // dungeon cell in another landblock

	TMap<uint32, uint32> IndexByIid;
	IndexByIid.Add(0x80000501u, 1u);
	IndexByIid.Add(0x80000502u, 2u);
	TMap<uint32, uint16> Instances;
	Instances.Add(0x80000501u, 7u);
	Instances.Add(0x80000502u, 1u);

	// Player facing East: quaternion rotating +Y (0,1,0) to +X (1,0,0) is -90 deg around +Z.
	const FQuat4f FacingEast(FVector3f::UpVector, -HALF_PI);
	FVector Relative = FVector::ZeroVector;
	float Distance = 0.0f;
	TestTrue(TEXT("resolves live outdoor cross-landblock pose"),
		FAcUiModelTestAccess::ResolveNearbyPoseInFrame(*Frame, 0x80000501u, IndexByIid,
			Frame->objects[0].cell_id, FVector3f(10.0f, 20.0f, 0.0f), FacingEast, true, 7u, &Instances,
			Relative, Distance));
	TestTrue(TEXT("distance is 200 m"), FMath::IsNearlyEqual(Distance, 200.0f, 0.01f));
	TestTrue(TEXT("200 m east while facing east is +Y ahead"), Relative.Equals(FVector(0.0, 200.0, 0.0), 0.05));

	// Instance mismatch (reused id in live frame): refused so a departing object never reads the new object's pose.
	TestFalse(TEXT("rejects mismatched instance on reused id"),
		FAcUiModelTestAccess::ResolveNearbyPoseInFrame(*Frame, 0x80000501u, IndexByIid,
			Frame->objects[0].cell_id, FVector3f(10.0f, 20.0f, 0.0f), FacingEast, true, 6u, &Instances,
			Relative, Distance));

	// Cross-landblock dungeon cell is not in the same space as outdoors.
	TestFalse(TEXT("rejects dungeon cell from outdoors"),
		FAcUiModelTestAccess::ResolveNearbyPoseInFrame(*Frame, 0x80000502u, IndexByIid,
			Frame->objects[0].cell_id, FVector3f(10.0f, 20.0f, 0.0f), FacingEast, true, 1u, &Instances,
			Relative, Distance));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
