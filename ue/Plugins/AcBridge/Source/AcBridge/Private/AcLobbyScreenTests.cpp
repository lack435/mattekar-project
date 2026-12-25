#include "AcLobbyScreen.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcHudLayoutTestViewport.h"
#include "AcLobbyDirectory.h"
#include "AcUiPresentation.h"
#include "AcUiSkin.h"
#include "AcUiTheme.h"
#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBoxSlot.h"
#include "HAL/IConsoleManager.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiSkinBorder.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Util/AcConsoleVariableOverride.h"

static bool AcLobbyTestIsUnder(const UWidget* Widget, const UWidget* Ancestor)
{
	for (const UWidget* At = Widget; At; At = At->GetParent())
	{
		if (At == Ancestor)
		{
			return true;
		}
	}
	return false;
}

// #7714: the lobby builds whole (a widget name used twice is a fatal error, and the layout's names are partly made
// from stems), names the game in its own column, heads the community list with its columns, and keeps each page's
// actions at the foot of its panel: Play at the Play page's.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLobbyScreenLayoutTest,
	"Mattekar.UI.Lobby.ScreenLayout",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLobbyScreenLayoutTest::RunTest(const FString& Parameters)
{
	// The layout with the character screens off (AcLobbySceneTests.cpp has the other).
	FAcConsoleVariableOverride Screens;
	Screens.Apply(TEXT("ac.CharacterScreens"), TEXT("0"));
	ON_SCOPE_EXIT { Screens.Restore(); };
	FHudLayoutTestViewport Viewport;
	UAcLobbyScreen* Screen = CreateWidget<UAcLobbyScreen>(Viewport.World, UAcLobbyScreen::StaticClass());
	if (!TestNotNull(TEXT("the lobby screen is created"), Screen) || !TestNotNull(TEXT("with its tree"),
		Screen->WidgetTree.Get()))
	{
		return false;
	}
	// What CreateWidget runs for a widget with a player: the layout's build.
	Screen->NativeOnInitialized();
	UWidgetTree& Tree = *Screen->WidgetTree;
	const UWidget* BrandColumn = Tree.FindWidget(TEXT("LobbyBrandColumn"));
	const UTextBlock* Wordmark = Cast<UTextBlock>(Tree.FindWidget(TEXT("LobbyBrand")));
	const UTextBlock* Kicker = Cast<UTextBlock>(Tree.FindWidget(TEXT("LobbyBrandKicker")));
	TestTrue(TEXT("the brand column holds the wordmark"), Wordmark && AcLobbyTestIsUnder(Wordmark, BrandColumn));
	TestTrue(TEXT("which reads MATTEKAR under PROJECT"), Wordmark && Kicker &&
		Wordmark->GetText().ToString() == TEXT("MATTEKAR") && Kicker->GetText().ToString() == TEXT("PROJECT"));
	TestNotNull(TEXT("the map has its place behind the frame"), Tree.FindWidget(TEXT("LobbyBackdropArt")));

	const UAcUiListRow* Header = Cast<UAcUiListRow>(Tree.FindWidget(TEXT("LobbyBrowseColumns")));
	TestTrue(TEXT("the community list has a column header"), Header && Header->IsHeader());

	const UWidget* Play = Tree.FindWidget(TEXT("LobbyPlay"));
	TestTrue(TEXT("Play is a kit button"), Cast<UAcUiButton>(Play) != nullptr);
	TestTrue(TEXT("at the foot of the Play page's panel"), AcLobbyTestIsUnder(Play, Tree.FindWidget(TEXT("LobbyPlayFooter"))));
	TestTrue(TEXT("a server's Save is at its form's foot"),
		AcLobbyTestIsUnder(Tree.FindWidget(TEXT("LobbyServerSave")), Tree.FindWidget(TEXT("LobbyServersFooter"))));
	TestTrue(TEXT("an account's Save is at its form's foot"),
		AcLobbyTestIsUnder(Tree.FindWidget(TEXT("LobbyAccountSave")), Tree.FindWidget(TEXT("LobbyAccountsFooter"))));
	TestNotNull(TEXT("the community list has its search"), Tree.FindWidget(TEXT("LobbyBrowseSearch")));

	// #8831: the Play page's Load Decal and Load RynthCore boxes line up, both in by the focus edge's outset.
	const UWidget* Decal = Tree.FindWidget(TEXT("LobbyPlayDecal"));
	const UWidget* RynthCore = Tree.FindWidget(TEXT("LobbyPlayRynthCore"));
	const UVerticalBoxSlot* DecalSlot = Decal ? Cast<UVerticalBoxSlot>(Decal->Slot) : nullptr;
	const UVerticalBoxSlot* RynthCoreSlot = RynthCore ? Cast<UVerticalBoxSlot>(RynthCore->Slot) : nullptr;
	if (TestTrue(TEXT("both plugin options sit in a column"), DecalSlot && RynthCoreSlot))
	{
		TestTrue(TEXT("the same column"), Decal->GetParent() == RynthCore->GetParent());
		TestEqual(TEXT("the same left inset"), RynthCoreSlot->GetPadding().Left, DecalSlot->GetPadding().Left);
		TestEqual(TEXT("which clears the focus edge"), DecalSlot->GetPadding().Left, AcUiKitMetrics::ShellFocusOutset);
		TestEqual(TEXT("the same alignment"), RynthCoreSlot->GetHorizontalAlignment(),
			DecalSlot->GetHorizontalAlignment());
	}
	return true;
}

// #7714: the community list runs A to Z whatever the list's own order, and a search keeps the entries whose name,
// type, software or status holds it, in any case.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLobbyScreenBrowseOrderTest,
	"Mattekar.UI.Lobby.BrowseOrder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLobbyScreenBrowseOrderTest::RunTest(const FString& Parameters)
{
	auto MakeEntry = [](const TCHAR* Name, const TCHAR* Type, EAcLobbyEmulator Emulator)
	{
		FAcLobbyDirectoryEntry Entry;
		Entry.Name = Name;
		Entry.Type = Type;
		Entry.Status = TEXT("Stable");
		Entry.Emulator = Emulator;
		return Entry;
	};
	const TArray<FAcLobbyDirectoryEntry> Directory = {
		MakeEntry(TEXT("snowreap"), TEXT("PvP"), EAcLobbyEmulator::Gdle),
		MakeEntry(TEXT("Drunkenfell"), TEXT("PvE"), EAcLobbyEmulator::Ace),
		MakeEntry(TEXT("AChard"), TEXT("PvP"), EAcLobbyEmulator::Ace)};
	TestEqual(TEXT("no search: every entry, by name in any case"), UAcLobbyScreen::BrowseOrder(Directory, FString()),
		TArray<int32>({2, 1, 0}));
	TestEqual(TEXT("a type, in any case"), UAcLobbyScreen::BrowseOrder(Directory, TEXT("pvp")), TArray<int32>({2, 0}));
	TestEqual(TEXT("the software"), UAcLobbyScreen::BrowseOrder(Directory, TEXT("gdle")), TArray<int32>({0}));
	TestEqual(TEXT("part of a name, spaces around it ignored"), UAcLobbyScreen::BrowseOrder(Directory, TEXT(" drunk ")),
		TArray<int32>({1}));
	TestTrue(TEXT("nothing matches"), UAcLobbyScreen::BrowseOrder(Directory, TEXT("zzz")).IsEmpty());
	return true;
}

// #8689 (sweep 2, C13): under ACUI the lobby's rules are the skin's hairline at its own height with no room around it;
// Mattekar and Classic keep the 1-unit accent band in its border's room, and a theme switch moves a built lobby.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLobbyScreenRulesTest,
	"Mattekar.UI.Lobby.RulesFollowTheme",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLobbyScreenRulesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	IConsoleVariable* Forced = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.Style"));
	// The developer skin switch outranks the theme's skin, so the test clears it.
	IConsoleVariable* Skin = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.Skin"));
	if (!TestNotNull(TEXT("ac.Ui.Style exists"), Forced) ||
		!TestNotNull(TEXT("ac.Ui.Skin exists"), Skin))
	{
		return false;
	}
	const int32 ForcedBefore = Forced->GetInt();
	const FString SkinBefore = Skin->GetString();
	const EConsoleVariableFlags ForcedSetBy = static_cast<EConsoleVariableFlags>(Forced->GetFlags() & ECVF_SetByMask);
	const EConsoleVariableFlags SkinSetBy = static_cast<EConsoleVariableFlags>(Skin->GetFlags() & ECVF_SetByMask);
	const TOptional<EAcUiStyle> OverrideBefore = AcUiPresentation::GetUiStyleOverride();
	ON_SCOPE_EXIT
	{
		Forced->Set(ForcedBefore, ForcedSetBy);
		Skin->Set(*SkinBefore, SkinSetBy);
		AcUiPresentation::SetUiStyleOverride(OverrideBefore);
		AcUiTheme::Reload();
	};
	Forced->Set(-1, ForcedSetBy);
	Skin->Set(TEXT(""), SkinSetBy);
	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Mattekar);
	AcUiTheme::Reload();

	// The layout with the character screens off (AcLobbySceneTests.cpp has the other).
	FAcConsoleVariableOverride Screens;
	Screens.Apply(TEXT("ac.CharacterScreens"), TEXT("0"));
	ON_SCOPE_EXIT { Screens.Restore(); };
	FHudLayoutTestViewport Viewport;
	UAcLobbyScreen* Screen = CreateWidget<UAcLobbyScreen>(Viewport.World, UAcLobbyScreen::StaticClass());
	if (!TestNotNull(TEXT("the lobby screen is created"), Screen) || !TestNotNull(TEXT("with its tree"),
		Screen->WidgetTree.Get()))
	{
		return false;
	}
	Screen->NativeOnInitialized();
	UWidgetTree& Tree = *Screen->WidgetTree;
	const TCHAR* const Rules[] = {TEXT("LobbyTitleRule"), TEXT("LobbyPlayRule"), TEXT("LobbyFooterRule")};
	const FMargin BandRoom = GetDefault<UBorder>()->GetPadding();
	const auto Expect = [this, &Tree, &Rules](const FString& Theme, const FMargin& Room, float Height, bool bHairline)
	{
		for (const TCHAR* Name : Rules)
		{
			const UAcUiSkinBorder* Rule = Cast<UAcUiSkinBorder>(Tree.FindWidget(Name));
			if (!TestNotNull(FString::Printf(TEXT("%s: %s is a skin border"), *Theme, Name), Rule))
			{
				continue;
			}
			TestTrue(FString::Printf(TEXT("%s: %s's room"), *Theme, Name), Rule->GetPadding() == Room);
			const USizeBox* Box = Cast<USizeBox>(Rule->GetContent());
			TestTrue(FString::Printf(TEXT("%s: %s's height"), *Theme, Name),
				Box && FMath::IsNearlyEqual(Box->GetHeightOverride(), Height));
			TestEqual(FString::Printf(TEXT("%s: %s draws the skin's hairline"), *Theme, Name), Rule->IsSkinDrawn(),
				bHairline);
		}
	};
	Expect(TEXT("Mattekar"), BandRoom, 1.0f, false);

	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Acui);
	AcUiTheme::Reload();
	const AcUiSkin::FPiece* Hairline = AcUiSkin::Find(TEXT("hairline"));
	if (TestNotNull(TEXT("ACUI's skin has the hairline"), Hairline))
	{
		Expect(TEXT("ACUI"), FMargin(0.0f), FMath::Max(1.0f, static_cast<float>(Hairline->GetBoxSize().Y)), true);
	}

	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Classic);
	AcUiTheme::Reload();
	Expect(TEXT("Classic"), BandRoom, 1.0f, false);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
