#include "AcObjectMirror.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcDungeonAmbientChannels.h"
#include "AcObjectMirrorInternal.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcMirroredPropChannelsTest,
	"Mattekar.Rendition.P2.MirroredPropChannels",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMirroredPropChannelsTest::RunTest(const FString&)
{
	FAcActorMirrorState State;
	AcObject Object{};
	UStaticMeshComponent* const Piece = NewObject<UStaticMeshComponent>();
	UPackage* const Package = CreatePackage(TEXT("/Game/Mattekar/TransientMirrorTest"));
	UStaticMesh* const Authored = NewObject<UStaticMesh>(Package, NAME_None, RF_Transient);
	auto Resolve = [&](UStaticMesh* Mesh)
	{
		Piece->SetStaticMesh(Mesh);
		ReconcileMirroredPropChannels(*Piece, Object, false, State);
		return uint32(GetLightingChannelMaskForStruct(Piece->LightingChannels));
	};
	TestEqual(TEXT("authored fixture"), Resolve(Authored), AcDungeonAmbientChannels::PropExact);
	TestEqual(TEXT("another authored mesh"), Resolve(NewObject<UStaticMesh>(Package, NAME_None, RF_Transient)),
		AcDungeonAmbientChannels::PropExact);
	TestEqual(TEXT("native fallback"), Resolve(NewObject<UStaticMesh>()), AcDungeonAmbientChannels::Native);
	TestEqual(TEXT("authored again"), Resolve(Authored), AcDungeonAmbientChannels::PropExact);
	Object.flags = AC_OBJ_IS_ITEM;
	TestEqual(TEXT("same setup on a loose item"), Resolve(Authored), AcDungeonAmbientChannels::Native);
	Object.flags = 0;
	AcDungeonAmbientChannels::SelectProp(*Piece);
	Resolve(Authored);
	TestEqual(TEXT("another owner's receiver survives fallback"), Resolve(nullptr), AcDungeonAmbientChannels::PropExact);
	return true;
}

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
	FAcObjectMirrorRuntimeRigTest,
	"Mattekar.Rendition.P2.ObjectMirrorRuntimeRig",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcObjectMirrorRuntimeRigTest::RunTest(const FString&)
{
	// #8556: a dropped sack's Setup has a rig (a few quest packs pair it with a motion table), but the sack
	// itself never animates, so it mirrors static and can take its placed prop or item payload.
	AcObject Sack{};
	Sack.flags = AC_OBJ_VISIBLE | AC_OBJ_IS_ITEM | AC_OBJ_STATIC_PLACEMENT;
	TestFalse(TEXT("an item with no playback stays static"),
		UAcObjectMirror::WantsRuntimeRig(Sack, /*bSetupHasRig=*/true, /*bSetupHasDefaultAnimation=*/false));
	TestTrue(TEXT("an item on a default loop keeps its rig"),
		UAcObjectMirror::WantsRuntimeRig(Sack, true, /*bSetupHasDefaultAnimation=*/true));
	AcObject Pack = Sack;
	Pack.playback_flags = AC_PLAYBACK_VALID;
	TestTrue(TEXT("an item the client animates keeps its rig"), UAcObjectMirror::WantsRuntimeRig(Pack, true, false));
	TestFalse(TEXT("no Setup rig, no rig"), UAcObjectMirror::WantsRuntimeRig(Pack, /*bSetupHasRig=*/false, true));
	AcObject Missile = Sack;
	Missile.flags |= AC_OBJ_IS_MISSILE;
	TestTrue(TEXT("a missile keeps its rig before its first playback"), UAcObjectMirror::WantsRuntimeRig(Missile, true, false));
	AcObject Chest{};
	Chest.flags = AC_OBJ_VISIBLE | AC_OBJ_SOLID;
	TestTrue(TEXT("a chest (not an item) keeps its rig before its first playback"),
		UAcObjectMirror::WantsRuntimeRig(Chest, true, false));
	AcObject Creature{};
	Creature.flags = AC_OBJ_VISIBLE | AC_OBJ_IS_CREATURE;
	TestTrue(TEXT("so does a creature"), UAcObjectMirror::WantsRuntimeRig(Creature, true, false));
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
