#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcFixtureLight.h"
#include "AcRetailLight.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFixtureLightTest, "Mattekar.Rendering.FixtureLight",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFixtureLightTest::RunTest(const FString&)
{
	const AcFixtureLight::FShape Policy{9.f, 1.f, 750.f, 1.f};
	const AcFixtureLight::FProfile Profile{FLinearColor::Red, {}, 8.f, {4.f, 2.5f, .5f}};

	const AcFixtureLight::FShape Street = AcFixtureLight::Resolve(&Profile, /*bOutdoor*/ true, Policy);
	TestEqual(TEXT("an outdoor placement keeps the policy range"), Street.RangeM, Policy.RangeM);
	TestEqual(TEXT("an outdoor placement keeps the policy falloff"), Street.FalloffExponent, Policy.FalloffExponent);
	TestEqual(TEXT("an outdoor placement takes no room intensity"), Street.IntensityScale, 1.f);
	TestEqual(TEXT("the fixture's source size goes with it"), Street.SourceRadiusCm, 8.f);

	const AcFixtureLight::FShape Room = AcFixtureLight::Resolve(&Profile, /*bOutdoor*/ false, Policy);
	TestEqual(TEXT("a room takes the room range"), Room.RangeM, 4.f);
	TestEqual(TEXT("a room takes the room falloff"), Room.FalloffExponent, 2.5f);
	TestEqual(TEXT("a room takes the room intensity"), Room.IntensityScale, .5f);
	TestEqual(TEXT("a room takes the fixture's source size"), Room.SourceRadiusCm, 8.f);

	const AcFixtureLight::FProfile Unset{};
	const AcFixtureLight::FShape Defaults = AcFixtureLight::Resolve(&Unset, /*bOutdoor*/ false, Policy);
	TestTrue(TEXT("unset fields keep the policy"), Defaults.RangeM == Policy.RangeM &&
		Defaults.FalloffExponent == Policy.FalloffExponent && Defaults.SourceRadiusCm == Policy.SourceRadiusCm);
	// A dungeon-only tuning leaves a building's room at the policy and reaches a dungeon.
	const AcFixtureLight::FProfile DungeonOnly{{}, {}, 0.f, {4.f, 2.5f, 3.f, /*bDungeonOnly*/ true}};
	const AcFixtureLight::FShape Building = AcFixtureLight::Resolve(&DungeonOnly, /*bOutdoor*/ false, Policy, /*bInDungeon*/ false);
	TestTrue(TEXT("a building room keeps the policy"), Building.RangeM == Policy.RangeM && Building.IntensityScale == 1.f);
	const AcFixtureLight::FShape Dungeon = AcFixtureLight::Resolve(&DungeonOnly, /*bOutdoor*/ false, Policy, /*bInDungeon*/ true);
	TestTrue(TEXT("a dungeon takes the tuning"), Dungeon.RangeM == 4.f && Dungeon.IntensityScale == 3.f);
	const AcFixtureLight::FShape None = AcFixtureLight::Resolve(nullptr, /*bOutdoor*/ false, Policy);
	TestEqual(TEXT("no profile is the policy"), None.RangeM, Policy.RangeM);

	const AcFixtureLight::FProfile* Lantern = AcFixtureLight::FindLamp(0x0200071A, /*bInDungeon*/ true);
	const AcFixtureLight::FShape TunnelLantern = AcFixtureLight::Resolve(Lantern, /*bOutdoor*/ false, Policy, /*bInDungeon*/ true);
	TestNearlyEqual(TEXT("a dungeon lantern resolves to the accepted six-metre pool at the default scale"),
		TunnelLantern.RangeM * 2.5f, 6.f);
	TestEqual(TEXT("a dungeon lantern keeps the accepted falloff"), TunnelLantern.FalloffExponent, 2.f);
	TestEqual(TEXT("a dungeon lantern takes the accepted local intensity gain"), TunnelLantern.IntensityScale, 1.9f);
	TestEqual(TEXT("the luminous core preserves cage shadows"), TunnelLantern.SourceRadiusCm, 1.f);
	TestTrue(TEXT("the lantern profile owns its flame colour and emitter"), Lantern->Colour.IsSet() &&
		Lantern->EmitterLocation.IsSet() && Lantern->Colour->Equals(FLinearColor(1.f, .48f, .16f)) &&
		Lantern->EmitterLocation->Equals(FVector(0, 0, 117)));
	const AcFixtureLight::FShape StreetLantern = AcFixtureLight::Resolve(Lantern, /*bOutdoor*/ true, Policy, /*bInDungeon*/ true);
	TestTrue(TEXT("dungeon tuning cannot reach an outdoor lantern"), StreetLantern.RangeM == Policy.RangeM &&
		StreetLantern.FalloffExponent == Policy.FalloffExponent && StreetLantern.IntensityScale == Policy.IntensityScale);
	const AcFixtureLight::FShape DungeonTorch = AcFixtureLight::Resolve(&AcFixtureLight::SlotWallTorch(), /*bOutdoor*/ false,
		Policy, /*bInDungeon*/ true);
	TestNearlyEqual(TEXT("a dungeon's slot torch pools within ten metres at the default scale"), DungeonTorch.RangeM * 2.5f, 10.f);
	TestEqual(TEXT("and falls off inside that reach"), DungeonTorch.FalloffExponent, 2.f);
	const AcFixtureLight::FShape RoomTorch = AcFixtureLight::Resolve(&AcFixtureLight::SlotWallTorch(), /*bOutdoor*/ false, Policy);
	TestTrue(TEXT("a building's slot torch keeps the policy"), RoomTorch.RangeM == Policy.RangeM &&
		RoomTorch.FalloffExponent == Policy.FalloffExponent);
	Lantern = AcFixtureLight::FindLamp(0x0200071A, /*bInDungeon*/ false);
	const AcFixtureLight::FShape BuildingLantern = AcFixtureLight::Resolve(Lantern, /*bOutdoor*/ false, Policy);
	TestTrue(TEXT("a building lantern retains its original room tuning"), BuildingLantern.RangeM == 4.f &&
		BuildingLantern.FalloffExponent == 2.5f && BuildingLantern.IntensityScale == 1.f);

	// A slot's chandelier on a medium or long chain burns amber wherever it hangs (#4281); retail's keeps its light.
	const AcFixtureLight::FProfile* Warm = AcFixtureLight::FindLamp(0x02000081, /*bInDungeon*/ false, /*bWarmChandelier*/ true);
	TestTrue(TEXT("a warm chandelier owns an amber light, with some blue in it"), Warm && Warm->Colour.IsSet() &&
		Warm->Colour->R > Warm->Colour->G && Warm->Colour->G > Warm->Colour->B && Warm->Colour->B > 0.f);
	TestNull(TEXT("a retail chandelier in a building keeps its native light"), AcFixtureLight::FindLamp(0x02000081, false));
	const AcFixtureLight::FProfile* FixedLantern = AcFixtureLight::FindLamp(0x020001BC, /*bInDungeon*/ false, false, false, /*bFixedLantern*/ true);
	TestTrue(TEXT("a house lantern on its own ironwork burns warmer"), FixedLantern && FixedLantern->Colour && FixedLantern->Colour->R > FixedLantern->Colour->B * 2.f);
	TestNull(TEXT("one hung in the air keeps its native light"), AcFixtureLight::FindLamp(0x020001BC, false));
	const AcFixtureLight::FProfile* StreetLamp = AcFixtureLight::FindLamp(0x02001239, /*bInDungeon*/ false);
	if (TestNotNull(TEXT("the Viamontian street lamp has its own light"), StreetLamp))
	{
		const AcFixtureLight::FShape Shape = AcFixtureLight::Resolve(StreetLamp, /*bOutdoor*/ true, Policy);
		TestTrue(TEXT("of another colour alone: place, reach and strength stay native"), StreetLamp->Colour.IsSet() &&
			!StreetLamp->EmitterLocation && Shape.RangeM == Policy.RangeM && Shape.IntensityScale == Policy.IntensityScale &&
			Shape.SourceRadiusCm == Policy.SourceRadiusCm);
	}
	const AcFixtureLight::FProfile* RetailDungeon = AcFixtureLight::FindLamp(0x02000081, /*bInDungeon*/ true);
	TestTrue(TEXT("and in a dungeon its native colour"), RetailDungeon && !RetailDungeon->Colour.IsSet());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailLightShapeTest, "Mattekar.Rendering.RetailLightShape",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailLightShapeTest::RunTest(const FString&)
{
	// The red room's lights: intensity 100, falloffs 8 and 3.
	const float Long = AcRetailLight::RangeM(8.f);
	const float Short = AcRetailLight::RangeM(3.f);
	TestEqual(TEXT("retail's reach is 1.3 x falloff"), Long, 10.4f);
	TestEqual(TEXT("a light draws its full colour close to"), AcRetailLight::DisplayLevel(100.f, Long, 5.f), 1.f);
	TestEqual(TEXT("nothing arrives past its reach"), AcRetailLight::DisplayLevel(100.f, Long, 10.4f), 0.f);
	TestTrue(TEXT("a surface 9 m from a 10.4 m light barely lights"), AcRetailLight::DisplayLevel(100.f, Long, 9.f) < .2f);

	// Where the fit is made, retail and UE agree on screen, whatever the light's reach.
	for (const float Range : {Long, Short})
	{
		const float Exponent = AcRetailLight::FalloffExponent(100.f, Range);
		float Fit = Range;
		while (AcRetailLight::DisplayLevel(100.f, Range, Fit) < .351f) { Fit -= .001f; }
		TestNearlyEqual(TEXT("the UE curve meets retail's at a tenth of its linear output"),
			AcRetailLight::UeAttenuation(Range, Exponent, Fit), .1f, .005f);
	}
	TestTrue(TEXT("a short light keeps a flatter pool than a long one"),
		AcRetailLight::FalloffExponent(100.f, Short) < AcRetailLight::FalloffExponent(100.f, Long));
	TestEqual(TEXT("a light too dim to reach the fit point stays valid"), AcRetailLight::FalloffExponent(.2f, Long), 2.f);

	const FLinearColor Red = AcRetailLight::LinearColour(FLinearColor(200.f / 255.f, 100.f / 255.f, 100.f / 255.f));
	TestTrue(TEXT("a red light stays red"), Red.R > 2.f * Red.G && Red.G == Red.B);
	TestEqual(TEXT("a white light stays white"), AcRetailLight::LinearColour(FLinearColor::White).R, 1.f);
	return true;
}
#endif
