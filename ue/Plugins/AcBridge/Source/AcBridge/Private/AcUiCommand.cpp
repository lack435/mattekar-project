#include "AcUiCommand.h"
#include "AcUiCommandPointer.h"

#include "AcBridgeSubsystem.h"
#include "AcChat.h"
#include "AcHudPanel.h"
#include "AcOverlayComposite.h"
#include "AcPanelCapture.h"
#include "AcPreWorldScreen.h"
#include "AcSettingsModel.h"
#include "AcUiLayoutCheck.h"
#include "AcUiPanelRegistry.h"
#include "AcUiPresentation.h"
#include "AcUiTextCheck.h"
#include "AcUiTheme.h"
#include "AcUiThemeOverlays.h"
#include "AcUiTooltipPreview.h"
#include "AcUiWindowManager.h"
#include "AcBridgeLog.h"
#include "MattekarPlayerSettings.h"

#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/CString.h"
#include "Misc/OutputDevice.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

static const TCHAR* const GAcUiNoGameWorld = TEXT("no game world: start PIE or -game");

static FString UiJsonToLine(const TSharedRef<FJsonObject>& Json)
{
	FString Line;
	const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Line);
	FJsonSerializer::Serialize(Json, Writer);
	return Line;
}

#if UE_BUILD_SHIPPING
static const TCHAR* const GAcUiActionList =
	TEXT("list, state, open, close, toggle, focus, escape, text, capture, layout_check, theme, profile, hit");
#else
static const TCHAR* const GAcUiActionList =
	TEXT("list, state, open, close, toggle, focus, escape, text, capture, layout_check, theme, profile, hit, click, drag, "
		"scroll, tooltip, chat, world_tooltip, wheel, choose, press, hover, pointer_hold, type");
#endif

/** The params each action accepts besides "action"; false for an unknown action. */
static bool FindUiActionFields(const FString& Action, TArray<FString>& OutFields)
{
	OutFields.Reset();
	if (Action == TEXT("list"))
	{
		return true;
	}
	if (Action == TEXT("state"))
	{
		OutFields.Add(TEXT("id"));
		return true;
	}
	if (Action == TEXT("open"))
	{
		OutFields = {TEXT("id"), TEXT("tab"), TEXT("settle_frames")};
		return true;
	}
	if (Action == TEXT("close") || Action == TEXT("toggle") || Action == TEXT("focus"))
	{
		OutFields = {TEXT("id"), TEXT("settle_frames")};
		return true;
	}
	if (Action == TEXT("escape"))
	{
		OutFields.Add(TEXT("settle_frames"));
		return true;
	}
	if (Action == TEXT("text"))
	{
		OutFields = {TEXT("id"), TEXT("include_content"), TEXT("all_runs")};
		return true;
	}
	if (Action == TEXT("capture"))
	{
		OutFields = {TEXT("id"), TEXT("name"), TEXT("padding")};
		return true;
	}
	if (Action == TEXT("layout_check"))
	{
		OutFields = {TEXT("layout"), TEXT("resolutions"), TEXT("ui_scales"), TEXT("panels")};
		return true;
	}
	if (Action == TEXT("theme"))
	{
		OutFields = {TEXT("op"), TEXT("value")};
		return true;
	}
	if (Action == TEXT("profile"))
	{
		OutFields = {TEXT("op"), TEXT("gid"), TEXT("value")};
		return true;
	}
	if (Action == TEXT("hit"))
	{
		OutFields = {TEXT("x"), TEXT("y")};
		return true;
	}
#if !UE_BUILD_SHIPPING
	// ADR 0046 P2 and P3 pointer ops (AcUiCommandPointer.cpp), and the tooltip preview (AcUiTooltipPreview.cpp).
	if (Action == TEXT("click"))
	{
		OutFields = {TEXT("id"), TEXT("widget"), TEXT("button"), TEXT("count"), TEXT("allow_destructive"),
			TEXT("persist"), TEXT("settle_frames")};
		return true;
	}
	if (Action == TEXT("drag"))
	{
		OutFields = {TEXT("id"), TEXT("handle"), TEXT("widget"), TEXT("dx"), TEXT("dy"), TEXT("persist"), TEXT("bypass_snap"),
			TEXT("settle_frames")};
		return true;
	}
	// A control below a scroll box's fold scrolled into view, with no pointer event (AcUiCommandPointer.cpp).
	if (Action == TEXT("scroll"))
	{
		OutFields = {TEXT("id"), TEXT("widget"), TEXT("to"), TEXT("settle_frames")};
		return true;
	}
	if (Action == TEXT("tooltip"))
	{
		OutFields = {TEXT("id"), TEXT("widget"), TEXT("full_detail"), TEXT("viewport")};
		return true;
	}
	// #2403: a kit dropdown's option chosen as the player's pick does, with no pointer event (AcUiCommandChoose.cpp).
	if (Action == TEXT("choose"))
	{
		OutFields = {TEXT("id"), TEXT("widget"), TEXT("key"), TEXT("settle_frames")};
		return true;
	}
	// #2430: the mouse wheel at a point, through Slate as the player's goes (AcUiCommandWheel.cpp).
	if (Action == TEXT("wheel"))
	{
		OutFields = {TEXT("x"), TEXT("y"), TEXT("notches"), TEXT("settle_frames")};
		return true;
	}
	// #5387: a button pressed and released at a point, through Slate (AcUiCommandPress.cpp).
	if (Action == TEXT("press"))
	{
		OutFields = {TEXT("x"), TEXT("y"), TEXT("dx"), TEXT("dy"), TEXT("button"), TEXT("count"),
			TEXT("expected_surface"), TEXT("frame"), TEXT("settle_frames")};
		return true;
	}
	// #5403: the pointer moved to a point with no button held (AcUiCommandPress.cpp).
	if (Action == TEXT("hover"))
	{
		OutFields = {TEXT("x"), TEXT("y"), TEXT("settle_frames")};
		return true;
	}
	if (Action == TEXT("pointer_hold"))
	{
		OutFields = {TEXT("op"), TEXT("x"), TEXT("y"), TEXT("expected_surface"), TEXT("settle_frames")};
		return true;
	}
	// #5403: text typed and a named key pressed into whatever holds the keyboard (AcUiCommandPress.cpp).
	if (Action == TEXT("type"))
	{
		OutFields = {TEXT("value"), TEXT("key"), TEXT("settle_frames")};
		return true;
	}
	// ADR 0046 P3-27c: a Chat tab's drag held mid-gesture for a capture (AcUiCommandChat.cpp).
	if (Action == TEXT("chat"))
	{
		OutFields = {TEXT("op"), TEXT("tab"), TEXT("dx"), TEXT("dy"), TEXT("window"), TEXT("key"), TEXT("value"),
			TEXT("settle_frames")};
		return true;
	}
	// #2209: the world tooltip posed on an object for a capture (AcUiCommandWorldTooltip.cpp).
	if (Action == TEXT("world_tooltip"))
	{
		OutFields = {TEXT("op"), TEXT("iid"), TEXT("anchor"), TEXT("x"), TEXT("y"), TEXT("label"), TEXT("kind"),
			TEXT("health"), TEXT("settle_frames")};
		return true;
	}
#endif
	return false;
}

static FString DescribeKnownUiPanelIds(UWorld& World)
{
	TArray<FString> Ids;
	for (const FAcUiPanelDescriptor& Descriptor : AcUiPanels::GetDescriptors())
	{
		Ids.Add(Descriptor.Id.ToString());
	}
	AcUiPanels::ForEachLivePanel(World, [&Ids](UAcHudPanel& Panel)
	{
		Ids.AddUnique(Panel.GetHudPanelId().ToString());
	});
	return FString::Join(Ids, TEXT(", "));
}

/** An optional whole-number param in [Min, Max]; false with the reason when it is malformed. */
static bool ReadUiIntegerParam(const FJsonObject& Params, const TCHAR* Field, int32 Min, int32 Max,
	int32& InOutValue, FString& OutError)
{
	if (!Params.HasField(Field))
	{
		return true;
	}
	double Number = 0.0;
	if (!Params.TryGetNumberField(Field, Number) || Number != FMath::FloorToDouble(Number) ||
		Number < Min || Number > Max)
	{
		OutError = FString::Printf(TEXT("%s must be a whole number from %d to %d"), Field, Min, Max);
		return false;
	}
	InOutValue = static_cast<int32>(Number);
	return true;
}

static TArray<TSharedPtr<FJsonValue>> UiNamesToJson(const TArray<FName>& Names)
{
	TArray<TSharedPtr<FJsonValue>> Values;
	for (const FName Name : Names)
	{
		Values.Add(MakeShared<FJsonValueString>(Name.ToString()));
	}
	return Values;
}

static bool ExecuteUiControl(UWorld& World, const FString& Action, FName PanelId,
	const FJsonObject& Params, AcUiCommand::FUiActionResult& OutResult, FString& OutError)
{
	int32 Tab = INDEX_NONE;
	if (Params.HasField(TEXT("tab")))
	{
		const int32 TabCount = AcUiPanels::GetTabCount(World, PanelId);
		if (TabCount == 0)
		{
			OutError = FString::Printf(TEXT("%s has no tabs; tab applies to CharacterSheet, Magic, "
				"Social, and Journal"), *PanelId.ToString());
			return false;
		}
		if (!ReadUiIntegerParam(Params, TEXT("tab"), 0, TabCount - 1, Tab, OutError))
		{
			return false;
		}
	}
	const EAcUiPanelOp Op = Action == TEXT("open") ? EAcUiPanelOp::Open
		: Action == TEXT("close") ? EAcUiPanelOp::Close : EAcUiPanelOp::Toggle;
	FAcUiControlOutcome Outcome;
	if (!AcUiPanels::Control(World, PanelId, Op, Tab, Outcome))
	{
		// A live panel without a descriptor (a UI mod) is read-only to tooling.
		Outcome.Resolution.Result = EAcUiControlResult::Refused;
		Outcome.Resolution.Refusal = EAcUiControlRefusal::ReadOnly;
	}
	const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("id"), PanelId.ToString());
	Json->SetStringField(TEXT("op"), Action);
	if (Tab != INDEX_NONE)
	{
		Json->SetNumberField(TEXT("tab"), Tab);
	}
	Json->SetStringField(TEXT("result"), AcUiPanels::ControlResultJsonName(Outcome.Resolution.Result));
	if (Outcome.Resolution.Refusal != EAcUiControlRefusal::None)
	{
		Json->SetStringField(TEXT("reason"),
			AcUiPanels::ControlRefusalJsonName(Outcome.Resolution.Refusal));
	}
	if (Outcome.Via.IsEmpty())
	{
		Json->SetField(TEXT("via"), MakeShared<FJsonValueNull>());
	}
	else
	{
		Json->SetStringField(TEXT("via"), Outcome.Via);
	}
	if (Outcome.bHasSubmitted)
	{
		Json->SetBoolField(TEXT("submitted"), Outcome.bSubmitted);
		if (Outcome.bRequestPending)
		{
			Json->SetBoolField(TEXT("request_pending"), true);
		}
	}
	OutResult.Json = Json;
	OutResult.StatePanelId = PanelId;
	return true;
}

static bool ExecuteUiFocus(UWorld& World, AcUiCommand::FUiActionResult& OutResult, FString& OutError)
{
	if (!AcUiPanels::FocusGame(World))
	{
		OutError = TEXT("Slate or the game viewport is unavailable");
		return false;
	}
	const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("id"), TEXT("game"));
	Json->SetStringField(TEXT("op"), TEXT("focus"));
	Json->SetStringField(TEXT("note"), TEXT("Gameplay keys are dropped while the application "
		"lacks OS focus (application_inactive), so focus alone does not make SlateInspector "
		"PressKey reach Enhanced Input. Call AcBridgeToolset.ControlSettings with "
		"Action=platform_focus_override Value=1 first (and 0 after), or inject a key with "
		"Action=input_press Category=<Key> (then input_release)."));
	OutResult.Json = Json;
	OutResult.bKeyboardFocus = true;
	return true;
}

/**
 * ADR 0046 P3: keyboard focus into the chat entry, where the Focus Chat key moves it, without the
 * key's input mode change (UAcChatWidget::FocusEntry). It is the pointer ops' recovery from
 * viewport_cursor_hidden: with the game viewport no longer focused, the game shows its cursor
 * again. `ac_ui escape` hands the keyboard back to the game.
 */
static bool ExecuteUiFocusChat(UWorld& World, AcUiCommand::FUiActionResult& OutResult)
{
	UAcChatWidget* Chat = Cast<UAcChatWidget>(AcUiPanels::FindLiveSurface(World, TEXT("Chat")));
	const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("id"), TEXT("Chat"));
	Json->SetStringField(TEXT("op"), TEXT("focus"));
	if (Chat == nullptr)
	{
		Json->SetStringField(TEXT("result"), TEXT("refused"));
		Json->SetStringField(TEXT("reason"), TEXT("not_constructed"));
	}
	else if (Chat->FocusEntry())
	{
		Json->SetStringField(TEXT("result"), TEXT("focused"));
	}
	else
	{
		// The entry is hidden (the window closed, ShowHUD off), or another field has the keyboard.
		Json->SetStringField(TEXT("result"), TEXT("refused"));
		Json->SetStringField(TEXT("reason"), TEXT("entry_unavailable"));
	}
	OutResult.Json = Json;
	OutResult.StatePanelId = TEXT("Chat");
	OutResult.bKeyboardFocus = true;
	return true;
}

/**
 * #2295: keyboard focus into the pre-world screen, where it would put it itself after a modal closes
 * (the roster row in focus, else the first enabled action; a control already focused keeps it). It is
 * the pre-world's recovery from viewport_cursor_hidden, where there is no chat entry to focus.
 */
static bool ExecuteUiFocusPreWorld(UWorld& World, AcUiCommand::FUiActionResult& OutResult)
{
	UUserWidget* Screen = AcUiPanels::FindLiveSurface(World, TEXT("PreWorld"));
	const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("id"), TEXT("PreWorld"));
	Json->SetStringField(TEXT("op"), TEXT("focus"));
	if (Screen == nullptr || !Screen->IsVisible())
	{
		Json->SetStringField(TEXT("result"), TEXT("refused"));
		Json->SetStringField(TEXT("reason"), Screen == nullptr ? TEXT("panel_missing") : TEXT("panel_not_visible"));
	}
	else
	{
		UAcPreWorldScreen* Remastered = Cast<UAcPreWorldScreen>(Screen);
		if (Remastered)
		{
			Remastered->RestoreFocusAfterModal();
		}
		else
		{
			Screen->SetKeyboardFocus();
		}
		// The screen itself holds the keyboard while a waiting state hides its controls.
		const FString Control = Remastered ? Remastered->GetFocusedControlName() : FString();
		const bool bFocused = !Control.IsEmpty() || Screen->HasAnyUserFocus();
		Json->SetStringField(TEXT("result"), bFocused ? TEXT("focused") : TEXT("refused"));
		if (bFocused)
		{
			Json->SetStringField(TEXT("control"), Control.IsEmpty() ? FString(TEXT("PreWorld")) : Control);
		}
		else
		{
			Json->SetStringField(TEXT("reason"), TEXT("nothing_to_focus"));
		}
	}
	OutResult.Json = Json;
	OutResult.bKeyboardFocus = true;
	return true;
}

/**
 * ADR 0046 P3: what a click at a point in the viewport's layout units would land on, as the game's
 * world input sees it. over_hud is UAcHudPanel::IsPointerOverHud there (a press would stay with
 * the UI, not reach the world), with each pointer blocker under the point and its panel. over_decal
 * says whether an ordinary left press goes to Decal, including when a raised overlay covers a blocker.
 * Read-only.
 */
static bool ExecuteUiHit(UWorld& World, const FJsonObject& Params, AcUiCommand::FUiActionResult& OutResult,
	FString& OutError)
{
	double X = 0.0;
	double Y = 0.0;
	if (!Params.TryGetNumberField(TEXT("x"), X) || !Params.TryGetNumberField(TEXT("y"), Y))
	{
		OutError = TEXT("hit needs x and y, in the viewport's layout units (rect_units)");
		return false;
	}
	FAcUiSnapshot Snapshot;
	FVector2D Origin = FVector2D::ZeroVector;
	if (!AcUiPanels::Snapshot(World, Snapshot) || !AcUiPanels::GetViewportOriginAbsolute(World, Origin) ||
		Snapshot.ViewportUnits.X <= 0.0 || Snapshot.ViewportUnits.Y <= 0.0)
	{
		OutError = TEXT("the game viewport has no layout (is the editor minimized?)");
		return false;
	}
	if (X < 0.0 || Y < 0.0 || X > Snapshot.ViewportUnits.X || Y > Snapshot.ViewportUnits.Y)
	{
		OutError = FString::Printf(TEXT("the point (%g, %g) is outside the viewport's %.1f x %.1f layout units"),
			X, Y, Snapshot.ViewportUnits.X, Snapshot.ViewportUnits.Y);
		return false;
	}
	const FVector2D PointPx(X * Snapshot.ViewportPx.X / Snapshot.ViewportUnits.X,
		Y * Snapshot.ViewportPx.Y / Snapshot.ViewportUnits.Y);
	TArray<UWidget*> Blockers;
	UAcHudPanel::FindPointerBlockersAt(Origin + PointPx, Blockers);
	const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("op"), TEXT("hit"));
	Json->SetNumberField(TEXT("x"), X);
	Json->SetNumberField(TEXT("y"), Y);
	TArray<TSharedPtr<FJsonValue>> PointPxJson;
	PointPxJson.Add(MakeShared<FJsonValueNumber>(FMath::RoundToInt(PointPx.X)));
	PointPxJson.Add(MakeShared<FJsonValueNumber>(FMath::RoundToInt(PointPx.Y)));
	Json->SetArrayField(TEXT("point_px"), PointPxJson);
	Json->SetBoolField(TEXT("over_hud"), !Blockers.IsEmpty());
	const UAcBridgeSubsystem* Bridge = World.GetSubsystem<UAcBridgeSubsystem>();
	const UAcOverlayComposite* Overlay = Bridge ? Bridge->GetDomain<UAcOverlayComposite>() : nullptr;
	Json->SetBoolField(TEXT("over_decal"), Overlay && Overlay->TakesPointerPressAt(Origin + PointPx, EKeys::LeftMouseButton));
	Json->SetBoolField(TEXT("decal_raised"), Overlay && Overlay->IsRaisedOverMattekar());
	TArray<TSharedPtr<FJsonValue>> BlockerJson;
	for (const UWidget* Blocker : Blockers)
	{
		const TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
		const UAcHudPanel* Owner = UAcHudPanel::FindBlockerOwner(*Blocker);
		if (Owner != nullptr)
		{
			Entry->SetStringField(TEXT("panel"), Owner->GetHudPanelId().ToString());
		}
		else
		{
			Entry->SetField(TEXT("panel"), MakeShared<FJsonValueNull>());
		}
		Entry->SetStringField(TEXT("widget"), Blocker->GetName());
		BlockerJson.Add(MakeShared<FJsonValueObject>(Entry));
	}
	Json->SetArrayField(TEXT("blockers"), BlockerJson);
	OutResult.Json = Json;
	return true;
}

/**
 * ADR 0046 P2: bring an open window to the front (activate it). It never takes keyboard
 * focus; the z change lands on the next Slate tick, before the settled state is read.
 */
static bool ExecuteUiActivate(UWorld& World, FName PanelId, AcUiCommand::FUiActionResult& OutResult,
	FString& OutError)
{
	UAcUiWindowManager* WindowManager = UAcUiWindowManager::Get(&World);
	if (WindowManager == nullptr)
	{
		OutError = TEXT("this world has no window manager (no bridge)");
		return false;
	}
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(PanelId);
	const bool bWindow = Descriptor != nullptr &&
		(Descriptor->Tier == EAcUiTier::Window || Descriptor->Tier == EAcUiTier::Contextual);
	const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("id"), PanelId.ToString());
	Json->SetStringField(TEXT("op"), TEXT("focus"));
	const EAcUiActivateResult Result = bWindow ? WindowManager->Activate(PanelId) : EAcUiActivateResult::NotOpen;
	if (Result == EAcUiActivateResult::Activated)
	{
		Json->SetStringField(TEXT("result"), TEXT("activated"));
	}
	else
	{
		Json->SetStringField(TEXT("result"), TEXT("refused"));
		Json->SetStringField(TEXT("reason"), !bWindow ? TEXT("not_a_window")
			: Result == EAcUiActivateResult::NotShown ? TEXT("not_shown") : TEXT("not_open"));
	}
	OutResult.Json = Json;
	OutResult.StatePanelId = PanelId;
	return true;
}

static bool ExecuteUiEscape(UWorld& World, AcUiCommand::FUiActionResult& OutResult, FString& OutError)
{
	FAcUiEscapeOutcome Outcome;
	if (!AcUiPanels::Escape(World, Outcome))
	{
		OutError = TEXT("the settings subsystem or the game viewport is unavailable");
		return false;
	}
	const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("op"), TEXT("escape"));
	Json->SetBoolField(TEXT("handled"), Outcome.bHandled);
	Json->SetStringField(TEXT("consumer"),
		Outcome.Consumer.IsNone() ? FString(TEXT("none")) : Outcome.Consumer.ToString());
	Json->SetArrayField(TEXT("escape_stack_before"), UiNamesToJson(Outcome.StackBefore));
	Json->SetArrayField(TEXT("escape_stack_after"), UiNamesToJson(Outcome.StackAfter));
	OutResult.Json = Json;
	OutResult.bEscapeStackAfter = true;
	return true;
}

/**
 * Focus and Escape send no pointer events, but their Slate replies can request pointer changes.
 * Tooling isolates those replies, then reports the OS pointer state. Shipping only runs the action.
 */
static bool RunUiFocusAction(const TCHAR* Operation, AcUiCommand::FUiActionResult& OutResult, FString& OutError,
	TFunctionRef<bool()> Run)
{
#if UE_BUILD_SHIPPING
	return Run();
#else
	if (!FSlateApplication::IsInitialized())
	{
		OutError = TEXT("Slate is unavailable");
		return false;
	}
	return AcUiPointer::CanIsolateSlatePointer(FSlateApplication::Get(), Operation, OutError) &&
		AcUiPointer::RunIsolatedFocus(OutResult, Run);
#endif
}

/** An optional bool param (default false); false with the reason when it is not a bool. */
static bool ReadUiBoolParam(const FJsonObject& Params, const TCHAR* Field, bool& OutValue,
	FString& OutError)
{
	OutValue = false;
	const TSharedPtr<FJsonValue> Value = Params.Values.FindRef(Field);
	if (!Value.IsValid())
	{
		return true;
	}
	// Strict: a JSON string value would otherwise read "yes" as true.
	if (Value->Type != EJson::Boolean)
	{
		OutError = FString::Printf(TEXT("%s must be true or false"), Field);
		return false;
	}
	OutValue = Value->AsBool();
	return true;
}

/** Why a panel's text is not scanned, or null when it is. */
static const TCHAR* FindUiTextSkipReason(const FAcUiPanelState& State, bool bIncludeContent)
{
	if (!State.bVisible || !State.Surface.IsValid())
	{
		return TEXT("not_visible");
	}
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(State.Id);
	if (Descriptor != nullptr && Descriptor->bServerAuthoredText && !bIncludeContent)
	{
		return TEXT("server_authored_text");
	}
	return nullptr;
}

/**
 * The rendered-text leak check over one panel (PanelId) or every visible panel (none).
 * Only runs with findings are returned unless bAllRuns.
 */
static TSharedRef<FJsonObject> BuildUiTextReport(const FAcUiSnapshot& Snapshot, FName PanelId,
	bool bIncludeContent, bool bAllRuns)
{
	TArray<TSharedPtr<FJsonValue>> Panels;
	int32 FindingCount = 0;
	for (const FAcUiPanelState& State : Snapshot.Panels)
	{
		if (PanelId.IsNone() ? !State.bVisible : State.Id != PanelId)
		{
			continue;
		}
		const TSharedRef<FJsonObject> PanelJson = MakeShared<FJsonObject>();
		PanelJson->SetStringField(TEXT("id"), State.Id.ToString());
		TArray<TSharedPtr<FJsonValue>> Runs;
		bool bTruncated = false;
		if (const TCHAR* SkipReason = FindUiTextSkipReason(State, bIncludeContent))
		{
			PanelJson->SetStringField(TEXT("skipped"), SkipReason);
		}
		else
		{
			PanelJson->SetField(TEXT("skipped"), MakeShared<FJsonValueNull>());
			TArray<FAcUiTextRun> TextRuns;
			AcUiTextCheck::CollectVisibleRuns(*State.Surface.Get(), State, TextRuns, bTruncated);
			for (const FAcUiTextRun& Run : TextRuns)
			{
				FindingCount += Run.Findings.Num();
				if (bAllRuns || !Run.Findings.IsEmpty())
				{
					Runs.Add(MakeShared<FJsonValueObject>(AcUiTextCheck::RunToJson(Run)));
				}
			}
		}
		PanelJson->SetBoolField(TEXT("truncated"), bTruncated);
		PanelJson->SetArrayField(TEXT("runs"), Runs);
		Panels.Add(MakeShared<FJsonValueObject>(PanelJson));
	}
	const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("op"), TEXT("text"));
	Json->SetArrayField(TEXT("panels"), Panels);
	Json->SetNumberField(TEXT("finding_count"), FindingCount);
	return Json;
}

/** Validate a capture's params; the caller starts it (AcUiCommand::StartCapture). */
static bool ExecuteUiCapture(FName PanelId, const FJsonObject& Params, AcUiCommand::FUiActionResult& OutResult,
	FString& OutError)
{
	FString Name = TEXT("ac_panels");
	if (Params.HasField(TEXT("name")) &&
		(!Params.TryGetStringField(TEXT("name"), Name) || Name.IsEmpty() || Name.Len() > 64))
	{
		OutError = TEXT("name must be a string of 1 to 64 characters");
		return false;
	}
	int32 PaddingUnits = 0;
	if (!ReadUiIntegerParam(Params, TEXT("padding"), 0, 64, PaddingUnits, OutError))
	{
		return false;
	}
	OutResult.bCapture = true;
	OutResult.CapturePanelId = PanelId;
	OutResult.CaptureName = Name;
	OutResult.CapturePaddingUnits = PaddingUnits;
	return true;
}

/** An optional list param; a lone value (the console's `key=value`) is a list of one. */
static TArray<TSharedPtr<FJsonValue>> ReadUiListParam(const FJsonObject& Params, const TCHAR* Field)
{
	const TSharedPtr<FJsonValue> Value = Params.Values.FindRef(Field);
	if (!Value.IsValid())
	{
		return {};
	}
	if (Value->Type == EJson::Array)
	{
		return Value->AsArray();
	}
	TArray<TSharedPtr<FJsonValue>> Single;
	Single.Add(Value);
	return Single;
}

/** "WxH" with whole pixel counts; false for anything else. */
static bool ParseUiResolution(const TSharedPtr<FJsonValue>& Value, FIntPoint& OutResolution)
{
	FString Text;
	FString Width;
	FString Height;
	if (!Value.IsValid() || !Value->TryGetString(Text) || !Text.Split(TEXT("x"), &Width, &Height) ||
		Width.IsEmpty() || Height.IsEmpty() || !Width.IsNumeric() || !Height.IsNumeric() ||
		Width.Contains(TEXT(".")) || Height.Contains(TEXT(".")))
	{
		return false;
	}
	OutResolution = FIntPoint(FCString::Atoi(*Width), FCString::Atoi(*Height));
	return OutResolution.X >= 320 && OutResolution.X <= 16384 &&
		OutResolution.Y >= 240 && OutResolution.Y <= 16384;
}

/** Validate a layout check's params and run it: a read, returned whole. */
static bool ExecuteUiLayoutCheck(UWorld& World, const FJsonObject& Params,
	AcUiCommand::FUiActionResult& OutResult, FString& OutError)
{
	AcUiLayoutCheck::FLiveRequest Request;
	if (Params.HasField(TEXT("layout")))
	{
		FString Layout;
		if (!Params.TryGetStringField(TEXT("layout"), Layout) ||
			(Layout != TEXT("default") && Layout != TEXT("current")))
		{
			OutError = TEXT("layout must be default or current");
			return false;
		}
		Request.Source = Layout == TEXT("current")
			? AcUiLayoutCheck::ESource::Current : AcUiLayoutCheck::ESource::Default;
	}
	for (const TSharedPtr<FJsonValue>& Value : ReadUiListParam(Params, TEXT("resolutions")))
	{
		FIntPoint Resolution = FIntPoint::ZeroValue;
		if (!ParseUiResolution(Value, Resolution))
		{
			OutError = TEXT("resolutions must be \"WxH\" strings, 320x240 to 16384x16384");
			return false;
		}
		Request.Resolutions.AddUnique(Resolution);
	}
	for (const TSharedPtr<FJsonValue>& Value : ReadUiListParam(Params, TEXT("ui_scales")))
	{
		double Scale = 0.0;
		if (!Value.IsValid() || !Value->TryGetNumber(Scale) ||
			Scale < FMattekarLocalSettingsValues::MinUiScale - UE_KINDA_SMALL_NUMBER ||
			Scale > FMattekarLocalSettingsValues::MaxUiScale + UE_KINDA_SMALL_NUMBER)
		{
			OutError = FString::Printf(TEXT("ui_scales must be numbers from %.2f to %.2f (the UI Scale "
				"setting's range)"), FMattekarLocalSettingsValues::MinUiScale,
				FMattekarLocalSettingsValues::MaxUiScale);
			return false;
		}
		Request.UiScales.AddUnique(static_cast<float>(Scale));
	}
	for (const TSharedPtr<FJsonValue>& Value : ReadUiListParam(Params, TEXT("panels")))
	{
		FString Id;
		if (!Value.IsValid() || !Value->TryGetString(Id) || Id.IsEmpty())
		{
			OutError = TEXT("panels must be panel id strings");
			return false;
		}
		const FName PanelId(*Id);
		if (AcUiPanels::FindDescriptor(PanelId) == nullptr && AcUiPanels::FindLiveSurface(World, PanelId) == nullptr)
		{
			OutError = FString::Printf(TEXT("unknown panel id '%s'; known ids: %s"),
				*Id, *DescribeKnownUiPanelIds(World));
			return false;
		}
		Request.Panels.AddUnique(PanelId);
	}
	AcUiLayoutCheck::FReport Report;
	if (!AcUiLayoutCheck::RunLive(World, Request, Report, OutError))
	{
		return false;
	}
	OutResult.Json = AcUiLayoutCheck::ToJson(Report);
	return true;
}

/** The contrast and Text Scale in effect, the player's saved values, and the session override. */
static TSharedRef<FJsonObject> PresentationToJson()
{
	const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	const AcUiPresentation::FSnapshot Effective = AcUiPresentation::Capture();
	Json->SetBoolField(TEXT("high_contrast"), Effective.bHighContrast);
	Json->SetNumberField(TEXT("text_scale"), Effective.TextScale);
	Json->SetNumberField(TEXT("ui_scale"), AcUiPresentation::GetUiScale());
	const UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
	const TSharedRef<FJsonObject> Player = MakeShared<FJsonObject>();
	Player->SetBoolField(TEXT("high_contrast"), Settings->GetHighContrastUi());
	Player->SetNumberField(TEXT("text_scale"), Settings->GetTextScale());
	Player->SetNumberField(TEXT("ui_scale"), Settings->GetUiScale());
	Json->SetObjectField(TEXT("player"), Player);
	const TSharedRef<FJsonObject> Override = MakeShared<FJsonObject>();
	const TOptional<bool> HighContrast = AcUiPresentation::GetHighContrastOverride();
	const TOptional<float> TextScale = AcUiPresentation::GetTextScaleOverride();
	if (HighContrast.IsSet())
	{
		Override->SetBoolField(TEXT("high_contrast"), HighContrast.GetValue());
	}
	else
	{
		Override->SetField(TEXT("high_contrast"), MakeShared<FJsonValueNull>());
	}
	if (TextScale.IsSet())
	{
		Override->SetNumberField(TEXT("text_scale"), TextScale.GetValue());
	}
	else
	{
		Override->SetField(TEXT("text_scale"), MakeShared<FJsonValueNull>());
	}
	const TOptional<float> UiScale = AcUiPresentation::GetUiScaleOverride();
	if (UiScale.IsSet())
	{
		Override->SetNumberField(TEXT("ui_scale"), UiScale.GetValue());
	}
	else
	{
		Override->SetField(TEXT("ui_scale"), MakeShared<FJsonValueNull>());
	}
	Json->SetObjectField(TEXT("session_override"), Override);
	return Json;
}

/**
 * `theme contrast|text_scale|ui_scale value=...` (ADR 0046 P3): a session override for captures. It
 * is never saved; `value=player` hands that part back to the player's setting.
 */
static bool ApplyPresentationOverride(const FString& Op, const FJsonObject& Params, FString& OutError)
{
	FString Text;
	double Number = 0.0;
	const bool bText = Params.TryGetStringField(TEXT("value"), Text);
	const bool bNumber = !bText && Params.TryGetNumberField(TEXT("value"), Number);
	if (Op == TEXT("contrast"))
	{
		if (bText && Text == TEXT("normal"))
		{
			AcUiPresentation::SetHighContrastOverride(false);
		}
		else if (bText && Text == TEXT("high"))
		{
			AcUiPresentation::SetHighContrastOverride(true);
		}
		else if (bText && Text == TEXT("player"))
		{
			AcUiPresentation::SetHighContrastOverride(TOptional<bool>());
		}
		else
		{
			OutError = TEXT("theme op=contrast needs value=normal, high or player");
			return false;
		}
		return true;
	}
	// text_scale, or ui_scale (ADR 0046 P3-17a: the UI Scale in memory only, for layout checks and
	// captures at each scale without the Settings apply that would save it).
	const bool bUiScale = Op == TEXT("ui_scale");
	const double Min = bUiScale ? FMattekarLocalSettingsValues::MinUiScale : FMattekarLocalSettingsValues::MinTextScale;
	const double Max = bUiScale ? FMattekarLocalSettingsValues::MaxUiScale : FMattekarLocalSettingsValues::MaxTextScale;
	if (bText && Text == TEXT("player"))
	{
		if (bUiScale)
		{
			AcUiPresentation::SetUiScaleOverride(TOptional<float>());
		}
		else
		{
			AcUiPresentation::SetTextScaleOverride(TOptional<float>());
		}
		return true;
	}
	if (bText && !Text.IsEmpty() && FCString::IsNumeric(*Text))
	{
		Number = FCString::Atod(*Text);
	}
	else if (!bNumber)
	{
		OutError = FString::Printf(TEXT("theme op=%s needs value=player or a number from %.2f to %.2f"), *Op, Min, Max);
		return false;
	}
	if (Number < Min - UE_KINDA_SMALL_NUMBER || Number > Max + UE_KINDA_SMALL_NUMBER)
	{
		OutError = FString::Printf(TEXT("theme op=%s value %g is outside %.2f to %.2f"), *Op, Number, Min, Max);
		return false;
	}
	if (bUiScale)
	{
		AcUiPresentation::SetUiScaleOverride(static_cast<float>(Number));
	}
	else
	{
		AcUiPresentation::SetTextScaleOverride(static_cast<float>(Number));
	}
	return true;
}

/**
 * `theme reload|dump|contrast|text_scale|ui_scale|overlay` (ADR 0046 P2, P3): the theme and the
 * presentation settings are module-global, so no game world is needed.
 */
static bool ExecuteUiTheme(const FJsonObject& Params, AcUiCommand::FUiActionResult& OutResult, FString& OutError)
{
	FString Op;
	const bool bKnownOp = Params.TryGetStringField(TEXT("op"), Op) && (Op == TEXT("reload") ||
		Op == TEXT("dump") || Op == TEXT("contrast") || Op == TEXT("text_scale") || Op == TEXT("ui_scale") ||
		Op == TEXT("overlay"));
	if (!bKnownOp)
	{
		OutError = TEXT("theme needs op=reload, dump, contrast, text_scale, ui_scale or overlay");
		return false;
	}
	const bool bOverride = Op == TEXT("contrast") || Op == TEXT("text_scale") || Op == TEXT("ui_scale");
	const bool bTakesValue = bOverride || Op == TEXT("overlay");
	if (bTakesValue != Params.HasField(TEXT("value")))
	{
		OutError = bTakesValue ? FString::Printf(TEXT("theme op=%s needs a value"), *Op)
			: FString::Printf(TEXT("theme op=%s takes no value"), *Op);
		return false;
	}
	if (Op == TEXT("reload"))
	{
		AcUiTheme::Reload();
	}
	else if (Op == TEXT("overlay"))
	{
#if UE_BUILD_SHIPPING
		OutError = TEXT("theme op=overlay is a development tool; a shipping build has no session overlay");
		return false;
#else
		// A session overlay for captures (never saved): the asset's path, or none to clear it.
		FString Path;
		if (!Params.TryGetStringField(TEXT("value"), Path) || Path.IsEmpty())
		{
			OutError = TEXT("theme op=overlay needs value=<overlay asset path> or none");
			return false;
		}
		if (!AcUiThemeOverlays::SetSessionOverlay(Path, OutError))
		{
			return false;
		}
#endif
	}
	else if (bOverride && !ApplyPresentationOverride(Op, Params, OutError))
	{
		return false;
	}
	// The override ops report the presentation only; the token dump is for reload, dump and overlay.
	const TSharedRef<FJsonObject> Json = bOverride ? MakeShared<FJsonObject>() : AcUiTheme::ToJson(AcUiTheme::Get());
	Json->SetStringField(TEXT("op"), TEXT("theme"));
	Json->SetStringField(TEXT("theme_op"), Op);
	Json->SetObjectField(TEXT("presentation"), PresentationToJson());
#if !UE_BUILD_SHIPPING
	const FString SessionOverlay = AcUiThemeOverlays::GetSessionOverlayPath();
	if (SessionOverlay.IsEmpty())
	{
		Json->SetField(TEXT("session_overlay"), MakeShared<FJsonValueNull>());
	}
	else
	{
		Json->SetStringField(TEXT("session_overlay"), SessionOverlay);
	}
#endif
	OutResult.Json = Json;
	return true;
}

bool AcUiCommand::Execute(UWorld& World, const FJsonObject& Params, FUiActionResult& OutResult,
	FString& OutError)
{
	OutResult = FUiActionResult();
	OutError.Reset();
	FString Action;
	TArray<FString> Allowed;
	if (!Params.TryGetStringField(TEXT("action"), Action) || !FindUiActionFields(Action, Allowed))
	{
		OutError = FString::Printf(TEXT("unknown action '%s'; actions: %s"), *Action, GAcUiActionList);
		return false;
	}
	for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : Params.Values)
	{
		if (Pair.Key != TEXT("action") && !Allowed.Contains(Pair.Key))
		{
			OutError = FString::Printf(TEXT("'%s' is not a parameter of action '%s'"),
				*Pair.Key, *Action);
			return false;
		}
	}
	if (Action == TEXT("theme"))
	{
		return ExecuteUiTheme(Params, OutResult, OutError);
	}
	if (!World.IsGameWorld())
	{
		OutError = GAcUiNoGameWorld;
		return false;
	}
	if (Action == TEXT("profile"))
	{
		return ExecuteProfile(World, Params, OutResult, OutError);
	}
	const bool bReads = Action == TEXT("list") || Action == TEXT("state") || Action == TEXT("text") ||
		Action == TEXT("layout_check") || Action == TEXT("hit") || Action == TEXT("tooltip");
	// A capture completes on the frame that serves its screenshot, not after a settle.
	const bool bCapture = Action == TEXT("capture");
	if (!bReads && !bCapture)
	{
		OutResult.SettleFrames = 2;
		if (!ReadUiIntegerParam(Params, TEXT("settle_frames"), 0, 10, OutResult.SettleFrames, OutError))
		{
			return false;
		}
	}
	if (Action == TEXT("escape"))
	{
		return RunUiFocusAction(TEXT("escape"), OutResult, OutError,
			[&]() { return ExecuteUiEscape(World, OutResult, OutError); });
	}
	if (Action == TEXT("layout_check"))
	{
		return ExecuteUiLayoutCheck(World, Params, OutResult, OutError);
	}
	if (Action == TEXT("hit"))
	{
		return ExecuteUiHit(World, Params, OutResult, OutError);
	}
#if !UE_BUILD_SHIPPING
	if (Action == TEXT("chat"))
	{
		return ExecuteChat(World, Params, OutResult, OutError);
	}
	if (Action == TEXT("world_tooltip"))
	{
		return ExecuteWorldTooltip(World, Params, OutResult, OutError);
	}
	if (Action == TEXT("wheel"))
	{
		return ExecuteWheel(World, Params, OutResult, OutError);
	}
	if (Action == TEXT("press"))
	{
		return ExecutePress(World, Params, OutResult, OutError);
	}
	if (Action == TEXT("hover"))
	{
		return ExecuteHover(World, Params, OutResult, OutError);
	}
	if (Action == TEXT("pointer_hold"))
	{
		return ExecutePointerHold(World, Params, OutResult, OutError);
	}
	if (Action == TEXT("type"))
	{
		return ExecuteType(Params, OutResult, OutError);
	}
#endif
	FString Id;
	const bool bHasId = Params.HasField(TEXT("id"));
	if (bHasId && (!Params.TryGetStringField(TEXT("id"), Id) || Id.IsEmpty()))
	{
		OutError = TEXT("id must be a panel id string");
		return false;
	}
	if (!bReads && !bCapture && !bHasId)
	{
		OutError = FString::Printf(TEXT("action '%s' needs an id"), *Action);
		return false;
	}
	if (Action == TEXT("state") && !bHasId)
	{
		OutError = TEXT("state needs an id; use list for every panel");
		return false;
	}
	if (Action == TEXT("tooltip") && !bHasId)
	{
		OutError = TEXT("tooltip needs an id: the panel whose widget to read");
		return false;
	}
	if (Action == TEXT("focus") && Id == TEXT("game"))
	{
		return RunUiFocusAction(TEXT("focus"), OutResult, OutError,
			[&]() { return ExecuteUiFocus(World, OutResult, OutError); });
	}
	if (Action == TEXT("focus") && Id == TEXT("Chat"))
	{
		return RunUiFocusAction(TEXT("focus"), OutResult, OutError,
			[&]() { return ExecuteUiFocusChat(World, OutResult); });
	}
	if (Action == TEXT("focus") && Id == TEXT("PreWorld"))
	{
		return RunUiFocusAction(TEXT("focus"), OutResult, OutError,
			[&]() { return ExecuteUiFocusPreWorld(World, OutResult); });
	}
	// "all" is the console's word for every visible panel (the MCP tool omits id).
	const bool bAllPanels = bCapture && Id == TEXT("all");
	const FName PanelId(*Id);
	if (bHasId && !bAllPanels && AcUiPanels::FindDescriptor(PanelId) == nullptr &&
		AcUiPanels::FindLiveSurface(World, PanelId) == nullptr)
	{
		OutError = FString::Printf(TEXT("unknown panel id '%s'; known ids: %s"),
			*Id, *DescribeKnownUiPanelIds(World));
		return false;
	}
#if !UE_BUILD_SHIPPING
	if (Action == TEXT("tooltip"))
	{
		return AcUiTooltipPreview::Execute(World, PanelId, Params, OutResult, OutError);
	}
#endif
	if (bCapture)
	{
		return ExecuteUiCapture(bHasId && !bAllPanels ? PanelId : NAME_None, Params, OutResult, OutError);
	}
#if !UE_BUILD_SHIPPING
	if (Action == TEXT("click") || Action == TEXT("drag"))
	{
		return AcUiPointer::Execute(World, Action, PanelId, Params, OutResult, OutError);
	}
	if (Action == TEXT("scroll"))
	{
		return AcUiPointer::ExecuteScroll(World, PanelId, Params, OutResult, OutError);
	}
	if (Action == TEXT("choose"))
	{
		return ExecuteChoose(World, PanelId, Params, OutResult, OutError);
	}
#endif
	if (Action == TEXT("focus"))
	{
		return RunUiFocusAction(TEXT("focus"), OutResult, OutError,
			[&]() { return ExecuteUiActivate(World, PanelId, OutResult, OutError); });
	}
	if (!bReads)
	{
		return ExecuteUiControl(World, Action, PanelId, Params, OutResult, OutError);
	}
	bool bIncludeContent = false;
	bool bAllRuns = false;
	if (!ReadUiBoolParam(Params, TEXT("include_content"), bIncludeContent, OutError) ||
		!ReadUiBoolParam(Params, TEXT("all_runs"), bAllRuns, OutError))
	{
		return false;
	}
	FAcUiSnapshot Snapshot;
	if (!AcUiPanels::Snapshot(World, Snapshot))
	{
		OutError = TEXT("the game world has no game viewport");
		return false;
	}
	if (Action == TEXT("text"))
	{
		OutResult.Json = BuildUiTextReport(Snapshot, bHasId ? PanelId : NAME_None,
			bIncludeContent, bAllRuns);
		return true;
	}
	const TSharedRef<FJsonObject> Json = AcUiPanels::SnapshotToJson(Snapshot);
	if (Action == TEXT("state"))
	{
		// The globals, plus the one requested record.
		Json->RemoveField(TEXT("panels"));
		if (const FAcUiPanelState* State = Snapshot.Panels.FindByPredicate(
			[PanelId](const FAcUiPanelState& Candidate) { return Candidate.Id == PanelId; }))
		{
			Json->SetObjectField(TEXT("panel"), AcUiPanels::PanelStateToJson(*State));
		}
	}
	OutResult.Json = Json;
	return true;
}

bool AcUiCommand::Complete(UWorld& World, const FUiActionResult& Result, FString& OutJson)
{
	OutJson.Reset();
	if (!Result.Json.IsValid())
	{
		OutJson = TEXT("the action produced no result");
		return false;
	}
	if (Result.OnSettled)
	{
		Result.OnSettled(*Result.Json);
	}
	if (!Result.StatePanelId.IsNone() || Result.bEscapeStackAfter || Result.bKeyboardFocus)
	{
		FAcUiSnapshot Snapshot;
		if (!AcUiPanels::Snapshot(World, Snapshot))
		{
			OutJson = TEXT("the game world has no game viewport");
			return false;
		}
		// False explains a null rect_px: a minimized editor lays nothing out.
		Result.Json->SetBoolField(TEXT("viewport_drawing"), Snapshot.bViewportDrawing);
		if (const FAcUiPanelState* State = Snapshot.Panels.FindByPredicate(
			[&Result](const FAcUiPanelState& Candidate) { return Candidate.Id == Result.StatePanelId; }))
		{
			Result.Json->SetObjectField(TEXT("state"), AcUiPanels::PanelStateToJson(*State));
		}
		if (Result.bEscapeStackAfter)
		{
			Result.Json->SetArrayField(TEXT("escape_stack_after"), UiNamesToJson(Snapshot.EscapeStack));
		}
		if (Result.bKeyboardFocus)
		{
			Result.Json->SetObjectField(TEXT("keyboard_focus"),
				AcUiPanels::FocusReportToJson(Snapshot.KeyboardFocus));
		}
	}
	OutJson = UiJsonToLine(Result.Json.ToSharedRef());
	return true;
}

bool AcUiCommand::StartCapture(UWorld& World, const FUiActionResult& Result,
	TFunction<void(bool bSucceeded, const FString& ManifestJsonOrError)> OnFinished,
	FString& OutManifestPathOrError)
{
	OutManifestPathOrError.Reset();
	if (!Result.bCapture)
	{
		OutManifestPathOrError = TEXT("the action is not a capture");
		return false;
	}
#if UE_BUILD_SHIPPING
	OutManifestPathOrError = TEXT("capture is not available in shipping builds");
	return false;
#else
	FString Error;
	if (!AcPanelCapture::Begin(World, Result.CapturePanelId, Result.CaptureName, Result.CapturePaddingUnits,
		MoveTemp(OnFinished), OutManifestPathOrError, Error))
	{
		OutManifestPathOrError = Error;
		return false;
	}
	return true;
#endif
}

bool AcUiCommand::RunSync(UWorld& World, const FJsonObject& Params, FString& OutJson)
{
	FUiActionResult Result;
	if (!Execute(World, Params, Result, OutJson))
	{
		return false;
	}
	if (!Result.bCapture)
	{
		return Complete(World, Result, OutJson);
	}
	// The capture completes on a later frame: report where its manifest will appear.
	FString ManifestPath;
	if (!StartCapture(World, Result, nullptr, ManifestPath))
	{
		OutJson = ManifestPath;
		return false;
	}
	const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("op"), TEXT("capture"));
	Json->SetBoolField(TEXT("queued"), true);
	Json->SetStringField(TEXT("manifest"), ManifestPath);
	OutJson = UiJsonToLine(Json);
	return true;
}

static TSharedPtr<FJsonValue> ParseUiConsoleScalar(const FString& Token)
{
	if (Token == TEXT("true") || Token == TEXT("false"))
	{
		return MakeShared<FJsonValueBoolean>(Token == TEXT("true"));
	}
	if (FCString::IsNumeric(*Token))
	{
		return MakeShared<FJsonValueNumber>(FCString::Atod(*Token));
	}
	return MakeShared<FJsonValueString>(Token);
}

/** The params an action's leading positional tokens fill, in order: the panel id, and more for pointer ops. */
static TArray<const TCHAR*> GetUiPositionalFields(const FString& Action)
{
	if (Action == TEXT("click") || Action == TEXT("tooltip") || Action == TEXT("scroll") || Action == TEXT("choose"))
	{
		return {TEXT("id"), TEXT("widget")};
	}
	if (Action == TEXT("drag"))
	{
		return {TEXT("id"), TEXT("handle"), TEXT("dx"), TEXT("dy")};
	}
	if (Action == TEXT("theme"))
	{
		return {TEXT("op"), TEXT("value")};
	}
	if (Action == TEXT("profile"))
	{
		return {TEXT("op"), TEXT("gid")};
	}
	if (Action == TEXT("chat") || Action == TEXT("world_tooltip"))
	{
		return {TEXT("op")};
	}
	if (Action == TEXT("type"))
	{
		return {TEXT("value")};
	}
	if (Action == TEXT("hit") || Action == TEXT("wheel") || Action == TEXT("press") || Action == TEXT("hover"))
	{
		return {TEXT("x"), TEXT("y")};
	}
	return {TEXT("id")};
}

bool AcUiCommand::ParseConsoleArgs(const TArray<FString>& Args, FJsonObject& OutParams)
{
	OutParams.Values.Reset();
	if (Args.IsEmpty() || Args[0].IsEmpty() || Args[0].Contains(TEXT("=")))
	{
		return false;
	}
	OutParams.SetStringField(TEXT("action"), Args[0]);
	const TArray<const TCHAR*> Positional = GetUiPositionalFields(Args[0]);
	bool bKeyValueSeen = false;
	for (int32 Index = 1; Index < Args.Num(); ++Index)
	{
		const FString& Token = Args[Index];
		FString Key;
		FString Value;
		if (!Token.Split(TEXT("="), &Key, &Value))
		{
			// Positional tokens come right after the action, before any key=value.
			const int32 Slot = Index - 1;
			if (bKeyValueSeen || !Positional.IsValidIndex(Slot) || Token.IsEmpty())
			{
				return false;
			}
			// Names stay strings; a drag's dx and dy, and a hit's x and y, are numbers.
			const bool bNumber = FCString::Strcmp(Positional[Slot], TEXT("dx")) == 0 ||
				FCString::Strcmp(Positional[Slot], TEXT("dy")) == 0 ||
				FCString::Strcmp(Positional[Slot], TEXT("x")) == 0 ||
				FCString::Strcmp(Positional[Slot], TEXT("y")) == 0;
			if (bNumber)
			{
				OutParams.SetField(Positional[Slot], ParseUiConsoleScalar(Token));
			}
			else
			{
				OutParams.SetStringField(Positional[Slot], Token);
			}
			continue;
		}
		bKeyValueSeen = true;
		if (Key.IsEmpty() || Value.IsEmpty() || Value.Contains(TEXT("=")) ||
			OutParams.HasField(Key))
		{
			return false;
		}
		if (!Value.Contains(TEXT(",")))
		{
			OutParams.SetField(Key, ParseUiConsoleScalar(Value));
			continue;
		}
		TArray<FString> Parts;
		Value.ParseIntoArray(Parts, TEXT(","), false);
		TArray<TSharedPtr<FJsonValue>> Items;
		for (const FString& Part : Parts)
		{
			if (Part.IsEmpty())
			{
				return false;
			}
			Items.Add(ParseUiConsoleScalar(Part));
		}
		OutParams.SetArrayField(Key, Items);
	}
	return true;
}

#if !UE_BUILD_SHIPPING
static void RunUiConsoleCommand(const TArray<FString>& Args, UWorld* World, FOutputDevice& Output)
{
	FJsonObject Params;
	if (!AcUiCommand::ParseConsoleArgs(Args, Params))
	{
		Output.Log(TEXT("ERROR: usage: ac.Ui <action> [id] [key=value ...]"));
		return;
	}
	if (World == nullptr)
	{
		Output.Logf(TEXT("ERROR: %s"), GAcUiNoGameWorld);
		return;
	}
	FString Action;
	Params.TryGetStringField(TEXT("action"), Action);
	const bool bNeedsIdleSlate = Action == TEXT("click") || Action == TEXT("drag") ||
		Action == TEXT("focus") || Action == TEXT("escape");
	if (bNeedsIdleSlate && FSlateApplication::IsInitialized() && FSlateApplication::Get().IsProcessingInput())
	{
		// A typed console line arrives inside a key event. Pointer and focus tooling needs
		// to run outside that dispatch, so defer it and report through the log.
		const TSharedRef<FJsonObject> Deferred = MakeShared<FJsonObject>(Params);
		const TWeakObjectPtr<UWorld> WeakWorld = World;
		FTSTicker::GetCoreTicker().AddTicker(TEXT("ac.Ui pointer"), 0.0f, [WeakWorld, Deferred](float)
		{
			FString Line = GAcUiNoGameWorld;
			const bool bOk = WeakWorld.IsValid() && AcUiCommand::RunSync(*WeakWorld.Get(), *Deferred, Line);
			UE_LOG(LogAcUi, Display, TEXT("AC_UI %s%s"), bOk ? TEXT("") : TEXT("ERROR: "), *Line);
			return false;
		});
		Output.Logf(TEXT("{\"op\":\"%s\",\"queued\":true,\"log\":\"AC_UI\"}"), *Action);
		return;
	}
	FString Json;
	if (!AcUiCommand::RunSync(*World, Params, Json))
	{
		Output.Logf(TEXT("ERROR: %s"), *Json);
		return;
	}
	Output.Log(Json);
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GAcUiConsoleCommand(
	TEXT("ac.Ui"),
	TEXT("ADR 0046 native UI panels as JSON, acting at once (no settle): ac.Ui list | "
		"state <id> | open <id> [tab=N] | close <id> | toggle <id> | focus game|<window id> | escape | "
		"text [id] [include_content=true] [all_runs=true] | click <id> <widget> [button=right] [count=2] "
		"[allow_destructive=true] (PreWorld: Delete, its confirmation, Create and Quit need it) [persist=true] (EditHud's "
		"element menu, in Edit HUD) | "
		"drag <id> title|grip <dx> <dy> [persist=true] (Edit HUD only) | drag <id> widget <dx> <dy> widget=<name> (layout units; typed into "
		"the console, queued to the next tick and printed as an AC_UI log line) | tooltip <id> <widget> "
		"(the widget's tooltip rendered offscreen: its text, and a PNG) | capture <id|all> [name=N] [padding=U] "
		"(queued: done on the AC_UI_CAPTURE PASS log line or manifest.json, failed on AC_UI_CAPTURE FAIL "
		"or manifest.error.json in the same folder, settled within 30 s) | layout_check "
		"[layout=default|current] [resolutions=WxH,...] [ui_scales=S,...] [panels=Id,...] | "
		"theme reload|dump (the UI theme: re-read theme.json and repaint, or print it) | "
		"theme contrast normal|high|player, theme text_scale <0.75-1.5>|player and theme ui_scale "
		"<0.75-1.5>|player (a session override for captures and layout checks, never saved; a Settings "
		"apply or the end of play clears it) | "
		"profile status|reset|revert|save_default|copy <gid> (the in-world character's layout profile) | "
		"profile readonly value=on|off (tooling: the profile writes no file until off or the end of play) | "
		"hit <x> <y> (layout units: would a click there stay with the UI, and which panels' blockers are "
		"under it) | focus Chat (keyboard focus into the chat entry: the viewport_cursor_hidden recovery) | "
		"focus PreWorld (keyboard focus into the pre-world screen: the recovery there)."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&RunUiConsoleCommand));
#endif
