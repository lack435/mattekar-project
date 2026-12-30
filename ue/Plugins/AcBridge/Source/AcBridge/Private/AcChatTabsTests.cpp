#include "AcChatTabs.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcChat.h"
#include "AcChatDomain.h"
#include "AcHudLayoutTestViewport.h"
#include "AcUiModel.h"
#include "AcUiWindowManager.h"
#include "Blueprint/WidgetTree.h"
#include "Components/EditableTextBox.h"
#include "Math/RandomStream.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// ADR 0046 P3: the chat tabs' filter kinds and keys (a persisted contract), tab ids and names, and
// the one chat log the chat windows are views of.

/** In the combat group: the attacks, your spells, and (#2656) the game's other magic lines. */
static bool AcTestIsCombatKind(EAcChatKind Kind)
{
	return Kind == EAcChatKind::CombatOutgoing || Kind == EAcChatKind::CombatIncoming ||
		Kind == EAcChatKind::CombatSpells || Kind == EAcChatKind::Magic;
}

/** In the chat group: every kind but the combat group's, screen and the plugin floating windows, in no group. */
static bool AcTestIsChatKind(EAcChatKind Kind)
{
	return !AcTestIsCombatKind(Kind) && Kind != EAcChatKind::Screen && Kind != EAcChatKind::PluginFloating1 &&
		Kind != EAcChatKind::PluginFloating2 && Kind != EAcChatKind::PluginFloating3 && Kind != EAcChatKind::PluginFloating4;
}

static FAcUiChatMessage AcTestSpeech(const TCHAR* Sender, const TCHAR* Text, bool bDirect = false, int32 ChatType = 2)
{
	FAcUiChatMessage Message;
	Message.SenderName = Sender;
	Message.Text = Text;
	Message.bDirect = bDirect;
	Message.ChatType = bDirect ? 3 : ChatType;
	return Message;
}

static FAcUiSystemMessage AcTestSystem(const TCHAR* Text, int32 ChatType)
{
	FAcUiSystemMessage Message;
	Message.Text = Text;
	Message.ChatType = ChatType;
	Message.bScreen = ChatType == 0x1A;
	return Message;
}

static FAcUiCombatHit AcTestHit(bool bOutgoing, int32 Amount)
{
	FAcUiCombatHit Hit;
	Hit.bOutgoing = bOutgoing;
	Hit.Name = TEXT("Drudge Skulker");
	Hit.Amount = Amount;
	Hit.DamageType = 0x04;
	return Hit;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatFiltersTest,
	"Mattekar.UI.Chat.Filters",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatFiltersTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// The keys are the contract (docs/ui/layout-profile-format.md): each selects its kind and only it.
	const TPair<EAcChatKind, const TCHAR*> Keys[] = {
		{EAcChatKind::Speech, TEXT("chat.speech")}, {EAcChatKind::Tell, TEXT("chat.tell")},
		{EAcChatKind::System, TEXT("chat.system")}, {EAcChatKind::Magic, TEXT("chat.magic")},
		{EAcChatKind::CombatOutgoing, TEXT("combat.outgoing")}, {EAcChatKind::CombatIncoming, TEXT("combat.incoming")},
		{EAcChatKind::Emote, TEXT("chat.emote")}, {EAcChatKind::SpellcastingOthers, TEXT("chat.spellcasting.others")},
		{EAcChatKind::Fellowship, TEXT("chat.fellowship")}, {EAcChatKind::Allegiance, TEXT("chat.allegiance")},
		{EAcChatKind::General, TEXT("chat.general")}, {EAcChatKind::Trade, TEXT("chat.trade")},
		{EAcChatKind::Lfg, TEXT("chat.lfg")}, {EAcChatKind::Roleplay, TEXT("chat.roleplay")},
		{EAcChatKind::Society, TEXT("chat.society")}, {EAcChatKind::Channel, TEXT("chat.channel")},
		{EAcChatKind::Appraisal, TEXT("chat.appraisal")}, {EAcChatKind::Help, TEXT("chat.help")},
		{EAcChatKind::Screen, TEXT("screen")}, {EAcChatKind::CombatSpells, TEXT("combat.spells")},
		{EAcChatKind::SpellcastingMine, TEXT("chat.spellcasting.mine")},
		{EAcChatKind::PluginFloating1, TEXT("plugin.floating1")}, {EAcChatKind::PluginFloating2, TEXT("plugin.floating2")},
		{EAcChatKind::PluginFloating3, TEXT("plugin.floating3")}, {EAcChatKind::PluginFloating4, TEXT("plugin.floating4")}};
	TestEqual(TEXT("every kind has a key here"), static_cast<int32>(UE_ARRAY_COUNT(Keys)), AcChatTabs::KindCount);
	for (const TPair<EAcChatKind, const TCHAR*>& Key : Keys)
	{
		TestEqual(FString::Printf(TEXT("%s is its kind's key"), Key.Value), FString(AcChatTabs::KeyFor(Key.Key)),
			FString(Key.Value));
		for (const EAcChatKind Kind : AcChatTabs::AllKinds())
		{
			TestEqual(FString::Printf(TEXT("%s selects %s"), Key.Value, AcChatTabs::KeyFor(Kind)),
				AcChatTabs::Selects({FString(Key.Value)}, Kind), Kind == Key.Key);
		}
		TestTrue(FString::Printf(TEXT("%s matches ignoring case"), Key.Value),
			AcChatTabs::Selects({FString(Key.Value).ToUpper()}, Key.Key));
	}
	for (const EAcChatKind Kind : AcChatTabs::AllKinds())
	{
		TestEqual(FString::Printf(TEXT("chat selects %s only if a chat kind"), AcChatTabs::KeyFor(Kind)),
			AcChatTabs::Selects({TEXT("chat")}, Kind), AcTestIsChatKind(Kind));
		TestEqual(FString::Printf(TEXT("combat selects %s only if a combat kind"), AcChatTabs::KeyFor(Kind)),
			AcChatTabs::Selects({TEXT("Combat")}, Kind), AcTestIsCombatKind(Kind));
		TestFalse(FString::Printf(TEXT("unknown keys select nothing (%s)"), AcChatTabs::KeyFor(Kind)),
			AcChatTabs::Selects({TEXT("chat.channel.general"), TEXT("bogus"), TEXT("")}, Kind));
		TestFalse(FString::Printf(TEXT("an empty list selects nothing (%s)"), AcChatTabs::KeyFor(Kind)),
			AcChatTabs::Selects({}, Kind));
	}

	// Kinds: the game's lines split by retail's chat type (re/offsets/chat.md); a type published before
	// v108 stays chat.system, as does one a later bridge adds; tells by the direct flag; hits by direction.
	// A centre-screen line (0x1A carries the screen flag here) is screen, whatever its type (review C9-2).
	const TPair<int32, EAcChatKind> Types[] = {
		{0x00, EAcChatKind::System}, {0x05, EAcChatKind::System}, {0x0D, EAcChatKind::System},
		{0x14, EAcChatKind::System}, {0x17, EAcChatKind::System}, {0x18, EAcChatKind::System},
		{0x19, EAcChatKind::System}, {0x1A, EAcChatKind::Screen}, {0x07, EAcChatKind::Magic},
		{0x04, EAcChatKind::Tell}, {0x1F, EAcChatKind::Tell}, {0x08, EAcChatKind::Channel},
		{0x09, EAcChatKind::Channel}, {0x0A, EAcChatKind::Channel}, {0x0B, EAcChatKind::Channel},
		{0x0E, EAcChatKind::Channel}, {0x0C, EAcChatKind::Emote}, {0x0F, EAcChatKind::Help},
		{0x10, EAcChatKind::Appraisal}, {0x11, EAcChatKind::SpellcastingOthers}, {0x12, EAcChatKind::Allegiance},
		{0x21, EAcChatKind::Allegiance}, {0x13, EAcChatKind::Fellowship}, {0x1B, EAcChatKind::General},
		{0x1C, EAcChatKind::Trade}, {0x1D, EAcChatKind::Lfg}, {0x1E, EAcChatKind::Roleplay},
		{0x20, EAcChatKind::Society}, {0x22, EAcChatKind::System}, {0x7F, EAcChatKind::System},
		// #4694: retail's garbled speech and tells arrive as the lines it printed, in the call's type.
		{0x02, EAcChatKind::Speech}, {0x03, EAcChatKind::Tell},
		// v109: the combat lines no combat record carries, by retail's direction (0x16 yours, 0x15 and 0x06 on you).
		{0x16, EAcChatKind::CombatOutgoing}, {0x15, EAcChatKind::CombatIncoming}, {0x06, EAcChatKind::CombatIncoming}};
	for (const TPair<int32, EAcChatKind>& Type : Types)
	{
		TestEqual(FString::Printf(TEXT("chat type 0x%02X"), Type.Key),
			FString(AcChatTabs::KeyFor(AcChatTabs::KindFor(AcTestSystem(TEXT("A line."), Type.Key)))),
			FString(AcChatTabs::KeyFor(Type.Value)));
	}
	// Periodic damage a modified server sends as a system line (beta field report: in the Chat tab) is combat when
	// its wording says the direction; periodic harm and healing, an unknown wording and other lines stay chat.system.
	const TPair<const TCHAR*, EAcChatKind> Periodic[] = {
		{TEXT("Your dirty fighting inflicts 30.199999 points of periodic damage."), EAcChatKind::CombatOutgoing},
		{TEXT("You receive 12 points of periodic damage."), EAcChatKind::CombatIncoming},
		{TEXT("You receive 7 points of periodic harm."), EAcChatKind::System},
		{TEXT("You receive 9 points of periodic healing."), EAcChatKind::System},
		{TEXT("You take 8 points of periodic damage."), EAcChatKind::System},
		{TEXT("Your opponent inflicts 8 points of periodic damage."), EAcChatKind::System},
		{TEXT("You have entered the Holtburg chat channel."), EAcChatKind::System}};
	for (const TPair<const TCHAR*, EAcChatKind>& Line : Periodic)
	{
		for (const int32 ChatType : {0x00, 0x05})
		{
			TestEqual(FString::Printf(TEXT("type 0x%02X: %s"), ChatType, Line.Key),
				FString(AcChatTabs::KeyFor(AcChatTabs::KindFor(AcTestSystem(Line.Key, ChatType)))),
				FString(AcChatTabs::KeyFor(Line.Value)));
		}
	}
	// #2410: the character's cast on a target or itself leaves chat.magic for combat.spells; the rest of the
	// magic type stays, and only a magic line is read so. #2656 (review 31): either way the default Combat tab
	// shows it and the default Chat tab does not (a Heal Self, a resist, an expiry alike).
	const TArray<FAcLayoutChatTab> DefaultTabs = AcChatTabs::Defaults();
	const TPair<const TCHAR*, EAcChatKind> MagicLines[] = {
		{TEXT("You cast Strength Other I on Ann."), EAcChatKind::CombatSpells},
		{TEXT("You cast Armor Self I on yourself."), EAcChatKind::CombatSpells},
		{TEXT("You cast Heal Other I on Ann and restore 12 points of her health."), EAcChatKind::CombatSpells},
		{TEXT("You cast Heal Self I and restore 24 points of your health."), EAcChatKind::Magic},
		{TEXT("Ann casts Heal Other I and restores 12 points of your health."), EAcChatKind::Magic},
		{TEXT("You cast Strength Self I."), EAcChatKind::Magic},
		{TEXT("The spell Strength Self I on you has expired."), EAcChatKind::Magic},
		{TEXT("Drudge Skulker resists your spell"), EAcChatKind::Magic},
		{TEXT("Your Training Wand is low on Mana."), EAcChatKind::Magic},
		// A portal's own magic is a spell's outcome, not a refusal (#3943).
		{TEXT("You have successfully linked with the portal."), EAcChatKind::Magic},
		{TEXT("You cannot recall to that portal!"), EAcChatKind::Magic},
		{TEXT("You have been teleported."), EAcChatKind::Magic}};
	for (const TPair<const TCHAR*, EAcChatKind>& Line : MagicLines)
	{
		const EAcChatKind Kind = AcChatTabs::KindFor(AcTestSystem(Line.Key, 7));
		TestEqual(FString::Printf(TEXT("\"%s\""), Line.Key), FString(AcChatTabs::KeyFor(Kind)),
			FString(AcChatTabs::KeyFor(Line.Value)));
		TestTrue(FString::Printf(TEXT("\"%s\" shows in Combat, not Chat"), Line.Key),
			AcChatTabs::Selects(DefaultTabs[1].Filters, Kind) && !AcChatTabs::Selects(DefaultTabs[0].Filters, Kind));
	}
	// #3943: a portal's refusal arrives as a magic line but says why the use did nothing, so it is
	// chat.system and shows in the default Main tab, not Combat. The first two were captured live.
	const TCHAR* const PortalRefusals[] = {
		TEXT("Non-player killers may not interact with that portal!"),
		TEXT("You must complete a quest to interact with that portal."),
		TEXT("You completed the quest this portal requires too long ago!"),
		TEXT("You are not powerful enough to interact with that portal!"),
		TEXT("You are too powerful to interact with that portal!"),
		TEXT("Player killers may not interact with that portal!"),
		TEXT("You have been teleported too recently!"),
		TEXT("You must be a guest in this house to interact with that portal."),
		TEXT("You are too powerful to use this portal."), // GDLE's own words, captured live.
		TEXT("You try to enter the portal but there is no effect.")};
	for (const TCHAR* const Refusal : PortalRefusals)
	{
		const EAcChatKind Kind = AcChatTabs::KindFor(AcTestSystem(Refusal, 7));
		TestEqual(FString::Printf(TEXT("\"%s\" is a system line"), Refusal), FString(AcChatTabs::KeyFor(Kind)),
			FString(AcChatTabs::KeyFor(EAcChatKind::System)));
		TestTrue(FString::Printf(TEXT("\"%s\" shows in Main, not Combat"), Refusal),
			AcChatTabs::Selects(DefaultTabs[0].Filters, Kind) && !AcChatTabs::Selects(DefaultTabs[1].Filters, Kind));
	}
	TestTrue(TEXT("a refusal's words inside another line are not a refusal"),
		AcChatTabs::KindFor(AcTestSystem(TEXT("Ann says, \"You are too powerful to interact with that portal!\""), 7)) ==
			EAcChatKind::Magic);
	// A player's filters win: a tab that unticked System messages does not gain the refusals.
	TestFalse(TEXT("a Main tab without System messages does not show a portal refusal"),
		AcChatTabs::Selects(AcChatTabs::ToggleKind({TEXT("chat")}, EAcChatKind::System, false),
			AcChatTabs::KindFor(AcTestSystem(PortalRefusals[0], 7))));
	TestTrue(TEXT("a cast line on another type keeps its type's kind"),
		AcChatTabs::KindFor(AcTestSystem(TEXT("You cast Strength Other I on Ann."), 0x00)) == EAcChatKind::System);
	FAcUiSystemMessage ScreenSystem = AcTestSystem(TEXT("A line."), 0x00);
	ScreenSystem.bScreen = true;
	TestTrue(TEXT("a centre-screen line of any type is screen"), AcChatTabs::KindFor(ScreenSystem) == EAcChatKind::Screen);
	FAcUiSystemMessage PlainRefusal = AcTestSystem(TEXT("A line."), 0x1A);
	PlainRefusal.bScreen = false;
	TestTrue(TEXT("a 0x1A line not shown centre-screen stays chat.system"),
		AcChatTabs::KindFor(PlainRefusal) == EAcChatKind::System);
	// VTank writes AddChatTextRaw(text, 6 or 7, 1): Decal's color is a retail type for its color only, and stock
	// Decal shows the line in the main window, so it reads in the Main tab, not Combat (its /vt replies, its banner).
	for (const int32 PluginColor : {6, 7})
	{
		for (const uint32 Target : {0u, 1u, 8u})
		{
			FAcUiSystemMessage Plugin = AcTestSystem(TEXT("[VTank] Option EnableBuffing = True"), PluginColor);
			Plugin.bDecalPlugin = true;
			Plugin.DecalChatTarget = Target;
			const EAcChatKind Kind = AcChatTabs::KindFor(Plugin);
			TestTrue(FString::Printf(TEXT("a plugin's line in color %d to target %u reads in Main, not Combat"), PluginColor, Target),
				Kind == EAcChatKind::System && AcChatTabs::Selects(DefaultTabs[0].Filters, Kind) &&
				!AcChatTabs::Selects(DefaultTabs[1].Filters, Kind));
		}
	}
	// A line for a floating chat window (Decal targets 2-5: VTank's /vt log, a meta-update category that Virindi
	// Chat System routes there) shows only in that window on retail: no default tab shows it, and a tab
	// that names the window's key shows that window's lines and no other's.
	{
		const EAcChatKind Floating[] = {EAcChatKind::PluginFloating1, EAcChatKind::PluginFloating2,
			EAcChatKind::PluginFloating3, EAcChatKind::PluginFloating4};
		for (uint32 Window = 0; Window < UE_ARRAY_COUNT(Floating); ++Window)
		{
			FAcUiSystemMessage Plugin = AcTestSystem(TEXT("[VTank] Meta transitioning to state: Monitor"), 7);
			Plugin.bDecalPlugin = true;
			Plugin.DecalChatTarget = Window + 2u;
			const EAcChatKind Kind = AcChatTabs::KindFor(Plugin);
			TestTrue(FString::Printf(TEXT("a plugin's line to target %u is floating chat %u's"), Window + 2u, Window + 1u),
				Kind == Floating[Window]);
			TestFalse(FString::Printf(TEXT("no default tab shows floating chat %u"), Window + 1u),
				AcChatTabs::Selects(DefaultTabs[0].Filters, Kind) || AcChatTabs::Selects(DefaultTabs[1].Filters, Kind));
			const TArray<FString> WithWindow = AcChatTabs::ToggleKind(DefaultTabs[0].Filters, Kind, true);
			TestTrue(FString::Printf(TEXT("ticking floating chat %u shows its lines"), Window + 1u),
				AcChatTabs::Selects(WithWindow, Kind) && WithWindow.Contains(FString::Printf(TEXT("plugin.floating%u"), Window + 1u)));
			TestFalse(FString::Printf(TEXT("ticking floating chat %u shows no other window's"), Window + 1u),
				AcChatTabs::Selects(WithWindow, Floating[(Window + 1u) % UE_ARRAY_COUNT(Floating)]));
		}
		// The window's line keeps its plugin's colour in the log.
		FAcChatLog Log;
		FAcUiSystemMessage Plugin = AcTestSystem(TEXT("[VTank] Meta executing action"), 7);
		Plugin.bDecalPlugin = true;
		Plugin.DecalChatTarget = 3u;
		Log.AddSystem(Plugin);
		const FAcChatLogLine& Added = Log.GetLines().Last();
		TestTrue(TEXT("a floating chat line keeps its plugin's colour"), Added.Kind == EAcChatKind::PluginFloating2 &&
			Added.ColorKind.IsSet() && Added.ColorKind.GetValue() == EAcChatKind::Magic);
		// A tell Virindi Chat System moves to a floating window: the Decal host keeps the server's line (it is
		// player chat), and the plugin's copy goes to the window, so the Chat tab shows the tell once.
		FAcChatLog TellLog;
		TellLog.AddSystem(AcTestSystem(TEXT("Example tells you, \"hi\""), 3));
		FAcUiSystemMessage TellCopy = AcTestSystem(TEXT("Example tells you, \"hi\""), 3);
		TellCopy.bDecalPlugin = true;
		TellCopy.DecalChatTarget = 2u;
		TellLog.AddSystem(TellCopy);
		int32 ChatTabTells = 0;
		for (const FAcChatLogLine& Line : TellLog.GetLines())
		{
			ChatTabTells += AcChatTabs::Selects(DefaultTabs[0].Filters, Line.Kind) ? 1 : 0;
		}
		TestEqual(TEXT("the Chat tab shows a tell a plugin moved to a floating window once"), ChatTabTells, 1);
		TestTrue(TEXT("the tell reads as a tell"), TellLog.GetLines().Num() == 2 &&
			TellLog.GetLines()[0].Kind == EAcChatKind::Tell);
	}
	{
		// In the log, a plugin's line keeps its color's colour: 7 the magic kind's, 6 incoming combat's.
		FAcChatLog Log;
		for (const TPair<int32, EAcChatKind>& Pair :
			{TPair<int32, EAcChatKind>(7, EAcChatKind::Magic), TPair<int32, EAcChatKind>(6, EAcChatKind::CombatIncoming)})
		{
			FAcUiSystemMessage Plugin = AcTestSystem(TEXT("[VTank] Option EnableBuffing = True"), Pair.Key);
			Plugin.bDecalPlugin = true;
			Plugin.DecalChatTarget = 1;
			Log.AddSystem(Plugin);
			const FAcChatLogLine& Added = Log.GetLines().Last();
			TestTrue(FString::Printf(TEXT("a plugin's line in color %d is a chat line in its color's colour"), Pair.Key),
				Added.Kind == EAcChatKind::System && Added.ColorKind.IsSet() && Added.ColorKind.GetValue() == Pair.Value);
		}
		Log.AddSystem(AcTestSystem(TEXT("You cast Strength Self I."), 7));
		TestFalse(TEXT("a server line's colour is its kind's"), Log.GetLines().Last().ColorKind.IsSet());
	}
	TestTrue(TEXT("the server's own magic line keeps its type's tab"),
		AcChatTabs::KindFor(AcTestSystem(TEXT("[VTank] Option EnableBuffing = True"), 7)) == EAcChatKind::Magic);
	FAcUiSystemMessage PluginStatus = AcTestSystem(TEXT("Buffing"), 0x1A);
	PluginStatus.bDecalPlugin = true;
	PluginStatus.bScreen = true;
	TestTrue(TEXT("a plugin's status line stays centre-screen"), AcChatTabs::KindFor(PluginStatus) == EAcChatKind::Screen);
	TestTrue(TEXT("speech"), AcChatTabs::KindFor(AcTestSpeech(TEXT("Ann"), TEXT("hi"))) == EAcChatKind::Speech);
	TestTrue(TEXT("a tell"), AcChatTabs::KindFor(AcTestSpeech(TEXT("Ann"), TEXT("hi"), true)) == EAcChatKind::Tell);
	TestTrue(TEXT("spell words said aloud, by no one known to be you"),
		AcChatTabs::KindFor(AcTestSpeech(TEXT("Ann"), TEXT("Zojak Malar"), false, 0x11)) == EAcChatKind::SpellcastingOthers);
	TestTrue(TEXT("an emote said aloud"),
		AcChatTabs::KindFor(AcTestSpeech(TEXT("Ann"), TEXT("waves"), false, 0x0C)) == EAcChatKind::Emote);
	FAcUiCombatHit Prose = AcTestHit(false, 0);
	Prose.bText = true;
	Prose.Text = TEXT("The Drudge Skulker bashes you!");
	TestTrue(TEXT("prose follows its direction"), AcChatTabs::KindFor(Prose) == EAcChatKind::CombatIncoming);
	TestTrue(TEXT("your hit is outgoing"), AcChatTabs::KindFor(AcTestHit(true, 5)) == EAcChatKind::CombatOutgoing);

	// Toggling: a group expands into the kinds still on, and collapses when all are on again.
	const TArray<FString> NoSystem = AcChatTabs::ToggleKind({TEXT("chat")}, EAcChatKind::System, false);
	TestEqual(TEXT("unticking System messages expands the chat group"), NoSystem,
		TArray<FString>{TEXT("chat.speech"), TEXT("chat.tell"), TEXT("chat.emote"),
			TEXT("chat.spellcasting.others"), TEXT("chat.fellowship"), TEXT("chat.allegiance"), TEXT("chat.general"),
			TEXT("chat.trade"), TEXT("chat.lfg"), TEXT("chat.roleplay"), TEXT("chat.society"), TEXT("chat.channel"),
			TEXT("chat.appraisal"), TEXT("chat.help"), TEXT("chat.spellcasting.mine")});
	TestTrue(TEXT("and still shows the new kinds"), AcChatTabs::Selects(NoSystem, EAcChatKind::General));
	TestEqual(TEXT("ticking it again collapses to chat"), AcChatTabs::ToggleKind(NoSystem, EAcChatKind::System, true),
		TArray<FString>{TEXT("chat")});
	TestEqual(TEXT("ticking Magic on Chat (#2656) keeps chat and adds its key"),
		AcChatTabs::ToggleKind({TEXT("chat")}, EAcChatKind::Magic, true), (TArray<FString>{TEXT("chat"), TEXT("chat.magic")}));
	TestEqual(TEXT("three chat kinds on stay as three keys"),
		AcChatTabs::ToggleKind({TEXT("chat.tell"), TEXT("chat.speech")}, EAcChatKind::System, true),
		TArray<FString>{TEXT("chat.speech"), TEXT("chat.tell"), TEXT("chat.system")});
	TestEqual(TEXT("every combat kind on collapses to combat"),
		AcChatTabs::ToggleKind({TEXT("chat.magic"), TEXT("combat.outgoing"), TEXT("combat.spells")}, EAcChatKind::CombatIncoming, true),
		TArray<FString>{TEXT("combat")});
	TestEqual(TEXT("unticking your spells keeps magic and the attacks as keys"),
		AcChatTabs::ToggleKind({TEXT("combat")}, EAcChatKind::CombatSpells, false),
		(TArray<FString>{TEXT("chat.magic"), TEXT("combat.outgoing"), TEXT("combat.incoming")}));
	TestEqual(TEXT("unticking Magic on Combat keeps the rest of the group"),
		AcChatTabs::ToggleKind({TEXT("combat")}, EAcChatKind::Magic, false),
		(TArray<FString>{TEXT("combat.outgoing"), TEXT("combat.incoming"), TEXT("combat.spells")}));
	TestEqual(TEXT("unknown keys are kept, once, after the known ones"),
		AcChatTabs::ToggleKind({TEXT("mod.whisper"), TEXT("chat.tell"), TEXT("MOD.whisper")}, EAcChatKind::Speech, true),
		TArray<FString>{TEXT("chat.speech"), TEXT("chat.tell"), TEXT("mod.whisper")});
	TestEqual(TEXT("a repeated key counts once, and turning it off removes it"),
		AcChatTabs::ToggleKind({TEXT("chat.tell"), TEXT("chat.tell")}, EAcChatKind::Tell, false), TArray<FString>());
	// screen is in no group: it is its own key, after the groups, and a group never takes it in.
	const TArray<FString> WithScreen = AcChatTabs::ToggleKind({TEXT("chat")}, EAcChatKind::Screen, true);
	TestEqual(TEXT("ticking Center-screen messages on Chat keeps chat and adds screen"), WithScreen,
		TArray<FString>{TEXT("chat"), TEXT("screen")});
	TestEqual(TEXT("and unticking it takes it away"), AcChatTabs::ToggleKind(WithScreen, EAcChatKind::Screen, false),
		TArray<FString>{TEXT("chat")});
	TestEqual(TEXT("unticking System messages keeps screen"), AcChatTabs::ToggleKind(WithScreen, EAcChatKind::System, false).Last(),
		FString(TEXT("screen")));
	TestEqual(TEXT("screen alone"), AcChatTabs::ToggleKind({}, EAcChatKind::Screen, true), TArray<FString>{TEXT("screen")});
	// Review 14 (C10): the filter menu spells it the American way; the saved key stays screen.
	TestEqual(TEXT("the filter reads Center-screen messages"), AcChatTabs::LabelFor(EAcChatKind::Screen).ToString(),
		FString(TEXT("Center-Screen Messages")));
	TestEqual(TEXT("its key is still screen"), FString(AcChatTabs::KeyFor(EAcChatKind::Screen)), FString(TEXT("screen")));
	TestFalse(TEXT("a screen-only tab shows no chat (no entry)"), AcChatTabs::SelectsAnyChat({TEXT("screen")}));
	const TArray<FString> Unchanged{TEXT("CHAT"), TEXT("chat.tell")};
	TestEqual(TEXT("a kind already on leaves the filters as they are"),
		AcChatTabs::ToggleKind(Unchanged, EAcChatKind::Tell, true), Unchanged);

	// The defaults: what a Chat entry with no tab list reads as.
	const TArray<FAcLayoutChatTab> Defaults = AcChatTabs::Defaults();
	FString Error;
	TestTrue(TEXT("the defaults are a valid list"), AcLayoutProfileFormat::AreChatTabsValid(Defaults, Error));
	TestTrue(TEXT("Main \"Chat\" [chat], then Combat \"Combat\" [combat]"), Defaults.Num() == 2 &&
		Defaults[0].Id == TEXT("Main") && Defaults[0].Name == TEXT("Chat") &&
		Defaults[0].Filters == TArray<FString>{TEXT("chat")} && Defaults[1].Id == TEXT("Combat") &&
		Defaults[1].Name == TEXT("Combat") && Defaults[1].Filters == TArray<FString>{TEXT("combat")});
	TestTrue(TEXT("the default Combat tab shows magic (#2656)"), AcChatTabs::Selects(Defaults[1].Filters,
		EAcChatKind::Magic) && !AcChatTabs::Selects(Defaults[0].Filters, EAcChatKind::Magic));
	// A player's filters win: a tab that names chat.magic (a Chat tab with a kind unticked lists every kind
	// still on) keeps the magic lines; a Combat tab narrowed to the attacks does not gain them.
	const TArray<FString> CustomChat = AcChatTabs::ToggleKind(
		{TEXT("chat.speech"), TEXT("chat.tell"), TEXT("chat.magic")}, EAcChatKind::Trade, true);
	TestTrue(TEXT("a saved tab naming chat.magic still shows magic"), AcChatTabs::Selects(CustomChat, EAcChatKind::Magic));
	TestFalse(TEXT("a Combat tab narrowed to the attacks does not"),
		AcChatTabs::Selects({TEXT("combat.outgoing"), TEXT("combat.incoming")}, EAcChatKind::Magic));
	for (const EAcChatKind Kind : AcChatTabs::AllKinds())
	{
		// The default Chat tab shows every chat kind, the Combat tab the combat ones; no default tab shows
		// screen (retail's chat never repeated its centre-screen lines, review C9-2) or a plugin's floating chat window.
		TestEqual(FString::Printf(TEXT("default tabs showing %s"), AcChatTabs::KeyFor(Kind)),
			static_cast<int32>(AcChatTabs::Selects(Defaults[0].Filters, Kind)) +
				static_cast<int32>(AcChatTabs::Selects(Defaults[1].Filters, Kind)),
			AcTestIsChatKind(Kind) || AcTestIsCombatKind(Kind) ? 1 : 0);
	}
	TestTrue(TEXT("a General-only tab shows chat"), AcChatTabs::SelectsAnyChat({TEXT("chat.general")}));
	TestFalse(TEXT("a combat tab does not"), AcChatTabs::SelectsAnyChat({TEXT("combat")}));
	return true;
}

static FAcUiChatMessage AcTestSpellWords(const TCHAR* Sender, int64 SenderIid)
{
	FAcUiChatMessage Message = AcTestSpeech(Sender, TEXT("Malar Zhapaj"), false, 0x11);
	Message.SenderIid = SenderIid;
	return Message;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatSpellWordsTest,
	"Mattekar.UI.Chat.SpellWords",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatSpellWordsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// #2676: spell words (0x11) split by speaker: the player's own (chat.spellcasting.mine) and other casters'
	// (chat.spellcasting.others). The speaker is the player by object id, else by name.
	FAcChatSelf Self;
	Self.Iid = 0x50000014u;
	Self.Name = TEXT("+Rethree");
	const EAcChatKind Mine = EAcChatKind::SpellcastingMine;
	const EAcChatKind Others = EAcChatKind::SpellcastingOthers;
	TestTrue(TEXT("your words, by id"), AcChatTabs::KindFor(AcTestSpellWords(TEXT("+Rethree"), 0x50000014), Self) == Mine);
	TestTrue(TEXT("the id wins over a matching name"),
		AcChatTabs::KindFor(AcTestSpellWords(TEXT("+Rethree"), 0x50000099), Self) == Others);
	TestTrue(TEXT("another caster's, by id"), AcChatTabs::KindFor(AcTestSpellWords(TEXT("Ann"), 0x50000099), Self) == Others);
	TestTrue(TEXT("no id: your name, ignoring case"),
		AcChatTabs::KindFor(AcTestSpellWords(TEXT("+rethree"), 0), Self) == Mine);
	TestTrue(TEXT("no id: another name"), AcChatTabs::KindFor(AcTestSpellWords(TEXT("Ann"), 0), Self) == Others);
	FAcChatSelf IdOnly;
	IdOnly.Iid = Self.Iid;
	TestTrue(TEXT("your id without your name yet"),
		AcChatTabs::KindFor(AcTestSpellWords(TEXT("+Rethree"), 0x50000014), IdOnly) == Mine);
	TestTrue(TEXT("nothing known about you: others'"),
		AcChatTabs::KindFor(AcTestSpellWords(TEXT("+Rethree"), 0x50000014)) == Others);
	TestTrue(TEXT("speech is still speech"),
		AcChatTabs::KindFor(AcTestSpeech(TEXT("+Rethree"), TEXT("hail")), Self) == EAcChatKind::Speech);
	// A line of spell words is yours only when it names you as its speaker.
	FAcUiSystemMessage Line = AcTestSystem(TEXT("+Rethree says, \"Malar Zhapaj\""), 0x11);
	TestTrue(TEXT("a line naming no speaker is others'"), AcChatTabs::KindFor(Line, Self) == Others);
	Line.SpeakerStart = 0;
	Line.SpeakerLength = 8;
	Line.SpeakerName = TEXT("+Rethree");
	Line.SpeakerIid = 0x50000014;
	TestTrue(TEXT("a line whose speaker is you is yours"), AcChatTabs::KindFor(Line, Self) == Mine);

	// Both are chat kinds: the default Chat tab shows both, as it showed spell words before.
	const TArray<FAcLayoutChatTab> Defaults = AcChatTabs::Defaults();
	TestTrue(TEXT("the default Chat tab shows both"),
		AcChatTabs::Selects(Defaults[0].Filters, Mine) && AcChatTabs::Selects(Defaults[0].Filters, Others));
	TestTrue(TEXT("the Combat tab neither"),
		!AcChatTabs::Selects(Defaults[1].Filters, Mine) && !AcChatTabs::Selects(Defaults[1].Filters, Others));
	const TArray<FString> HideMine = AcChatTabs::ToggleKind(Defaults[0].Filters, Mine, false);
	TestTrue(TEXT("Chat with yours hidden shows others'"),
		!AcChatTabs::Selects(HideMine, Mine) && AcChatTabs::Selects(HideMine, Others));
	TestEqual(TEXT("and ticking yours again collapses to chat"), AcChatTabs::ToggleKind(HideMine, Mine, true),
		TArray<FString>{TEXT("chat")});

	// A tab saved before the split names chat.spellcasting: it still selects both, and editing it writes the
	// new keys in its place.
	const TArray<FString> Saved{TEXT("chat.speech"), TEXT("Chat.Spellcasting")};
	TestTrue(TEXT("the legacy key selects yours"), AcChatTabs::Selects(Saved, Mine));
	TestTrue(TEXT("and others'"), AcChatTabs::Selects(Saved, Others));
	TestFalse(TEXT("and nothing else"), AcChatTabs::Selects(Saved, EAcChatKind::Emote));
	TestEqual(TEXT("unticking yours writes others' key"), AcChatTabs::ToggleKind(Saved, Mine, false),
		(TArray<FString>{TEXT("chat.speech"), TEXT("chat.spellcasting.others")}));
	TestEqual(TEXT("unticking others' writes yours"), AcChatTabs::ToggleKind(Saved, Others, false),
		(TArray<FString>{TEXT("chat.speech"), TEXT("chat.spellcasting.mine")}));
	TestEqual(TEXT("another edit writes both"), AcChatTabs::ToggleKind(Saved, EAcChatKind::Tell, true),
		(TArray<FString>{TEXT("chat.speech"), TEXT("chat.tell"), TEXT("chat.spellcasting.others"),
			TEXT("chat.spellcasting.mine")}));

	// The saved profile itself: its filters are read as written and show both kinds' lines.
	const FString Json = TEXT("{\"schema\":\"mattekar.ui.layout\",\"version\":1,\"panels\":{\"Chat\":{\"tabs\":[")
		TEXT("{\"id\":\"Main\",\"name\":\"Chat\",\"filters\":[\"chat.speech\",\"chat.spellcasting\"]}]}}}");
	const FTCHARToUTF8 Utf8(*Json);
	FAcLayoutDocument Document;
	FString Error;
	const bool bParsed = AcLayoutProfileFormat::Parse(
		TArrayView<const uint8>(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length()), Document, Error);
	const FAcLayoutEntry* Chat = bParsed ? Document.Panels.Find(TEXT("Chat")) : nullptr;
	if (!TestTrue(FString::Printf(TEXT("the saved profile loads (%s)"), *Error), Chat != nullptr && Chat->ChatTabs.Num() == 1))
	{
		return false;
	}
	FAcChatLog Log;
	Log.SetSelf(Self);
	Log.AddChat(AcTestSpellWords(TEXT("+Rethree"), 0x50000014));
	Log.AddChat(AcTestSpellWords(TEXT("Ann"), 0x50000099));
	Log.AddChat(AcTestSpeech(TEXT("Ann"), TEXT("hail")));
	TestTrue(TEXT("the log keeps each line's kind"), Log.GetLines().Num() == 3 && Log.GetLines()[0].Kind == Mine &&
		Log.GetLines()[1].Kind == Others);
	TestEqual(TEXT("the saved tab shows every line it showed"), Log.Select(Chat->ChatTabs[0].Filters),
		(TArray<FString>{TEXT("+Rethree: Malar Zhapaj"), TEXT("Ann: Malar Zhapaj"), TEXT("Ann: hail")}));
	TestEqual(TEXT("with yours hidden, others' still show"),
		Log.Select(AcChatTabs::ToggleKind(Chat->ChatTabs[0].Filters, Mine, false)),
		(TArray<FString>{TEXT("Ann: Malar Zhapaj"), TEXT("Ann: hail")}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatTabIdsTest,
	"Mattekar.UI.Chat.TabIds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatTabIdsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FRandomStream Expected(1234);
	const FString First = FString::Printf(TEXT("t%08x"), Expected.GetUnsignedInt());
	const FString Second = FString::Printf(TEXT("t%08x"), Expected.GetUnsignedInt());
	FRandomStream Random(1234);
	TArray<FString> Asked;
	const FString Id = AcChatTabs::MakeTabId(Random, [&Asked, &First](const FString& Candidate)
	{
		Asked.Add(Candidate);
		return Candidate.Equals(First, ESearchCase::IgnoreCase);
	});
	TestEqual(TEXT("a taken id is tried again"), Asked, TArray<FString>{First, Second});
	TestEqual(TEXT("the next free one is used"), Id, Second);
	TestTrue(TEXT("t and 8 hex digits, a valid tab id"), Id.Len() == 9 && Id[0] == TEXT('t') &&
		AcLayoutProfileFormat::IsValidChatTabId(Id));
	TestTrue(TEXT("nothing when every try is taken"),
		AcChatTabs::MakeTabId(Random, [](const FString&) { return true; }).IsEmpty());

	FString Name;
	TestTrue(TEXT("a name is trimmed"), AcChatTabs::NormalizeName(TEXT("  Tells  "), Name) && Name == TEXT("Tells"));
	TestTrue(TEXT("24 characters fit"), AcChatTabs::NormalizeName(FString::ChrN(24, TEXT('a')), Name));
	TestFalse(TEXT("25 do not"), AcChatTabs::NormalizeName(FString::ChrN(25, TEXT('a')), Name));
	TestFalse(TEXT("a blank name is refused"), AcChatTabs::NormalizeName(TEXT("   "), Name));
	TestFalse(TEXT("an empty one too"), AcChatTabs::NormalizeName(FString(), Name));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatLogTest,
	"Mattekar.UI.Chat.Log",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatLogTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// Each kind keeps its newest 100 lines: a busy kind never pushes a quiet one out.
	FAcChatLog Log;
	Log.AddSystem(AcTestSystem(TEXT("You cast Strength Self I."), 7));
	for (int32 Index = 0; Index < 150; ++Index)
	{
		Log.AddChat(AcTestSpeech(TEXT("Ann"), *FString::Printf(TEXT("#%d"), Index)));
	}
	Log.AddCombat(AcTestHit(true, 12));
	TestEqual(TEXT("100 speech lines, the magic line and the hit"), Log.GetLines().Num(), 102);
	TestTrue(TEXT("the magic line is still the oldest"), Log.GetLines()[0].Kind == EAcChatKind::Magic);
	TestEqual(TEXT("the oldest speech kept is #50"), Log.GetLines()[1].Line, FString(TEXT("Ann: #50")));
	const TArray<FString> ChatView = Log.Select({AcChatTabs::ChatGroupKey});
	TestTrue(TEXT("a view shows its newest 100 lines, oldest first"), ChatView.Num() == FAcChatLog::MaxViewLines &&
		ChatView[0] == TEXT("Ann: #50") && ChatView.Last() == TEXT("Ann: #149"));
	TestEqual(TEXT("the magic line shows where fewer lines are selected"),
		Log.Select({TEXT("chat.magic"), TEXT("combat")}),
		TArray<FString>{TEXT("You cast Strength Self I."), TEXT("You hit Drudge Skulker for 12 bludgeoning damage.")});

	// v110 (#2097): a hit's attack conditions put retail's words ahead of it in retail's order (critical,
	// overpower, sneak attack, recklessness; "Reckless!" on you), and critical protection adds retail's
	// sentence after it.
	FAcUiCombatHit Sneak = AcTestHit(true, 1);
	Sneak.AttackConditions = 0x4 | 0x2;
	TestEqual(TEXT("an outgoing sneak attack with recklessness"), FAcChatLog::FormatCombat(Sneak),
		FString(TEXT("Sneak Attack! Recklessness! You hit Drudge Skulker for 1 bludgeoning damage.")));
	FAcUiCombatHit Crushing = AcTestHit(false, 30);
	Crushing.bCritical = true;
	Crushing.AttackConditions = 0x8 | 0x4 | 0x2;
	TestEqual(TEXT("an incoming hit with every word"), FAcChatLog::FormatCombat(Crushing),
		FString(TEXT("Critical hit! Overpower! Sneak Attack! Reckless! Drudge Skulker hits you for 30 bludgeoning damage.")));
	FAcUiCombatHit Avoided = AcTestHit(true, 5);
	Avoided.AttackConditions = 0x1;
	TestEqual(TEXT("the target's critical protection"), FAcChatLog::FormatCombat(Avoided),
		FString(TEXT("You hit Drudge Skulker for 5 bludgeoning damage. Your target's Critical Protection augmentation "
			"allows them to avoid your critical hit!")));
	Avoided.bOutgoing = false;
	TestEqual(TEXT("your critical protection"), FAcChatLog::FormatCombat(Avoided),
		FString(TEXT("Drudge Skulker hits you for 5 bludgeoning damage. Your Critical Protection augmentation allows "
			"you to avoid a critical hit!")));
	FAcUiCombatHit Critical = AcTestHit(true, 9);
	Critical.bCritical = true;
	TestEqual(TEXT("a critical hit reads as retail's"), FAcChatLog::FormatCombat(Critical),
		FString(TEXT("Critical hit! You hit Drudge Skulker for 9 bludgeoning damage.")));
	Critical.Text = TEXT("You bash Drudge Skulker for 9 points of bludgeoning damage!");
	Critical.AttackConditions = 0x8 | 0x4 | 0x2;
	TestEqual(TEXT("Outgoing structured weapon text puts retail conditions ahead of the sentence"),
		FAcChatLog::FormatCombat(Critical), FString(TEXT("Critical hit!  Overpower! Sneak Attack! Recklessness! "
			"You bash Drudge Skulker for 9 points of bludgeoning damage!")));
	Crushing.Text = TEXT("Drudge Skulker crushes your foot for 30 points of bludgeoning damage!");
	TestEqual(TEXT("Incoming structured weapon text keeps its location and condition order"),
		FAcChatLog::FormatCombat(Crushing), FString(TEXT("Critical hit! Overpower! Sneak Attack! Reckless! "
			"Drudge Skulker crushes your foot for 30 points of bludgeoning damage!")));
	Avoided.Text = TEXT("Drudge Skulker bashes your chest for 5 points of bludgeoning damage!");
	TestEqual(TEXT("Structured weapon text retains critical protection"),
		FAcChatLog::FormatCombat(Avoided), FString(TEXT("Drudge Skulker bashes your chest for 5 points of "
			"bludgeoning damage! Your Critical Protection augmentation allows you to avoid a critical hit!")));

	// v126 (#2376): a stamina or mana drain names its vital, as retail's drain line does.
	FAcUiCombatHit Drain = AcTestHit(true, 12);
	Drain.Vital = EAcUiVital::Stamina;
	TestEqual(TEXT("your stamina drain"), FAcChatLog::FormatCombat(Drain),
		FString(TEXT("You drain 12 points of stamina from Drudge Skulker.")));
	Drain.bOutgoing = false;
	Drain.Vital = EAcUiVital::Mana;
	TestEqual(TEXT("a mana drain on you"), FAcChatLog::FormatCombat(Drain),
		FString(TEXT("Drudge Skulker drains 12 points of your mana.")));

	// #2174: an evasion reads as retail's line in each direction (re/offsets/chat.md); a resisted spell carries
	// retail's own line as prose.
	FAcUiCombatHit Evaded = AcTestHit(false, 0);
	Evaded.bEvasion = true;
	TestEqual(TEXT("an attack you evade"), FAcChatLog::FormatCombat(Evaded), FString(TEXT("You evaded Drudge Skulker!")));
	Evaded.bOutgoing = true;
	TestEqual(TEXT("your attack it evades"), FAcChatLog::FormatCombat(Evaded),
		FString(TEXT("Drudge Skulker evaded your attack.")));
	FAcUiCombatHit Resisted;
	Resisted.bEvasion = true;
	Resisted.bText = true;
	Resisted.Text = TEXT("You resist the spell cast by Mosswart Shaman");
	TestEqual(TEXT("a resisted spell reads as retail's line"), FAcChatLog::FormatCombat(Resisted),
		FString(TEXT("You resist the spell cast by Mosswart Shaman")));
	TestTrue(TEXT("a resisted spell is incoming"), AcChatTabs::KindFor(Resisted) == EAcChatKind::CombatIncoming);

	// The domain feeds it from the model's three events, in arrival order, and clears it on bridge loss.
	UAcUiModel* Model = NewObject<UAcUiModel>();
	UAcChatDomain* Domain = NewObject<UAcChatDomain>();
	Domain->BindUiModel(Model);
	ON_SCOPE_EXIT { Domain->BindUiModel(nullptr); };
	TArray<EAcChatKind> Announced;
	Domain->OnChatLine().AddLambda([&Announced](const FAcChatLogLine& Line) { Announced.Add(Line.Kind); });
	Model->OnChatMessage.Broadcast(AcTestSpeech(TEXT("Ann"), TEXT("hail")));
	Model->OnCombatHit.Broadcast(AcTestHit(false, 3));
	Model->OnSystemMessage.Broadcast(AcTestSystem(TEXT("Re is already at full health!"), 0x1A));
	Model->OnSystemMessage.Broadcast(AcTestSystem(TEXT(""), 0));
	Model->OnChatMessage.Broadcast(AcTestSpeech(TEXT("Bo"), TEXT("psst"), true));
	Model->OnSystemMessage.Broadcast(AcTestSystem(TEXT("Your spell fizzled."), 7));
	Model->OnCombatHit.Broadcast(AcTestHit(true, 9));
	const TArray<EAcChatKind> ExpectedKinds{EAcChatKind::Speech, EAcChatKind::CombatIncoming, EAcChatKind::Screen,
		EAcChatKind::Tell, EAcChatKind::Magic, EAcChatKind::CombatOutgoing};
	TestTrue(TEXT("each line is announced once, in arrival order (the empty one never)"), Announced == ExpectedKinds);
	TArray<FString> Lines;
	for (const FAcChatLogLine& Line : Domain->GetChatLog().GetLines())
	{
		Lines.Add(Line.Line);
	}
	TestEqual(TEXT("the log holds them as shown, in arrival order"), Lines, TArray<FString>{TEXT("Ann: hail"),
		TEXT("Drudge Skulker hits you for 3 bludgeoning damage."), TEXT("Re is already at full health!"),
		TEXT("Bo: psst"), TEXT("Your spell fizzled."), TEXT("You hit Drudge Skulker for 9 bludgeoning damage.")});

	// The windows read the log: the Chat window its selected tab's lines, a detached tab's window its own.
	if (FApp::CanEverRender())
	{
		FHudLayoutTestViewport Viewport;
		UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();
		Domain->BindForTesting(Viewport.World, Manager);
		Domain->EnsureWindowsForTesting();
		ON_SCOPE_EXIT { Domain->OnBridgeLost(); };
		UAcChatWidget* Chat = Domain->GetPrimaryWindow();
		const FVector2D Drop(600.0, 300.0);
		Domain->DetachTab(AcChatTabs::CombatTabId, &Drop);
		UAcChatWidget* Combat = Domain->FindTabWindow(AcChatTabs::CombatTabId);
		if (!TestNotNull(TEXT("Chat created"), Chat) || !TestNotNull(TEXT("Combat created"), Combat))
		{
			return false;
		}
		TestEqual(TEXT("the chat view shows the log's chat lines"), Chat->GetShownLogText(),
			FString(TEXT("[Ann]: hail\n[Bo]: psst")));
		TestEqual(TEXT("a combat window shows the log's combat and magic lines (#2656)"), Combat->GetShownLogText(),
			FString(TEXT("Drudge Skulker hits you for 3 bludgeoning damage.\nYour spell fizzled.\n"
				"You hit Drudge Skulker for 9 bludgeoning damage.")));
		Model->OnCombatHit.Broadcast(AcTestHit(false, 4));
		Model->OnSystemMessage.Broadcast(AcTestSystem(TEXT("You feel better."), 0));
		TestEqual(TEXT("a detached tab counts nothing unread"), Domain->GetUnreadCount(AcChatTabs::CombatTabId), 0);
		TestTrue(TEXT("a system line shows in the chat view"),
			Chat->GetShownLogText().EndsWith(TEXT("\nYou feel better.")));
		TestTrue(TEXT("and never in the combat window"),
			Combat->GetShownLogText().EndsWith(TEXT("for 4 bludgeoning damage.")));

		// v109 (#2023, #2024): a 2000-character server line and a 1500-character tell show whole, each as
		// one line; a combat line no combat record carries shows in the combat window, never in Chat.
		const FString LongSystem = FString::ChrN(2000, TEXT('s'));
		const FString LongTell = FString::ChrN(1500, TEXT('t'));
		Model->OnSystemMessage.Broadcast(AcTestSystem(*LongSystem, 0));
		Model->OnChatMessage.Broadcast(AcTestSpeech(TEXT("Bo"), *LongTell, true));
		Model->OnSystemMessage.Broadcast(AcTestSystem(TEXT("You bleed for 3 points of damage."), 0x16));
		Model->OnSystemMessage.Broadcast(AcTestSystem(TEXT("You fell and took 12 points of damage."), 0x06));
		TestTrue(TEXT("the long lines show whole in the chat view"),
			Chat->GetShownLogText().EndsWith(LongSystem + TEXT("\n[Bo]: ") + LongTell));
		TestTrue(TEXT("the combat lines show in the combat window"),
			Combat->GetShownLogText().EndsWith(TEXT("for 4 bludgeoning damage.\nYou bleed for 3 points of damage.\n"
				"You fell and took 12 points of damage.")));
	}
	else
	{
		AddWarning(TEXT("No renderer: the view checks are skipped"));
	}

	Domain->OnBridgeLost();
	TestTrue(TEXT("a lost bridge clears the log"), Domain->GetChatLog().GetLines().IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatSelfTellTest,
	"Mattekar.UI.Chat.SelfTell", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatSelfTellTest::RunTest(const FString& Parameters)
{
	FAcChatLog Log;
	FAcUiChatMessage Tell;
	Tell.bDirect = true;
	Tell.ChatType = 3;
	Tell.Text = TEXT("hi");
	Tell.SenderName = TEXT("+Example");
	Tell.SenderIid = 0x50000080u;
	Tell.TargetIid = Tell.SenderIid;
	Log.AddChat(Tell);

	const FAcChatLogLine& Thought = Log.GetLines().Last();
	TestEqual(TEXT("Remastered prints the self-tell as a thought"), Thought.Line, FString(TEXT("You think, \"hi\"")));
	TestEqual(TEXT("Original View prints the same thought"), Thought.RetailText, Thought.Line);
	TestTrue(TEXT("The thought has the tell kind and no sender link"),
		Thought.Kind == EAcChatKind::Tell && !Thought.HasSpeaker() && Thought.RetailNameLength == 0);

	Tell.TargetIid = 0x50000081u;
	Log.AddChat(Tell);
	TestEqual(TEXT("A tell from another character keeps its retail text"), Log.GetLines().Last().RetailText,
		FString(TEXT("+Example tells you, \"hi\"")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatEntryLimitTest,
	"Mattekar.UI.Chat.EntryLimit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatEntryLimitTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// #2096 (v110): the command SendChat builds must fit the bridge's 2048-byte channel with its NUL, so
	// 2047 UTF-8 bytes, "/say " counted.
	TestEqual(TEXT("plain text is said"), UAcUiModel::MakeChatCommand(TEXT("  hail  ")), FString(TEXT("/say hail")));
	TestEqual(TEXT("a slash command passes through"), UAcUiModel::MakeChatCommand(TEXT("/general hi")),
		FString(TEXT("/general hi")));
	TestEqual(TEXT("an at command passes through to chat dispatch"), UAcUiModel::MakeChatCommand(TEXT(" @create 7 ")),
		FString(TEXT("@create 7")));
	TestTrue(TEXT("nothing to send fits"), UAcUiModel::ChatCommandFits(TEXT("   ")));
	const FString SayAtCap = FString::ChrN(2047 - 5, TEXT('a'));
	TestTrue(TEXT("speech at the cap fits with its /say"), UAcUiModel::ChatCommandFits(SayAtCap));
	TestFalse(TEXT("one more character does not"), UAcUiModel::ChatCommandFits(SayAtCap + TEXT("a")));
	const FString SlashAtCap = TEXT("/general ") + FString::ChrN(2047 - 9, TEXT('b'));
	TestTrue(TEXT("a slash command at the cap fits"), UAcUiModel::ChatCommandFits(SlashAtCap));
	TestFalse(TEXT("one more does not"), UAcUiModel::ChatCommandFits(SlashAtCap + TEXT("b")));
	// Multibyte characters count their UTF-8 bytes: a three-byte euro sign straddling the cap does not fit.
	const FString Euro(TEXT("\u20AC"));
	const FString NearCap = FString::ChrN(2047 - 5 - 2, TEXT('c'));
	TestFalse(TEXT("a multibyte character straddling the cap"), UAcUiModel::ChatCommandFits(NearCap + Euro));
	TestTrue(TEXT("one that ends at the cap"), UAcUiModel::ChatCommandFits(FString::ChrN(2047 - 5 - 3, TEXT('c')) + Euro));

	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the entry checks are skipped"));
		return true;
	}
	// The entry refuses an edit or paste that would pass the cap whole, keeping the last draft that fit.
	FHudLayoutTestViewport Viewport;
	UAcUiModel* Model = NewObject<UAcUiModel>();
	UAcChatDomain* Domain = NewObject<UAcChatDomain>();
	Domain->BindUiModel(Model);
	UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();
	Domain->BindForTesting(Viewport.World, Manager);
	Domain->EnsureWindowsForTesting();
	ON_SCOPE_EXIT
	{
		Domain->OnBridgeLost();
		Domain->BindUiModel(nullptr);
	};
	UAcChatWidget* Chat = Domain->GetPrimaryWindow();
	UEditableTextBox* Entry = Chat != nullptr
		? Cast<UEditableTextBox>(Chat->WidgetTree->FindWidget(TEXT("ChatEntry"))) : nullptr;
	if (!TestNotNull(TEXT("the chat entry"), Entry))
	{
		return false;
	}
	// An edit as Slate reports one: the field's text changes, then OnTextChanged fires with it.
	auto Edit = [Entry](const FString& Value)
	{
		const FText Text = FText::FromString(Value);
		Entry->SetText(Text);
		Entry->OnTextChanged.Broadcast(Text);
	};
	Edit(SayAtCap);
	TestEqual(TEXT("a draft at the cap is kept"), Entry->GetText().ToString(), SayAtCap);
	Edit(SayAtCap + TEXT("d"));
	TestEqual(TEXT("typing past the cap is refused"), Entry->GetText().ToString(), SayAtCap);
	const FString Short(TEXT("hello"));
	Edit(Short);
	Edit(Short + FString::ChrN(3000, TEXT('e')));
	TestEqual(TEXT("a paste past the cap pastes nothing"), Entry->GetText().ToString(), Short);
	return true;
}

// A game line's line feeds at either end are retail's line ends, never lines of their own (the soak on #5022): the
// log keeps the words between them, with a speaker's span moved to match, and drops a line of line feeds alone.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatLogLineFeedsTest,
	"Mattekar.UI.Chat.LogLineFeeds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatLogLineFeedsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FAcChatLog Log;
	FAcUiSystemMessage Notice;
	Notice.Text = TEXT("You are now listening to the General channel.\n");
	Notice.ChatType = 0x00;
	TestTrue(TEXT("a notice is added"), Log.AddSystem(Notice));
	TestEqual(TEXT("without its closing line feed"), Log.GetLines().Last().Line,
		FString(TEXT("You are now listening to the General channel.")));

	FAcUiSystemMessage Room;
	Room.Text = TEXT("\n[General] +Rethree says, \"a\nb\"\n\n");
	Room.ChatType = 0x1B;
	Room.SpeakerStart = 11;
	Room.SpeakerLength = 8;
	Room.SpeakerName = TEXT("+Rethree");
	Log.AddSystem(Room);
	const FAcChatLogLine& Said = Log.GetLines().Last();
	TestEqual(TEXT("both ends are trimmed and an inner break kept"), Said.Line, FString(TEXT("[General] +Rethree says, \"a\nb\"")));
	TestTrue(TEXT("the speaker's span follows the trim"), Said.HasSpeaker() &&
		Said.Line.Mid(Said.SpeakerStart, Said.SpeakerLength) == TEXT("+Rethree"));

	const int32 Count = Log.GetLines().Num();
	FAcUiSystemMessage Feeds;
	Feeds.Text = TEXT("\n\n");
	TestFalse(TEXT("a line of line feeds alone adds nothing"), Log.AddSystem(Feeds));
	TestEqual(TEXT("and leaves the log as it was"), Log.GetLines().Num(), Count);
	return true;
}

// #7805: every line but a centre-screen one keeps its arrival time in retail's form, and a view's WithTimestamp puts
// it before the line with the speaker and links moved along.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatArrivalTimestampTest,
	"Mattekar.UI.Chat.ArrivalTimestamp",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatArrivalTimestampTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FDateTime LocalTime(2026, 12, 11, 5, 6, 7);
	FAcChatLog Log;
	Log.AddChat(AcTestSpeech(TEXT("Ann"), TEXT("hail")));
	Log.SetNewestArrivalTimestamp(LocalTime);
	FAcUiSystemMessage Screen = AcTestSystem(TEXT("In Portal Space"), 0x00);
	Screen.bScreen = true;
	Log.AddSystem(Screen);
	Log.SetNewestArrivalTimestamp(LocalTime);
	const TArray<FAcChatLogLine>& Lines = Log.GetLines();
	if (!TestEqual(TEXT("two lines"), Lines.Num(), 2))
	{
		return false;
	}
	TestEqual(TEXT("a line keeps retail's stamp form"), Lines[0].ArrivalTimestamp, FString(TEXT("5:06:07 ")));
	TestTrue(TEXT("a centre-screen line keeps none"), Lines[1].ArrivalTimestamp.IsEmpty());
	TestTrue(TEXT("nor is it the retail option's"), Lines[0].RetailTimestamp.IsEmpty());

	const FAcChatLogLine Stamped = Lines[0].WithTimestamp();
	TestEqual(TEXT("shown with the stamp first"), Stamped.Line, FString(TEXT("5:06:07 ")) + Lines[0].Line);
	TestEqual(TEXT("its length marked"), Stamped.TimestampLength, 8);
	TestEqual(TEXT("the speaker moves with the text"), Stamped.Line.Mid(Stamped.SpeakerStart, Stamped.SpeakerLength),
		FString(TEXT("Ann")));
	TestEqual(TEXT("stamped once"), Stamped.WithTimestamp().Line, Stamped.Line);
	const FAcChatLogLine Bracketed = Stamped.WithBracketedSpeaker();
	TestEqual(TEXT("and still takes its brackets"), Bracketed.Line.Mid(Bracketed.SpeakerStart, Bracketed.SpeakerLength),
		FString(TEXT("[Ann]")));
	FAcChatLogLine Linked;
	Linked.Line = TEXT("See Bob");
	Linked.ArrivalTimestamp = TEXT("12:00:00 ");
	Linked.Links.Add({4, 3, 1u, TEXT("Bob")});
	const FAcChatLogLine LinkedShown = Linked.WithTimestamp();
	TestEqual(TEXT("a link moves with the text"),
		LinkedShown.Line.Mid(LinkedShown.Links[0].Start, LinkedShown.Links[0].Length), FString(TEXT("Bob")));
	TestEqual(TEXT("a line with no stamp is shown as it is"), Lines[1].WithTimestamp().Line, Lines[1].Line);
	return true;
}

#endif
