#include "AcServerFeatures.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCharacterSheetInternal.h"
#include "AcCharacterSheetTestAccess.h"
#include "AcExperienceBarWidget.h"
#include "AcHousingDomain.h"
#include "AcJournalDomain.h"
#include "AcJournalWidget.h"
#include "AcMagicWidget.h"
#include "AcSocialWidget.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiWindowFrame.h"
#include "ac_bridge_protocol.h"

#include "Blueprint/WidgetTree.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// On a server without them (Classic GDL), the windows have no tab or button for the features the player asked to see
// gone rather than greyed: nothing holds their place, and every way to such a tab lands on one that shows. The same
// windows opened again on another server have them back.

static UAcUiTabStrip* FindFrameTabs(const UAcHudPanel& Panel)
{
	const UAcUiWindowFrame* Frame = Panel.GetWindowFrame();
	return Frame ? Frame->GetTabStrip() : nullptr;
}

static bool HasExperienceMode(const UAcHudPanel& Bar, const TCHAR* Name)
{
	TArray<FAcHudElementOption> Options;
	Bar.GetElementOptions(Options);
	return Options.ContainsByPredicate([Name](const FAcHudElementOption& Option)
	{
		return Option.Choices.ContainsByPredicate([Name](const auto& Choice) { return Choice.Label.ToString() == Name; });
	});
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcServerFeaturesWindowsTest, "Mattekar.UI.ServerFeatures.Windows",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcServerFeaturesWindowsTest::RunTest(const FString&)
{
	IConsoleVariable* Force = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Native.ForceClassicGdl"));
	if (!TestNotNull(TEXT("the forced profile"), Force))
	{
		return false;
	}
	const bool bWasForced = Force->GetBool();
	ON_SCOPE_EXIT { Force->Set(bWasForced, ECVF_SetByConsole); };
	Force->Set(true, ECVF_SetByConsole);
	const uint64 Hidden = AcServerFeatures::GetUnsupportedPlayerOptions(nullptr);
	TestTrue(TEXT("the options of missing features go, the others stay"),
		(Hidden & (uint64{1} << AC_PLAYER_OPTION_IGNORE_TRADE_REQUESTS)) != 0u &&
		(Hidden & (uint64{1} << AC_PLAYER_OPTION_APPEAR_OFFLINE)) != 0u &&
		(Hidden & (uint64{1} << AC_PLAYER_OPTION_IGNORE_FELLOWSHIP_REQUESTS)) == 0u &&
		(Hidden & (uint64{1} << AC_PLAYER_OPTION_FELLOWSHIP_SHARE_XP)) == 0u);
	constexpr uint32 ShowHelm = 47u;
	constexpr uint32 LaterOptions[] = {24u, 45u, 46u, 50u}; // Allegiance logins, volatile rares, society chat, the cloak.
	for (const uint32 Option : LaterOptions)
	{
		TestTrue(FString::Printf(TEXT("option %u goes"), Option), (Hidden & (uint64{1} << Option)) != 0u);
	}
	TestTrue(TEXT("the helm's stays"), (Hidden & (uint64{1} << ShowHelm)) == 0u);

	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* Windows = NewObject<UAcUiWindowManager>();

	UAcExperienceBarWidget* Bar = CreateWidget<UAcExperienceBarWidget>(Viewport.World, UAcExperienceBarWidget::StaticClass());
	constexpr uint32 Trinket = 0x04000000u;
	constexpr uint32 Cloak = 0x08000000u;
	constexpr uint32 Head = 0x00000001u;
	TestTrue(TEXT("no place for a trinket or a cloak"), AcServerFeatures::IsEquipLocationSupported(*Bar, Head) &&
		!AcServerFeatures::IsEquipLocationSupported(*Bar, Trinket) && !AcServerFeatures::IsEquipLocationSupported(*Bar, Cloak));
	TestTrue(TEXT("no society or legacy channel lines to filter, while chat rooms stay"),
		AcServerFeatures::IsChatKindOffered(*Bar, EAcChatKind::System) &&
		AcServerFeatures::IsChatKindOffered(*Bar, EAcChatKind::General) &&
		AcServerFeatures::IsChatKindOffered(*Bar, EAcChatKind::Trade) &&
		!AcServerFeatures::IsChatKindOffered(*Bar, EAcChatKind::Society) &&
		!AcServerFeatures::IsChatKindOffered(*Bar, EAcChatKind::Channel));
	// Saved chat tab filters keep legacy channel selection intact when toggling another filter on Classic GDL (#9741).
	const TArray<FString> SavedFilters = {AcChatTabs::KeyFor(EAcChatKind::Channel), AcChatTabs::KeyFor(EAcChatKind::Speech)};
	const TArray<FString> AfterOtherToggle = AcChatTabs::ToggleKind(SavedFilters, EAcChatKind::Speech, false);
	TestTrue(TEXT("saved legacy channel filter survives toggling another kind"),
		AcChatTabs::Selects(AfterOtherToggle, EAcChatKind::Channel));
	TestTrue(TEXT("the experience bar has no luminance"), HasExperienceMode(*Bar, TEXT("XP")) &&
		!HasExperienceMode(*Bar, TEXT("Luminance")));

	UAcSocialWidget* Social = CreateWidget<UAcSocialWidget>(Viewport.World, UAcSocialWidget::StaticClass());
	Windows->Present(Social);
	ON_SCOPE_EXIT { Social->RemoveFromParent(); };
	Social->SetSocialOpen(true);
	const UAcUiTabStrip* SocialTabs = FindFrameTabs(*Social);
	if (!TestNotNull(TEXT("Social has tabs"), SocialTabs))
	{
		return false;
	}
	TestTrue(TEXT("Social keeps Allegiance and Fellowship only"), SocialTabs->IsTabShown(0) && SocialTabs->IsTabShown(1) &&
		!SocialTabs->IsTabShown(2) && !SocialTabs->IsTabShown(3));
	Social->SetActiveTabForVerification(3);
	TestTrue(TEXT("asked for Squelch, it shows Allegiance"), Social->GetActiveTab() == 0 && SocialTabs->GetSelectedIndex() == 0);

	UAcJournalDomain* JournalDomain = FAcUiModelTestAccess::MakeJournalDomain();
	UAcJournalWidget* Journal = CreateWidget<UAcJournalWidget>(Viewport.World, UAcJournalWidget::StaticClass());
	Windows->Present(Journal);
	ON_SCOPE_EXIT { Journal->RemoveFromParent(); };
	Journal->SetJournalDomain(JournalDomain);
	Journal->SetJournalOpen(true);
	const UAcUiTabStrip* JournalTabs = FindFrameTabs(*Journal);
	TestTrue(TEXT("the Journal opens on its own page, with no Contracts"), JournalTabs && !JournalTabs->IsTabShown(0) &&
		JournalTabs->IsTabShown(1) && Journal->GetActiveTab() == 1 && JournalTabs->GetSelectedIndex() == 1);

	using namespace AcCharacterSheetTestData;
	const FScopedTestPreferences Preferences;
	UAcCharacterDomain* Domain = FAcUiModelTestAccess::MakeCharacterDomain();
	UAcHousingDomain* Housing = FAcUiModelTestAccess::MakeHousingDomain();
	UAcCharacterSheetWidget* Sheet = MakeSheet(*this, Viewport, *Windows, Domain, Preferences);
	if (!Sheet)
	{
		return false;
	}
	ON_SCOPE_EXIT { Sheet->RemoveFromParent(); };
	FAcCharacterSheetWidgetTestAccess::UseHousingDomain(*Sheet, *Housing);
	const auto IsButtonShown = [Sheet](const TCHAR* Name)
	{
		const UAcUiButton* Button = Cast<UAcUiButton>(Sheet->WidgetTree->FindWidget(FName(Name)));
		return Button && Button->GetVisibility() != ESlateVisibility::Collapsed;
	};
	Sheet->SetCharacterSheetOpen(true);
	FillCharacter(*Domain->GetModel());
	FAcCharacterSheetWidgetTestAccess::SetTitleAndHousingModels(*Sheet, NewObject<UAcTitleModel>(), Housing->GetModel());
	FillHouse(*Housing->GetModel());
	const UAcUiTabStrip* SheetTabs = FindFrameTabs(*Sheet);
	Sheet->SelectTab(EAcCharacterSheetTab::Titles);
	const int32 TitlesTab = AcCharacterSheetPrivate::TabStripIndex(EAcCharacterSheetTab::Titles);
	TestTrue(TEXT("Character has no Titles, and shows Attributes for it"), SheetTabs && !SheetTabs->IsTabShown(TitlesTab) &&
		SheetTabs->GetSelectedIndex() == AcCharacterSheetPrivate::TabStripIndex(EAcCharacterSheetTab::Attributes));
	const auto IsSheetTabShown = [SheetTabs](EAcCharacterSheetTab Tab)
	{
		return SheetTabs->IsTabShown(AcCharacterSheetPrivate::TabStripIndex(Tab));
	};
	TestTrue(TEXT("nor Augmentations and Luminance"), !IsSheetTabShown(EAcCharacterSheetTab::Augmentations) &&
		!IsSheetTabShown(EAcCharacterSheetTab::Luminance) && IsSheetTabShown(EAcCharacterSheetTab::Skills));
	const auto CountInformation = [Sheet]()
	{
		// One widget for each heading and row of the Information tab.
		AcCore::FPlayerDescriptionQualities Qualities;
		constexpr uint32 SecondsPlayed = 125u;
		Qualities.Properties.Integers.Entries[SecondsPlayed] = 60;
		FAcCharacterSheetWidgetTestAccess::SetInformationFromQualities(*Sheet, Qualities, 200, 1000);
		return FAcCharacterSheetWidgetTestAccess::Content(*Sheet)->GetChildrenCount();
	};
	Sheet->SelectTab(EAcCharacterSheetTab::Information);
	const int32 ClassicInformation = CountInformation();
	Sheet->SelectTab(EAcCharacterSheetTab::Property);
	TestTrue(TEXT("Property adds guests"), IsButtonShown(TEXT("CharacterGuestAdd")));
	TestFalse(TEXT("and boots nobody"), IsButtonShown(TEXT("CharacterBootNamed")) || IsButtonShown(TEXT("CharacterBootAll")) ||
		IsButtonShown(TEXT("CharacterGuestBoot")));

	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	Windows->Present(Magic);
	ON_SCOPE_EXIT { Magic->RemoveFromParent(); };
	Magic->SetMagicOpen(true);
	const auto IsFilterShown = [Magic](const TCHAR* Name)
	{
		const UAcUiCheckBox* Check = Cast<UAcUiCheckBox>(Magic->WidgetTree->FindWidget(FName(Name)));
		return Check && Check->GetVisibility() != ESlateVisibility::Collapsed;
	};
	TestTrue(TEXT("Magic filters by the schools and levels of 2005"), IsFilterShown(TEXT("MagicSchool4")) &&
		IsFilterShown(TEXT("MagicLevel7")) && !IsFilterShown(TEXT("MagicSchool5")) && !IsFilterShown(TEXT("MagicLevel8")));
	const FString Lore = TEXT("SOLDIERS fight.\n\nThe Soldier profession contains the Heavy Weapons skills.");
	TestEqual(TEXT("a profession's words name no later skills"), AcServerFeatures::GetProfessionText(*Magic, Lore),
		FString(TEXT("SOLDIERS fight.")));

	Force->Set(false, ECVF_SetByConsole);
	Magic->SetMagicOpen(true);
	TestTrue(TEXT("on another server every filter and word is back"), IsFilterShown(TEXT("MagicSchool5")) &&
		IsFilterShown(TEXT("MagicLevel8")) && AcServerFeatures::GetProfessionText(*Magic, Lore) == Lore);
	Social->SetSocialOpen(true);
	Social->SetActiveTabForVerification(2);
	Journal->SetJournalOpen(true);
	Sheet->SetCharacterSheetOpen(true);
	Sheet->SelectTab(EAcCharacterSheetTab::Titles);
	TestTrue(TEXT("on another server they are back"), Social->GetActiveTab() == 2 && SocialTabs->IsTabShown(3) &&
		JournalTabs->IsTabShown(0) && SheetTabs->GetSelectedIndex() == TitlesTab);
	TestTrue(TEXT("with Augmentations and Luminance"), IsSheetTabShown(EAcCharacterSheetTab::Augmentations) &&
		IsSheetTabShown(EAcCharacterSheetTab::Luminance));
	Sheet->SelectTab(EAcCharacterSheetTab::Information);
	// Time played, enlightenment, chess and burden augmentations, a society heading and row, and a masteries heading and three rows.
	TestEqual(TEXT("with the whole Information tab"), CountInformation(), ClassicInformation + 10);
	TestTrue(TEXT("with places for a trinket and a cloak, society and channel lines, and luminance"),
		AcServerFeatures::IsEquipLocationSupported(*Bar, Trinket) && AcServerFeatures::IsEquipLocationSupported(*Bar, Cloak) &&
		AcServerFeatures::IsChatKindOffered(*Bar, EAcChatKind::Society) &&
		AcServerFeatures::IsChatKindOffered(*Bar, EAcChatKind::Channel) && HasExperienceMode(*Bar, TEXT("Luminance")));
	const FString LuminanceTab = FString::FromInt(static_cast<int32>(EAcCharacterSheetTab::Luminance));
	Sheet->SelectTab(EAcCharacterSheetTab::Luminance);
	TestEqual(TEXT("the last tab is kept"), Preferences.Read(TEXT("LastTab")), LuminanceTab);
	Force->Set(true, ECVF_SetByConsole);
	Sheet->SetCharacterSheetOpen(true);
	TestTrue(TEXT("a classic server shows Attributes for it"), SheetTabs->GetSelectedIndex() ==
		AcCharacterSheetPrivate::TabStripIndex(EAcCharacterSheetTab::Attributes));
	Sheet->SetCharacterSheetOpen(false);
	TestEqual(TEXT("and leaves the player's choice"), Preferences.Read(TEXT("LastTab")), LuminanceTab);
	Force->Set(false, ECVF_SetByConsole);
	Sheet->SetCharacterSheetOpen(true);
	TestTrue(TEXT("which shows again where the tab is there"), SheetTabs->GetSelectedIndex() ==
		AcCharacterSheetPrivate::TabStripIndex(EAcCharacterSheetTab::Luminance));
	TestEqual(TEXT("with every option"), AcServerFeatures::GetUnsupportedPlayerOptions(nullptr), uint64{0});
	return true;
}

#endif
