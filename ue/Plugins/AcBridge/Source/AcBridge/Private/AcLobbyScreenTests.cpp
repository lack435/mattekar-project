#include "AcLobbyScreen.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcHudLayoutTestViewport.h"
#include "AcLobbyDirectory.h"
#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Components/TextBlock.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiListRow.h"
#include "Misc/AutomationTest.h"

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

#endif // WITH_DEV_AUTOMATION_TESTS
