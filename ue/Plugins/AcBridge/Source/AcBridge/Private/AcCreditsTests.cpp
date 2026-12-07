#include "AcCredits.h"
#include "AcSettingsWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/Widget.h"
#include "Misc/AutomationTest.h"
#include "Misc/DateTime.h"
#include "Misc/ScopeExit.h"

#include "AcHudLayoutTestViewport.h"
#include "AcSettingsWidgetTestAccess.h"

// The Credits page (#1809): the licences' attribution (NVIDIA RTX, Epic's notice lines) and
// every shipped component, read from the same manifest the bundle's notices come from.

namespace
{
	const TCHAR* CreditsManifest = TEXT(R"({
		"schema": "mattekar.third-party.v1",
		"components": [
			{"id": "mattekar", "own": true, "name": "Mattekar", "shipped": ["game/acbridge.dll"]},
			{"id": "engine", "name": "Engine", "by": "Engine Co.", "use": "The runtime",
			 "licence": "Engine licence.", "statement": ["Engine{registered}, 1998 {dash} {year}."]},
			{"id": "vendor", "name": "Vendor SDK", "by": "Vendor Inc.",
			 "licence": "Vendor licence", "game_plugin": "VendorPlugin"}
		]
	})");

	bool AnyLine(const TArray<FAcCreditsSection>& Sections, const FString& Needle)
	{
		return Sections.ContainsByPredicate([&Needle](const FAcCreditsSection& Section)
		{
			return Section.Lines.ContainsByPredicate([&Needle](const FString& Line) { return Line.Contains(Needle); });
		});
	}
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreditsParseTest,
	"Mattekar.UI.Credits.Parse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCreditsParseTest::RunTest(const FString& Parameters)
{
	TArray<FAcCreditsSection> Sections;
	FString Error;
	TestTrue(TEXT("parses"), AcCredits::Parse(CreditsManifest, [](const FString&) { return false; },
		2031, Sections, Error));
	// Mattekar's own entry is not a credit; a component whose plugin is not in the build is not shipped.
	TestEqual(TEXT("one section"), Sections.Num(), 1);
	if (Sections.Num() == 1)
	{
		TestEqual(TEXT("heading"), Sections[0].Heading, FString(TEXT("Engine")));
		TestEqual(TEXT("maker and use"), Sections[0].Lines[0], FString(TEXT("By Engine Co. The runtime.")));
		TestEqual(TEXT("licence"), Sections[0].Lines[1], FString(TEXT("Licence: Engine licence.")));
		const FString Expected = FString::Printf(TEXT("Engine%c, 1998 %c 2031."), TCHAR(0x00AE), TCHAR(0x2013));
		TestEqual(TEXT("statement marks and year"), Sections[0].Lines[2], Expected);
	}
	TestTrue(TEXT("parses with the plugin"), AcCredits::Parse(CreditsManifest,
		[](const FString& Name) { return Name == TEXT("VendorPlugin"); }, 2031, Sections, Error));
	TestEqual(TEXT("a present plugin's component is credited"), Sections.Num(), 2);
	if (Sections.Num() == 2)
	{
		TestEqual(TEXT("a maker ending its own sentence, with no use"), Sections[1].Lines[0],
			FString(TEXT("By Vendor Inc.")));
	}
	TestFalse(TEXT("not a manifest"), AcCredits::Parse(TEXT("{\"schema\": \"other\"}"),
		[](const FString&) { return true; }, 2031, Sections, Error));
	TestFalse(TEXT("not JSON"), AcCredits::Parse(TEXT("credits"), [](const FString&) { return true; },
		2031, Sections, Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreditsStagedManifestTest,
	"Mattekar.UI.Credits.StagedManifest",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCreditsStagedManifestTest::RunTest(const FString& Parameters)
{
	// The copy staged with the game content is the one the page reads.
	const TArray<FAcCreditsSection> Sections = AcCredits::Load();
	TestTrue(TEXT("Unreal Engine is credited"), Sections.ContainsByPredicate(
		[](const FAcCreditsSection& Section) { return Section.Heading == TEXT("Unreal Engine"); }));
	const FString EpicNotice = FString::Printf(TEXT("Unreal%c Engine, Copyright 1998 %c %d, Epic Games, Inc."),
		TCHAR(0x00AE), TCHAR(0x2013), FDateTime::Now().GetYear());
	TestTrue(TEXT("Epic's notice, for this year"), AnyLine(Sections, EpicNotice));
	TestTrue(TEXT("the NVIDIA RTX mark whenever DLSS is in the build"),
		!AcCredits::IsPluginPresent(TEXT("DLSS")) || AnyLine(Sections, TEXT("NVIDIA RTX")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreditsPageTest,
	"Mattekar.UI.SystemMenu.CreditsPage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCreditsPageTest::RunTest(const FString& Parameters)
{
	FHudLayoutTestViewport Viewport;
	UAcSettingsWidget* Shell = CreateWidget<UAcSettingsWidget>(Viewport.World, UAcSettingsWidget::StaticClass());
	if (!TestNotNull(TEXT("the system menu is created"), Shell))
	{
		return false;
	}
	ON_SCOPE_EXIT { Shell->RemoveFromParent(); };
	FAcSettingsWidgetTestAccess::Initialize(*Shell);
	Shell->ShowSystemRoot();
	auto Visible = [Shell](const TCHAR* Name)
	{
		const UWidget* Widget = Shell->GetWidgetFromName(Name);
		return Widget != nullptr && Widget->GetVisibility() != ESlateVisibility::Collapsed;
	};
	TestTrue(TEXT("the menu offers Credits"), Visible(TEXT("SystemCredits")));
	TestFalse(TEXT("the page starts closed"), Visible(TEXT("CreditsPanel")));

	Shell->ShowCredits();
	TestTrue(TEXT("showing credits"), Shell->IsShowingCredits());
	TestTrue(TEXT("the page is shown"), Visible(TEXT("CreditsPanel")));
	TestFalse(TEXT("in place of the menu"), Visible(TEXT("SystemMenuPanel")));
	TestNotNull(TEXT("Mattekar is credited first"), Shell->GetWidgetFromName(TEXT("CreditsHeading0")));
	TestNotNull(TEXT("then the manifest's components"), Shell->GetWidgetFromName(TEXT("CreditsHeading1")));

	// A page of the menu: Escape goes back to the menu, not out of it.
	TestTrue(TEXT("Escape is handled"), Shell->HandleShellEscape());
	TestFalse(TEXT("back on the menu"), Shell->IsShowingCredits());
	TestTrue(TEXT("the menu is shown"), Visible(TEXT("SystemMenuPanel")));
	TestFalse(TEXT("the page is closed"), Visible(TEXT("CreditsPanel")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
