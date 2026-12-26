#include "AcChatSettingsWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcChatColors.h"
#include "AcChatCombatOptions.h"
#include "AcChatTestFixture.h"
#include "AcUiEscape.h"
#include "AcUiKitConformance.h"
#include "AcUiPanelRegistry.h"
#include "AcUiPresentation.h"
#include "AcUiSettleTestHelpers.h"
#include "AcUiTextCheck.h"
#include "AcUiTheme.h"
#include "AcUiThemeLegibility.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiColorWheel.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiContextMenu.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiTextField.h"
#include "Kit/AcUiWindowFrame.h"

#include "Components/ScrollBox.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/ScopeExit.h"

// ADR 0046 P3-27c (Chat Settings): the player's colour for each kind of chat line wins over the theme in
// both contrasts, is saved to [Mattekar.ChatColors] (never by tooling or a read-only session), resets per
// kind and for all, and the Chat Settings window opens from a tab's menu and the log's right-click, shows
// a legibility warning for a colour hard to read on the log, and answers Escape in order.

namespace AcChatSettingsTests
{
	using AcChatDragTests::FDragFixture;

	/** A Chat domain on a painted viewport whose colours live in File (never MattekarUser.ini). */
	struct FSettingsFixture : FDragFixture
	{
		FConfigFile File;

		FSettingsFixture()
		{
			Domain->SetColorConfigForTesting(&File);
		}

		~FSettingsFixture()
		{
			Domain->CloseChatSettings();
		}

		UAcChatSettingsWidget* Open()
		{
			Domain->OpenChatSettings();
			Paint();
			return Domain->GetChatSettingsWindow();
		}

		template <typename WidgetType>
		static WidgetType* Find(const UAcChatSettingsWidget& Window, const TCHAR* Name)
		{
			return Cast<WidgetType>(AcUiKitChrome::Resolve(*Window.WidgetTree, Window.GetWindowFrame(), Name));
		}

		FString Saved(const TCHAR* Key) const
		{
			FString Value;
			File.GetString(FAcChatColorOverrides::ConfigSection, Key, Value);
			return Value;
		}
	};

	/** One Escape through the window steps: the label of the step that consumed it. */
	FString PressEscape(UAcUiWindowManager& WindowManager)
	{
		FAcUiEscapeInputs Inputs;
		WindowManager.DescribeEscapeWindows(Inputs.WindowsBottomFirst);
		WindowManager.DescribeEscapeFocus(Inputs);
		TArray<FAcUiEscapeStep> Steps;
		AcUiEscape::BuildEscapePlan(Inputs, Steps);
		for (const FAcUiEscapeStep& Step : Steps)
		{
			UObject* Consumer = nullptr;
			if (Step.Kind == EAcUiEscapeStepKind::OpenSystemMenu || WindowManager.RunEscapeWindowStep(Step, Consumer))
			{
				return AcUiEscape::DescribeStep(Step);
			}
		}
		return FString();
	}
}

// The store: a round trip through a config file, a malformed or unknown key ignored with a warning, and
// Reset removing the key.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatColorStoreTest,
	"Mattekar.UI.Chat.ColorStore",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatColorStoreTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FColor Parsed;
	TestTrue(TEXT("#rrggbb parses"), AcChatColors::ParseHex(TEXT(" #FF7f00 "), Parsed) && Parsed == FColor(255, 127, 0, 255));
	TestTrue(TEXT("without # too"), AcChatColors::ParseHex(TEXT("102030"), Parsed) && Parsed == FColor(16, 32, 48, 255));
	TestFalse(TEXT("too short"), AcChatColors::ParseHex(TEXT("#fff"), Parsed));
	TestFalse(TEXT("not hex"), AcChatColors::ParseHex(TEXT("#gg0000"), Parsed));
	TestEqual(TEXT("written lower case"), AcChatColors::ToHex(FColor(255, 127, 0)), FString(TEXT("#ff7f00")));

	FConfigFile File;
	FAcChatColorOverrides Colors;
	TestTrue(TEXT("a colour is set"), Colors.Set(EAcChatKind::Tell, FColor(1, 2, 3, 0)));
	TestFalse(TEXT("the same colour changes nothing"), Colors.Set(EAcChatKind::Tell, FColor(1, 2, 3, 255)));
	Colors.Set(EAcChatKind::CombatIncoming, FColor(200, 10, 10));
	Colors.Save(File);
	FString Value;
	TestTrue(TEXT("the version is written"), File.GetString(FAcChatColorOverrides::ConfigSection, TEXT("Version"), Value) &&
		Value == TEXT("1"));
	TestTrue(TEXT("a kind is written under its filter key"),
		File.GetString(FAcChatColorOverrides::ConfigSection, TEXT("chat.tell"), Value) && Value == TEXT("#010203"));
	TestFalse(TEXT("a kind without a colour writes nothing"),
		File.GetString(FAcChatColorOverrides::ConfigSection, TEXT("chat.speech"), Value));

	FAcChatColorOverrides Read;
	TArray<FString> Warnings;
	File.SetString(FAcChatColorOverrides::ConfigSection, TEXT("chat.speech"), TEXT("blue"));
	File.SetString(FAcChatColorOverrides::ConfigSection, TEXT("chat.nosuch"), TEXT("#ffffff"));
	Read.Load(File, Warnings);
	TestTrue(TEXT("read back"), Read.Find(EAcChatKind::Tell) != nullptr && *Read.Find(EAcChatKind::Tell) == FColor(1, 2, 3) &&
		Read.Find(EAcChatKind::CombatIncoming) != nullptr);
	TestTrue(TEXT("a malformed colour falls back to the theme"), Read.Find(EAcChatKind::Speech) == nullptr);
	TestEqual(TEXT("with a warning for it and for the unknown key"), Warnings.Num(), 2);

	TestTrue(TEXT("Reset"), Read.Reset(EAcChatKind::Tell));
	Read.Save(File);
	TestFalse(TEXT("Reset removes the key"), File.GetString(FAcChatColorOverrides::ConfigSection, TEXT("chat.tell"), Value));
	TestTrue(TEXT("Reset All"), Read.ResetAll() && Read.IsEmpty());
	TestFalse(TEXT("Reset all again changes nothing"), Read.ResetAll());
	Read.Save(File);
	TestFalse(TEXT("Reset all removes the keys"),
		File.GetString(FAcChatColorOverrides::ConfigSection, TEXT("combat.incoming"), Value));

	// #2676: a colour saved for spell words before they split colours both kinds, a kind's own key winning;
	// the next save writes their own keys in its place.
	FConfigFile Legacy;
	Legacy.SetString(FAcChatColorOverrides::ConfigSection, TEXT("chat.spellcasting"), TEXT("#102030"));
	Legacy.SetString(FAcChatColorOverrides::ConfigSection, TEXT("chat.spellcasting.others"), TEXT("#405060"));
	FAcChatColorOverrides Split;
	Warnings.Reset();
	Split.Load(Legacy, Warnings);
	TestTrue(TEXT("the legacy key is known"), Warnings.IsEmpty());
	TestTrue(TEXT("it colours your spell words"), Split.Find(EAcChatKind::SpellcastingMine) != nullptr &&
		*Split.Find(EAcChatKind::SpellcastingMine) == FColor(0x10, 0x20, 0x30));
	TestTrue(TEXT("others' keep their own key"), Split.Find(EAcChatKind::SpellcastingOthers) != nullptr &&
		*Split.Find(EAcChatKind::SpellcastingOthers) == FColor(0x40, 0x50, 0x60));
	Split.Save(Legacy);
	TestFalse(TEXT("the save drops the legacy key"),
		Legacy.GetString(FAcChatColorOverrides::ConfigSection, TEXT("chat.spellcasting"), Value));
	TestTrue(TEXT("for yours"), Legacy.GetString(FAcChatColorOverrides::ConfigSection, TEXT("chat.spellcasting.mine"), Value) &&
		Value == TEXT("#102030"));
	return true;
}

// The player's colour wins over the theme in both contrasts, for its kind alone (System messages for
// every system sub-colour); every chat window repaints; it is saved on commit, never by tooling or in a
// read-only session, and the resets remove it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatColorOverrideTest,
	"Mattekar.UI.Chat.ColorOverride",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatColorOverrideTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatSettingsTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the chat window checks are skipped"));
		return true;
	}
	const TOptional<bool> PriorContrast = AcUiPresentation::GetHighContrastOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetHighContrastOverride(PriorContrast); };
	AcUiPresentation::SetHighContrastOverride(false);
	FSettingsFixture Fixture;
	const TSharedRef<const FAcUiResolvedTheme> Theme = AcUiTheme::GetShared();
	UAcChatDomain& Domain = *Fixture.Domain;
	const FColor Pink(255, 0, 170);

	TestTrue(TEXT("a colour is set"), Domain.SetKindColor(EAcChatKind::Tell, Pink));
	for (const bool bHighContrast : {false, true})
	{
		TestTrue(FString::Printf(TEXT("the player's colour wins (%s)"), bHighContrast ? TEXT("high contrast") : TEXT("normal")),
			Domain.GetLineColor(EAcChatKind::Tell, 0x03, bHighContrast).Equals(FLinearColor(Pink), 0.0001f));
		TestTrue(TEXT("another kind keeps its theme colour"), Domain.GetLineColor(EAcChatKind::Speech, 0x02, bHighContrast)
			.Equals(Theme->Get(TEXT("chat.speech"), bHighContrast), 0.0001f));
	}
	TestEqual(TEXT("saved at once"), Fixture.Saved(TEXT("chat.tell")), FString(TEXT("#ff00aa")));

	// System messages cover the system sub-colours.
	Domain.SetKindColor(EAcChatKind::System, FColor(10, 200, 10));
	TestTrue(TEXT("an advancement line takes the System messages colour"),
		Domain.GetLineColor(EAcChatKind::System, 0x0D, false).Equals(FLinearColor(FColor(10, 200, 10)), 0.0001f));

	// Every chat window repaints its lines.
	Fixture.Model->OnChatMessage.Broadcast([]() { FAcUiChatMessage Message; Message.SenderName = TEXT("Ann");
		Message.Text = TEXT("psst"); Message.ChatType = 0x03; Message.bDirect = true; return Message; }());
	FString Text;
	FLinearColor Color;
	TestTrue(TEXT("a tell is drawn in the player's colour"), Fixture.Chat()->GetShownLine(0, Text, Color) &&
		Color.Equals(FLinearColor(Pink), 0.0001f));
	Domain.SetKindColor(EAcChatKind::Tell, FColor(0, 170, 255));
	TestTrue(TEXT("and repainted when it changes"), Fixture.Chat()->GetShownLine(0, Text, Color) &&
		Color.Equals(FLinearColor(FColor(0, 170, 255)), 0.0001f));

	// A drag's moves show without saving; its end saves.
	Domain.SetKindColor(EAcChatKind::Tell, FColor(1, 1, 1), false);
	TestEqual(TEXT("a move under way is not saved"), Fixture.Saved(TEXT("chat.tell")), FString(TEXT("#00aaff")));
	Domain.SetKindColor(EAcChatKind::Tell, FColor(1, 1, 1), true);
	TestEqual(TEXT("its end is, though its colour did not change"), Fixture.Saved(TEXT("chat.tell")), FString(TEXT("#010101")));

	// Tooling and a read-only session change the session only.
	{
		const FAcUiToolingLayoutScope Tooling;
		Domain.SetKindColor(EAcChatKind::Emote, FColor(9, 9, 9));
	}
	TestEqual(TEXT("tooling saves nothing"), Fixture.Saved(TEXT("chat.emote")), FString());
	TestTrue(TEXT("but the colour shows"), Domain.FindKindColor(EAcChatKind::Emote) != nullptr);
	if (TestTrue(TEXT("the session goes read-only"), Fixture.Manager->SetLayoutSessionReadOnly(true)))
	{
		Domain.SetKindColor(EAcChatKind::Trade, FColor(8, 8, 8));
		Fixture.Manager->SetLayoutSessionReadOnly(false);
	}
	TestEqual(TEXT("a read-only session saves nothing"), Fixture.Saved(TEXT("chat.trade")), FString());
	Domain.SetKindColor(EAcChatKind::Tell, FColor(2, 3, 4));
	TestEqual(TEXT("the player's next color saves"), Fixture.Saved(TEXT("chat.tell")), FString(TEXT("#020304")));
	TestEqual(TEXT("without saving the tooling color"), Fixture.Saved(TEXT("chat.emote")), FString());
	TestEqual(TEXT("or the read-only session color"), Fixture.Saved(TEXT("chat.trade")), FString());
	Domain.RestoreSavedKindColors();
	TestTrue(TEXT("the saved colours come back"), Domain.FindKindColor(EAcChatKind::Emote) == nullptr &&
		Domain.FindKindColor(EAcChatKind::Tell) != nullptr);

	TestTrue(TEXT("Reset"), Domain.ResetKindColor(EAcChatKind::Tell));
	TestEqual(TEXT("removes the key"), Fixture.Saved(TEXT("chat.tell")), FString());
	TestTrue(TEXT("Reset All"), Domain.ResetAllKindColors());
	TestEqual(TEXT("removes every key"), Fixture.Saved(TEXT("chat.system")), FString());
	TestFalse(TEXT("nothing custom is left"), Domain.HasKindColors());
	return true;
}

// A later commit writes only player choices, including after temporary edits and resets.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatColorPersistenceIsolationTest,
	"Mattekar.UI.Chat.ColorPersistenceIsolation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatColorPersistenceIsolationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FConfigFile File;
	File.SetString(FAcChatColorOverrides::ConfigSection, TEXT("chat.emote"), TEXT("#010203"));
	UAcChatDomain* Domain = NewObject<UAcChatDomain>();
	Domain->SetColorConfigForTesting(&File);
	const auto Saved = [&File](const TCHAR* Key)
	{
		FString Value;
		File.GetString(FAcChatColorOverrides::ConfigSection, Key, Value);
		return Value;
	};
	{
		const FAcUiToolingLayoutScope Tooling;
		Domain->SetKindColor(EAcChatKind::Emote, FColor(9, 9, 9));
		Domain->SetKindColor(EAcChatKind::Trade, FColor(8, 8, 8));
	}
	FAcChatCombatOptions Options;
	Options.bHideEvadesOnYou = true;
	Domain->SetCombatOptions(Options);
	TestEqual(TEXT("a combat commit preserves the loaded color"), Saved(TEXT("chat.emote")), FString(TEXT("#010203")));
	TestEqual(TEXT("a combat commit excludes new tooling colors"), Saved(TEXT("chat.trade")), FString());
	TestTrue(TEXT("the temporary color still shows"), Domain->FindKindColor(EAcChatKind::Emote) &&
		*Domain->FindKindColor(EAcChatKind::Emote) == FColor(9, 9, 9));

	Domain->SetKindColor(EAcChatKind::Tell, FColor(4, 5, 6));
	Domain->SetKindColor(EAcChatKind::Tell, FColor(7, 8, 9), false);
	Domain->SetKindColor(EAcChatKind::Speech, FColor(10, 11, 12));
	TestEqual(TEXT("another commit cannot save an unfinished drag"), Saved(TEXT("chat.tell")), FString(TEXT("#040506")));
	Domain->SetKindColor(EAcChatKind::Tell, FColor(7, 8, 9), true);
	TestEqual(TEXT("the unchanged drag release saves its color"), Saved(TEXT("chat.tell")), FString(TEXT("#070809")));
	Domain->ResetKindColor(EAcChatKind::Speech);
	TestEqual(TEXT("a player reset removes its own key"), Saved(TEXT("chat.speech")), FString());
	TestEqual(TEXT("a player reset preserves another saved color"), Saved(TEXT("chat.emote")), FString(TEXT("#010203")));
	TestEqual(TEXT("a player reset excludes another temporary color"), Saved(TEXT("chat.trade")), FString());

	// A player can explicitly choose a color already displayed by tooling.
	Domain->SetKindColor(EAcChatKind::Trade, FColor(8, 8, 8));
	TestEqual(TEXT("an explicit unchanged choice saves"), Saved(TEXT("chat.trade")), FString(TEXT("#080808")));
	{
		const FAcUiToolingLayoutScope Tooling;
		Domain->ResetKindColor(EAcChatKind::Emote);
	}
	Options.bHideZeroDamageHitsOnYou = true;
	Domain->SetCombatOptions(Options);
	TestEqual(TEXT("a temporary reset cannot erase a saved color"), Saved(TEXT("chat.emote")), FString(TEXT("#010203")));
	TestTrue(TEXT("the player's reset still clears an already reset display"), Domain->ResetKindColor(EAcChatKind::Emote));
	TestEqual(TEXT("the explicit reset removes the saved key"), Saved(TEXT("chat.emote")), FString());
	{
		const FAcUiToolingLayoutScope Tooling;
		Domain->ResetAllKindColors();
	}
	Domain->SetKindColor(EAcChatKind::Speech, FColor(20, 21, 22));
	TestEqual(TEXT("temporary reset all preserves saved colors on the next save"), Saved(TEXT("chat.tell")), FString(TEXT("#070809")));
	Domain->RestoreSavedKindColors();
	TestTrue(TEXT("reload restores the saved colors"), Domain->FindKindColor(EAcChatKind::Tell) &&
		*Domain->FindKindColor(EAcChatKind::Tell) == FColor(7, 8, 9));
	{
		const FAcUiToolingLayoutScope Tooling;
		Domain->ResetAllKindColors();
	}
	TestTrue(TEXT("player reset all clears saved colors even with an empty display"), Domain->ResetAllKindColors());
	TestEqual(TEXT("reset all removes Tell"), Saved(TEXT("chat.tell")), FString());
	TestEqual(TEXT("reset all removes Trade"), Saved(TEXT("chat.trade")), FString());
	TestEqual(TEXT("reset all removes Speech"), Saved(TEXT("chat.speech")), FString());
	Domain->RestoreSavedKindColors();
	TestFalse(TEXT("no overrides return after reset all"), Domain->HasKindColors());
	return true;
}

// Chat Settings opens from a tab's menu, from the log's right-click (a right press and release on the
// log, taken by the window), and through its window hook (ac_ui open id=ChatSettings); its close closes it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatSettingsOpensTest,
	"Mattekar.UI.Chat.SettingsOpens",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatSettingsOpensTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatSettingsTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the chat window checks are skipped"));
		return true;
	}
	FSettingsFixture Fixture;
	UAcChatWidget* Chat = Fixture.Chat();
	if (!TestNotNull(TEXT("Chat"), Chat))
	{
		return false;
	}
	UAcUiContextMenu* TabMenu = Cast<UAcUiContextMenu>(Chat->WidgetTree->FindWidget(TEXT("ChatTabMenu")));
	UAcUiContextMenu* LogMenu = Cast<UAcUiContextMenu>(Chat->WidgetTree->FindWidget(TEXT("ChatLogMenu")));
	if (!TestTrue(TEXT("the menus"), TabMenu != nullptr && LogMenu != nullptr))
	{
		return false;
	}
	const auto Choose = [](UAcUiContextMenu& Menu, const TCHAR* Key)
	{
		for (const FAcUiMenuItem& Item : Menu.GetItems())
		{
			if (Item.Payload.Key == FName(Key))
			{
				Menu.OnItemChosen().Broadcast(Menu, Item.Payload);
				return true;
			}
		}
		return false;
	};

	Chat->OpenTabMenu(AcChatTabs::MainTabId, FVector2D(200.0, 700.0));
	TestTrue(TEXT("a tab's menu offers Chat Settings..."), Choose(*TabMenu, TEXT("ChatSettings")));
	TestTrue(TEXT("which opens it"), Fixture.Domain->IsChatSettingsOpen());
	Fixture.Domain->CloseChatSettings();

	UScrollBox* Log = Cast<UScrollBox>(Chat->WidgetTree->FindWidget(TEXT("ChatScroll")));
	if (!TestNotNull(TEXT("the log"), Log))
	{
		return false;
	}
	const FGeometry& LogGeometry = Log->GetCachedGeometry();
	const FVector2D OnLog(LogGeometry.LocalToAbsolute(LogGeometry.GetLocalSize() * 0.5));
	const auto Right = [&OnLog](bool bHeld)
	{
		TSet<FKey> Pressed;
		if (bHeld)
		{
			Pressed.Add(EKeys::RightMouseButton);
		}
		return FPointerEvent(0, OnLog, OnLog, Pressed, EKeys::RightMouseButton, 0.0f, FModifierKeysState());
	};
	TestTrue(TEXT("a point in the log is on it"), Chat->IsPointOnLog(OnLog));
	TestTrue(TEXT("a right press on the log is the window's (never the game's mouse-look)"),
		Chat->NativeOnMouseButtonDown(Chat->GetCachedGeometry(), Right(true)).IsEventHandled());
	TestFalse(TEXT("the menu waits for the release"), LogMenu->IsOpen());
	TestTrue(TEXT("the release is taken too"), Chat->NativeOnMouseButtonUp(Chat->GetCachedGeometry(), Right(false)).IsEventHandled());
	TestTrue(TEXT("and opens the log's menu"), LogMenu->IsOpen());
	TestTrue(TEXT("ending in Chat Settings..."), LogMenu->GetItems().Num() > 0 &&
		LogMenu->GetItems().Last().Payload.Key == FName(TEXT("ChatSettings")));
	TestTrue(TEXT("its entry"), Choose(*LogMenu, TEXT("ChatSettings")));
	TestTrue(TEXT("opens Chat Settings"), Fixture.Domain->IsChatSettingsOpen());

	// The frame's close (the window manager's close through the hook), then ac_ui's open.
	UAcChatSettingsWidget* Window = Fixture.Domain->GetChatSettingsWindow();
	FAcUiControlOutcome Outcome;
	TestTrue(TEXT("the close hook closes it"), Window != nullptr &&
		Fixture.Manager->RunWindowHook(TEXT("ChatSettings"), EAcUiControlDecision::CallClose, INDEX_NONE, Outcome) &&
		!Fixture.Domain->IsChatSettingsOpen());
	TestTrue(TEXT("the open hook opens it (ac_ui open id=ChatSettings)"),
		Fixture.Manager->RunWindowHook(TEXT("ChatSettings"), EAcUiControlDecision::CallOpen, INDEX_NONE, Outcome) &&
		Fixture.Domain->IsChatSettingsOpen());
	const FAcUiPanelDescriptor* Row = AcUiPanels::FindDescriptor(TEXT("ChatSettings"));
	TestTrue(TEXT("a window in the window zone, opened and closed"), Row != nullptr && Row->Tier == EAcUiTier::Window &&
		Row->DefaultZone == EAcUiZone::WindowBand && Row->Control == EAcUiPanelControl::OpenClose);
	TestFalse(TEXT("its id is no chat tab's"), AcUiPanels::IsChatTabPanelId(TEXT("ChatSettings")));
	return true;
}

// The window: every kind listed, a row's click selects it, the wheel and the field set its colour, the
// preview shows it, Reset and Reset all (asked first) put colours back, the warning shows for a colour
// hard to read on the log, and Escape answers the question, then the field, then closes the window.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatSettingsWindowTest,
	"Mattekar.UI.Chat.SettingsWindow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatSettingsWindowTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatSettingsTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the window checks are skipped"));
		return true;
	}
	FSettingsFixture Fixture;
	UAcChatSettingsWidget* Window = Fixture.Open();
	if (!TestNotNull(TEXT("the window"), Window))
	{
		return false;
	}
	UAcChatDomain& Domain = *Fixture.Domain;
	UAcUiColorWheel* Wheel = FSettingsFixture::Find<UAcUiColorWheel>(*Window, TEXT("ChatSettingsWheel"));
	UAcUiTextField* Field = FSettingsFixture::Find<UAcUiTextField>(*Window, TEXT("ChatSettingsColor"));
	UAcUiButton* Reset = FSettingsFixture::Find<UAcUiButton>(*Window, TEXT("ChatSettingsReset"));
	UAcUiButton* ResetAll = FSettingsFixture::Find<UAcUiButton>(*Window, TEXT("ChatSettingsResetAll"));
	UAcUiConfirmation* Prompt = FSettingsFixture::Find<UAcUiConfirmation>(*Window, TEXT("ChatSettingsResetPrompt"));
	if (!TestTrue(TEXT("its controls"), Wheel != nullptr && Field != nullptr && Reset != nullptr && ResetAll != nullptr &&
		Prompt != nullptr))
	{
		return false;
	}

	// Every kind has a row, combat included; a click selects it.
	TArray<EAcChatKind> Listed;
	UAcUiListRow* TellRow = nullptr;
	for (int32 Index = 0;; ++Index)
	{
		UAcUiListRow* Row = FSettingsFixture::Find<UAcUiListRow>(*Window, *FString::Printf(TEXT("ChatSettingsRow%d"), Index));
		if (Row == nullptr)
		{
			break;
		}
		const EAcChatKind Kind = static_cast<EAcChatKind>(Row->GetPayload().Aux);
		Listed.Add(Kind);
		TellRow = Kind == EAcChatKind::Tell ? Row : TellRow;
	}
	// The plugin floating windows' lines keep their plugin's colour, so they have no row.
	TestEqual(TEXT("every kind with its own colour is listed once"), Listed.Num(), AcChatTabs::KindCount - 4);
	TestFalse(TEXT("no plugin floating window row"), Listed.Contains(EAcChatKind::PluginFloating1));
	TestTrue(TEXT("combat included"), Listed.Contains(EAcChatKind::CombatIncoming) && Listed.Contains(EAcChatKind::CombatOutgoing));
	if (!TestNotNull(TEXT("the Tells row"), TellRow))
	{
		return false;
	}
	TellRow->OnClicked.Broadcast();
	TestTrue(TEXT("a row's click selects its kind"), Window->GetSelectedKind() == EAcChatKind::Tell && TellRow->IsSelected());
	if (IConsoleVariable* Force = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Native.ForceClassicGdl")))
	{
		const bool bWasForced = Force->GetBool();
		Window->SelectKind(EAcChatKind::Society);
		TestTrue(TEXT("society chat can be selected"), Window->GetSelectedKind() == EAcChatKind::Society);
		Force->Set(true, ECVF_SetByConsole);
		Window->SelectKind(EAcChatKind::Society);
		TestTrue(TEXT("but not on a server without it"), Window->GetSelectedKind() == EAcChatKind::Speech);
		Force->Set(bWasForced, ECVF_SetByConsole);
		Window->SelectKind(EAcChatKind::Tell);
	}
	TestFalse(TEXT("Reset is off until the kind has a colour of its own"), Reset->GetIsEnabled());
	TestFalse(TEXT("so is Reset all"), ResetAll->GetIsEnabled());

	// The field: Enter applies; anything it can't read, and Escape, put the colour shown back.
	Field->SetText(FText::FromString(TEXT("#12ab34")));
	Field->OnTextCommitted.Broadcast(Field->GetText(), ETextCommit::OnEnter);
	TestTrue(TEXT("Enter applies the colour"), Domain.FindKindColor(EAcChatKind::Tell) != nullptr &&
		*Domain.FindKindColor(EAcChatKind::Tell) == FColor(0x12, 0xab, 0x34));
	TestTrue(TEXT("the wheel follows"), Wheel->GetColor() == FColor(0x12, 0xab, 0x34));
	FLinearColor Swatch;
	TestTrue(TEXT("the row's swatch follows"), TellRow->GetCellSwatch(0, Swatch) &&
		Swatch.Equals(FLinearColor(FColor(0x12, 0xab, 0x34)), 0.0001f));
	TestEqual(TEXT("and it says Custom"), TellRow->GetCellText(2).ToString(), FString(TEXT("Custom")));
	TestTrue(TEXT("Reset and Reset all are on"), Reset->GetIsEnabled() && ResetAll->GetIsEnabled());
	Field->SetText(FText::FromString(TEXT("nope")));
	Field->OnTextCommitted.Broadcast(Field->GetText(), ETextCommit::OnEnter);
	TestEqual(TEXT("a colour it can't read puts the colour shown back"), Field->GetText().ToString(), FString(TEXT("#12ab34")));
	Field->SetText(FText::FromString(TEXT("#000000")));
	Field->OnTextCommitted.Broadcast(Field->GetText(), ETextCommit::OnCleared);
	TestEqual(TEXT("Escape in the field puts it back too"), Field->GetText().ToString(), FString(TEXT("#12ab34")));

	// The wheel: a move shows, its end saves.
	Wheel->OnColorChanged().Broadcast(*Wheel, FColor(200, 100, 50), false);
	TestTrue(TEXT("the wheel's move shows at once"), *Domain.FindKindColor(EAcChatKind::Tell) == FColor(200, 100, 50));
	TestEqual(TEXT("unsaved"), Fixture.Saved(TEXT("chat.tell")), FString(TEXT("#12ab34")));
	Wheel->OnColorChanged().Broadcast(*Wheel, FColor(200, 100, 50), true);
	TestEqual(TEXT("its release saves"), Fixture.Saved(TEXT("chat.tell")), FString(TEXT("#c86432")));

	// The warning: a colour below 4.5:1 on the log's ground in either contrast, none at 4.6:1 and over.
	const TSharedRef<const FAcUiResolvedTheme> Theme = AcUiTheme::GetShared();
	const auto WorstRatio = [&Theme](const FColor& Color)
	{
		double Worst = 21.0;
		for (const bool bHighContrast : {false, true})
		{
			Worst = FMath::Min(Worst, AcUiThemeLegibility::ContrastOn(FLinearColor(Color), TEXT("color.panelInset"),
				AcUiThemeLegibility::ChatGroundAlpha, *Theme, bHighContrast));
		}
		return Worst;
	};
	TOptional<FColor> Poor;
	TOptional<FColor> Fine;
	for (int32 Grey = 0; Grey < 256; ++Grey)
	{
		const FColor Color(Grey, Grey, Grey);
		const double Ratio = WorstRatio(Color);
		if (Ratio >= 4.3 && Ratio < 4.5)
		{
			Poor = Color;
		}
		if (!Fine.IsSet() && Ratio >= 4.6)
		{
			Fine = Color;
		}
	}
	if (TestTrue(TEXT("greys either side of the rule"), Poor.IsSet() && Fine.IsSet()))
	{
		Domain.SetKindColor(EAcChatKind::Tell, Poor.GetValue());
		TestTrue(FString::Printf(TEXT("a colour at %.2f:1 warns"), WorstRatio(Poor.GetValue())), Window->IsLegibilityWarningShown());
		Domain.SetKindColor(EAcChatKind::Tell, Fine.GetValue());
		TestFalse(FString::Printf(TEXT("one at %.2f:1 does not"), WorstRatio(Fine.GetValue())), Window->IsLegibilityWarningShown());
	}
	Domain.ResetKindColor(EAcChatKind::Tell);
	TestFalse(TEXT("nor does a default colour"), Window->IsLegibilityWarningShown());

	// Reset puts the selected kind back; Reset all asks first.
	Domain.SetKindColor(EAcChatKind::Tell, FColor(1, 2, 3));
	Domain.SetKindColor(EAcChatKind::General, FColor(4, 5, 6));
	Reset->OnClicked.Broadcast();
	TestTrue(TEXT("Reset: the selected kind alone"), Domain.FindKindColor(EAcChatKind::Tell) == nullptr &&
		Domain.FindKindColor(EAcChatKind::General) != nullptr);
	ResetAll->OnClicked.Broadcast();
	TestTrue(TEXT("Reset all asks"), Prompt->IsPending() && Domain.HasKindColors());
	const FString First = PressEscape(*Fixture.Manager);
	TestTrue(FString::Printf(TEXT("Escape answers the question first (%s)"), *First),
		First == TEXT("ChatSettings (dismiss)") || First == TEXT("ChatSettings (confirmation)"));
	TestTrue(TEXT("keeping the colours, the window open"), Domain.HasKindColors() && Domain.IsChatSettingsOpen());
	ResetAll->OnClicked.Broadcast();
	Prompt->Confirm();
	TestFalse(TEXT("Reset all resets every kind"), Domain.HasKindColors());
	TestEqual(TEXT("the next Escape closes the window"), PressEscape(*Fixture.Manager), FString(TEXT("ChatSettings (close)")));
	TestFalse(TEXT("closed"), Domain.IsChatSettingsOpen());
	return true;
}

// A temporary reset changes the display, but the player must still be able to clear the saved override.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatSettingsResetSavedColorsTest,
	"Mattekar.UI.Chat.SettingsResetSavedColors",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatSettingsResetSavedColorsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatSettingsTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the window checks are skipped"));
		return true;
	}
	FSettingsFixture Fixture;
	UAcChatSettingsWidget* Window = Fixture.Open();
	if (!TestNotNull(TEXT("the window"), Window))
	{
		return false;
	}
	UAcChatDomain& Domain = *Fixture.Domain;
	UAcUiButton* Reset = FSettingsFixture::Find<UAcUiButton>(*Window, TEXT("ChatSettingsReset"));
	UAcUiButton* ResetAll = FSettingsFixture::Find<UAcUiButton>(*Window, TEXT("ChatSettingsResetAll"));
	UAcUiConfirmation* Prompt = FSettingsFixture::Find<UAcUiConfirmation>(*Window, TEXT("ChatSettingsResetPrompt"));
	if (!TestTrue(TEXT("reset controls exist"), Reset && ResetAll && Prompt))
	{
		return false;
	}
	Domain.SetKindColor(EAcChatKind::Tell, FColor(1, 2, 3));
	Domain.SetKindColor(EAcChatKind::Emote, FColor(4, 5, 6));
	Window->SelectKind(EAcChatKind::Tell);
	{
		const FAcUiToolingLayoutScope Tooling;
		Domain.ResetKindColor(EAcChatKind::Tell);
	}
	TestFalse(TEXT("the selected color has no displayed override"), Domain.FindKindColor(EAcChatKind::Tell) != nullptr);
	TestEqual(TEXT("tooling left the saved override intact"), Fixture.Saved(TEXT("chat.tell")), FString(TEXT("#010203")));
	if (TestTrue(TEXT("Reset stays enabled for a saved override"), Reset->GetIsEnabled()))
	{
		Reset->OnClicked.Broadcast();
	}
	TestEqual(TEXT("the player's Reset clears the saved key"), Fixture.Saved(TEXT("chat.tell")), FString());
	TestEqual(TEXT("another saved kind survives"), Fixture.Saved(TEXT("chat.emote")), FString(TEXT("#040506")));
	TestFalse(TEXT("Reset turns off once both copies are clear"), Reset->GetIsEnabled());
	TestTrue(TEXT("Reset all still offers the other kind"), ResetAll->GetIsEnabled());

	if (TestTrue(TEXT("the session goes read-only"), Fixture.Manager->SetLayoutSessionReadOnly(true)))
	{
		Domain.ResetAllKindColors();
		Fixture.Manager->SetLayoutSessionReadOnly(false);
	}
	TestFalse(TEXT("no displayed overrides remain"), Domain.HasKindColors());
	TestEqual(TEXT("the read-only reset kept the saved color"), Fixture.Saved(TEXT("chat.emote")), FString(TEXT("#040506")));
	if (TestTrue(TEXT("Reset all stays enabled for saved colors"), ResetAll->GetIsEnabled()))
	{
		ResetAll->OnClicked.Broadcast();
	}
	TestTrue(TEXT("Reset all still asks for confirmation"), Prompt->IsPending());
	TestEqual(TEXT("asking has not cleared the saved color"), Fixture.Saved(TEXT("chat.emote")), FString(TEXT("#040506")));
	Prompt->Confirm();
	TestEqual(TEXT("confirming clears the saved color"), Fixture.Saved(TEXT("chat.emote")), FString());
	TestFalse(TEXT("Reset all turns off after clearing both copies"), ResetAll->GetIsEnabled());
	Domain.RestoreSavedKindColors();
	TestFalse(TEXT("no saved colors return on reload"), Domain.HasKindColors());

	// Session-only colors must remain resettable too.
	{
		const FAcUiToolingLayoutScope Tooling;
		Domain.SetKindColor(EAcChatKind::Tell, FColor(7, 8, 9));
	}
	TestTrue(TEXT("a displayed-only color enables both controls"), Reset->GetIsEnabled() && ResetAll->GetIsEnabled());
	Reset->OnClicked.Broadcast();
	TestFalse(TEXT("Reset clears the displayed-only color"), Domain.HasKindColors());
	TestEqual(TEXT("without persisting it"), Fixture.Saved(TEXT("chat.tell")), FString());
	return true;
}

// #2114: with each combat option on, an incoming hit for 0 or an incoming evasion adds no line to Chat's log;
// off, it does. The character's own attacks, a hit on it that does damage and retail's composed prose are never
// left out. The options are read from and saved to [Mattekar.ChatCombat] (no key while off).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatCombatOptionsFilterTest,
	"Mattekar.UI.Chat.CombatOptionsFilter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatCombatOptionsFilterTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcChatDomain* Domain = NewObject<UAcChatDomain>();
	UAcUiModel* Model = NewObject<UAcUiModel>();
	FConfigFile File;
	Domain->SetColorConfigForTesting(&File);
	Domain->BindUiModel(Model);
	ON_SCOPE_EXIT { Domain->BindUiModel(nullptr); };
	TestFalse(TEXT("both off by default"), Domain->GetCombatOptions().bHideZeroDamageHitsOnYou ||
		Domain->GetCombatOptions().bHideEvadesOnYou);

	const auto Hit = [](bool bOutgoing, bool bEvasion, int32 Amount)
	{
		FAcUiCombatHit Record;
		Record.bOutgoing = bOutgoing;
		Record.bEvasion = bEvasion;
		Record.Amount = Amount;
		Record.Name = TEXT("Drudge Skulker");
		return Record;
	};
	// Each broadcast: the number of lines it added to the log.
	const auto Added = [Domain, Model](const FAcUiCombatHit& Record)
	{
		const int32 Before = Domain->GetChatLog().GetLines().Num();
		Model->OnCombatHit.Broadcast(Record);
		return Domain->GetChatLog().GetLines().Num() - Before;
	};
	FAcUiCombatHit Prose = Hit(false, false, 0);
	Prose.bText = true;
	Prose.Text = TEXT("Drudge Skulker scratches you for 0 points of slashing damage!");
	// A resisted spell: an evasion on you that carries retail's line (#2174).
	FAcUiCombatHit Resisted = Hit(false, true, 0);
	Resisted.bText = true;
	Resisted.Name.Reset();
	Resisted.Text = TEXT("You resist the spell cast by Mosswart Shaman");

	TestEqual(TEXT("off: a hit on you for 0 shows"), Added(Hit(false, false, 0)), 1);
	TestEqual(TEXT("off: an attack you evade shows"), Added(Hit(false, true, 0)), 1);
	TestEqual(TEXT("off: a spell you resist shows"), Added(Resisted), 1);

	FAcChatCombatOptions Options;
	Options.bHideZeroDamageHitsOnYou = true;
	TestTrue(TEXT("hide 0-damage hits on"), Domain->SetCombatOptions(Options));
	TestFalse(TEXT("the same options change nothing"), Domain->SetCombatOptions(Options));
	TestEqual(TEXT("a hit on you for 0 adds no line"), Added(Hit(false, false, 0)), 0);
	TestEqual(TEXT("an evade still shows"), Added(Hit(false, true, 0)), 1);
	TestEqual(TEXT("a hit on you for 3 shows"), Added(Hit(false, false, 3)), 1);
	TestEqual(TEXT("your own hit for 0 shows"), Added(Hit(true, false, 0)), 1);
	TestEqual(TEXT("retail's prose shows"), Added(Prose), 1);
	FString Value;
	TestTrue(TEXT("saved"), File.GetString(FAcChatCombatOptions::ConfigSection, FAcChatCombatOptions::HideZeroDamageKey, Value) &&
		Value == TEXT("True"));
	TestFalse(TEXT("an option that is off has no key"),
		File.GetString(FAcChatCombatOptions::ConfigSection, FAcChatCombatOptions::HideEvadesKey, Value));

	Options = FAcChatCombatOptions();
	Options.bHideEvadesOnYou = true;
	Domain->SetCombatOptions(Options);
	TestEqual(TEXT("an attack you evade adds no line"), Added(Hit(false, true, 0)), 0);
	TestEqual(TEXT("nor does a spell you resist"), Added(Resisted), 0);
	TestEqual(TEXT("retail's prose still shows"), Added(Prose), 1);
	TestEqual(TEXT("a hit on you for 0 shows again"), Added(Hit(false, false, 0)), 1);
	TestEqual(TEXT("your attack it evades shows"), Added(Hit(true, true, 0)), 1);

	// Read back by a domain on the same file; tooling's change lasts the session only.
	UAcChatDomain* Reader = NewObject<UAcChatDomain>();
	Reader->SetColorConfigForTesting(&File);
	TestTrue(TEXT("read back"), Reader->GetCombatOptions() == Options);
	{
		const FAcUiToolingLayoutScope Tooling;
		Domain->SetCombatOptions(FAcChatCombatOptions());
	}
	TestTrue(TEXT("tooling saves nothing"), File.GetString(FAcChatCombatOptions::ConfigSection, FAcChatCombatOptions::HideEvadesKey,
		Value) && Value == TEXT("True"));
	Domain->SetKindColor(EAcChatKind::Tell, FColor(1, 2, 3));
	TestTrue(TEXT("nor does the player's next save of a color"), File.GetString(FAcChatCombatOptions::ConfigSection,
		FAcChatCombatOptions::HideEvadesKey, Value) && Value == TEXT("True"));
	Domain->RestoreSavedKindColors();
	TestTrue(TEXT("the saved options come back"), Domain->GetCombatOptions() == Options);
	return true;
}

// The window's two check boxes show the options and set them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatSettingsCombatOptionsTest,
	"Mattekar.UI.Chat.SettingsCombatOptions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatSettingsCombatOptionsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatSettingsTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the window checks are skipped"));
		return true;
	}
	FSettingsFixture Fixture;
	UAcChatSettingsWidget* Window = Fixture.Open();
	if (!TestNotNull(TEXT("the window"), Window))
	{
		return false;
	}
	UAcUiCheckBox* ZeroDamage = FSettingsFixture::Find<UAcUiCheckBox>(*Window, TEXT("ChatSettingsHideZeroDamage"));
	UAcUiCheckBox* Evades = FSettingsFixture::Find<UAcUiCheckBox>(*Window, TEXT("ChatSettingsHideEvades"));
	if (!TestTrue(TEXT("its check boxes"), ZeroDamage != nullptr && Evades != nullptr))
	{
		return false;
	}
	TestFalse(TEXT("both clear by default"), ZeroDamage->IsChecked() || Evades->IsChecked());
	const auto Toggle = [](UAcUiCheckBox& Check, bool bChecked)
	{
		Check.SetIsChecked(bChecked);
		Check.OnCheckStateChanged.Broadcast(bChecked);
	};
	Toggle(*Evades, true);
	TestTrue(TEXT("checking one sets its option alone"), Fixture.Domain->GetCombatOptions().bHideEvadesOnYou &&
		!Fixture.Domain->GetCombatOptions().bHideZeroDamageHitsOnYou);
	Toggle(*ZeroDamage, true);
	TestTrue(TEXT("and the other"), Fixture.Domain->GetCombatOptions().bHideZeroDamageHitsOnYou);
	Toggle(*Evades, false);
	TestFalse(TEXT("clearing it clears its option"), Fixture.Domain->GetCombatOptions().bHideEvadesOnYou);
	FAcChatCombatOptions Both;
	Both.bHideZeroDamageHitsOnYou = true;
	Both.bHideEvadesOnYou = true;
	Fixture.Domain->SetCombatOptions(Both);
	TestTrue(TEXT("the boxes follow the domain"), ZeroDamage->IsChecked() && Evades->IsChecked());
	return true;
}

// Chat Settings conforms to the kit and reads clean (the advisory rules included), in both contrasts.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitConformanceChatSettingsTest,
	"Mattekar.UI.Kit.Conformance.ChatSettings",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitConformanceChatSettingsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatSettingsTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the window checks are skipped"));
		return true;
	}
	FSettingsFixture Fixture;
	UAcChatSettingsWidget* Window = Fixture.Open();
	if (!TestNotNull(TEXT("the window"), Window))
	{
		return false;
	}
	TArray<AcUiKitConformance::FFinding> Findings;
	AcUiKitConformance::Check(*Window, Findings);
	for (const AcUiKitConformance::FFinding& Finding : Findings)
	{
		AddError(FString::Printf(TEXT("%s: %s"), *Finding.Widget, *Finding.Rule.ToString()));
	}
	TestEqual(TEXT("no conformance finding"), Findings.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatSettingsTextCheckCleanTest,
	"Mattekar.UI.Chat.SettingsTextCheckClean",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatSettingsTextCheckCleanTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatSettingsTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the rendered text checks are skipped"));
		return true;
	}
	FSettingsFixture Fixture;
	UAcChatSettingsWidget* Window = Fixture.Open();
	if (!TestNotNull(TEXT("the window"), Window))
	{
		return false;
	}
	// A custom colour hard to read: the Custom note and the warning show too.
	Fixture.Domain->SetKindColor(EAcChatKind::Speech, FColor(0x30, 0x30, 0x30));
	Fixture.Paint();
	TestTrue(TEXT("the warning shows"), Window->IsLegibilityWarningShown());
	TArray<FAcUiTextRun> Runs;
	bool bTruncated = false;
	if (const TSharedPtr<SWidget> Slate = Window->GetCachedWidget())
	{
		AcUiTextCheck::CollectSlateRuns(*Slate, FVector2D::ZeroVector, Runs, bTruncated);
	}
	for (const FAcUiTextRun& Run : Runs)
	{
		for (const FAcUiTextFinding& Finding : Run.Findings)
		{
			AddError(FString::Printf(TEXT("'%s' is flagged %s ('%s')"), *Run.Text, *Finding.Rule.ToString(), *Finding.Match));
		}
	}
	TestTrue(FString::Printf(TEXT("the check read the window (%d runs)"), Runs.Num()), Runs.Num() >= 12);
	return true;
}

// #2475: Chat Settings lays out on its first paint, opened and through a kind's selection, its own colour,
// the legibility warning, another kind and Reset all's question.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiSettleChatSettingsTest,
	"Mattekar.UI.Settle.ChatSettings",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiSettleChatSettingsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatSettingsTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted settle checks are skipped"));
		return true;
	}
	FSettingsFixture Fixture;
	// Opened with no paint between (not Fixture.Open, which paints): the first step's paint is the window's first.
	Fixture.Domain->OpenChatSettings();
	UAcChatSettingsWidget* Window = Fixture.Domain->GetChatSettingsWindow();
	if (!TestNotNull(TEXT("the window"), Window))
	{
		return false;
	}
	UAcChatDomain& Domain = *Fixture.Domain;
	// A kind's row, clicked as the player does.
	const auto ClickRow = [Window](EAcChatKind Kind)
	{
		for (int32 Index = 0;; ++Index)
		{
			UAcUiListRow* Row = FSettingsFixture::Find<UAcUiListRow>(*Window, *FString::Printf(TEXT("ChatSettingsRow%d"), Index));
			if (Row == nullptr)
			{
				return;
			}
			if (static_cast<EAcChatKind>(Row->GetPayload().Aux) == Kind)
			{
				Row->OnClicked.Broadcast();
				return;
			}
		}
	};
	TArray<AcUiSettleTests::FStep> Steps;
	Steps.Add({TEXT("open"), []() {}});
	Steps.Add({TEXT("select the Tells row"), [&]() { ClickRow(EAcChatKind::Tell); }});
	Steps.Add({TEXT("a colour of its own"), [&]() { Domain.SetKindColor(EAcChatKind::Tell, FColor(0x12, 0xab, 0x34)); }});
	Steps.Add({TEXT("a colour hard to read: the warning shows"), [&]()
	{
		Domain.SetKindColor(EAcChatKind::Tell, FColor(0x30, 0x30, 0x30));
		TestTrue(TEXT("the warning shows"), Window->IsLegibilityWarningShown());
	}});
	Steps.Add({TEXT("select the General row"), [&]() { ClickRow(EAcChatKind::General); }});
	Steps.Add({TEXT("Reset all asks"), [&]()
	{
		if (UAcUiButton* ResetAll = FSettingsFixture::Find<UAcUiButton>(*Window, TEXT("ChatSettingsResetAll")))
		{
			ResetAll->OnClicked.Broadcast();
		}
	}});
	Steps.Add({TEXT("Reset all confirmed"), [&]()
	{
		if (UAcUiConfirmation* Prompt = FSettingsFixture::Find<UAcUiConfirmation>(*Window, TEXT("ChatSettingsResetPrompt")))
		{
			Prompt->Confirm();
		}
	}});
	AcUiSettleTests::CheckSteps(*this, *Window, [&Fixture]()
	{
		PaintHudLayoutTestViewport(Fixture.Viewport, FIntPoint(1920, 1080));
	}, Steps);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
