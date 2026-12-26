#include "AcSettingsWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcSettingsModel.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiHeadingLine.h"
#include "Kit/AcUiStepper.h"
#include "MattekarModernBehaviours.h"
#include "MattekarSettingsSubsystem.h"

#include "Blueprint/WidgetTree.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Engine/GameInstance.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#include "AcHudLayoutTestViewport.h"
#include "AcSettingsWidgetTestAccess.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

// #2534 (review 28): Settings pages group their rows under plain section headings, as Graphics' ADVANCED QUALITY.
// Each test reads a built page's rows in order and checks which heading each row's control sits under.

namespace AcSettingsSectionHeadingsTests
{
	/** One expected section: its heading's widget name and words, and controls that must sit under it. */
	struct FSection
	{
		const TCHAR* Heading;
		const TCHAR* Title;
		TArray<const TCHAR*> Controls;
	};

	/** A page's rows split at its headings: the heading's name ("" before the first) and every widget name under it. */
	struct FGroup
	{
		FString Heading;
		FString Title;
		TSet<FString> Names;
	};

	static TArray<FGroup> GroupRows(const UVerticalBox& Rows, const TArray<FSection>& Expected)
	{
		TSet<FString> Headings;
		for (const FSection& Section : Expected)
		{
			Headings.Add(Section.Heading);
		}
		TArray<FGroup> Groups;
		Groups.AddDefaulted();
		for (int32 Index = 0; Index < Rows.GetChildrenCount(); ++Index)
		{
			UWidget* Row = Rows.GetChildAt(Index);
			if (Row == nullptr)
			{
				continue;
			}
			TArray<UWidget*> Under;
			UWidgetTree::GetChildWidgets(Row, Under);
			// #8689: a heading sits in a row of its own (Name + "Row"), which ACUI dresses with its marker and line.
			FString RowName = Row->GetName();
			if (RowName.RemoveFromEnd(TEXT("Row")) && Headings.Contains(RowName))
			{
				FGroup& Group = Groups.AddDefaulted_GetRef();
				Group.Heading = RowName;
				for (const UWidget* Widget : Under)
				{
					const UTextBlock* Text = Cast<UTextBlock>(Widget);
					if (Text && Text->GetName() == RowName)
					{
						Group.Title = Text->GetText().ToString();
					}
				}
				continue;
			}
			Under.Add(Row);
			for (const UWidget* Widget : Under)
			{
				if (Widget != nullptr)
				{
					Groups.Last().Names.Add(Widget->GetName());
				}
			}
		}
		return Groups;
	}

	/** The page's sections are Expected, in order, each with its controls; bLeadAllowed lets a notice sit above them. */
	static void ExpectSections(FAutomationTestBase& Test, const TCHAR* Page, const UVerticalBox* Rows,
		const TArray<FSection>& Expected, bool bLeadAllowed)
	{
		if (!Test.TestNotNull(FString::Printf(TEXT("%s: the page is built"), Page), Rows))
		{
			return;
		}
		const TArray<FGroup> Groups = GroupRows(*Rows, Expected);
		if (!bLeadAllowed)
		{
			Test.TestEqual(FString::Printf(TEXT("%s: nothing sits above the first heading"), Page),
				Groups[0].Names.Num(), 0);
		}
		TArray<FString> Order;
		for (int32 Index = 1; Index < Groups.Num(); ++Index)
		{
			Order.Add(Groups[Index].Heading);
		}
		TArray<FString> ExpectedOrder;
		for (const FSection& Section : Expected)
		{
			ExpectedOrder.Add(Section.Heading);
		}
		if (!Test.TestEqual(FString::Printf(TEXT("%s: the headings, in order"), Page),
			FString::Join(Order, TEXT(", ")), FString::Join(ExpectedOrder, TEXT(", "))))
		{
			return;
		}
		for (int32 Index = 0; Index < Expected.Num(); ++Index)
		{
			const FSection& Section = Expected[Index];
			const FGroup& Group = Groups[Index + 1];
			Test.TestEqual(FString::Printf(TEXT("%s: %s reads"), Page, Section.Heading), Group.Title,
				FString(Section.Title));
			for (const TCHAR* Control : Section.Controls)
			{
				Test.TestTrue(FString::Printf(TEXT("%s: %s is under %s"), Page, Control, Section.Heading),
					Group.Names.Contains(Control));
			}
		}
	}

	/** The System Menu with a settings model (every page's rows read one), torn down by the caller's scope. */
	struct FShell
	{
		FHudLayoutTestViewport Viewport;
		UAcSettingsWidget* Widget = nullptr;
		UMattekarSettingsSubsystem* Settings = nullptr;
		UAcSettingsModel* Model = nullptr;

		explicit FShell(FAutomationTestBase& Test)
		{
			Test.AddExpectedMessage(TEXT("is not a valid local player"), ELogVerbosity::Error,
				EAutomationExpectedMessageFlags::Contains, -1, false);
			Widget = CreateWidget<UAcSettingsWidget>(Viewport.World, UAcSettingsWidget::StaticClass());
			if (Widget == nullptr)
			{
				return;
			}
			FAcSettingsWidgetTestAccess::Initialize(*Widget);
			UGameInstance* GameInstance = NewObject<UGameInstance>();
			Settings = NewObject<UMattekarSettingsSubsystem>(GameInstance);
			Model = NewObject<UAcSettingsModel>(Settings);
			Model->SetCommitted(FMattekarLocalSettingsValues{});
			FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, Model);
			Widget->SetSettingsSubsystem(Settings);
		}

		~FShell()
		{
			if (Widget != nullptr)
			{
				FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, nullptr);
				Widget->SetSettingsSubsystem(nullptr);
			}
		}
	};

	static uint64 SupportedBits()
	{
		return (static_cast<uint64>(AC_PLAYER_OPTION_SUPPORTED_HI) << 32) | AC_PLAYER_OPTION_SUPPORTED_LO;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsInterfaceSectionsTest,
	"Mattekar.UI.Settings.Sections.Interface",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/** Interface: General, Nameplates, Combat Text, HUD Layout and Experimental (#2345, last), each over its rows. */
bool FAcSettingsInterfaceSectionsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSettingsSectionHeadingsTests;
	FShell Shell(*this);
	if (!TestNotNull(TEXT("the Settings shell is built"), Shell.Widget))
	{
		return false;
	}
	Shell.Widget->ShowSettings(false, TEXT("Interface"));
	ExpectSections(*this, TEXT("Interface"), FAcSettingsWidgetTestAccess::Rows(*Shell.Widget), {
		{TEXT("InterfaceGeneralHeading"), TEXT("General"), {TEXT("UiScaleSlider"), TEXT("WorldTooltipAnchorChoice"),
			TEXT("ItemTooltipComparisonCheck"), TEXT("ExamineSpellDescriptionsChoice"), TEXT("DungeonMapRevealAllCheck"),
			TEXT("WindowDockingCheck"),
			TEXT("LowHealthWarningCheck"), TEXT("LowHealthWarningThresholdSlider")}},
		{TEXT("NameplatesHeading"), TEXT("Nameplates"), {TEXT("NameplateHostilesCheck"), TEXT("NameplatePlayersCheck"),
			TEXT("NameplateNpcsCheck"), TEXT("NameplateVisibilityChoice"), TEXT("NameplateDistanceSlider")}},
		{TEXT("CombatTextHeading"), TEXT("Combat Text"), {TEXT("FloatingCombatTextChoice"),
			TEXT("FloatingCombatTextMissesCheck"), TEXT("FloatingCombatTextHideSelfEvadesCheck"),
			TEXT("FloatingCombatTextHideNoDamageTakenCheck"), TEXT("FloatingCombatTextHideSelfResistsCheck"),
			TEXT("FloatingCombatTextHideTargetEvadesCheck"), TEXT("FloatingCombatTextHideNoDamageDealtCheck"),
			TEXT("FloatingCombatTextHideTargetResistsCheck")}},
		{TEXT("LayoutProfileHeading"), TEXT("HUD Layout"), {TEXT("EditHudRow"), TEXT("ResetHudLayout"),
			TEXT("RevertLayout"), TEXT("SaveDefaultLayout"), TEXT("CopyLayout"), TEXT("CopyLayoutSource")}},
		{TEXT("ExperimentalHeading"), TEXT("Experimental"), {TEXT("NameplateEstimatedEffectsChoice"),
			TEXT("NameplateEffectIconSizeSlider"), TEXT("ExaminePreviewCheck")}},
	}, false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsEstimatedEffectsRowTest,
	"Mattekar.UI.Settings.EstimatedEffects.DefaultOffAndSteps",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/**
 * #2345: Estimated Effects on Nameplates is Off by default and steps through My Casts to All Observed (S2), where
 * the next arrow is off, and back.
 */
bool FAcSettingsEstimatedEffectsRowTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSettingsSectionHeadingsTests;
	TestTrue(TEXT("the settings' default is Off"), FMattekarLocalSettingsValues{}.NameplateEstimatedEffects == EAcNameplateEstimatedEffects::Off);
	FShell Shell(*this);
	if (!TestNotNull(TEXT("the Settings shell is built"), Shell.Widget))
	{
		return false;
	}
	Shell.Widget->ShowSettings(false, TEXT("Interface"));
	const auto FindStepper = [&Shell]() -> UAcUiStepper*
	{
		TArray<UWidget*> Widgets;
		UWidgetTree::GetChildWidgets(FAcSettingsWidgetTestAccess::Rows(*Shell.Widget), Widgets);
		for (UWidget* Widget : Widgets)
		{
			if (Widget && Widget->GetFName() == TEXT("NameplateEstimatedEffectsChoice"))
			{
				return Cast<UAcUiStepper>(Widget);
			}
		}
		return nullptr;
	};
	UAcUiStepper* Stepper = FindStepper();
	if (!TestNotNull(TEXT("the row's stepper"), Stepper))
	{
		return false;
	}
	const auto Expect = [this, Stepper](const TCHAR* What, const TCHAR* Value, bool bPrevious, bool bNext)
	{
		TestTrue(FString::Printf(TEXT("%s: shows %s"), What, Value), Stepper->GetChoiceText().ToString().StartsWith(Value));
		TestEqual(FString::Printf(TEXT("%s: previous arrow"), What), Stepper->GetDecreaseButton()->GetIsEnabled(), bPrevious);
		TestEqual(FString::Printf(TEXT("%s: next arrow"), What), Stepper->GetIncreaseButton()->GetIsEnabled(), bNext);
	};
	Expect(TEXT("default"), TEXT("Off"), false, true);
	Shell.Settings->AdjustDraftChoice(TEXT("NameplateEstimatedEffects"), 1);
	FAcSettingsWidgetTestAccess::RefreshFromModel(*Shell.Widget);
	TestTrue(TEXT("next: My Casts"), Shell.Model->GetDraft().NameplateEstimatedEffects == EAcNameplateEstimatedEffects::MyCasts);
	Expect(TEXT("My Casts"), TEXT("My Casts"), true, true);
	Shell.Settings->AdjustDraftChoice(TEXT("NameplateEstimatedEffects"), 1);
	FAcSettingsWidgetTestAccess::RefreshFromModel(*Shell.Widget);
	TestTrue(TEXT("next: All Observed"), Shell.Model->GetDraft().NameplateEstimatedEffects == EAcNameplateEstimatedEffects::AllObserved);
	Expect(TEXT("All Observed"), TEXT("All Observed"), true, false);
	Shell.Settings->AdjustDraftChoice(TEXT("NameplateEstimatedEffects"), 1);
	TestTrue(TEXT("All Observed is the last"), Shell.Model->GetDraft().NameplateEstimatedEffects == EAcNameplateEstimatedEffects::AllObserved);
	Shell.Settings->AdjustDraftChoice(TEXT("NameplateEstimatedEffects"), -2);
	TestTrue(TEXT("back to Off"), Shell.Model->GetDraft().NameplateEstimatedEffects == EAcNameplateEstimatedEffects::Off);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsEffectIconSizeRowTest,
	"Mattekar.UI.Settings.EstimatedEffects.IconSizeSlider",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/** #7818: Effect Icon Size is 100% by default, moves in whole 5% steps and stays within 75-200%. */
bool FAcSettingsEffectIconSizeRowTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSettingsSectionHeadingsTests;
	TestEqual(TEXT("the settings' default is 100%"), FMattekarLocalSettingsValues{}.NameplateEffectIconSize, 100.0f);
	FShell Shell(*this);
	if (!TestNotNull(TEXT("the Settings shell is built"), Shell.Widget))
	{
		return false;
	}
	const auto Draft = [&Shell]() { return Shell.Model->GetDraft().NameplateEffectIconSize; };
	Shell.Settings->SetDraftNameplateEffectIconSize(137.0f);
	TestEqual(TEXT("a drag lands on a 5% step"), Draft(), 135.0f);
	Shell.Settings->SetDraftNameplateEffectIconSize(1000.0f);
	TestEqual(TEXT("no larger than 200%"), Draft(), 200.0f);
	Shell.Settings->SetDraftNameplateEffectIconSize(0.0f);
	TestEqual(TEXT("no smaller than 75%"), Draft(), 75.0f);
	Shell.Settings->SetDraftNameplateEffectIconSize(std::numeric_limits<float>::quiet_NaN());
	TestEqual(TEXT("not a number changes nothing"), Draft(), 75.0f);
	FMattekarLocalSettingsValues Loaded;
	Loaded.NameplateEffectIconSize = std::numeric_limits<float>::quiet_NaN();
	Loaded.Validate();
	TestEqual(TEXT("a broken saved value reads 100%"), Loaded.NameplateEffectIconSize, 100.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsAudioSectionsTest,
	"Mattekar.UI.Settings.Sections.Audio",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/** Audio: its Original View notice, then Volume and Playback over their rows. */
bool FAcSettingsAudioSectionsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSettingsSectionHeadingsTests;
	FShell Shell(*this);
	if (!TestNotNull(TEXT("the Settings shell is built"), Shell.Widget))
	{
		return false;
	}
	Shell.Widget->ShowSettings(false, TEXT("Audio"));
	ExpectSections(*this, TEXT("Audio"), FAcSettingsWidgetTestAccess::Rows(*Shell.Widget), {
		{TEXT("AudioVolumeHeading"), TEXT("Volume"), {TEXT("EffectsVolumeSlider"), TEXT("WorldVolumeSlider"),
			TEXT("AmbienceVolumeSlider"), TEXT("WeatherVolumeSlider"), TEXT("InterfaceVolumeSlider"),
			TEXT("MusicVolumeSlider")}},
		{TEXT("AudioPlaybackHeading"), TEXT("Playback"), {TEXT("AudioFidelityChoice"), TEXT("Headphones3DCheck"),
			TEXT("NormalizeEffectsCheck")}},
	}, true);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsGameplaySectionsTest,
	"Mattekar.UI.Settings.Sections.Gameplay",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/**
 * Gameplay: Appearance, Social, Fellowship, Radar and Targeting, Crafting and Chat over the client's options; a section with no option
 * the client offers has no heading.
 */
bool FAcSettingsGameplaySectionsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSettingsSectionHeadingsTests;
	FShell Shell(*this);
	if (!TestNotNull(TEXT("the Settings shell is built"), Shell.Widget))
	{
		return false;
	}
	Shell.Model->SetGameplaySnapshot(7u, 3u, 0x50000016u, 11u, SupportedBits(), 0u, 0u);
	Shell.Widget->ShowSettings(false, TEXT("Gameplay"));
	ExpectSections(*this, TEXT("Gameplay"), FAcSettingsWidgetTestAccess::Rows(*Shell.Widget), {
		{TEXT("GameplaySection8Heading"), TEXT("Appearance"), {TEXT("gameplay_show_helmCheck"),
			TEXT("gameplay_show_cloakCheck")}},
		{TEXT("GameplaySection0Heading"), TEXT("Social"), {TEXT("gameplay_accept_allegiance_requestsCheck"),
			TEXT("gameplay_accept_trade_requestsCheck"), TEXT("gameplay_appear_offlineCheck")}},
		{TEXT("GameplaySection1Heading"), TEXT("Fellowship"), {TEXT("gameplay_accept_fellowship_requestsCheck"),
			TEXT("gameplay_auto_accept_fellowship_requestsCheck"), TEXT("gameplay_fellowship_share_xpCheck"),
			TEXT("gameplay_fellowship_share_lootCheck")}},
		{TEXT("GameplaySection2Heading"), TEXT("Radar and Targeting"), {TEXT("gameplay_coordinates_on_radarCheck"),
			TEXT("gameplay_vivid_targeting_indicatorCheck")}},
		{TEXT("GameplaySection3Heading"), TEXT("Crafting"), {TEXT("gameplay_use_craft_success_dialogCheck"),
			TEXT("gameplay_salvage_multipleCheck")}},
		{TEXT("GameplaySection4Heading"), TEXT("Chat"), {TEXT("gameplay_display_chat_timestampsCheck"),
			TEXT("gameplay_display_allegiance_logon_notificationsCheck"),
			TEXT("gameplay_hear_pk_death_messagesCheck")}},
	}, false);

	// Only option 14 offered: one section, one heading.
	Shell.Model->SetGameplaySnapshot(7u, 3u, 0x50000016u, 12u,
		uint64{1} << AC_PLAYER_OPTION_VIVID_TARGETING_INDICATOR, 0u, 0u);
	FAcSettingsWidgetTestAccess::RebuildRows(*Shell.Widget);
	ExpectSections(*this, TEXT("Gameplay, one option"), FAcSettingsWidgetTestAccess::Rows(*Shell.Widget), {
		{TEXT("GameplaySection2Heading"), TEXT("Radar and Targeting"),
			{TEXT("gameplay_vivid_targeting_indicatorCheck")}},
	}, false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsControlsSectionsTest,
	"Mattekar.UI.Settings.Sections.Controls",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/**
 * #2590 PR6: Controls' 96 spell bar slot keys sit under a heading per spell tab, twelve rows each, the first with its
 * note; the other bindings stay above them.
 */
bool FAcSettingsControlsSectionsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSettingsSectionHeadingsTests;
	FShell Shell(*this);
	if (!TestNotNull(TEXT("the Settings shell is built"), Shell.Widget))
	{
		return false;
	}
	Shell.Widget->ShowSettings(false, TEXT("Controls"));
	TArray<FSection> Expected;
	TArray<FString> Names;
	for (int32 Tab = 1; Tab <= 8; ++Tab)
	{
		Names.Add(FString::Printf(TEXT("SpellBarKeysHeading%d"), Tab));
	}
	TArray<FString> Rows;
	TArray<FString> Titles;
	for (int32 Tab = 1; Tab <= 8; ++Tab)
	{
		Titles.Add(FString::Printf(TEXT("SPELL TAB %d KEYS"), Tab));
		for (int32 Slot = 1; Slot <= 12; ++Slot)
		{
			Rows.Add(FString::Printf(TEXT("BindingRow_spell_bar_%d_%d"), Tab, Slot));
		}
	}
	for (int32 Tab = 0; Tab < 8; ++Tab)
	{
		FSection& Section = Expected.AddDefaulted_GetRef();
		Section.Heading = *Names[Tab];
		Section.Title = *Titles[Tab];
		for (int32 Slot = 0; Slot < 12; ++Slot)
		{
			Section.Controls.Add(*Rows[Tab * 12 + Slot]);
		}
		if (Tab == 0)
		{
			Section.Controls.Add(TEXT("SpellBarKeysNote"));
		}
	}
	ExpectSections(*this, TEXT("Controls"), FAcSettingsWidgetTestAccess::Rows(*Shell.Widget), Expected, true);
	const TArray<FGroup> Groups = GroupRows(*FAcSettingsWidgetTestAccess::Rows(*Shell.Widget), Expected);
	TestTrue(TEXT("Controls: the other bindings stay above the slot keys"), Groups[0].Names.Contains(
		TEXT("BindingRow_action_bar_1")) && Groups[0].Names.Contains(TEXT("BindingRow_spell_cast_selected")));
	TestTrue(TEXT("Controls: the last tab holds exactly its twelve"), Groups.Last().Names.Contains(
		TEXT("BindingRow_spell_bar_8_12")) && !Groups.Last().Names.Contains(TEXT("BindingRow_spell_bar_7_12")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsModernBehaviourSectionTest,
	"Mattekar.UI.Settings.Sections.ModernBehaviour",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// ADR 0060: Gameplay ends with a Modern Behaviour group, a check box per registered behaviour, absent when none is.
bool FAcSettingsModernBehaviourSectionTest::RunTest(const FString& Parameters)
{
	using namespace AcSettingsSectionHeadingsTests;
	const FName Id(TEXT("gameplay.modern.test_alpha"));
	{
		FShell Shell(*this);
		if (!TestNotNull(TEXT("the Settings shell is built"), Shell.Widget))
		{
			return false;
		}
		const MattekarModernBehaviours::FScopedRegistryForTest Registry({});
		Shell.Model->SetGameplaySnapshot(7u, 3u, 0x50000016u, 11u, SupportedBits(), 0u, 0u);
		Shell.Widget->ShowSettings(false, TEXT("Gameplay"));
		TArray<UWidget*> Built;
		UWidgetTree::GetChildWidgets(FAcSettingsWidgetTestAccess::Rows(*Shell.Widget), Built);
		TestFalse(TEXT("no group when no behaviour is registered"), Built.ContainsByPredicate([](const UWidget* Widget)
		{
			return Widget && Widget->GetName() == TEXT("GameplayModernHeading");
		}));
	}

	FShell Shell(*this);
	if (!TestNotNull(TEXT("the Settings shell is built"), Shell.Widget))
	{
		return false;
	}
	const MattekarModernBehaviours::FScopedRegistryForTest Registry({{Id, TEXT("TestAlpha"),
		FText::FromString(TEXT("Alpha")), FText::FromString(TEXT("Alpha."))}});
	Shell.Model->SetCommitted(FMattekarLocalSettingsValues{});
	Shell.Model->SetGameplaySnapshot(7u, 3u, 0x50000016u, 11u, SupportedBits(), 0u, 0u);
	Shell.Widget->ShowSettings(false, TEXT("Gameplay"));
	UVerticalBox* Rows = FAcSettingsWidgetTestAccess::Rows(*Shell.Widget);
	if (!TestNotNull(TEXT("the page is built"), Rows))
	{
		return false;
	}
	const TArray<FGroup> Groups = GroupRows(*Rows, {{TEXT("GameplayModernHeading"), TEXT("Modern Behaviour"), {}}});
	TestEqual(TEXT("the group is last"), Groups.Last().Heading, FString(TEXT("GameplayModernHeading")));
	TestTrue(TEXT("the group's heading, in Title Case on every theme"),
		Groups.Last().Title.Equals(TEXT("Modern Behaviour"), ESearchCase::CaseSensitive));
	TestTrue(TEXT("the behaviour's row is under it"), Groups.Last().Names.Contains(TEXT("gameplay_modern_test_alphaCheck")));

	UAcUiCheckBox* CheckBox = nullptr;
	TArray<UWidget*> Built;
	UWidgetTree::GetChildWidgets(Rows, Built);
	for (UWidget* Widget : Built)
	{
		if (Widget && Widget->GetName() == TEXT("gameplay_modern_test_alphaCheck"))
		{
			CheckBox = Cast<UAcUiCheckBox>(Widget);
		}
	}
	if (!TestNotNull(TEXT("the row's check box"), CheckBox))
	{
		return false;
	}
	FAcSettingsWidgetTestAccess::RefreshFromModel(*Shell.Widget);
	TestTrue(TEXT("a fresh switch is ticked"), CheckBox->IsChecked());
	// A toggle row has no On/Off line under it; its unapplied-change marker sits beside the box instead.
	TestNull(TEXT("no value line under the row"), Shell.Widget->WidgetTree->FindWidget(
		TEXT("gameplay_modern_test_alpha_Value")));
	const UTextBlock* Mark = Cast<UTextBlock>(Shell.Widget->WidgetTree->FindWidget(
		TEXT("gameplay_modern_test_alphaChanged")));
	if (!TestNotNull(TEXT("the row's change marker"), Mark))
	{
		return false;
	}
	TestFalse(TEXT("no marker while nothing has changed"), Mark->IsVisible());
	// As a click does: the box changes, then tells its handlers.
	CheckBox->SetIsChecked(false);
	CheckBox->OnPayloadCheckChanged().Broadcast(*CheckBox, false, CheckBox->GetPayload());
	TestFalse(TEXT("clearing the box clears the draft"), MattekarModernBehaviours::IsTicked(
		Shell.Model->GetDraft().ModernSettings, Id));
	TestTrue(TEXT("the draft is dirty until Apply"), Shell.Model->IsDirty());
	FAcSettingsWidgetTestAccess::RefreshFromModel(*Shell.Widget);
	TestFalse(TEXT("the row shows the draft"), CheckBox->IsChecked());
	TestTrue(TEXT("the marker shows beside the box"), Mark->IsVisible());
	TestEqual(TEXT("as the accent asterisk"), Mark->GetText().ToString(), FString(TEXT(" *")));
	TestTrue(TEXT("in the box's control, before it"), Mark->GetParent() != nullptr &&
		Mark->GetParent() == CheckBox->GetParent() && Mark->GetParent()->GetChildIndex(Mark) <
		Mark->GetParent()->GetChildIndex(CheckBox));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsAcuiSelectionTest,
	"Mattekar.UI.Settings.Sections.AcuiSelectionAndHeadings",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/**
 * #8689 (sweep 2, C06): under ACUI the open category's rail button shows red and held down, and a section heading takes the
 * skin's marker and line; Mattekar and Classic keep every rail button at rest and the heading's words alone.
 */
bool FAcSettingsAcuiSelectionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSettingsSectionHeadingsTests;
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
	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Acui);
	AcUiTheme::Reload();

	FShell Shell(*this);
	if (!TestNotNull(TEXT("the Settings shell is built"), Shell.Widget))
	{
		return false;
	}
	UWidgetTree& Tree = *Shell.Widget->WidgetTree;
	const TArray<FName> Categories = {TEXT("Interface"), TEXT("Presentation"), TEXT("Graphics"), TEXT("Controls"),
		TEXT("Accessibility"), TEXT("Audio"), TEXT("Gameplay")};
	// The category whose rail button shows held down, "" for none, "several" for more than one.
	const auto Selected = [&Tree, &Categories]()
	{
		FString Found;
		for (const FName Category : Categories)
		{
			const UAcUiButton* Button = Tree.FindWidget<UAcUiButton>(*(TEXT("Category") + Category.ToString()));
			if (Button && (Button->IsToggled() || Button->GetRole() != EAcUiButtonRole::Secondary))
			{
				Found = Found.IsEmpty() ? Category.ToString() : FString(TEXT("several"));
			}
		}
		return Found;
	};
	const auto MarkerShown = [&Tree](const TCHAR* Heading)
	{
		const UWidget* Marker = Tree.FindWidget(*(FString(Heading) + TEXT("RowMarker")));
		return Marker && Marker->GetVisibility() != ESlateVisibility::Collapsed;
	};

	Shell.Widget->ShowSettings(false, TEXT("Interface"));
	TestEqual(TEXT("ACUI: the open category shows selected"), Selected(), FString(TEXT("Interface")));
	TestTrue(TEXT("ACUI: a section heading takes the marker"), MarkerShown(TEXT("NameplatesHeading")));
	TestNotNull(TEXT("ACUI: a section heading takes the line"),
		Tree.FindWidget<UAcUiHeadingLine>(TEXT("NameplatesHeadingRowLine")));
	FAcSettingsWidgetTestAccess::SetCategory(*Shell.Widget, TEXT("Audio"));
	TestEqual(TEXT("ACUI: the selection follows the page"), Selected(), FString(TEXT("Audio")));
	const UAcUiButton* AudioButton = Tree.FindWidget<UAcUiButton>(TEXT("CategoryAudio"));
	TestTrue(TEXT("ACUI: the open category is on the red plate, held down"), AudioButton &&
		AudioButton->GetRole() == EAcUiButtonRole::Primary && AudioButton->IsToggled());
	TestTrue(TEXT("ACUI: the Audio page's heading takes the marker"), MarkerShown(TEXT("AudioVolumeHeading")));

	for (const EAcUiStyle Style : {EAcUiStyle::Mattekar, EAcUiStyle::Classic})
	{
		const FString Theme = Style == EAcUiStyle::Classic ? TEXT("Classic") : TEXT("Mattekar");
		AcUiPresentation::SetUiStyleOverride(Style);
		AcUiTheme::Reload();
		FAcSettingsWidgetTestAccess::SetCategory(*Shell.Widget, TEXT("Audio"));
		TestEqual(Theme + TEXT(": no rail button shows selected"), Selected(), FString());
		TestFalse(Theme + TEXT(": the heading's marker is collapsed"), MarkerShown(TEXT("AudioVolumeHeading")));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
