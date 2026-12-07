#include "AcWeaponElementRegistry.h"
#include "AcWeaponElementPlacement.h"
#include "AcWeaponElementTable.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWeaponElementRegistryTest,
	"AcBridge.WeaponElement.Registry", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWeaponElementRegistryTest::RunTest(const FString& Parameters)
{
	// The shipped registry: every element the table names, placed as its look needs (#3570).
	FAcWeaponElementRegistry Shipped;
	FString Error;
	if (!TestTrue(TEXT("the shipped registry loads"), FAcWeaponElementRegistry::LoadShipped(Shipped, Error)))
	{
		AddError(Error);
		return false;
	}
	const FAcWeaponElementEntry* Fire = Shipped.Get(Shipped.Find(TEXT("Fire")));
	TestTrue(TEXT("fire is found in any case, with its system and coal overlay"), Fire &&
		Fire->SystemPath.EndsWith(TEXT("NS_AcWeaponFire")) && Fire->OverlayPath.EndsWith(TEXT("M_AcWeaponFireCoal")) &&
		Fire->Extent == AcWeaponElement::EBladeExtent::Hooks);
	const FAcWeaponElementEntry* Hollow = Shipped.Get(Shipped.Find(TEXT("hollow")));
	TestTrue(TEXT("hollow draws the light and a see-through weapon"), Hollow && Hollow->bReplacesWeaponLights &&
		FMath::IsNearlyEqual(Hollow->WeaponTranslucency, 0.7f));
	const FAcWeaponElementEntry* Quiddity = Shipped.Get(Shipped.Find(TEXT("quiddity")));
	TestTrue(TEXT("quiddity lights the whole crystal"), Quiddity && Quiddity->bDrawnOnCrystal &&
		Quiddity->Extent == AcWeaponElement::EBladeExtent::WholeWeapon);
	const FAcWeaponElementEntry* Singularity = Shipped.Get(Shipped.Find(TEXT("singularity")));
	TestTrue(TEXT("singularity reaches end to end"), Singularity &&
		Singularity->Extent == AcWeaponElement::EBladeExtent::EndToEnd);
	const FAcWeaponElementEntry* Acid = Shipped.Get(Shipped.Find(TEXT("acid")));
	const FAcWeaponElementEntry* Frost = Shipped.Get(Shipped.Find(TEXT("frost")));
	TestTrue(TEXT("acid, fire and frost have their world systems beside their systems"), Acid &&
		Acid->WorldSystemPath.EndsWith(TEXT("NS_AcWeaponAcidWorld")) && Fire &&
		Fire->WorldSystemPath.EndsWith(TEXT("NS_AcWeaponFireWorld")) && Frost &&
		Frost->WorldSystemPath.EndsWith(TEXT("NS_AcWeaponFrostWorld")));
	TestTrue(TEXT("piercing has no overlay"), Shipped.Get(Shipped.Find(TEXT("piercing"))) &&
		Shipped.Get(Shipped.Find(TEXT("piercing")))->OverlayPath.IsEmpty());
	TestTrue(TEXT("none is no element"), Shipped.Find(TEXT("none")) == EAcWeaponElement::None &&
		!Shipped.Get(EAcWeaponElement::None));

	// Malformed entries are refused, so a typo cannot silently place an element differently.
	FAcWeaponElementRegistry Refused;
	const TCHAR* const BadEntries[] = {
		TEXT(R"({"name": "Fire", "system": "/Game/A.A"})"),
		TEXT(R"({"name": "none", "system": "/Game/A.A"})"),
		TEXT(R"({"name": "glow"})"),
		TEXT(R"({"name": "glow", "system": "A.A"})"),
		TEXT(R"({"name": "glow", "system": "/Game/A.A", "extent": "blade"})"),
		TEXT(R"({"name": "glow", "system": "/Game/A.A", "crystal": "yes"})"),
		TEXT(R"({"name": "glow", "system": "/Game/A.A", "translucency": 1.0})"),
		TEXT(R"({"name": "glow", "system": "/Game/A.A", "overlay": 3})"),
		TEXT(R"({"name": "glow", "system": "/Game/A.A", "translucency": "0.5"})"),
		TEXT(R"({"name": "glow", "system": "/Game/A.A", "replaces_lights": 1})"),
		TEXT(R"({"name": "glow", "system": "/Game/A.A", "world_system": "B.B"})"),
		TEXT(R"({"name": "glow", "system": "/Game/A.A", "world_system": true})"),
	};
	for (const TCHAR* Entry : BadEntries)
	{
		TestFalse(FString::Printf(TEXT("%s is refused"), Entry), Refused.LoadFromString(FString::Printf(
			TEXT(R"({"schema": "mattekar.weapon-element-systems.v1", "elements": [%s]})"), Entry), Error));
	}
	TestFalse(TEXT("a repeated name is refused"), Refused.LoadFromString(TEXT(R"({"schema":
		"mattekar.weapon-element-systems.v1", "elements": [{"name": "glow", "system": "/Game/A.A"},
		{"name": "glow", "system": "/Game/B.B"}]})"), Error));
	TestFalse(TEXT("another schema is refused"), Refused.LoadFromString(TEXT(R"({"schema": "mattekar.weapon-elements.v1",
		"elements": []})"), Error));

	// A new element needs only its entry: the table names it, and it is placed as the entry says. Swapped in for the
	// shipped registry, then the shipped one back.
	FAcWeaponElementRegistry Added;
	TestTrue(TEXT("a registry with a new element loads"), Added.LoadFromString(TEXT(R"({"schema":
		"mattekar.weapon-element-systems.v1", "elements": [{"name": "fire", "system": "/Game/Fire.Fire"},
		{"name": "testglow", "system": "/Game/TestGlow.TestGlow", "overlay": "/Game/TestCoat.TestCoat",
			"extent": "end_to_end", "replaces_lights": true}]})"), Error));
	FAcWeaponElementRegistry Previous = FAcWeaponElementRegistry::ReplaceShipped(MoveTemp(Added));
	FAcWeaponElementTable Table;
	const bool bTableLoads = Table.LoadFromString(TEXT(R"({"schema": "mattekar.weapon-elements.v1",
		"emitters": [{"emitter": "0x10", "element": "testglow", "role": "core"}], "excluded_setups": []})"), Error);
	const EAcWeaponElement TestGlow = Table.Classify(0x10, 0x02000001, {0x10}).Element;
	const FString Name = AcWeaponElement::GetName(TestGlow);
	const FString SystemPath = AcWeaponElement::GetSystemPath(TestGlow) ? AcWeaponElement::GetSystemPath(TestGlow) : TEXT("");
	const FString OverlayPath = AcWeaponElement::GetOverlayPath(TestGlow) ? AcWeaponElement::GetOverlayPath(TestGlow) : TEXT("");
	const AcWeaponElement::EBladeExtent Extent = AcWeaponElement::GetBladeExtent(TestGlow);
	const bool bReplacesLights = AcWeaponElement::ReplacesWeaponLights(TestGlow);
	FAcWeaponElementRegistry::ReplaceShipped(MoveTemp(Previous));
	TestTrue(TEXT("the table names the new element"), bTableLoads && TestGlow == static_cast<EAcWeaponElement>(2));
	TestEqual(TEXT("its name"), Name, FString(TEXT("testglow")));
	TestEqual(TEXT("its system"), SystemPath, FString(TEXT("/Game/TestGlow.TestGlow")));
	TestEqual(TEXT("its overlay"), OverlayPath, FString(TEXT("/Game/TestCoat.TestCoat")));
	TestTrue(TEXT("placed as its entry says"), Extent == AcWeaponElement::EBladeExtent::EndToEnd && bReplacesLights);
	TestTrue(TEXT("the shipped registry is back"),
		FAcWeaponElementRegistry::Shipped().Find(TEXT("lostlight")) != EAcWeaponElement::None);
	return true;
}
#endif
