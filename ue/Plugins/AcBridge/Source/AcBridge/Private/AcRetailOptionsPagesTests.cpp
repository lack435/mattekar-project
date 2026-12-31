#include "AcRetailOptionsCharacter.h"
#include "AcRetailOptionsChat.h"
#include "AcRetailOptionsConfig.h"
#include "AcRetailOptionsDomain.h"
#include "AcRetailUserPreferences.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcPlayerStateActions.h"
#include "AcNativeRenderDegrades.h"
#include "AcOptionsRetailLayout.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcPlayerOptionCatalog.h"
#include "AcRetailOptionRows.h"
#include "AcRetailPointerPixel.h"
#include "AcSettingsModel.h"
#include "ac_bridge_protocol.h"
#include "Misc/AutomationTest.h"
#include "Styling/SlateBrush.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailOptionsRemembersTabTest,
	"Mattekar.UI.OriginalView.Options.RemembersTab",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailOptionsRemembersTabTest::RunTest(const FString& Parameters)
{
	UAcRetailOptionsDomain* Options = NewObject<UAcRetailOptionsDomain>(GetTransientPackage());
	Options->Toggle();
	TestEqual(TEXT("the first open shows Gameplay"), Options->GetActiveTab(), AcOptionsRetail::GameplayTab);
	TestTrue(TEXT("the Config tab opens"), Options->ShowTab(AcOptionsRetail::ConfigTab));
	Options->SetOpen(false);
	Options->Toggle();
	TestTrue(TEXT("toggle reopens a closed window"), Options->IsOpen());
	TestEqual(TEXT("the window reopens on Config"), Options->GetActiveTab(), AcOptionsRetail::ConfigTab);
	Options->OnBridgeLost();
	Options->Toggle();
	TestEqual(TEXT("a new session opens on Gameplay"), Options->GetActiveTab(), AcOptionsRetail::GameplayTab);
	return true;
}

// #5954: the Options window's Chat and Config pages (re/wire/ui-options-chat-config.md), driven without a session: the
// rows they build from the DAT templates, the values they write and what Apply, Reset and leaving the page do.

// Rows as the page presents them; a string resolves to "table:id", so a test sees which table row a label names.
class FAcOptionsPageTestWindow final : public IAcOriginalViewRetailWindow
{
public:
	void SetMeterValue(uint32 ElementId, float Value) override {}
	void SetText(uint32 ElementId, const FString& Text) override {}
	void SetState(uint32 ElementId, uint32 State) override {}
	void SetVisible(uint32 ElementId, bool bVisible) override {}
	FString ResolveTableText(uint32 TableId, uint32 StringId) const override
	{
		return FString::Printf(TEXT("%08X:%08X"), TableId, StringId);
	}
	void SetLayoutList(uint32 ListElementId, uint32 EntryLayoutId, const TArray<FAcRetailListRow>& InRows,
		int32 Selected) override
	{
		ListId = ListElementId;
		Rows = InRows;
	}
	void SetChildGhosted(uint32 ParentId, uint32 ChildId, bool bGhosted) override { Ghosted.Add(ChildId, bGhosted); }
	const FSlateBrush& GetBrush() override { return Brush; }

	uint32 ListId = 0;
	TArray<FAcRetailListRow> Rows;
	TMap<uint32, bool> Ghosted;

private:
	FSlateBrush Brush;
};

// The option-row templates (re/wire/ui-options-character.md).
static constexpr uint32 HeaderTemplate = 0x10000216u;
static constexpr uint32 SeparatorTemplate = 0x10000217u;
static constexpr uint32 FlagTemplate = 0x10000521u;
static constexpr uint32 ToggleField = 0x10000219u;
static constexpr uint32 SliderField = 0x1000021Cu;
static constexpr uint32 MenuField = 0x10000224u;

// What the Chat page wrote, as the session would hold it.
struct FAcChatStoreLog
{
	TMap<uint32, uint64> Filters;
	TOptional<AcCore::FUiChatOpacity> Opacity;
	int32 Saves = 0;
	int32 Resets = 0;

	FAcRetailChatOptionsStore MakeStore()
	{
		FAcRetailChatOptionsStore Store;
		Store.SetFilter = [this](uint32 WindowId, uint64 Mask) { Filters.Add(WindowId, Mask); return true; };
		Store.SetOpacity = [this](float Resting, float Active) { Opacity = AcCore::FUiChatOpacity{Resting, Active}; return true; };
		Store.Save = [this]() { ++Saves; return true; };
		Store.Reset = [this]() { ++Resets; return true; };
		return Store;
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailOptionsChatPageTest,
	"Mattekar.UI.OriginalView.RetailUiHost.OptionsChatPage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailOptionsChatPageTest::RunTest(const FString& Parameters)
{
	constexpr uint64 Society = 0x100000000ull;
	constexpr uint64 Combat = 0x600040ull;
	// A bit no row covers: a toggle keeps it.
	constexpr uint64 Uncovered = 0x8000000000000000ull;
	FAcRetailChatOptionValues Session;
	for (int32 Index = 0; Index < AcOptionsChat::WindowCount; ++Index)
	{
		Session.Filters[Index] = AcCore::GetUiChatFilterDefault(AcOptionsChat::WindowIds[Index]);
	}
	Session.Filters[0] = Society | 0x40u | Uncovered;
	Session.Opacity = {0.5f, 0.6f};

	FAcChatStoreLog Log;
	FAcRetailOptionsChat Page;
	FAcOptionsPageTestWindow Window;
	Page.Observe(Session, Log.MakeStore(), 0.0);
	Page.Sync(Window);

	// A heading, the two sliders, then a heading and a flag group per chat window.
	TArray<int32> GroupSizes;
	TArray<FString> GroupFirstLabels;
	for (const FAcRetailListRow& Row : Window.Rows)
	{
		if (Row.TemplateKey == HeaderTemplate)
		{
			GroupSizes.Add(0);
			GroupFirstLabels.AddDefaulted();
		}
		else if (Row.TemplateKey == FlagTemplate && GroupSizes.Num() > 0)
		{
			if (GroupSizes.Last()++ == 0 && Row.Fields.Num() > 0)
			{
				GroupFirstLabels.Last() = Row.Fields[0].Text.Get(FString());
			}
		}
	}
	TestEqual(TEXT("the page lists into its own list box"), Window.ListId, AcOptionsChat::List);
	TestEqual(TEXT("the general heading and one heading per chat window"), GroupSizes.Num(), 1 + AcOptionsChat::WindowCount);
	TestEqual(TEXT("a divider before each chat window's heading, and one closing the list"),
		Window.Rows.FilterByPredicate([](const FAcRetailListRow& Row) { return Row.TemplateKey == SeparatorTemplate; }).Num(),
		AcOptionsChat::WindowCount + 1);
	TestTrue(TEXT("the list ends in a divider"), Window.Rows.Num() > 0 && Window.Rows.Last().TemplateKey == SeparatorTemplate);
	if (GroupSizes.Num() == 1 + AcOptionsChat::WindowCount)
	{
		TestEqual(TEXT("the general options have no flags"), GroupSizes[0], 0);
		TestEqual(TEXT("the main chat has no Gameplay row"), GroupSizes[1], 12);
		TestEqual(TEXT("the main chat's rows start at Combat"), GroupFirstLabels[1], FString(TEXT("2300000D:092969E4")));
		for (int32 Group = 2; Group < GroupSizes.Num(); ++Group)
		{
			TestEqual(TEXT("a floating chat has all thirteen rows"), GroupSizes[Group], 13);
			TestEqual(TEXT("a floating chat's rows start at Gameplay"), GroupFirstLabels[Group],
				FString(TEXT("2300000D:0B6D1BD9")));
		}
	}
	TestTrue(TEXT("Apply and Reset wait for a change"),
		Window.Ghosted.FindRef(AcOptionsChat::Apply) && Window.Ghosted.FindRef(AcOptionsChat::Reset));

	// A row's toggle sets only its bits, and the whole mask is written at once.
	Page.ToggleFilter(0, Combat, true);
	TestEqual(TEXT("a toggle keeps every bit its row does not cover"), Log.Filters.FindRef(0x08u),
		Society | Combat | Uncovered);
	Page.ToggleFilter(0, Society, false);
	TestEqual(TEXT("clearing a row clears only its bits"), Log.Filters.FindRef(0x08u), Combat | Uncovered);

	// The slider moved wins; the other follows so resting stays at or below active. A drag writes nothing.
	Page.EditOpacity(false, 0.8f, EAcRetailOptionEdit::Drag);
	TestFalse(TEXT("a drag does not write"), Log.Opacity.IsSet());
	Page.EditOpacity(false, 0.8f, EAcRetailOptionEdit::Commit);
	TestTrue(TEXT("raising resting above active raises active"),
		Log.Opacity && Log.Opacity->Resting == 0.8f && Log.Opacity->Active == 0.8f);
	Page.EditOpacity(true, 0.3f, EAcRetailOptionEdit::Commit);
	TestTrue(TEXT("lowering active below resting lowers resting"),
		Log.Opacity && Log.Opacity->Resting == 0.3f && Log.Opacity->Active == 0.3f);

	// The session's copy lags a frame: the page keeps its own write until the copy shows it.
	Page.Observe(Session, Log.MakeStore(), 0.1);
	TestEqual(TEXT("a stale copy does not undo the edit"), Page.GetValues().Filters[0], Combat | Uncovered);
	Page.Sync(Window);
	TestFalse(TEXT("an edit enables Reset"), Window.Ghosted.FindRef(AcOptionsChat::Reset));

	// Reset returns to the last Apply.
	Page.HandleButton(AcOptionsChat::Reset);
	TestTrue(TEXT("Reset restores the session's values"), Log.Resets == 1 && Page.GetValues() == Session);

	// Leaving the page reverts what was not applied; an applied edit stays.
	Page.ToggleFilter(1, Combat, true);
	Page.Leave();
	TestTrue(TEXT("leaving the page reverts an unapplied edit"), Log.Resets == 2 && Page.GetValues() == Session);
	Page.ToggleFilter(1, Combat, true);
	Page.HandleButton(AcOptionsChat::Apply);
	Page.Leave();
	TestTrue(TEXT("Apply saves, and leaving then keeps the edit"), Log.Saves == 1 && Log.Resets == 2 &&
		(Page.GetValues().Filters[1] & Combat) == Combat);

	// Defaults writes the page's defaults, the main chat's included, without saving.
	Page.HandleButton(AcOptionsChat::Defaults);
	TestEqual(TEXT("Defaults writes the main chat's default"), Log.Filters.FindRef(0x08u), uint64{0xFBFFFFFFull});
	TestTrue(TEXT("Defaults writes the default opacities"),
		Log.Opacity && Log.Opacity->Resting == 0.5f && Log.Opacity->Active == 1.0f);
	TestEqual(TEXT("Defaults does not save"), Log.Saves, 1);

	// Without a store (the retail client's session) the page only shows its values.
	FAcRetailOptionsChat ReadOnly;
	FAcOptionsPageTestWindow ReadOnlyWindow;
	ReadOnly.Observe(Session, {}, 0.0);
	ReadOnly.Sync(ReadOnlyWindow);
	ReadOnly.ToggleFilter(0, Combat, true);
	TestEqual(TEXT("a read-only page does not edit"), ReadOnly.GetValues().Filters[0], Session.Filters[0]);
	TestTrue(TEXT("a read-only page ghosts Defaults"), ReadOnlyWindow.Ghosted.FindRef(AcOptionsChat::Defaults));

	// A module with no saved chat options: the main chat routes everything, a floating chat keeps its default.
	const FAcRetailChatOptionValues Unsaved = FAcRetailChatOptionValues::FromGameplayOptions(nullptr);
	TestTrue(TEXT("an unsaved main chat shows every row on"), Unsaved.Filters[0] == MAX_uint64);
	TestTrue(TEXT("an unsaved floating chat shows its default"), Unsaved.Filters[1] == 0x101Cu);
	TestTrue(TEXT("an unsaved opacity pair is the page's default"),
		Unsaved.Opacity.Resting == 0.5f && Unsaved.Opacity.Active == 1.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailOptionsConfigPageTest,
	"Mattekar.UI.OriginalView.RetailUiHost.OptionsConfigPage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailOptionsConfigPageTest::RunTest(const FString& Parameters)
{
	using ESetting = EAcRetailConfigSetting;
	// The Mattekar rows map to Mattekar's settings.
	FAcRetailConfigValues Values;
	AcRetailConfig::Write(Values, ESetting::WorldVolume, 0.4f);
	AcRetailConfig::Write(Values, ESetting::AmbienceVolume, 0.2f);
	AcRetailConfig::Write(Values, ESetting::InterfaceVolume, 0.0f);
	AcRetailConfig::Write(Values, ESetting::MonoAudio, 1.0f);
	AcRetailConfig::Write(Values, ESetting::ChatFontSize, 3.0f);
	AcRetailConfig::Write(Values, ESetting::SyncToRefresh, 1.0f);
	TestTrue(TEXT("the three volumes"),
		Values.Local.WorldVolume == 0.4f && Values.Local.AmbienceVolume == 0.2f && Values.Local.InterfaceVolume == 0.0f);
	TestTrue(TEXT("Mono is the mono downmix"), Values.Local.bMonoDownmix);
	TestTrue(TEXT("the chat font size"), Values.Local.OriginalViewChatFontSize == EAcChatFontSize::Large);
	TestTrue(TEXT("Sync to Refresh is VSync"), Values.Engine.bVSync);

	// Full Screen: every mode but Windowed reads ticked; ticking it from Windowed is Borderless, a fullscreen mode stays.
	Values.Engine.DisplayMode = 0;
	TestEqual(TEXT("Fullscreen reads ticked"), AcRetailConfig::Read(Values, ESetting::FullScreen), 1.0f);
	AcRetailConfig::Write(Values, ESetting::FullScreen, 1.0f);
	TestEqual(TEXT("ticking keeps a fullscreen mode"), Values.Engine.DisplayMode, 0);
	AcRetailConfig::Write(Values, ESetting::FullScreen, 0.0f);
	TestEqual(TEXT("clearing it is Windowed"), Values.Engine.DisplayMode, 2);
	AcRetailConfig::Write(Values, ESetting::FullScreen, 1.0f);
	TestEqual(TEXT("ticking it from Windowed is Borderless"), Values.Engine.DisplayMode, 1);

	// Mouselook: the ends and the defaults meet, both axes follow, and the slider shows the inverse.
	const auto Look = [&Values](float Retail)
	{
		AcRetailConfig::Write(Values, ESetting::LookSensitivity, Retail);
		return Values.Local.LookHorizontalSensitivity;
	};
	TestTrue(TEXT("retail's slowest is Mattekar's slowest"), FMath::IsNearlyEqual(Look(0.01f), 0.1f, 1.0e-4f));
	TestTrue(TEXT("retail's default is Mattekar's default"), FMath::IsNearlyEqual(Look(0.55f), 1.0f, 1.0e-4f));
	TestTrue(TEXT("retail's fastest is Mattekar's fastest"), FMath::IsNearlyEqual(Look(1.0f), 3.0f, 1.0e-4f));
	TestTrue(TEXT("a value between is linear on its side"), FMath::IsNearlyEqual(Look(0.775f), 2.0f, 1.0e-4f));
	TestTrue(TEXT("one slider sets both axes"), Values.Local.LookVerticalSensitivity == Values.Local.LookHorizontalSensitivity);
	TestTrue(TEXT("the slider shows the inverse"),
		FMath::IsNearlyEqual(AcRetailConfig::Read(Values, ESetting::LookSensitivity), 0.775f, 1.0e-4f));
	TestTrue(TEXT("a value below the default reads back"),
		FMath::IsNearlyEqual(AcRetailConfig::RetailFromLook(AcRetailConfig::LookFromRetail(0.2f)), 0.2f, 1.0e-4f));

	// The page edits the draft live; a volume's check box mutes it and brings back its last level.
	FAcRetailConfigValues Committed;
	Committed.Local.WorldVolume = 0.6f;
	Committed.Engine.Resolution = FIntPoint(1600, 900);
	Committed.Engine.DisplayMode = 1;
	const TArray<FIntPoint> Resolutions = {FIntPoint(1280, 720), FIntPoint(1920, 1080)};
	TArray<FAcRetailConfigValues> Previews;
	int32 Applies = 0;
	int32 Cancels = 0;
	// The preferences file as the store sees it, and each write's pairs.
	TMap<FString, FString> File = {{TEXT("Render.FieldOfView"), TEXT("75.00")}, {TEXT("Render.TextureFiltering"), TEXT("sharp")},
		{TEXT("Camera.AlignToSlope"), TEXT("False")}, {TEXT("Render.DegradeDistance"), TEXT("not a number")}};
	TArray<TArray<TPair<FString, FString>>> Writes;
	FAcRetailConfigStore Store;
	Store.Preview = [&Previews](const FAcRetailConfigValues& Desired) { Previews.Add(Desired); };
	Store.Apply = [&Applies]() { ++Applies; return true; };
	Store.Cancel = [&Cancels]() { ++Cancels; };
	Store.ReadPreference = [&File](const FString& Name) { return File.FindRef(Name); };
	Store.WritePreferences = [&File, &Writes](const TArray<TPair<FString, FString>>& Written)
	{
		Writes.Add(Written);
		for (const TPair<FString, FString>& Pair : Written)
		{
			File.Add(Pair.Key, Pair.Value);
		}
		return true;
	};
	FAcRetailOptionsConfig Page;
	FAcOptionsPageTestWindow Window;
	Page.Observe(Committed, Committed, Resolutions, Store);
	Page.Sync(Window);
	TestEqual(TEXT("the page lists into its own list box"), Window.ListId, AcOptionsConfig::List);
	Page.CheckVolume(ESetting::WorldVolume, false);
	TestTrue(TEXT("clearing the check box sets the volume to 0"),
		Previews.Num() == 1 && Previews.Last().Local.WorldVolume == 0.0f);
	Page.Observe(Previews.Last(), Committed, Resolutions, Store);
	Page.CheckVolume(ESetting::WorldVolume, true);
	TestTrue(TEXT("ticking it restores the last level"), Previews.Num() == 2 && Previews.Last().Local.WorldVolume == 0.6f);

	// Saved preferences read in their own form; a missing or unreadable one is retail's default.
	const int32 FieldOfView = FAcRetailOptionsConfig::FindPreferenceRow(TEXT("Render.FieldOfView"));
	const int32 Filtering = FAcRetailOptionsConfig::FindPreferenceRow(TEXT("render.texturefiltering"));
	const int32 Slope = FAcRetailOptionsConfig::FindPreferenceRow(TEXT("Camera.AlignToSlope"));
	const int32 Degrade = FAcRetailOptionsConfig::FindPreferenceRow(TEXT("Render.DegradeDistance"));
	const int32 Draw = FAcRetailOptionsConfig::FindPreferenceRow(TEXT("Render.LandscapeDrawDistance"));
	TestTrue(TEXT("each preference has its row"), FieldOfView != INDEX_NONE && Filtering != INDEX_NONE &&
		Slope != INDEX_NONE && Degrade != INDEX_NONE && Draw != INDEX_NONE);
	TestEqual(TEXT("a slider reads its number"), Page.GetPreferenceValue(FieldOfView), 75.0f);
	TestEqual(TEXT("a menu reads its choice's name, in any case"), Page.GetPreferenceValue(Filtering), 2.0f);
	TestEqual(TEXT("a check box reads False"), Page.GetPreferenceValue(Slope), 0.0f);
	TestEqual(TEXT("an unreadable number is retail's default"), Page.GetPreferenceValue(Degrade), 50.0f);
	TestEqual(TEXT("a missing menu is retail's default (Medium)"), Page.GetPreferenceValue(Draw), 2.0f);

	// The stock list: six headings, a divider before each after the first and one closing the list, and no row ghosted.
	TArray<uint32> Templates;
	int32 Controls = 0;
	int32 Enabled = 0;
	for (const FAcRetailListRow& Row : Window.Rows)
	{
		if (Row.TemplateKey == HeaderTemplate || Row.TemplateKey == SeparatorTemplate)
		{
			Templates.Add(Row.TemplateKey);
		}
		bool bControl = false;
		bool bGhosted = true;
		for (const FAcRetailListField& Field : Row.Fields)
		{
			if (Field.ElementId == ToggleField || Field.ElementId == SliderField || Field.ElementId == MenuField)
			{
				bControl = true;
				bGhosted &= Field.bGhosted.Get(false);
			}
		}
		Controls += bControl ? 1 : 0;
		Enabled += bControl && !bGhosted ? 1 : 0;
	}
	const TArray<uint32> ExpectedTemplates = {HeaderTemplate, SeparatorTemplate, HeaderTemplate, SeparatorTemplate,
		HeaderTemplate, SeparatorTemplate, HeaderTemplate, SeparatorTemplate, HeaderTemplate, SeparatorTemplate,
		HeaderTemplate, SeparatorTemplate};
	TestTrue(TEXT("headings and dividers in the stock order"), Templates == ExpectedTemplates);
	TestTrue(TEXT("the list ends in a divider"), Window.Rows.Num() > 0 && Window.Rows.Last().TemplateKey == SeparatorTemplate);
	TestEqual(TEXT("the stock page's 27 controls"), Controls, 27);
	TestEqual(TEXT("only Resolution is ghosted, in Borderless (#9822)"), Enabled, Controls - 1);

	// The Resolution menu lists the engine's sizes and the one in use, smallest first; a choice is the draft's size.
	Page.Observe(Committed, Committed, Resolutions, Store);
	constexpr int32 ResolutionRow = 14;
	const int32 PreviewsBeforeResolution = Previews.Num();
	Page.EditRow(ResolutionRow, 2.0f);
	TestEqual(TEXT("Borderless uses the desktop's size, so the menu changes nothing (#9822)"),
		Previews.Num(), PreviewsBeforeResolution);
	FAcRetailConfigValues Windowed = Committed;
	Windowed.Engine.DisplayMode = 2;
	Page.Observe(Windowed, Windowed, Resolutions, Store);
	Page.EditRow(ResolutionRow, 2.0f);
	TestTrue(TEXT("a Resolution choice previews that size"),
		Previews.Num() > 0 && Previews.Last().Engine.Resolution == FIntPoint(1920, 1080));
	Page.Observe(Committed, Committed, Resolutions, Store);
	Page.Edit(ESetting::FullScreen, 0.0f);
	TestEqual(TEXT("clearing Full Screen previews Windowed"), Previews.Last().Engine.DisplayMode, 2);

	// A preference edit waits for Apply, which writes only what changed, in retail's form.
	Page.Observe(Committed, Committed, Resolutions, Store);
	Page.EditRow(FieldOfView, 70.0f);
	Page.EditRow(Draw, 5.0f);
	Page.Sync(Window);
	TestFalse(TEXT("a preference edit enables Apply"), Window.Ghosted.FindRef(AcOptionsConfig::Apply));
	TestEqual(TEXT("nothing is written before Apply"), Writes.Num(), 0);
	Page.HandleButton(AcOptionsConfig::Apply);
	TestTrue(TEXT("Apply writes the changed preferences"), Writes.Num() == 1 && Writes[0].Num() == 2 &&
		File.FindRef(TEXT("Render.FieldOfView")) == TEXT("70.00") && File.FindRef(TEXT("Render.LandscapeDrawDistance")) == TEXT("Extreme"));
	TestEqual(TEXT("Apply without a setting change does not apply settings"), Applies, 0);

	// Reset returns a preference to what was saved; leaving the page reads the file again.
	Page.EditRow(FieldOfView, 120.0f);
	Page.HandleButton(AcOptionsConfig::Reset);
	TestEqual(TEXT("Reset restores the saved preference"), Page.GetPreferenceValue(FieldOfView), 70.0f);
	Page.EditRow(Slope, 1.0f);
	File.Add(TEXT("Render.FieldOfView"), TEXT("100.00"));
	Page.Leave();
	Page.Observe(Committed, Committed, Resolutions, Store);
	TestTrue(TEXT("leaving drops the edit and reads the file again"),
		Page.GetPreferenceValue(Slope) == 0.0f && Page.GetPreferenceValue(FieldOfView) == 100.0f);

	// Defaults restores retail's preferences; the display stays as it is.
	Page.HandleButton(AcOptionsConfig::Defaults);
	TestEqual(TEXT("Defaults restores retail's field of view"), Page.GetPreferenceValue(FieldOfView), 90.0f);
	TestTrue(TEXT("Defaults leaves the display"), Previews.Last().Engine.Resolution == Committed.Engine.Resolution &&
		Previews.Last().Engine.DisplayMode == Committed.Engine.DisplayMode);
	Page.Leave();

	// Apply commits the settings; Reset and leaving the page revert them, and only when something changed.
	Cancels = 0;
	Page.Observe(Committed, Committed, Resolutions, Store);
	Page.HandleButton(AcOptionsConfig::Apply);
	Page.Leave();
	TestTrue(TEXT("nothing to apply or revert without a change"), Applies == 0 && Cancels == 0);
	FAcRetailConfigValues Edited = Committed;
	Edited.Local.bMonoDownmix = true;
	Page.Observe(Edited, Committed, Resolutions, Store);
	Page.HandleButton(AcOptionsConfig::Reset);
	Page.Leave();
	TestEqual(TEXT("Reset and leaving revert an unapplied change"), Cancels, 2);
	Page.HandleButton(AcOptionsConfig::Apply);
	TestEqual(TEXT("Apply commits the change"), Applies, 1);

	// Without a store (Settings open, or no settings) nothing is editable.
	FAcRetailOptionsConfig ReadOnly;
	FAcOptionsPageTestWindow ReadOnlyWindow;
	ReadOnly.Observe(Committed, Committed, Resolutions, {});
	ReadOnly.Sync(ReadOnlyWindow);
	ReadOnly.Edit(ESetting::WorldVolume, 0.1f);
	TestTrue(TEXT("a read-only page ghosts Defaults"), ReadOnlyWindow.Ghosted.FindRef(AcOptionsConfig::Defaults));

	File.Add(TEXT("Camera.AlignToSlope"), TEXT("True"));
	FAcRetailOptionsConfig PresetPage;
	PresetPage.Observe(Committed, Committed, Resolutions, Store);
	const int32 PreviousApplies = Applies;
	const int32 PreviousWrites = Writes.Num();
	bool bPresetChanged = false;
	TestTrue(TEXT("the Gameplay preset applies straight away"), PresetPage.ApplyMouseTurningPreset(bPresetChanged) && bPresetChanged);
	TestEqual(TEXT("the preset applies settings once"), Applies, PreviousApplies + 1);
	TestEqual(TEXT("the preset saves the five preferences together"), Writes.Num(), PreviousWrites + 1);
	TestEqual(TEXT("preset stiffness"), File.FindRef(TEXT("Camera.Stiffness")), FString(TEXT("0.95")));
	TestEqual(TEXT("preset camera adjustment"), File.FindRef(TEXT("Camera.AdjustmentSpeed")), FString(TEXT("50.00")));
	TestEqual(TEXT("the preset disables Align to Slope"), File.FindRef(TEXT("Camera.AlignToSlope")), FString(TEXT("False")));
	TestEqual(TEXT("the preset enables mouse turning"), File.FindRef(TEXT("Input.UseMouseTurning")), FString(TEXT("True")));
	TestEqual(TEXT("the preset inverts Original View's mouselook"), File.FindRef(TEXT("Input.InvertMouseLookYAxis")),
		FString(TEXT("True")));
	TestTrue(TEXT("the preset applies 0.70 mouselook sensitivity"),
		FMath::IsNearlyEqual(AcRetailConfig::Read(Previews.Last(), ESetting::LookSensitivity), 0.70f, 1.0e-4f));
	// #7159: Mattekar's invert is the Remastered camera's alone; the Original View preset leaves it as it was.
	TestEqual(TEXT("the preset leaves the Remastered invert"), Previews.Last().Local.bInvertVerticalLook,
		Committed.Local.bInvertVerticalLook);
	TestEqual(TEXT("the preset leaves unrelated preferences alone"), File.FindRef(TEXT("Render.FieldOfView")), FString(TEXT("100.00")));
	TestTrue(TEXT("a repeated preset press makes no changes"),
		PresetPage.ApplyMouseTurningPreset(bPresetChanged) && !bPresetChanged && Applies == PreviousApplies + 1 &&
		Writes.Num() == PreviousWrites + 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailConfigPreferencePreviewTest,
	"Mattekar.UI.OriginalView.RetailUiHost.ConfigPreferencePreview",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailConfigPreferencePreviewTest::RunTest(const FString& Parameters)
{
	const TCHAR* Name = TEXT("Render.TextureFiltering");
	const int32 Row = FAcRetailOptionsConfig::FindPreferenceRow(Name);
	FString Saved = TEXT("Sharp");
	TOptional<FString> Preview;
	TArray<FString> ClearedAgainst;
	bool bCanWrite = false;
	FAcRetailConfigStore Store;
	Store.Preview = [](const FAcRetailConfigValues&) {};
	Store.Apply = []() { return true; };
	Store.Cancel = []() {};
	Store.ReadPreference = [&](const FString& Key) { return Key == Name ? Saved : FString(); };
	Store.WritePreferences = [&](const TArray<TPair<FString, FString>>& Entries)
	{
		if (!bCanWrite || Entries.Num() != 1 || Entries[0].Key != Name)
		{
			return false;
		}
		Saved = Entries[0].Value;
		return true;
	};
	FAcRetailOptionsConfig Page;
	Page.Observe({}, {}, {}, Store);
	const FDelegateHandle Handle = Page.RegisterPreferencePreview(Name,
		[&Preview](const FString& Value) { Preview = Value; },
		[&]() { Preview.Reset(); ClearedAgainst.Add(Saved); });
	TestTrue(TEXT("registering an unchanged preference leaves the saved value active"), Handle.IsValid() && !Preview.IsSet());
	Page.EditRow(Row, 0.0f);
	TestTrue(TEXT("editing previews the formatted value without writing"),
		Preview.Get(FString()) == TEXT("Bilinear") && Saved == TEXT("Sharp"));
	Page.HandleButton(AcOptionsConfig::Apply);
	TestTrue(TEXT("failed Apply keeps the preview"), Preview.IsSet() && ClearedAgainst.IsEmpty());
	bCanWrite = true;
	Page.HandleButton(AcOptionsConfig::Apply);
	TestTrue(TEXT("successful Apply saves before clearing the preview"),
		!Preview.IsSet() && ClearedAgainst == TArray<FString>{TEXT("Bilinear")});
	Page.EditRow(Row, 2.0f);
	Page.HandleButton(AcOptionsConfig::Reset);
	TestTrue(TEXT("Reset clears the unsaved value"),
		!Preview.IsSet() && Page.GetPreferenceValue(Row) == 0.0f && ClearedAgainst.Num() == 2);
	Page.HandleButton(AcOptionsConfig::Defaults);
	TestEqual(TEXT("Defaults also previews"), Preview.Get(FString()), FString(TEXT("Trilinear")));
	Page.Leave();
	TestTrue(TEXT("leaving clears the Defaults preview without writing"),
		!Preview.IsSet() && Saved == TEXT("Bilinear") && ClearedAgainst.Num() == 3);
	Page.UnregisterPreferencePreview(Name, Handle);
	Page.Observe({}, {}, {}, Store);
	Page.EditRow(Row, 3.0f);
	TestFalse(TEXT("an unregistered consumer does not see later changes"), Preview.IsSet());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeRenderDegradesTest,
	"Mattekar.UI.OriginalView.RetailUiHost.NativeRenderDegrades",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeRenderDegradesTest::RunTest(const FString& Parameters)
{
	const AcParticleRenderPolicy Defaults = AcNativeRenderDegrades::Resolve([](const TCHAR*) { return FString(); });
	TestEqual(TEXT("normal-world flags"), Defaults.flags, static_cast<uint32>(AC_PARTICLE_RENDER_POLICY_VALID));
	TestEqual(TEXT("no fixed level"), Defaults.fixed_level, -1);
	TestEqual(TEXT("default manual bias"), Defaults.effective_bias, 0.0f);
	TestEqual(TEXT("default offset"), Defaults.distance_offset_m, 50.0f);

	TMap<FString, FString> Saved;
	const auto Read = [&Saved](const TCHAR* Name) { return Saved.FindRef(Name); };
	Saved.Add(AcNativeRenderDegrades::Automatic, TEXT("False"));
	Saved.Add(AcNativeRenderDegrades::Performance, TEXT("-1.00"));
	Saved.Add(AcNativeRenderDegrades::Distance, TEXT("0.00"));
	const AcParticleRenderPolicy Close = AcNativeRenderDegrades::Resolve(Read);
	TestEqual(TEXT("manual Speed"), Close.effective_bias, -1.0f);
	TestEqual(TEXT("Close is zero metres"), Close.distance_offset_m, 0.0f);

	Saved.Add(AcNativeRenderDegrades::Performance, TEXT("1.00"));
	Saved.Add(AcNativeRenderDegrades::Distance, TEXT("100.00"));
	const AcParticleRenderPolicy Far = AcNativeRenderDegrades::Resolve(Read);
	TestEqual(TEXT("manual Detail"), Far.effective_bias, 1.0f);
	TestEqual(TEXT("Far is one hundred metres"), Far.distance_offset_m, 100.0f);
	TestEqual(TEXT("manual values leave the threshold independent"), Far.shared_distance_squared_m2,
		Close.shared_distance_squared_m2);

	Saved.Add(AcNativeRenderDegrades::Automatic, TEXT("True"));
	Saved.Add(AcNativeRenderDegrades::Performance, TEXT("-1.00"));
	const AcParticleRenderPolicy Automatic = AcNativeRenderDegrades::Resolve(Read);
	TestEqual(TEXT("Automatic uses the settled rendering bias"), Automatic.effective_bias, 1.0f);
	TestEqual(TEXT("Automatic retains the selected distance"), Automatic.distance_offset_m, 100.0f);
	TestEqual(TEXT("settled particle threshold"), Automatic.shared_distance_squared_m2, 625.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailPreferenceReaderTest,
	"Mattekar.UI.OriginalView.RetailUiHost.PreferenceReader",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #6484: stock applies a Config row as it is edited, so a reader of that preference (the camera, brightness, draw
// distance) takes the page's unapplied value, and the file's again after Reset.
bool FAcRetailPreferenceReaderTest::RunTest(const FString& Parameters)
{
	const TCHAR* Name = TEXT("Render.FieldOfView");
	const int32 Row = FAcRetailOptionsConfig::FindPreferenceRow(Name);
	FAcRetailConfigStore Store;
	Store.Preview = [](const FAcRetailConfigValues&) {};
	Store.Apply = []() { return true; };
	Store.Cancel = []() {};
	Store.ReadPreference = [](const FString&) { return FString(TEXT("90.00")); };
	Store.WritePreferences = [](const TArray<TPair<FString, FString>>&) { return false; };
	UAcRetailOptionsDomain* Options = NewObject<UAcRetailOptionsDomain>(GetTransientPackage());
	FAcRetailOptionsConfig& Page = Options->GetConfigForTest();
	Page.Observe({}, {}, {}, Store);
	const FString Saved = AcRetailUserPreferences::Read(Name);

	TOptional<FAcRetailPreferenceReader> Reader;
	Reader.Emplace();
	TestTrue(TEXT("the first poll reads"), Reader->PollOptions(Options));
	TestEqual(TEXT("with nothing edited it reads the file"), Reader->Read(Name), Saved);
	TestFalse(TEXT("then nothing has moved"), Reader->PollOptions(Options));
	Page.EditRow(Row, 70.0f);
	TestTrue(TEXT("an edit asks for a read"), Reader->PollOptions(Options));
	TestEqual(TEXT("which returns the edit"), Reader->Read(Name), FString(TEXT("70.00")));
	Page.HandleButton(AcOptionsConfig::Reset);
	TestTrue(TEXT("Reset asks for a read"), Reader->PollOptions(Options));
	TestEqual(TEXT("which returns the file's value"), Reader->Read(Name), Saved);

	// A reader made while an edit is pending takes it on its first read, without a second poll.
	Page.EditRow(Row, 120.0f);
	TOptional<FAcRetailPreferenceReader> Late;
	Late.Emplace();
	Late->PollOptions(Options);
	TestEqual(TEXT("a late reader sees the pending edit"), Late->Read(Name), FString(TEXT("120.00")));
	TestFalse(TEXT("reading it is not a change"), Late->PollOptions(Options));
	TestTrue(TEXT("losing the Options domain asks for a read"), Late->PollOptions(nullptr));
	TestEqual(TEXT("and drops the preview"), Late->Read(Name), Saved);

	// Destroyed readers leave the page: these edits would call into them otherwise.
	Reader.Reset();
	Late.Reset();
	Page.EditRow(Row, 80.0f);
	Page.HandleButton(AcOptionsConfig::Reset);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailOptionsCharacterRowsTest,
	"Mattekar.UI.OriginalView.RetailUiHost.OptionsCharacterRows",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #6484: no Character check box is ghosted on the native client. Each row has a player option the native snapshot
// supports (the reader supports every catalog entry), the settings model holds it, and the native session's preview
// stores it.
bool FAcRetailOptionsCharacterRowsTest::RunTest(const FString& Parameters)
{
	const TArray<uint32> Options = AcOptionsCharacter::GetCheckBoxOptions();
	TestTrue(TEXT("the page has check boxes"), Options.Num() > 0);
	uint64 Supported = 0u;
	for (const FAcPlayerOptionDefinition& Definition : AcPlayerOptionCatalog::Entries())
	{
		Supported |= uint64{1} << Definition.NativeOptionId;
	}
	uint64 PageBits = 0u;
	for (const uint32 Option : Options)
	{
		PageBits |= uint64{1} << Option;
	}
	UAcSettingsModel* Model = NewObject<UAcSettingsModel>();
	Model->SetGameplaySnapshot(1u, 1u, 1u, 1u, Supported, PageBits, 0u);
	TSet<uint32> Seen;
	for (const uint32 Option : Options)
	{
		TestFalse(FString::Printf(TEXT("option %u is on the page once"), Option), Seen.Contains(Option));
		Seen.Add(Option);
		const FAcPlayerOptionDefinition* Definition = AcPlayerOptionCatalog::FindNative(Option);
		if (!TestNotNull(FString::Printf(TEXT("option %u has a definition"), Option), Definition))
		{
			continue;
		}
		bool bValue = false;
		TestTrue(FString::Printf(TEXT("option %u is available"), Option),
			Model->GetGameplayCommittedValue(Definition->Id, bValue));
		TestTrue(FString::Printf(TEXT("option %u reads its native bit"), Option),
			AcPlayerOptionCatalog::ToNativeValue(*Definition, bValue));
		AcCore::FPlayerStateActions Session(AcCore::FPlayerDescriptionOptions{});
		Session.PreviewPlayerOption(Option, true, 0.0);
		TestTrue(FString::Printf(TEXT("option %u is stored by a preview"), Option),
			(AcCore::GetPlayerOptionBits(Session.GetOptions()) & (uint64{1} << Option)) != 0u);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailOptionsCharacterBackendsTest,
	"Mattekar.UI.OriginalView.RetailUiHost.OptionsCharacterBackends",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #7118: on either backend a Character check box whose option is known is never ghosted (retail's ghosted check box
// draws one image for both states) and shows its option's state. The retail client's bridge writes only its allowlist;
// those rows edit through it, and Reset writes the earlier values back.
bool FAcRetailOptionsCharacterBackendsTest::RunTest(const FString& Parameters)
{
	const TArray<uint32> Options = AcOptionsCharacter::GetCheckBoxOptions();
	const auto IsSet = [](uint32 Option) { return Option % 3u == 0u; };
	uint64 NativeBits = 0u;
	uint64 Catalog = 0u;
	for (const FAcPlayerOptionDefinition& Definition : AcPlayerOptionCatalog::Entries())
	{
		Catalog |= uint64{1} << Definition.NativeOptionId;
		NativeBits |= IsSet(Definition.NativeOptionId) ? uint64{1} << Definition.NativeOptionId : 0u;
	}
	const uint64 BridgeWritable = uint64{AC_PLAYER_OPTION_SUPPORTED_LO} | (uint64{AC_PLAYER_OPTION_SUPPORTED_HI} << 32);

	// The page's check boxes as presented: (ghosted, checked), in page order.
	const auto Present = [](FAcRetailOptionsCharacter& Page, FAcOptionsPageTestWindow& Window)
	{
		Page.Sync(Window);
		TArray<TPair<bool, bool>> Boxes;
		for (const FAcRetailListRow& Row : Window.Rows)
		{
			for (const FAcRetailListField& Field : Row.Fields)
			{
				if (Field.ElementId == ToggleField)
				{
					Boxes.Emplace(Field.bGhosted.Get(false), Field.bHighlighted.Get(false));
				}
			}
		}
		return Boxes;
	};
	const auto Expect = [&](const TCHAR* Backend, const TArray<TPair<bool, bool>>& Boxes, uint32 FirstUnknown)
	{
		if (!TestEqual(FString::Printf(TEXT("%s: a check box per option"), Backend), Boxes.Num(), Options.Num()))
		{
			return;
		}
		for (int32 Index = 0; Index < Options.Num(); ++Index)
		{
			const uint32 Option = Options[Index];
			const bool bKnown = Option < FirstUnknown;
			TestEqual(FString::Printf(TEXT("%s: option %u is ghosted only when unknown"), Backend, Option),
				Boxes[Index].Key, !bKnown);
			TestEqual(FString::Printf(TEXT("%s: option %u shows its state"), Backend, Option),
				Boxes[Index].Value, bKnown && IsSet(Option));
		}
	};

	// The native session: it holds and writes every option.
	{
		UAcSettingsModel* Model = NewObject<UAcSettingsModel>();
		Model->SetGameplaySnapshot(1u, 1u, 1u, 1u, Catalog, NativeBits, 0u);
		FAcRetailCharacterOptionsStore Store;
		Store.Preview = [](TConstArrayView<TPair<FName, bool>>) { return true; };
		Store.Apply = []() { return true; };
		Store.Revert = [](TConstArrayView<TPair<FName, bool>>) { return true; };
		FAcRetailOptionsCharacter Page;
		Page.Observe(*Model, Store);
		FAcOptionsPageTestWindow Window;
		Expect(TEXT("native"), Present(Page, Window), 64u);
	}

	// The retail client: the model holds the bridge's writable options, the rest are read from the published snapshot
	// (0-52).
	UAcSettingsModel* Model = NewObject<UAcSettingsModel>();
	Model->SetGameplaySnapshot(1u, 1u, 1u, 1u, BridgeWritable, NativeBits, 0u);
	TArray<TPair<FName, bool>> Written;
	TArray<TPair<FName, bool>> Restored;
	FAcRetailCharacterOptionsStore Store;
	Store.Read = [NativeBits](uint32 Option, bool& bOutNativeValue)
	{
		bOutNativeValue = (NativeBits & (uint64{1} << Option)) != 0u;
		return Option < 53u;
	};
	// The bridge's writes land later; the test commits them (or not) by hand.
	Store.Preview = [&Written](TConstArrayView<TPair<FName, bool>> Edits) { Written.Append(Edits.GetData(), Edits.Num()); return true; };
	Store.Apply = []() { return true; };
	Store.Revert = [&Restored](TConstArrayView<TPair<FName, bool>> Edits) { Restored.Append(Edits.GetData(), Edits.Num()); return false; };
	FAcRetailOptionsCharacter Page;
	Page.Observe(*Model, Store);
	FAcOptionsPageTestWindow Window;
	Expect(TEXT("retail"), Present(Page, Window), 53u);

	// Defaults writes only what the bridge can, and leaving the page restores it.
	Page.HandleButton(0x100001FEu);
	TSet<FName> Expected;
	for (const uint32 Option : Options)
	{
		if ((BridgeWritable & (uint64{1} << Option)) != 0u && IsSet(Option))
		{
			Expected.Add(AcPlayerOptionCatalog::FindNative(Option)->Id);
		}
	}
	TSet<FName> WrittenIds;
	for (const TPair<FName, bool>& Edit : Written)
	{
		WrittenIds.Add(Edit.Key);
		Model->CommitGameplayOption(Edit.Key, Edit.Value);
	}
	TestTrue(TEXT("retail: Defaults writes the changed writable options"), Expected.Num() > 0 && WrittenIds.Num() == Expected.Num() &&
		WrittenIds.Includes(Expected));
	Page.Leave();
	TMap<FName, bool> RestoredValues;
	for (const TPair<FName, bool>& Edit : Restored)
	{
		RestoredValues.Add(Edit.Key, Edit.Value);
	}
	TSet<FName> RestoredIds;
	RestoredValues.GetKeys(RestoredIds);
	TestTrue(TEXT("retail: leaving the page restores what Defaults wrote"), RestoredIds.Includes(Expected));
	// The restore did not land (a failed request): the earlier values stay saved and are asked for again.
	const int32 FirstAttempt = Restored.Num();
	Page.Observe(*Model, Store);
	const int32 SecondAttempt = Restored.Num();
	TestEqual(TEXT("retail: a restore that did not land is sent again"), SecondAttempt - FirstAttempt, Expected.Num());
	Page.Observe(*Model, Store);
	const int32 ThirdAttempt = Restored.Num();
	TestEqual(TEXT("retail: and once more"), ThirdAttempt - SecondAttempt, Expected.Num());
	Page.Observe(*Model, Store);
	Page.Observe(*Model, Store);
	TestEqual(TEXT("retail: a restore that keeps failing stops after three tries"), Restored.Num(), ThirdAttempt);
	Page.HandleButton(0x100001FDu);
	const int32 PlayerAttempt = Restored.Num();
	TestEqual(TEXT("retail: Reset tries the restore again"), PlayerAttempt - ThirdAttempt, Expected.Num());
	// It lands: the page lets the saved values go and sends nothing more.
	for (const TPair<FName, bool>& Edit : RestoredValues)
	{
		Model->CommitGameplayOption(Edit.Key, Edit.Value);
	}
	Page.Observe(*Model, Store);
	Page.Observe(*Model, Store);
	TestEqual(TEXT("retail: a restore that landed is not sent again"), Restored.Num(), PlayerAttempt);
	const int32 WrittenBefore = Written.Num();
	Page.HandleButton(0x100001FEu);
	TestEqual(TEXT("retail: the restored page takes edits again"), Written.Num(), WrittenBefore + Expected.Num());

	// An apply in flight leaves every row showing its state.
	Model->SetGameplayApplyPending(true);
	Page.Observe(*Model, Store);
	Expect(TEXT("retail, applying"), Present(Page, Window), 53u);
	return true;
}

// One slider row on the opacity track's geometry: a 120 px track and a 7 px thumb (stock, 1024 x 768).
class FAcSliderTrackTestWindow final : public IAcOriginalViewRetailWindow
{
public:
	void SetMeterValue(uint32 ElementId, float Value) override {}
	void SetText(uint32 ElementId, const FString& Text) override {}
	void SetState(uint32 ElementId, uint32 State) override {}
	void SetVisible(uint32 ElementId, bool bVisible) override {}
	FString ResolveTableText(uint32 TableId, uint32 StringId) const override { return FString(); }
	void SetLayoutList(uint32 ListElementId, uint32 EntryLayoutId, const TArray<FAcRetailListRow>& InRows,
		int32 Selected) override {}
	void SetChildGhosted(uint32 ParentId, uint32 ChildId, bool bGhosted) override {}
	const FSlateBrush& GetBrush() override { return Brush; }
	bool FindItemSlotAt(const FIntPoint& Pixel, uint32& OutListId, int32& OutIndex) const override
	{
		OutListId = List;
		OutIndex = 0;
		return Track.Contains(Pixel);
	}
	bool FindListRowFieldRect(uint32 ListElementId, int32 Index, uint32 FieldId, FIntRect& Out) const override
	{
		if (ListElementId != List || Index != 0)
		{
			return false;
		}
		if (FieldId == SliderField)
		{
			Out = Track;
			return true;
		}
		Out = Thumb;
		return FieldId == 1u && bHasThumb;
	}

	static constexpr uint32 List = 0x1000050Du;
	FIntRect Track{867, 352, 987, 364};
	FIntRect Thumb{923, 352, 930, 364};
	bool bHasThumb = true;

private:
	FSlateBrush Brush;
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailOptionSliderTrackClickTest,
	"Mattekar.UI.OriginalView.RetailUiHost.OptionSliderTrackClick",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #6968: a press on an option slider's track sets the value retail's scrollbar does, so the thumb lands where stock's
// does (re/wire/ui-options-chat-config.md, "Slider track clicks").
bool FAcRetailOptionSliderTrackClickTest::RunTest(const FString& Parameters)
{
	FAcSliderTrackTestWindow Window;
	FAcRetailOptionRows Rows;
	const FName Id(TEXT("Opacity"));
	float Edited = -1.0f;
	Rows.AddSlider(Id, {}, {}, 0.5f, [&Edited](float Value, EAcRetailOptionEdit) { Edited = Value; });
	Rows.Present(Window, FAcSliderTrackTestWindow::List);
	const int32 Travel = Window.Track.Width() - Window.Thumb.Width();
	// The pixel into the track pressed, and the thumb's left edge stock showed (the panel places it at the track's
	// left plus the travel times the value, truncated).
	const TPair<int32, int32> Clicks[] = {{12, 9}, {30, 27}, {90, 87}, {108, 105}};
	for (const TPair<int32, int32>& Click : Clicks)
	{
		Rows.SetValue(Id, 0.5f);
		Edited = -1.0f;
		TestTrue(TEXT("a press on the track holds the slider"),
			Rows.BeginSlider(Window, FAcSliderTrackTestWindow::List, {Window.Track.Min.X + Click.Key, 358}));
		Rows.EndSlider(false);
		TestEqual(FString::Printf(TEXT("a press %d px into the track puts the thumb where stock does"), Click.Key),
			FMath::TruncToInt32(static_cast<double>(Travel) * Edited), Click.Value);
	}
	const auto PressAt = [&](int32 X)
	{
		Rows.SetValue(Id, 0.5f);
		Edited = -1.0f;
		Rows.BeginSlider(Window, FAcSliderTrackTestWindow::List, {X, 358});
		Rows.EndSlider(false);
		return Edited;
	};
	TestEqual(TEXT("the track's first pixel is the minimum"), PressAt(Window.Track.Min.X), 0.0f);
	TestEqual(TEXT("the track's last pixel is the maximum"), PressAt(Window.Track.Max.X - 1), 1.0f);
	TestEqual(TEXT("a press under half the thumb from the end is the maximum"), PressAt(Window.Track.Max.X - 4), 1.0f);
	const FIntRect FullTrack = Window.Track;
	Window.Track = FIntRect(FullTrack.Min.X, FullTrack.Min.Y, FullTrack.Min.X + Window.Thumb.Width() + 2, FullTrack.Max.Y);
	TestEqual(TEXT("a track one step longer than the thumb still reaches the minimum"), PressAt(Window.Track.Min.X), 0.0f);
	TestEqual(TEXT("a track one step longer than the thumb still reaches the maximum"),
		PressAt(Window.Track.Max.X - 1), 1.0f);
	Window.Track = FullTrack;
	Window.bHasThumb = false;
	TestEqual(TEXT("without a thumb the whole track is the travel"), PressAt(Window.Track.Min.X + 60), 60.0f / 119.0f);

	// The press reaching the track is the pixel under the pointer: a live PIE pointer on raster pixel (975, 358) at
	// 1024 x 768 (viewport scale 0.7105) read 1372.2086 x 503.8469 units, which scale back to 974.99995 x 357.99998.
	constexpr float PieScale = 0.7105333209037781f;
	TestEqual(TEXT("a pointer on a whole pixel stays on it through the unit round trip"),
		AcRetailPointer::ToWindowPixel(FVector2D(1372.2086181640625, 503.84686279296875), PieScale), FIntPoint(975, 358));
	TestEqual(TEXT("a pointer inside a pixel takes that pixel"),
		AcRetailPointer::ToWindowPixel(FVector2D(896.5 / PieScale, 358.9 / PieScale), PieScale), FIntPoint(896, 358));
	TestEqual(TEXT("a scaled pointer a hundredth short of a pixel stays left of it"),
		AcRetailPointer::ToWindowPixel(FVector2D(896.99 / PieScale, 358.0 / PieScale), PieScale).X, 896);
	TestEqual(TEXT("a pointer left of the window is outside it"),
		AcRetailPointer::ToWindowPixel(FVector2D(-0.5, 0.0), PieScale).X, -1);
	return true;
}

#endif
