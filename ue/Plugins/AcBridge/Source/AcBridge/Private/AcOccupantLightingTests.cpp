#if WITH_DEV_AUTOMATION_TESTS
#include "AcDungeonAmbientChannels.h"
#include "AcOccupantLighting.h"
#include "AcPortalRig.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOccupantLightingPolicyTest,
	"Mattekar.Rendering.Presentation.OccupantLighting",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOccupantLightingPolicyTest::RunTest(const FString&)
{
	using AcDungeonAmbientChannels::EReceiver;
	using AcOccupantLighting::ECell;

	// Every receiver class keeps its own dungeon ambient; only the full set is an occupant's.
	TestTrue(TEXT("native geometry"), AcDungeonAmbientChannels::ReceiverFor(0b001) == EReceiver::Native);
	TestTrue(TEXT("no channels reads as native"), AcDungeonAmbientChannels::ReceiverFor(0b000) == EReceiver::Native);
	TestTrue(TEXT("Remastered architecture"), AcDungeonAmbientChannels::ReceiverFor(0b011) == EReceiver::Architecture);
	TestTrue(TEXT("architecture without channel 0"), AcDungeonAmbientChannels::ReceiverFor(0b010) == EReceiver::Architecture);
	TestTrue(TEXT("authored prop"), AcDungeonAmbientChannels::ReceiverFor(0b101) == EReceiver::Prop);
	TestTrue(TEXT("occupant"), AcDungeonAmbientChannels::ReceiverFor(0b111) == EReceiver::Occupant);

	UStaticMeshComponent* Piece = NewObject<UStaticMeshComponent>();
	auto Channels = [Piece]() { return uint32(GetLightingChannelMaskForStruct(Piece->LightingChannels)); };
	AcDungeonAmbientChannels::SelectOccupant(*Piece, true);
	TestEqual(TEXT("a default piece joins the occupant set"), Channels(), AcDungeonAmbientChannels::OccupantExact);
	AcDungeonAmbientChannels::SelectOccupant(*Piece, false);
	TestEqual(TEXT("leaving restores the native default"), Channels(), AcDungeonAmbientChannels::Native);
	AcDungeonAmbientChannels::SelectProp(*Piece);
	AcDungeonAmbientChannels::SelectOccupant(*Piece, true);
	TestEqual(TEXT("a prop binding is never claimed"), Channels(), AcDungeonAmbientChannels::PropExact);
	AcDungeonAmbientChannels::SelectOccupant(*Piece, false);
	TestEqual(TEXT("nor released"), Channels(), AcDungeonAmbientChannels::PropExact);
	UStaticMeshComponent* Item = NewObject<UStaticMeshComponent>();
	Item->ComponentTags.Add(AcDungeonAmbientChannels::RestingPropTag);
	AcDungeonAmbientChannels::SelectOccupant(*Item, false);
	TestEqual(TEXT("a resting item is lit as a prop"), uint32(GetLightingChannelMaskForStruct(Item->LightingChannels)),
		AcDungeonAmbientChannels::PropExact);
	AcDungeonAmbientChannels::SelectOccupant(*Item, true);
	TestEqual(TEXT("held, it joins its holder"), uint32(GetLightingChannelMaskForStruct(Item->LightingChannels)),
		AcDungeonAmbientChannels::OccupantExact);
	AcDungeonAmbientChannels::SelectOccupant(*Item, false);
	TestEqual(TEXT("dropped, it is a prop again"), uint32(GetLightingChannelMaskForStruct(Item->LightingChannels)),
		AcDungeonAmbientChannels::PropExact);

	AcObject Object{};
	TestFalse(TEXT("scenery is no occupant"), AcOccupantLighting::IsOccupant(Object));
	Object.flags = AC_OBJ_IS_DOOR | AC_OBJ_SOLID;
	TestFalse(TEXT("an animated door is no occupant"), AcOccupantLighting::IsOccupant(Object));
	Object.flags = AC_OBJ_IS_ITEM;
	TestFalse(TEXT("an item is no occupant"), AcOccupantLighting::IsOccupant(Object));
	Object.flags = AC_OBJ_IS_PLAYER;
	TestTrue(TEXT("the player"), AcOccupantLighting::IsOccupant(Object));
	Object.flags = AC_OBJ_IS_CREATURE;
	TestTrue(TEXT("a creature or another character"), AcOccupantLighting::IsOccupant(Object));
	Object.flags = AC_OBJ_NONE;
	Object.weenie_class_id = AcCorpseWeenieClassId;
	TestTrue(TEXT("a corpse stays lit as the creature was"), AcOccupantLighting::IsOccupant(Object));

	const float Interior = 4.0f;
	const float Night = 7.0f;
	auto Resolve = [&](ECell Cell, bool bOccupant) { return AcOccupantLighting::Resolve(Cell, bOccupant, Interior, Night); };
	TestEqual(TEXT("a building lights every object"), Resolve(ECell::Building, false).Glow, Interior);
	TestEqual(TEXT("and its occupants alike"), Resolve(ECell::Building, true).Glow, Interior);
	TestEqual(TEXT("outdoors only occupants take the night glow"), Resolve(ECell::Outdoor, true).Glow, Night);
	TestEqual(TEXT("outdoor scenery takes none"), Resolve(ECell::Outdoor, false).Glow, 0.0f);
	TestEqual(TEXT("a dungeon gives no glow"), Resolve(ECell::Dungeon, true).Glow, 0.0f);
	for (const ECell Cell : {ECell::Outdoor, ECell::Building, ECell::Dungeon})
	{
		TestTrue(TEXT("an occupant takes the occupant channels wherever it stands"), Resolve(Cell, true).bOccupantChannels);
		TestFalse(TEXT("props and scenery do not"), Resolve(Cell, false).bOccupantChannels);
	}
	const float Reflection = 0.9f;
	auto Reflects = [&](ECell Cell, bool bOccupant)
		{ return AcOccupantLighting::Resolve(Cell, bOccupant, Interior, Night, Reflection).WornReflection; };
	TestEqual(TEXT("worn metal reflects the open sky in full"), Reflects(ECell::Outdoor, true), Reflection);
	TestEqual(TEXT("scenery does not"), Reflects(ECell::Outdoor, false), 0.0f);
	for (const ECell Room : {ECell::Building, ECell::Dungeon})
	{
		TestTrue(TEXT("a room less"), Reflects(Room, true) > 0.0f && Reflects(Room, true) < Reflection);
		TestEqual(TEXT("its props not at all"), Reflects(Room, false), 0.0f);
	}
	TestFalse(TEXT("an unknown cell lights nothing"), Resolve(ECell::Unknown, true).bOccupantChannels ||
		Resolve(ECell::Unknown, true).Glow > 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPortalKeyLightReachTest,
	"Mattekar.Rendering.Presentation.PortalKeyLightReach",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPortalKeyLightReachTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("world"), World)) { return false; }
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	// Where the gate parks the rig (AcTeleportGatePortalVisual.cpp), with the retail key direction,
	// which points slightly below the horizon.
	const FVector RigLocation(0.0, 0.0, 500000.0);
	AAcPortalRig* Rig = World->SpawnActor<AAcPortalRig>(RigLocation, FRotator::ZeroRotator);
	if (!TestNotNull(TEXT("rig"), Rig) || !TestNotNull(TEXT("key light"), Rig->KeyLight.Get())) { return false; }
	const FVector TowardLight = FVector(-0.1478, 0.9358, -0.3201).GetSafeNormal();
	const float Lux = 10.0f;
	Rig->AimKeyLight(RigLocation, TowardLight, Lux);
	const UPointLightComponent& Light = *Rig->KeyLight;
	const FVector LightLocation = Light.GetComponentLocation();
	TestTrue(TEXT("the key light stands along the key direction"),
		(LightLocation - RigLocation).GetSafeNormal().Equals(TowardLight, 1e-4));
	TestTrue(TEXT("it reaches the tunnel"), FVector::Dist(LightLocation, RigLocation) < Light.AttenuationRadius);
	// Its reach must end far above anything in the world, a mountain top included.
	const double LowestReachCm = LightLocation.Z - Light.AttenuationRadius;
	TestTrue(TEXT("it cannot reach the world below"), LowestReachCm > 300000.0);
	// It lights the tunnel's centre as the directional light did: candelas / m^2 x window = lux.
	const double DistanceM = FVector::Dist(LightLocation, RigLocation) / 100.0;
	const double Window = FMath::Square(1.0 - FMath::Square(FMath::Square(
		FVector::Dist(LightLocation, RigLocation) / Light.AttenuationRadius)));
	TestEqual(TEXT("the tunnel takes the configured illuminance"),
		Light.Intensity / (DistanceM * DistanceM) * Window, double(Lux), 1e-3);
	TestEqual(TEXT("the key light stays on channel 2 alone"),
		uint32(GetLightingChannelMaskForStruct(Light.LightingChannels)), 4u);
	return true;
}
#endif
