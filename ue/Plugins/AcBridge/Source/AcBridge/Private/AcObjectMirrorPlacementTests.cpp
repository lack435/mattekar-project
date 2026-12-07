#include "AcObjectMirror.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcObjectMirrorHeldStaticPlacementTest,
	"Mattekar.Rendition.P2.ObjectMirrorHeldStaticPlacement",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcObjectMirrorHeldStaticPlacementTest::RunTest(const FString&)
{
	// #3816: a held item the client flags static rode its holder's hand as a static placement, so
	// it never settled and went Movable -> re-placed -> Static every frame.
	TestFalse(TEXT("a held item is never a static placement, even when flagged one"),
		UAcObjectMirror::WantsStaticPlacement(AC_OBJ_STATIC_PLACEMENT, /*bHeld=*/true));
	TestTrue(TEXT("an unheld static-flagged object stays a static placement"),
		UAcObjectMirror::WantsStaticPlacement(AC_OBJ_STATIC_PLACEMENT, /*bHeld=*/false));
	TestFalse(TEXT("an unflagged object is not a static placement"),
		UAcObjectMirror::WantsStaticPlacement(0u, /*bHeld=*/false));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcObjectMirrorHookPlacementTest,
	"Mattekar.Rendition.P2.ObjectMirrorHookPlacement",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcObjectMirrorHookPlacementTest::RunTest(const FString&)
{
	// #3969: ACE's house hook adopts its item's Setup at the item's HookPlacement (Hook 103 for nearly
	// every weenie; Other 102, 99 and 104-108 for a few), and retail poses the parts by it: a bow hangs
	// flat on the wall. Each selects its baked pose at placement_id + 1, held or not.
	for (const uint32 Placement : {99u, 102u, 103u, 104u, 105u, 106u, 107u, 108u})
	{
		TestTrue(FString::Printf(TEXT("%u is a hook placement"), Placement), UAcObjectMirror::IsHookPlacement(Placement));
		TestEqual(FString::Printf(TEXT("hook placement %u selects its pose variant"), Placement),
			UAcObjectMirror::WieldPlacementVariant(Placement, /*bHeld=*/false).Get(0), Placement + 1);
	}
	TestFalse(TEXT("Resting is not a hook placement"), UAcObjectMirror::IsHookPlacement(101));
	TestFalse(TEXT("a random scenery placement is not either"), UAcObjectMirror::IsHookPlacement(121));
	TestFalse(TEXT("so it stays canonical"), UAcObjectMirror::WieldPlacementVariant(121, /*bHeld=*/false).IsSet());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcObjectMirrorLooseObjectFlagsTest,
	"Mattekar.Rendition.P2.ObjectMirrorLooseObjectFlags",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcObjectMirrorLooseObjectFlagsTest::RunTest(const FString&)
{
	// What a player may drag off the ground: an item lying there, settled or not.
	TestTrue(TEXT("an item on the ground lies loose"),
		UAcObjectMirror::IsLooseObjectFlags(AC_OBJ_VISIBLE | AC_OBJ_IS_ITEM | AC_OBJ_STATIC_PLACEMENT));
	TestTrue(TEXT("so does one still falling"), UAcObjectMirror::IsLooseObjectFlags(AC_OBJ_VISIBLE | AC_OBJ_IS_ITEM));
	// #4883: what the bridge does not call an item (a weenie-less static, a stuck portal, a chest) does not, though
	// none of the excluded kinds says so.
	TestFalse(TEXT("what is not an item does not"),
		UAcObjectMirror::IsLooseObjectFlags(AC_OBJ_VISIBLE | AC_OBJ_STATIC_PLACEMENT));
	TestFalse(TEXT("nor a portal"), UAcObjectMirror::IsLooseObjectFlags(AC_OBJ_VISIBLE | AC_OBJ_IS_PORTAL));
	// #4742: a missile stopped being a solid fixture (the camera met every bolt as a wall), which was all that
	// kept an arrow or a thrown weapon in the air out of this set; it is an item by its weenie.
	TestFalse(TEXT("a missile in flight does not"),
		UAcObjectMirror::IsLooseObjectFlags(AC_OBJ_VISIBLE | AC_OBJ_IS_ITEM | AC_OBJ_IS_MISSILE));
	TestFalse(TEXT("nor one spent and hanging where it stopped"),
		UAcObjectMirror::IsLooseObjectFlags(
			AC_OBJ_VISIBLE | AC_OBJ_IS_ITEM | AC_OBJ_STATIC_PLACEMENT | AC_OBJ_IS_MISSILE));
	TestFalse(TEXT("a fixture does not"), UAcObjectMirror::IsLooseObjectFlags(AC_OBJ_VISIBLE | AC_OBJ_SOLID));
	TestFalse(TEXT("nor a door"), UAcObjectMirror::IsLooseObjectFlags(AC_OBJ_VISIBLE | AC_OBJ_IS_DOOR));
	TestFalse(TEXT("nor a house hook"), UAcObjectMirror::IsLooseObjectFlags(AC_OBJ_VISIBLE | AC_OBJ_HOUSE_HOOK));
	TestFalse(TEXT("nor a creature"), UAcObjectMirror::IsLooseObjectFlags(AC_OBJ_VISIBLE | AC_OBJ_IS_CREATURE));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcObjectMirrorAnimatedFixtureCameraTest,
	"Mattekar.Rendition.P2.ObjectMirrorAnimatedFixtureCamera",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcObjectMirrorAnimatedFixtureCameraTest::RunTest(const FString&)
{
	// A Frost Bolt (no motion table, so default-only) read visible|solid|nodraw for well over a quarter second before
	// its first missile bit, and again at its target's head when it landed, drawn in between: its camera proxies
	// pushed the follow camera off it at every cast.
	const uint32 HiddenSolid = AC_OBJ_VISIBLE | AC_OBJ_SOLID | AC_OBJ_NODRAW;
	TestFalse(TEXT("a new bolt, never drawn nor flown, does not stop the camera"),
		UAcObjectMirror::AnimatedFixtureBlocksCamera(HiddenSolid, true, false, false));
	TestFalse(TEXT("nor one in flight"),
		UAcObjectMirror::AnimatedFixtureBlocksCamera(AC_OBJ_VISIBLE | AC_OBJ_IS_MISSILE, true, true, true));
	TestFalse(TEXT("nor one landed, drawn as it flew"),
		UAcObjectMirror::AnimatedFixtureBlocksCamera(HiddenSolid, true, true, true));
	// A default-only fixture (the settlement marker, #3380) blocks as its static body did: while SOLID once drawn,
	// through NODRAW as well (the static path keeps a hidden fixture's collision, #1416).
	TestTrue(TEXT("a drawn default-only fixture blocks"),
		UAcObjectMirror::AnimatedFixtureBlocksCamera(AC_OBJ_VISIBLE | AC_OBJ_SOLID, true, true, false));
	TestTrue(TEXT("and keeps blocking once hidden"),
		UAcObjectMirror::AnimatedFixtureBlocksCamera(HiddenSolid, true, true, false));
	TestTrue(TEXT("so does a closed door"),
		UAcObjectMirror::AnimatedFixtureBlocksCamera(AC_OBJ_VISIBLE | AC_OBJ_SOLID | AC_OBJ_IS_DOOR, false, true, false));
	TestFalse(TEXT("but not an undrawn door"),
		UAcObjectMirror::AnimatedFixtureBlocksCamera(HiddenSolid | AC_OBJ_IS_DOOR, false, true, false));
	TestFalse(TEXT("nor an open one"),
		UAcObjectMirror::AnimatedFixtureBlocksCamera(AC_OBJ_VISIBLE | AC_OBJ_IS_DOOR, false, true, false));
	TestFalse(TEXT("nor another animated fixture"),
		UAcObjectMirror::AnimatedFixtureBlocksCamera(AC_OBJ_VISIBLE | AC_OBJ_SOLID, false, true, false));
	return true;
}

#endif
