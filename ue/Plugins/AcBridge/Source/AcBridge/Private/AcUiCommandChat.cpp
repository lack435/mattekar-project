#include "AcUiCommand.h"

#if !UE_BUILD_SHIPPING

#include "AcBridgeSubsystem.h"
#include "AcChat.h"
#include "AcChatColors.h"
#include "AcChatDomain.h"
#include "AcUiCommandPointer.h"
#include "AcUiWindowManager.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/World.h"

// ADR 0046 P3-27c: `ac_ui chat op=sample_lines` adds one line in each chat colour to this session's log
// (a gallery or review capture; nothing reaches the game), the speech line last with its speaker's name. `ac_ui chat op=color key=<filter key>
// value=#rrggbb|default|player` sets a kind's colour for this session only (never saved: it runs under a
// tooling scope); value=player reads the player's saved colours and combat options back. `ac_ui chat op=selection|clear_selection` reads or ends a window's log selection. `ac_ui chat op=drag_pose|drag_end`. A pointer op (ac_ui drag) runs a whole gesture in
// one call, so it cannot stop mid-drag for a capture; this holds the chat domain's drag session open
// instead. It sends no pointer event, so the OS cursor, focus and capture are never touched, and the
// session records nothing (the tab's window follows unrecorded; drag_end cancels).

static TArray<TSharedPtr<FJsonValue>> UiChatPairToJson(const FVector2D& Value)
{
	return {MakeShared<FJsonValueNumber>(FMath::RoundToDouble(Value.X)), MakeShared<FJsonValueNumber>(FMath::RoundToDouble(Value.Y))};
}

static bool ReadUiChatNumber(const FJsonObject& Params, const TCHAR* Field, double Min, double Max, double& OutValue,
	FString& OutError)
{
	if (!Params.TryGetNumberField(Field, OutValue) || OutValue < Min || OutValue > Max)
	{
		OutError = FString::Printf(TEXT("chat drag_pose needs %s, a number from %.0f to %.0f"), Field, Min, Max);
		return false;
	}
	return true;
}

/** One line of each chat colour (theme tokens chat.*), in retail's words, oldest first. */
struct FUiChatSampleLine
{
	EAcChatKind Kind;
	int32 ChatType;
	const TCHAR* Text;
};

static const FUiChatSampleLine GUiChatSampleLines[] = {
	{EAcChatKind::System, 0x00, TEXT("Welcome to Asheron's Call!")},
	{EAcChatKind::Tell, 0x03, TEXT("Bo tells you, \"Meet me at the lifestone.\"")},
	{EAcChatKind::Emote, 0x0C, TEXT("Ann waves.")},
	{EAcChatKind::SpellcastingOthers, 0x11, TEXT("Ann says, \"Zojak Quafeth\"")},
	{EAcChatKind::SpellcastingMine, 0x11, TEXT("You say, \"Malar Zhapaj\"")},
	{EAcChatKind::Fellowship, 0x13, TEXT("[Fellowship] Bo says, \"Ready when you are.\"")},
	{EAcChatKind::Allegiance, 0x12, TEXT("[Allegiance] Cy says, \"Welcome to the house.\"")},
	{EAcChatKind::General, 0x1B, TEXT("[General] Dee says, \"Anyone headed to Arwic?\"")},
	{EAcChatKind::Trade, 0x1C, TEXT("[Trade] Eli says, \"Selling pyreal motes.\"")},
	{EAcChatKind::Lfg, 0x1D, TEXT("[LFG] Fay says, \"Looking for a group in the Direlands.\"")},
	{EAcChatKind::Roleplay, 0x1E, TEXT("[Roleplay] Gus says, \"The Hopeslayer stirs.\"")},
	{EAcChatKind::Society, 0x20, TEXT("[Celestial Hand] Hal says, \"For the Hand!\"")},
	{EAcChatKind::Allegiance, 0x12, TEXT("[Olthoi] Ivy says, \"Anyone out there?\"")},
	{EAcChatKind::Appraisal, 0x10, TEXT("You appraise the Pyreal Mote.")},
	{EAcChatKind::Help, 0x0F, TEXT("Unknown command: nosuch")},
	{EAcChatKind::Magic, 0x07, TEXT("You cast Strength Self I.")},
	{EAcChatKind::System, 0x05, TEXT("The server will restart in 5 minutes.")},
	{EAcChatKind::System, 0x0D, TEXT("Your Melee Defense has increased to 120!")},
	{EAcChatKind::System, 0x1A, TEXT("You're too busy!")},
	{EAcChatKind::CombatOutgoing, -1, TEXT("You hit Drudge Skulker for 12 slashing damage.")},
	{EAcChatKind::CombatIncoming, -1, TEXT("Drudge Skulker hits you for 4 bludgeoning damage.")},
	{EAcChatKind::CombatSpells, 0x07, TEXT("You cast Strength Other I on Ann.")},
};

/** `chat op=color`: a kind's colour for this session only (a capture of Chat Settings or a recoloured log). */
static bool ExecuteChatColor(UAcChatDomain* Chat, const FJsonObject& Params, AcUiCommand::FUiActionResult& OutResult,
	FString& OutError)
{
	if (Chat == nullptr)
	{
		OutError = TEXT("chat: no chat domain (get in world first)");
		return false;
	}
	FString Value;
	Params.TryGetStringField(TEXT("value"), Value);
	// Nothing tooling does to the colours is saved (UAcChatDomain::SetKindColor skips under this scope).
	const FAcUiToolingLayoutScope ToolingScope;
	if (Value == TEXT("player"))
	{
		Chat->RestoreSavedKindColors();
	}
	else
	{
		FString Key;
		Params.TryGetStringField(TEXT("key"), Key);
		const EAcChatKind* Kind = AcChatTabs::AllKinds().FindByPredicate([&Key](EAcChatKind Candidate)
		{
			return Key.Equals(AcChatTabs::KeyFor(Candidate), ESearchCase::IgnoreCase);
		});
		FColor Color;
		if (Kind == nullptr)
		{
			OutError = TEXT("chat color needs key, a kind's filter key (chat.tell, combat.incoming, ...)");
			return false;
		}
		if (Value == TEXT("default"))
		{
			Chat->ResetKindColor(*Kind);
		}
		else if (AcChatColors::ParseHex(Value, Color))
		{
			Chat->SetKindColor(*Kind, Color, true);
		}
		else
		{
			OutError = TEXT("chat color needs value: #rrggbb, default or player");
			return false;
		}
	}
	const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("op"), TEXT("chat"));
	Json->SetStringField(TEXT("chat_op"), TEXT("color"));
	TArray<FString> Custom;
	for (const EAcChatKind Kind : AcChatTabs::AllKinds())
	{
		if (const FColor* Color = Chat->FindKindColor(Kind))
		{
			Custom.Add(FString::Printf(TEXT("%s=%s"), AcChatTabs::KeyFor(Kind), *AcChatColors::ToHex(*Color)));
		}
	}
	Json->SetStringField(TEXT("custom"), FString::Join(Custom, TEXT(" ")));
	// Chat Settings' combat options (#2114), which value=player reads back too.
	Json->SetBoolField(TEXT("hide_zero_damage_hits_on_you"), Chat->GetCombatOptions().bHideZeroDamageHitsOnYou);
	Json->SetBoolField(TEXT("hide_evades_on_you"), Chat->GetCombatOptions().bHideEvadesOnYou);
	Json->SetBoolField(TEXT("saved"), false);
	OutResult.Json = Json;
	return true;
}

bool AcUiCommand::ExecuteChat(UWorld& World, const FJsonObject& Params, FUiActionResult& OutResult, FString& OutError)
{
	FString Op;
	if (!Params.TryGetStringField(TEXT("op"), Op) || (Op != TEXT("drag_pose") && Op != TEXT("drag_end") &&
		Op != TEXT("sample_lines") && Op != TEXT("color") && Op != TEXT("selection") && Op != TEXT("clear_selection")))
	{
		OutError = TEXT("chat needs op: sample_lines, color (with key, value), drag_pose (with tab, dx, dy), drag_end, "
			"selection or clear_selection");
		return false;
	}
	const UAcBridgeSubsystem* Bridge = World.GetSubsystem<UAcBridgeSubsystem>();
	UAcChatDomain* Chat = Bridge != nullptr ? Bridge->GetDomain<UAcChatDomain>() : nullptr;
	if (Op == TEXT("color"))
	{
		return ExecuteChatColor(Chat, Params, OutResult, OutError);
	}
	if (Op == TEXT("sample_lines"))
	{
		if (Chat == nullptr || !Chat->IsChatPresent())
		{
			OutError = TEXT("chat: the Chat window is not up (get in world first)");
			return false;
		}
		for (const FUiChatSampleLine& Line : GUiChatSampleLines)
		{
			Chat->AddToolingLine(Line.Kind, Line.ChatType, Line.Text);
		}
		// Speech last, as a speech record: the newest line a chat tab shows has a speaker's name
		// (ChatLogLineLast, P4-8) with no object id, so its Select is off.
		FAcUiChatMessage Speech;
		Speech.ChatType = 0x02;
		Speech.SenderName = TEXT("Ann");
		Speech.Text = TEXT("Well met, traveler.");
		Chat->AddToolingChat(Speech);
		const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
		Json->SetStringField(TEXT("op"), TEXT("chat"));
		Json->SetStringField(TEXT("chat_op"), Op);
		Json->SetNumberField(TEXT("added"), UE_ARRAY_COUNT(GUiChatSampleLines) + 1);
		OutResult.Json = Json;
		return true;
	}
	// window=<main tab id> poses a tab of that detached window's strip (P3-27c); else the Chat window's.
	FString WindowKey;
	Params.TryGetStringField(TEXT("window"), WindowKey);
	UAcChatWidget* Window = Chat != nullptr ? Chat->FindWindow(WindowKey) : nullptr;
	if (Window == nullptr)
	{
		OutError = WindowKey.IsEmpty() ? TEXT("chat: the Chat window is not up (get in world first)")
			: TEXT("chat: no chat window has that main tab (window=<its first tab's id>)");
		return false;
	}
	if (Op == TEXT("selection") || Op == TEXT("clear_selection"))
	{
		// The window's log selection (a selection drag, ac_ui drag handle=widget widget=ChatLogLine<n>): read, or ended.
		const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
		Json->SetStringField(TEXT("op"), TEXT("chat"));
		Json->SetStringField(TEXT("chat_op"), Op);
		Json->SetBoolField(TEXT("selected"), Window->HasLogSelection());
		Json->SetStringField(TEXT("text"), Window->GetLogSelectionText());
		if (Op == TEXT("clear_selection"))
		{
			Window->ClearLogSelection();
			Json->SetBoolField(TEXT("cleared"), !Window->HasLogSelection());
		}
		OutResult.Json = Json;
		return true;
	}
	const AcUiPointer::FOsPointerState Before = AcUiPointer::ReadOsPointerState();
	const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("op"), TEXT("chat"));
	Json->SetStringField(TEXT("chat_op"), Op);
	if (Op == TEXT("drag_end"))
	{
		Json->SetBoolField(TEXT("ended"), Chat->IsTabDragActive());
		Chat->CancelTabDrag();
	}
	else
	{
		// A pose still held ends first (a moved window goes back; its geometry follows on the next layout).
		Chat->CancelTabDrag();
		const TArray<FString>& StripTabIds = Window->GetStripTabIds();
		double TabNumber = 0.0;
		double Dx = 0.0;
		double Dy = 0.0;
		if (!ReadUiChatNumber(Params, TEXT("tab"), 0.0, FMath::Max(0.0, StripTabIds.Num() - 1.0), TabNumber, OutError) ||
			TabNumber != FMath::FloorToDouble(TabNumber) || !ReadUiChatNumber(Params, TEXT("dx"), -10000.0, 10000.0, Dx, OutError) ||
			!ReadUiChatNumber(Params, TEXT("dy"), -10000.0, 10000.0, Dy, OutError))
		{
			if (OutError.IsEmpty())
			{
				OutError = TEXT("chat drag_pose needs tab, a whole tab index on Chat's strip");
			}
			return false;
		}
		const FString TabId = StripTabIds.IsValidIndex(static_cast<int32>(TabNumber)) ? StripTabIds[static_cast<int32>(TabNumber)]
			: FString();
		FVector2D TabOrigin = FVector2D::ZeroVector;
		if (TabId.IsEmpty() || !Window->GetTabScreenOrigin(TabId, TabOrigin))
		{
			OutError = TEXT("chat drag_pose: the tab has no geometry yet (let a frame pass)");
			return false;
		}
		// Grabbed a little inside the tab's top-left, as a player's press would be; moved the delta in layout units.
		const float Scale = Window->GetCachedGeometry().GetAccumulatedLayoutTransform().GetScale();
		const FVector2D Press = TabOrigin + FVector2D(12.0, 8.0) * Scale;
		const FVector2D Pointer = Press + FVector2D(Dx, Dy) * Scale;
		Chat->BeginTabDrag(*Window, TabId, Press);
		Chat->UpdateTabDrag(Pointer);
		Json->SetStringField(TEXT("tab_id"), TabId);
		Json->SetArrayField(TEXT("press_px"), UiChatPairToJson(Press));
		Json->SetArrayField(TEXT("pointer_px"), UiChatPairToJson(Pointer));
		Json->SetNumberField(TEXT("insert_index"), Window->FindTabInsertIndex(Pointer));
		Json->SetBoolField(TEXT("moves_window"), Chat->IsMainTab(TabId));
		Json->SetBoolField(TEXT("posed"), Chat->IsTabDragActive());
	}
	OutResult.Json = Json;
	AcUiPointer::ReportOsPointerState(Before, OutResult);
	if (Op == TEXT("drag_pose"))
	{
		// The window's first placement waits for its first layout: it is read once the frames have settled.
		OutResult.OnSettled = [OsSettled = MoveTemp(OutResult.OnSettled), WeakChat = TWeakObjectPtr<UAcChatDomain>(Chat)](
			FJsonObject& Settled)
		{
			if (OsSettled)
			{
				OsSettled(Settled);
			}
			const UAcChatWidget* Preview = WeakChat.IsValid() ? WeakChat->GetTabDragPreview() : nullptr;
			Settled.SetBoolField(TEXT("preview"), Preview != nullptr);
			Settled.SetBoolField(TEXT("preview_shown"), Preview != nullptr && Preview->GetRenderOpacity() > 0.0f);
		};
	}
	return true;
}

#endif // !UE_BUILD_SHIPPING
