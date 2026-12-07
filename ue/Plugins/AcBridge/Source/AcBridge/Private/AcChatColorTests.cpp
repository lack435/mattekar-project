#include "AcChatColors.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcChat.h"
#include "AcChatDomain.h"
#include "AcHudLayoutTestViewport.h"
#include "AcUiModel.h"
#include "AcUiPresentation.h"
#include "AcUiTextCheck.h"
#include "AcUiTheme.h"
#include "AcUiWindowManager.h"

#include "Blueprint/WidgetTree.h"
#include "Components/ScrollBox.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// ADR 0046 P3-27c: Chat's lines in retail's colours. Each kind (and a system line's retail sub-type)
// picks its `chat` token; every chat window draws each line in its token's colour for the contrast in
// effect, repainting on a toggle; the native log is a pool capped at a view's 100 lines.

namespace AcChatColorTests
{
	/** A theme whose chat tokens are all distinct and differ between the variants (not the shipped values). */
	TSharedRef<const FAcUiResolvedTheme> TestTheme()
	{
		FString Chat;
		int32 Index = 0;
		for (const FName Token : AcUiTheme::GetTokens())
		{
			FString Field = Token.ToString();
			if (!Field.RemoveFromStart(TEXT("chat.")))
			{
				continue;
			}
			Chat += FString::Printf(TEXT("%s\"%s\":{\"normal\":\"#%02x2020\",\"highContrast\":\"#20%02x20\"}"),
				Index == 0 ? TEXT("") : TEXT(","), *Field, 0x40 + Index * 8, 0x40 + Index * 8);
			++Index;
		}
		return AcUiTheme::Resolve(FString::Printf(TEXT("{\"schema\":\"mattekar.ui.theme\",\"version\":6,\"chat\":{%s}}"),
			*Chat), FString(), TEXT("chat-test.json"));
	}

	FAcUiChatMessage Chat(const TCHAR* Text, int32 ChatType, bool bDirect = false)
	{
		FAcUiChatMessage Message;
		Message.SenderName = TEXT("Ann");
		Message.Text = Text;
		Message.ChatType = ChatType;
		Message.bDirect = bDirect;
		return Message;
	}

	FAcUiSystemMessage System(const TCHAR* Text, int32 ChatType)
	{
		FAcUiSystemMessage Message;
		Message.Text = Text;
		Message.ChatType = ChatType;
		return Message;
	}

	FAcUiCombatHit Hit(bool bOutgoing)
	{
		FAcUiCombatHit Result;
		Result.bOutgoing = bOutgoing;
		Result.Name = TEXT("Drudge");
		Result.Amount = 7;
		return Result;
	}

	/** A Chat domain with its windows on a test viewport. */
	struct FChatWindows
	{
		FHudLayoutTestViewport Viewport;
		UAcUiModel* Model = NewObject<UAcUiModel>();
		UAcChatDomain* Domain = NewObject<UAcChatDomain>();
		UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();

		FChatWindows()
		{
			Domain->BindUiModel(Model);
			Domain->BindForTesting(Viewport.World, Manager);
			Domain->EnsureWindowsForTesting();
		}

		~FChatWindows()
		{
			Domain->OnBridgeLost();
			Domain->BindUiModel(nullptr);
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatKindColorsTest,
	"Mattekar.UI.Chat.KindColors",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatKindColorsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatColorTests;
	const TSharedRef<const FAcUiResolvedTheme> Theme = TestTheme();
	TestEqual(TEXT("the test theme rejects nothing"), Theme->Rejected.Num(), 0);
	// Every kind, with no chat type and with an ordinary one, picks a token this build's theme has.
	for (const EAcChatKind Kind : AcChatTabs::AllKinds())
	{
		for (const int32 ChatType : {-1, 0})
		{
			const FName Token = AcChatColors::TokenFor(Kind, ChatType);
			TestTrue(FString::Printf(TEXT("%s (type %d) is drawn in a chat token (%s)"), AcChatTabs::KeyFor(Kind), ChatType,
				*Token.ToString()), Token.ToString().StartsWith(TEXT("chat.")) && Theme->Find(Token, false) != nullptr);
		}
	}
	// Each kind has its own token, named after it.
	const TPair<EAcChatKind, const TCHAR*> Expected[] = {
		{EAcChatKind::Speech, TEXT("chat.speech")}, {EAcChatKind::Tell, TEXT("chat.tell")},
		{EAcChatKind::Magic, TEXT("chat.magic")}, {EAcChatKind::CombatOutgoing, TEXT("chat.combatOutgoing")},
		{EAcChatKind::CombatIncoming, TEXT("chat.combatIncoming")}, {EAcChatKind::Emote, TEXT("chat.emote")},
		{EAcChatKind::Fellowship, TEXT("chat.fellowship")},
		{EAcChatKind::Allegiance, TEXT("chat.allegiance")}, {EAcChatKind::General, TEXT("chat.general")},
		{EAcChatKind::Trade, TEXT("chat.trade")}, {EAcChatKind::Lfg, TEXT("chat.lfg")},
		{EAcChatKind::Roleplay, TEXT("chat.roleplay")}, {EAcChatKind::Society, TEXT("chat.society")},
		{EAcChatKind::Channel, TEXT("chat.channel")}, {EAcChatKind::Appraisal, TEXT("chat.appraisal")},
		{EAcChatKind::Help, TEXT("chat.help")},
		// Centre-screen lines keep retail's own colour for its centre-screen type (review C9-2).
		{EAcChatKind::Screen, TEXT("chat.refusal")},
		// A cast moved to the Combat tab keeps the magic lines' colour (#2410).
		{EAcChatKind::CombatSpells, TEXT("chat.magic")},
		// Both kinds of spell words keep retail's one colour for them (#2676).
		{EAcChatKind::SpellcastingMine, TEXT("chat.spellcasting")}, {EAcChatKind::SpellcastingOthers, TEXT("chat.spellcasting")},
	};
	for (const TPair<EAcChatKind, const TCHAR*>& Pair : Expected)
	{
		TestTrue(FString::Printf(TEXT("%s is drawn in %s"), AcChatTabs::KeyFor(Pair.Key), Pair.Value),
			AcChatColors::TokenFor(Pair.Key, -1) == FName(Pair.Value));
	}
	// A system line keeps retail's sub-colours by chat type; a Mattekar line (no type) is chat.system.
	const TPair<int32, const TCHAR*> SystemTypes[] = {
		{-1, TEXT("chat.system")}, {0x00, TEXT("chat.system")}, {0x05, TEXT("chat.systemEvent")},
		{0x0D, TEXT("chat.advancement")}, {0x14, TEXT("chat.system")}, {0x17, TEXT("chat.system")},
		{0x1A, TEXT("chat.refusal")},
	};
	for (const TPair<int32, const TCHAR*>& Pair : SystemTypes)
	{
		TestTrue(FString::Printf(TEXT("a system line of type %d is drawn in %s"), Pair.Key, Pair.Value),
			AcChatColors::TokenFor(EAcChatKind::System, Pair.Key) == FName(Pair.Value));
	}
	// The contrast picks the token's own variant.
	TestEqual(TEXT("normal: the token's normal value"), static_cast<int32>(Theme->Get(TEXT("chat.tell"), false).ToFColor(true).G),
		0x20);
	TestEqual(TEXT("high contrast: its high-contrast value"),
		static_cast<int32>(Theme->Get(TEXT("chat.tell"), true).ToFColor(true).R), 0x20);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatLineColorsTest,
	"Mattekar.UI.Chat.LineColors",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatLineColorsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatColorTests;
	// The log keeps each line's chat type.
	FAcChatLog Log;
	Log.AddChat(Chat(TEXT("hail"), 0x02));
	Log.AddSystem(System(TEXT("Your Melee Defense has increased!"), 0x0D));
	Log.AddCombat(Hit(true));
	Log.Add(EAcChatKind::System, TEXT("Mattekar says hello."));
	const TArray<FAcChatLogLine> Selected = Log.SelectLines({AcChatTabs::ChatGroupKey, AcChatTabs::CombatGroupKey});
	TestTrue(TEXT("each line carries its kind and chat type"), Selected.Num() == 4 &&
		Selected[0].Kind == EAcChatKind::Speech && Selected[0].ChatType == 0x02 &&
		Selected[1].Kind == EAcChatKind::System && Selected[1].ChatType == 0x0D &&
		Selected[2].Kind == EAcChatKind::CombatOutgoing && Selected[2].ChatType == -1 &&
		Selected[3].ChatType == -1);

	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the window checks are skipped"));
		return true;
	}
	const TSharedRef<const FAcUiResolvedTheme> Original = AcUiTheme::GetShared();
	const TOptional<bool> PriorContrast = AcUiPresentation::GetHighContrastOverride();
	ON_SCOPE_EXIT
	{
		AcUiPresentation::SetHighContrastOverride(PriorContrast);
		AcUiTheme::Apply(Original);
	};
	const TSharedRef<const FAcUiResolvedTheme> Theme = TestTheme();
	AcUiTheme::Apply(Theme);
	AcUiPresentation::SetHighContrastOverride(false);

	FChatWindows Windows;
	Windows.Domain->DetachTab(AcChatTabs::CombatTabId, nullptr);
	UAcChatWidget* Main = Windows.Domain->GetPrimaryWindow();
	UAcChatWidget* Combat = Windows.Domain->FindTabWindow(AcChatTabs::CombatTabId);
	if (!TestTrue(TEXT("both windows"), Main != nullptr && Combat != nullptr))
	{
		return false;
	}
	TestEqual(TEXT("an empty log shows its empty state"), Main->GetShownLogText(), FString(TEXT("No chat messages yet.")));
	TestEqual(TEXT("and no line"), Main->GetShownLineCount(), 0);

	Windows.Model->OnChatMessage.Broadcast(Chat(TEXT("hail"), 0x02));
	Windows.Model->OnChatMessage.Broadcast(Chat(TEXT("psst"), 0x03, true));
	Windows.Model->OnSystemMessage.Broadcast(System(TEXT("[General] Bo says, \"wts\""), 0x1B));
	Windows.Model->OnSystemMessage.Broadcast(System(TEXT("You can't do that."), 0x1A));
	Windows.Model->OnCombatHit.Broadcast(Hit(false));
	const auto Check = [this, &Theme](const UAcChatWidget& Window, const TCHAR* What,
		TConstArrayView<const TCHAR*> Tokens, bool bHighContrast)
	{
		TestEqual(FString::Printf(TEXT("%s shows its lines"), What), Window.GetShownLineCount(), Tokens.Num());
		for (int32 Index = 0; Index < Tokens.Num(); ++Index)
		{
			FString Text;
			FLinearColor Color;
			TestTrue(FString::Printf(TEXT("%s line %d is drawn in %s (%s)"), What, Index, Tokens[Index],
				bHighContrast ? TEXT("high contrast") : TEXT("normal")),
				Window.GetShownLine(Index, Text, Color) && Color.Equals(Theme->Get(Tokens[Index], bHighContrast), 0.0001f));
		}
	};
	const TCHAR* const MainTokens[] = {TEXT("chat.speech"), TEXT("chat.tell"), TEXT("chat.general"), TEXT("chat.refusal")};
	const TCHAR* const CombatTokens[] = {TEXT("chat.combatIncoming")};
	Check(*Main, TEXT("Chat"), MainTokens, false);
	Check(*Combat, TEXT("the Combat window"), CombatTokens, false);
	TestEqual(TEXT("the lines read as before, a speaker's name in brackets (#2319)"), Main->GetShownLogText(),
		FString(TEXT("[Ann]: hail\n[Ann]: psst\n[General] Bo says, \"wts\"\nYou can't do that.")));

	// A contrast toggle repaints every window's lines in their high-contrast values.
	AcUiPresentation::SetHighContrastOverride(true);
	Check(*Main, TEXT("Chat"), MainTokens, true);
	Check(*Combat, TEXT("the Combat window"), CombatTokens, true);
	AcUiPresentation::SetHighContrastOverride(false);

	// A view shows its newest 100 lines: the pool never grows past that, and the newest line is in view.
	for (int32 Index = 0; Index < 150; ++Index)
	{
		Windows.Model->OnChatMessage.Broadcast(Chat(*FString::Printf(TEXT("#%d"), Index), 0x02));
	}
	TestEqual(TEXT("100 lines shown"), Main->GetShownLineCount(), FAcChatLog::MaxViewLines);
	int32 Blocks = 0;
	Main->WidgetTree->ForEachWidget([&Blocks](UWidget* Widget)
	{
		// The pool's blocks (ChatLogLine0 ...), not their box (ChatLogLines).
		const FString Name = Widget->GetName();
		Blocks += Name.StartsWith(TEXT("ChatLogLine")) && FChar::IsDigit(Name[Name.Len() - 1]) ? 1 : 0;
	});
	TestEqual(TEXT("in a pool of 100 blocks"), Blocks, FAcChatLog::MaxViewLines);
	FString Last;
	FLinearColor LastColor;
	TestTrue(TEXT("the newest line is last"), Main->GetShownLine(FAcChatLog::MaxViewLines - 1, Last, LastColor) &&
		Last == TEXT("[Ann]: #149"));
	for (int32 Paint = 0; Paint < 3; ++Paint)
	{
		PaintHudLayoutTestViewport(Windows.Viewport, FIntPoint(1920, 1080));
	}
	UScrollBox* Scroll = Main->WidgetTree->FindWidget<UScrollBox>(TEXT("ChatScroll"));
	if (!TestNotNull(TEXT("the log scrolls"), Scroll))
	{
		return false;
	}
	TestTrue(FString::Printf(TEXT("the log is scrolled to its newest line (%.0f of %.0f)"), Scroll->GetScrollOffset(),
		Scroll->GetScrollOffsetOfEnd()), Scroll->GetScrollOffsetOfEnd() > 0.0f &&
		Scroll->GetScrollOffset() >= Scroll->GetScrollOffsetOfEnd() - 2.0f);

	// Regression (live, @help's burst): long lines arriving between frames wrap to their height a frame
	// late; the log still ends on the newest line, not where the end was before they wrapped.
	const FString Long = FString::ChrN(12, TEXT('x')).Replace(TEXT("x"), TEXT("A long line that wraps "));
	for (int32 Index = 0; Index < 6; ++Index)
	{
		Windows.Model->OnChatMessage.Broadcast(Chat(*FString::Printf(TEXT("%s%d"), *Long, Index), 0x02));
		Windows.Model->OnChatMessage.Broadcast(Chat(*FString::Printf(TEXT("%s%d b"), *Long, Index), 0x02));
		PaintHudLayoutTestViewport(Windows.Viewport, FIntPoint(1920, 1080));
	}
	for (int32 Paint = 0; Paint < 3; ++Paint)
	{
		PaintHudLayoutTestViewport(Windows.Viewport, FIntPoint(1920, 1080));
	}
	TestTrue(FString::Printf(TEXT("after a burst of wrapping lines the log still ends on the newest (%.0f of %.0f)"),
		Scroll->GetScrollOffset(), Scroll->GetScrollOffsetOfEnd()),
		Scroll->GetScrollOffset() >= Scroll->GetScrollOffsetOfEnd() - 2.0f);

	// Scrolled up by the player, the log stays where they are as lines arrive.
	Scroll->SetScrollOffset(0.0f);
	Scroll->OnUserScrolled.Broadcast(0.0f);
	Windows.Model->OnChatMessage.Broadcast(Chat(TEXT("while reading back"), 0x02));
	for (int32 Paint = 0; Paint < 3; ++Paint)
	{
		PaintHudLayoutTestViewport(Windows.Viewport, FIntPoint(1920, 1080));
	}
	TestTrue(FString::Printf(TEXT("a log scrolled up stays put (%.0f)"), Scroll->GetScrollOffset()),
		Scroll->GetScrollOffset() < 2.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatTextCheckCleanTest,
	"Mattekar.UI.Chat.TextCheckClean",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatTextCheckCleanTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatColorTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the rendered text checks are skipped"));
		return true;
	}
	FChatWindows Windows;
	UAcChatWidget* Main = Windows.Domain->GetPrimaryWindow();
	if (!TestNotNull(TEXT("Chat"), Main))
	{
		return false;
	}
	const auto Check = [this, &Windows, Main](const TCHAR* When, int32 MinimumRuns)
	{
		for (int32 Paint = 0; Paint < 3; ++Paint)
		{
			PaintHudLayoutTestViewport(Windows.Viewport, FIntPoint(1920, 1080));
		}
		TArray<FAcUiTextRun> Runs;
		bool bTruncated = false;
		if (const TSharedPtr<SWidget> Slate = Main->GetCachedWidget())
		{
			AcUiTextCheck::CollectSlateRuns(*Slate, FVector2D::ZeroVector, Runs, bTruncated);
		}
		for (const FAcUiTextRun& Run : Runs)
		{
			for (const FAcUiTextFinding& Finding : Run.Findings)
			{
				AddError(FString::Printf(TEXT("%s: '%s' is flagged %s ('%s')"), When, *Run.Text, *Finding.Rule.ToString(),
					*Finding.Match));
			}
		}
		TestTrue(FString::Printf(TEXT("%s: the check read the window (%d runs)"), When, Runs.Num()), Runs.Num() >= MinimumRuns);
	};
	Check(TEXT("empty"), 2);
	Windows.Model->OnChatMessage.Broadcast(Chat(TEXT("hail"), 0x02));
	Windows.Model->OnSystemMessage.Broadcast(System(TEXT("Your Melee Defense has increased to 120!"), 0x0D));
	Windows.Model->OnCombatHit.Broadcast(Hit(true));
	Check(TEXT("with lines"), 3);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
