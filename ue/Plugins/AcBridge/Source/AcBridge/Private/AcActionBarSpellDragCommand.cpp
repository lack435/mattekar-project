// ADR 0035 P1 (#2191): ac.ActionBar.SpellDrag, a development helper that drives the action bar's spell
// drag and drop without the OS pointer. A UMG drag never starts from tooling (docs/harness.md "ac_ui
// reference": pointer ops), so this builds the same UAcSpellDragOperation a row or slot builds and hands
// it to the same handlers Slate's drop and cancellation call: UAcActionBarWidget::DeliverSpellDrop
// (a release over the bar) and UAcActionBarSlotWidget::HandleSpellDragEnded (a release nothing took, or
// Escape). The edit then goes through the domain and the bridge exactly as a player's does. Its sibling
// ac.ActionBar.Input (#2227) casts a slot and steps the spell tab the same way.

#include "AcActionBar.h"
#include "AcActionBarDomain.h"
#include "AcActionBarSlotWidget.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcMagicDomain.h"
#include "AcMagicModel.h"
#include "AcSpellBarWindows.h"
#include "AcSpellDragOperation.h"
#include "AcActionBarSpellDrop.h"
#include "Kit/AcUiItemSlot.h"
#include "Containers/Ticker.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Templates/SharedPointer.h"

#if !UE_BUILD_SHIPPING

static const TCHAR* SpellDropVerdictName(EAcUiItemSlotDrop Verdict)
{
	switch (Verdict)
	{
	case EAcUiItemSlotDrop::Accept: return TEXT("accept");
	case EAcUiItemSlotDrop::Reject: return TEXT("reject");
	default: return TEXT("none");
	}
}

static void RunSpellDragCommand(const TArray<FString>& Args, UWorld* World)
{
	UAcBridgeSubsystem* Subsystem = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	UAcActionBarDomain* Domain = Subsystem ? Subsystem->GetDomain<UAcActionBarDomain>() : nullptr;
	UAcActionBarWidget* Bar = Domain ? Domain->GetActionBarWidget() : nullptr;
	const FString Op = Args.Num() > 0 ? Args[0].ToLower() : FString();
	if (Bar == nullptr)
	{
		UE_LOG(LogAcUi, Warning, TEXT("ac.ActionBar.SpellDrag %s: refused=no_action_bar"), *Op);
		return;
	}
	const int32 First = Args.Num() > 1 ? FCString::Atoi(*Args[1]) : INDEX_NONE;
	const int32 Second = Args.Num() > 2 ? FCString::Atoi(*Args[2]) : INDEX_NONE;
	if (Op == TEXT("feedback"))
	{
		// The centre-screen line an answer posts: <AcSpellFavoriteResult> (a landed edit posts none), or "timeout".
		const bool bTimedOut = Args.Num() > 1 && Args[1].Equals(TEXT("timeout"), ESearchCase::IgnoreCase);
		const FText Posted = Domain->PostFavoriteOutcome(
			bTimedOut ? 0u : static_cast<uint32>(FMath::Max(First, 0)), bTimedOut);
		UE_LOG(LogAcUi, Display, TEXT("ac.ActionBar.SpellDrag feedback posted='%s'"), *Posted.ToString());
		return;
	}
	if (Op == TEXT("clear"))
	{
		Bar->PreviewSpellDrop(nullptr, INDEX_NONE);
		Bar->PreviewSpellTabDrop(nullptr, INDEX_NONE);
		UE_LOG(LogAcUi, Display, TEXT("ac.ActionBar.SpellDrag clear"));
		return;
	}
	if (Op == TEXT("tab") || Op == TEXT("tabpreview"))
	{
		// #2196: a learned spell's row from the Magic window released (or held) over tab number <tab> + 1.
		const UAcMagicDomain* Magic = Subsystem->GetDomain<UAcMagicDomain>();
		const UAcMagicModel* Model = Magic ? Magic->GetModel() : nullptr;
		const FAcMagicSpellValue* Spell = Model ? Model->FindSpell(First) : nullptr;
		UAcSpellDragOperation* Drag = AcSpellDrag::MakeOperation(*Bar, World, First,
			Spell ? Spell->IconId : 0, 0, Spell ? Spell->Name : FString(), FAcUiItemArt());
		Drag->Source = EAcSpellDragSource::Spellbook;
		if (Op == TEXT("tabpreview"))
		{
			Bar->PreviewSpellTabDrop(Drag, Second);
			UE_LOG(LogAcUi, Display, TEXT("ac.ActionBar.SpellDrag tabpreview spell=%d tab=%d verdict=%s"),
				First, Second, SpellDropVerdictName(Bar->GetSpellTabDropVerdict(*Drag, Second)));
			return;
		}
		Drag->bDropHandled = true;
		const EAcUiItemSlotDrop Verdict = Bar->DeliverSpellTabDrop(*Drag, Second);
		UE_LOG(LogAcUi, Display, TEXT("ac.ActionBar.SpellDrag tab spell=%d tab=%d verdict=%s pending=%d"),
			First, Second, SpellDropVerdictName(Verdict), Domain->IsFavoriteEditPending() ? 1 : 0);
		return;
	}
	if (Op == TEXT("place") || Op == TEXT("preview"))
	{
		// A learned spell's row from the Magic window: <spell id> <insert index>.
		const UAcMagicDomain* Magic = Subsystem->GetDomain<UAcMagicDomain>();
		const UAcMagicModel* Model = Magic ? Magic->GetModel() : nullptr;
		const FAcMagicSpellValue* Spell = Model ? Model->FindSpell(First) : nullptr;
		UAcSpellDragOperation* Drag = AcSpellDrag::MakeOperation(*Bar, World, First,
			Spell ? Spell->IconId : 0, 0, Spell ? Spell->Name : FString(), FAcUiItemArt());
		Drag->Source = EAcSpellDragSource::Spellbook;
		if (Op == TEXT("preview"))
		{
			Bar->PreviewSpellDrop(Drag, Second);
			UE_LOG(LogAcUi, Display, TEXT("ac.ActionBar.SpellDrag preview spell=%d index=%d verdict=%s"),
				First, Second, SpellDropVerdictName(Bar->GetShownInsertVerdict()));
			return;
		}
		Drag->bDropHandled = true;
		const EAcUiItemSlotDrop Verdict = Bar->DeliverSpellDrop(*Drag, Second);
		UE_LOG(LogAcUi, Display, TEXT("ac.ActionBar.SpellDrag place spell=%d index=%d verdict=%s pending=%d"),
			First, Second, SpellDropVerdictName(Verdict), Domain->IsFavoriteEditPending() ? 1 : 0);
		return;
	}
	if (Op == TEXT("window"))
	{
		// #2590: a slot's spell from one split window released over another's slots: window <from> <slot> <to> <index>,
		// a window named by its main tab id ("1"-"8"), "-" for the spell bar itself.
		UAcSpellBarWindows* Windows = Domain->GetSpellBarWindows();
		const auto WindowKey = [](const FString& Arg) { return Arg == TEXT("-") ? FString() : Arg; };
		UAcActionBarWidget* From = Windows && Args.Num() > 4 ? Windows->FindWindow(WindowKey(Args[1])) : nullptr;
		UAcActionBarWidget* To = Windows && Args.Num() > 4 ? Windows->FindWindow(WindowKey(Args[3])) : nullptr;
		UAcActionBarSlotWidget* FromSlot = From ? From->GetSpellSlot(FCString::Atoi(*Args[2])) : nullptr;
		UAcSpellDragOperation* WindowDrag = FromSlot ? FromSlot->MakeSpellDrag() : nullptr;
		if (To == nullptr || WindowDrag == nullptr)
		{
			UE_LOG(LogAcUi, Warning, TEXT("ac.ActionBar.SpellDrag window: refused=no_window_or_spell"));
			return;
		}
		WindowDrag->bDropHandled = true;
		const EAcUiItemSlotDrop Verdict = To->DeliverSpellDrop(*WindowDrag, FCString::Atoi(*Args[4]));
		UE_LOG(LogAcUi, Display, TEXT("ac.ActionBar.SpellDrag window from=%s slot=%s to=%s index=%s spell=%lld "
			"source_tab=%d verdict=%s pending=%d"), *Args[1], *Args[2], *Args[3], *Args[4], WindowDrag->SpellId,
			WindowDrag->SourceTab, SpellDropVerdictName(Verdict), Domain->IsFavoriteEditPending() ? 1 : 0);
		return;
	}
	if (Op == TEXT("cells"))
	{
		// #2590 PR5: the cells window <window> ("-" the spell bar) shows for its tab, a gap as 0.
		UAcSpellBarWindows* Windows = Domain->GetSpellBarWindows();
		UAcActionBarWidget* Window = Windows && Args.Num() > 1
			? Windows->FindWindow(Args[1] == TEXT("-") ? FString() : Args[1]) : nullptr;
		if (Window == nullptr)
		{
			UE_LOG(LogAcUi, Warning, TEXT("ac.ActionBar.SpellDrag cells: refused=no_window"));
			return;
		}
		TArray<FString> Parts;
		for (const int32 Cell : Window->GetShownCells())
		{
			Parts.Add(FString::FromInt(Cell));
		}
		UE_LOG(LogAcUi, Display, TEXT("ac.ActionBar.SpellDrag cells window=%s tab=%d shown=%d cells=[%s]"), *Args[1],
			Window->GetShownActiveTab() + 1, Window->AreCellsShown() ? 1 : 0, *FString::Join(Parts, TEXT(",")));
		return;
	}
	if (Op == TEXT("cell") || Op == TEXT("cellpreview"))
	{
		// #2590 PR5: a slot's spell from one split window released over (or held over) cell <cell> of another (or the
		// same): cell <from> <slot> <to> <cell>. A gap, or a cell past the last spell, is dropped into; a spell's cell is
		// inserted before.
		UAcSpellBarWindows* Windows = Domain->GetSpellBarWindows();
		const auto WindowKey = [](const FString& Arg) { return Arg == TEXT("-") ? FString() : Arg; };
		UAcActionBarWidget* From = Windows && Args.Num() > 4 ? Windows->FindWindow(WindowKey(Args[1])) : nullptr;
		UAcActionBarWidget* To = Windows && Args.Num() > 4 ? Windows->FindWindow(WindowKey(Args[3])) : nullptr;
		UAcActionBarSlotWidget* FromSlot = From ? From->GetSpellSlot(FCString::Atoi(*Args[2])) : nullptr;
		UAcSpellDragOperation* CellDrag = FromSlot ? FromSlot->MakeSpellDrag() : nullptr;
		if (To == nullptr || CellDrag == nullptr || !To->AreCellsShown())
		{
			UE_LOG(LogAcUi, Warning, TEXT("ac.ActionBar.SpellDrag %s: refused=no_window_spell_or_cells from=%d slot=%d "
				"to=%d cells=%d"), *Op, From != nullptr ? 1 : 0, FromSlot != nullptr ? 1 : 0, To != nullptr ? 1 : 0,
				To != nullptr && To->AreCellsShown() ? 1 : 0);
			return;
		}
		const int32 Cell = FMath::Max(0, FCString::Atoi(*Args[4]));
		const TArray<int32>& Cells = To->GetShownCells();
		const bool bIntoGap = Cell >= Cells.Num() || Cells[Cell] == 0;
		if (Op == TEXT("cellpreview"))
		{
			To->PreviewSpellCellDrop(CellDrag, Cell, bIntoGap);
			UE_LOG(LogAcUi, Display, TEXT("ac.ActionBar.SpellDrag cellpreview cell=%d gap=%d verdict=%s"), Cell,
				bIntoGap ? 1 : 0, SpellDropVerdictName(To->GetShownInsertVerdict()));
			return;
		}
		CellDrag->bDropHandled = true;
		const EAcUiItemSlotDrop Verdict = To->DeliverSpellCellDrop(*CellDrag, Cell, bIntoGap);
		UE_LOG(LogAcUi, Display, TEXT("ac.ActionBar.SpellDrag cell from=%s slot=%s to=%s cell=%d gap=%d spell=%lld "
			"verdict=%s pending=%d"), *Args[1], *Args[2], *Args[3], Cell, bIntoGap ? 1 : 0, CellDrag->SpellId,
			SpellDropVerdictName(Verdict), Domain->IsFavoriteEditPending() ? 1 : 0);
		return;
	}
	UAcActionBarSlotWidget* Slot = Bar->GetSpellSlot(First);
	UAcSpellDragOperation* Drag = Slot ? Slot->MakeSpellDrag() : nullptr;
	if (Drag == nullptr)
	{
		UE_LOG(LogAcUi, Warning, TEXT("ac.ActionBar.SpellDrag %s: refused=no_spell_in_slot slot=%d"), *Op, First);
		return;
	}
	if (Op == TEXT("move"))
	{
		// A slot's spell released over the bar at <insert index>: a reorder.
		Drag->bDropHandled = true;
		const EAcUiItemSlotDrop Verdict = Bar->DeliverSpellDrop(*Drag, Second);
		UE_LOG(LogAcUi, Display, TEXT("ac.ActionBar.SpellDrag move slot=%d index=%d verdict=%s pending=%d"),
			First, Second, SpellDropVerdictName(Verdict), Domain->IsFavoriteEditPending() ? 1 : 0);
	}
	else if (Op == TEXT("slottab"))
	{
		// #2196: a slot's spell released over tab number <tab> + 1: a move to that tab.
		Drag->bDropHandled = true;
		const EAcUiItemSlotDrop Verdict = Bar->DeliverSpellTabDrop(*Drag, Second);
		UE_LOG(LogAcUi, Display, TEXT("ac.ActionBar.SpellDrag slottab slot=%d tab=%d verdict=%s pending=%d"),
			First, Second, SpellDropVerdictName(Verdict), Domain->IsFavoriteEditPending() ? 1 : 0);
	}
	else if (Op == TEXT("off") || Op == TEXT("escape"))
	{
		// A slot's spell released where nothing takes it (off), or the drag ended by Escape.
		const bool bRemoved = Slot->HandleSpellDragEnded(*Drag, Op == TEXT("off"));
		UE_LOG(LogAcUi, Display, TEXT("ac.ActionBar.SpellDrag %s slot=%d spell=%lld removal_sent=%d"),
			*Op, First, Drag->SpellId, bRemoved ? 1 : 0);
	}
	else
	{
		UE_LOG(LogAcUi, Warning, TEXT("ac.ActionBar.SpellDrag: unknown op '%s'"), *Op);
	}
}

// #2227: the bar's other inputs, for a live check without the OS: cast slot <n> as its double-click and
// action_bar.<n+1> do, and step the open spell tab as retail's four tab keys do.
static void RunActionBarInputCommand(const TArray<FString>& Args, UWorld* World)
{
	UAcBridgeSubsystem* Subsystem = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	UAcActionBarDomain* Domain = Subsystem ? Subsystem->GetDomain<UAcActionBarDomain>() : nullptr;
	UAcActionBarWidget* Bar = Domain ? Domain->GetActionBarWidget() : nullptr;
	const FString Op = Args.Num() > 0 ? Args[0].ToLower() : FString();
	const FString Value = Args.Num() > 1 ? Args[1].ToLower() : FString();
	if (Bar == nullptr)
	{
		UE_LOG(LogAcUi, Warning, TEXT("ac.ActionBar.Input %s: refused=no_action_bar"), *Op);
		return;
	}
	if (Op == TEXT("cast"))
	{
		Bar->CastSlot(FCString::Atoi(*Value));
		UE_LOG(LogAcUi, Display, TEXT("ac.ActionBar.Input cast slot=%s"), *Value);
		return;
	}
	if (Op == TEXT("key"))
	{
		// #7372: action_bar.<n+1>'s press, as HandleShortcutKeys delivers it.
		Bar->CastKeySlot(FCString::Atoi(*Value));
		UE_LOG(LogAcUi, Display, TEXT("ac.ActionBar.Input key slot=%s"), *Value);
		return;
	}
	if (Op == TEXT("slotkey") && Args.Num() > 2)
	{
		// #7372: spell_bar.<tab+1>.<slot+1>'s press.
		const bool bSent = Domain->CastSpellBarSlotKey(FCString::Atoi(*Args[1]), FCString::Atoi(*Args[2]));
		UE_LOG(LogAcUi, Display, TEXT("ac.ActionBar.Input slotkey tab=%s slot=%s sent=%d"), *Args[1], *Args[2],
			bSent ? 1 : 0);
		return;
	}
	if (Op == TEXT("select"))
	{
		// A single click on slot <n>.
		Bar->SelectSlot(FCString::Atoi(*Value));
		UE_LOG(LogAcUi, Display, TEXT("ac.ActionBar.Input select slot=%s"), *Value);
		return;
	}
	if (Op == TEXT("selected"))
	{
		// #7372: the open tab and its selected spell, as the selection frame shows it.
		const FAcUiActionBarState* State = Domain->GetActionBarState();
		const bool bTab = State != nullptr && State->Tabs.IsValidIndex(State->ActiveTab);
		UE_LOG(LogAcUi, Display, TEXT("ac.ActionBar.Input selected tab=%d spell=%lld"), bTab ? State->ActiveTab : -1,
			bTab ? State->Tabs[State->ActiveTab].SelectedSpellId : 0);
		return;
	}
	if (Op == TEXT("trace"))
	{
		// #2318: log the bar's frame once a frame for <frames> frames (as painted: cached geometry), so a live tab
		// switch can be checked for a frame whose height or place differs.
		const int32 Frames = FMath::Clamp(Value.IsEmpty() ? 600 : FCString::Atoi(*Value), 1, 6000);
		TWeakObjectPtr<UAcActionBarWidget> WeakBar(Bar);
		TSharedRef<int32> Left = MakeShared<int32>(Frames);
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakBar, Left](float DeltaTime)
		{
			(void)DeltaTime;
			UAcActionBarWidget* Traced = WeakBar.Get();
			if (Traced == nullptr || --(*Left) < 0)
			{
				UE_LOG(LogAcUi, Display, TEXT("ac.ActionBar.Input trace end"));
				return false;
			}
			const FAcHudPanelLayoutFacts Facts = Traced->MeasureLayoutFacts();
			const FVector2D Min = Facts.LiveRectLocal.Min;
			const FVector2D Size = Facts.bHasLiveRect ? Facts.LiveRectLocal.GetSize() : FVector2D::ZeroVector;
			UE_LOG(LogAcUi, Display, TEXT("ac.ActionBar.Input trace frame=%llu tab=%d live=%d rect=%.1f,%.1f,%.1f,%.1f desired=%.1f,%.1f"),
				static_cast<uint64>(GFrameCounter), Traced->GetShownActiveTab(), Facts.bHasLiveRect ? 1 : 0, Min.X, Min.Y,
				Size.X, Size.Y, Facts.CurrentSize.X, Facts.CurrentSize.Y);
			return true;
		}), 0.0f);
		UE_LOG(LogAcUi, Display, TEXT("ac.ActionBar.Input trace frames=%d"), Frames);
		return;
	}
	if (Op == TEXT("tab"))
	{
		const TMap<FString, EAcSpellTabStep> Steps = {
			{TEXT("next"), EAcSpellTabStep::Next}, {TEXT("previous"), EAcSpellTabStep::Previous},
			{TEXT("first"), EAcSpellTabStep::First}, {TEXT("last"), EAcSpellTabStep::Last}};
		if (const EAcSpellTabStep* Step = Steps.Find(Value))
		{
			const bool bSent = Domain->StepSpellTab(*Step);
			UE_LOG(LogAcUi, Display, TEXT("ac.ActionBar.Input tab %s sent=%d"), *Value, bSent ? 1 : 0);
			return;
		}
	}
	UE_LOG(LogAcUi, Warning, TEXT("ac.ActionBar.Input: unknown '%s %s'"), *Op, *Value);
}

// #2528 S2: the bar at a shape and scroll for this session (never recorded), for the UI gallery's captures; clear puts
// its size and scroll back.
static void RunActionBarPreviewCommand(const TArray<FString>& Args, UWorld* World)
{
	UAcBridgeSubsystem* Subsystem = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	UAcActionBarDomain* Domain = Subsystem ? Subsystem->GetDomain<UAcActionBarDomain>() : nullptr;
	UAcActionBarWidget* Bar = Domain ? Domain->GetActionBarWidget() : nullptr;
	const FString Op = Args.Num() > 0 ? Args[0].ToLower() : FString();
	if (Bar == nullptr)
	{
		UE_LOG(LogAcUi, Warning, TEXT("ac.ActionBar.Preview %s: refused=no_action_bar"), *Op);
		return;
	}
	if (Op == TEXT("shape") && Args.Num() > 2)
	{
		const bool bVertical = Args.Num() > 3 && Args[3].Equals(TEXT("vertical"), ESearchCase::IgnoreCase);
		Bar->PreviewGridForTooling(FIntPoint(FCString::Atoi(*Args[1]), FCString::Atoi(*Args[2])), bVertical);
		UE_LOG(LogAcUi, Display, TEXT("ac.ActionBar.Preview shape %s vertical=%d compact=%d"),
			*Bar->GetGridShape().ToString(), Bar->IsVerticalScroll() ? 1 : 0, Bar->IsCompactTabStepper() ? 1 : 0);
		return;
	}
	if (Op == TEXT("combat") && Args.Num() > 1)
	{
		// #8553: combat <desired> [charge=<0..1>] [band] [release] [reckless] -- the attack bar's meter in a pose.
		UAcActionBarWidget::FCombatMeterPreview Preview;
		Preview.Combat.DesiredPower = FMath::Clamp(FCString::Atof(*Args[1]), 0.0f, 1.0f);
		for (int32 Index = 2; Index < Args.Num(); ++Index)
		{
			const FString Arg = Args[Index].ToLower();
			if (Arg.StartsWith(TEXT("charge=")))
			{
				Preview.Combat.bBuilding = true;
				Preview.Combat.ChargePower = FMath::Clamp(FCString::Atof(*Arg.Mid(7)), 0.0f, 1.0f);
			}
			Preview.bBand |= Arg == TEXT("band");
			Preview.bReleaseFlash |= Arg == TEXT("release");
			Preview.bRecklessFlash |= Arg == TEXT("reckless");
		}
		Bar->PreviewCombatMeterForTooling(Preview);
		UE_LOG(LogAcUi, Display, TEXT("ac.ActionBar.Preview combat desired=%.2f building=%d charge=%.2f band=%d"),
			Preview.Combat.DesiredPower, Preview.Combat.bBuilding ? 1 : 0, Preview.Combat.ChargePower,
			Preview.bBand ? 1 : 0);
		return;
	}
	if (Op == TEXT("empty"))
	{
		// #10473: no spell on any tab, as a new character's bar.
		Domain->PreviewEmptyForTooling(true);
		UE_LOG(LogAcUi, Display, TEXT("ac.ActionBar.Preview empty"));
		return;
	}
	if (Op == TEXT("clear"))
	{
		Domain->PreviewEmptyForTooling(false);
		Bar->ClearGridPreview();
		Bar->ClearCombatMeterPreview();
		UE_LOG(LogAcUi, Display, TEXT("ac.ActionBar.Preview clear shape=%s"), *Bar->GetGridShape().ToString());
		return;
	}
	UE_LOG(LogAcUi, Warning, TEXT("ac.ActionBar.Preview: unknown op '%s'"), *Op);
}

static FAutoConsoleCommandWithWorldAndArgs GActionBarPreviewCommand(
	TEXT("ac.ActionBar.Preview"),
	TEXT("ac.ActionBar.Preview shape <columns> <rows> [horizontal|vertical] | combat <desired> [charge=<0..1>] [band] ")
	TEXT("[release] [reckless] | empty | clear -- show the spell bar at a shape and scroll, the attack bar's meter in a ")
	TEXT("pose, or the spell bar with no spell on it, ")
	TEXT("for this session, never recorded or sent; clear puts them back."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&RunActionBarPreviewCommand));

static FAutoConsoleCommandWithWorldAndArgs GActionBarInputCommand(
	TEXT("ac.ActionBar.Input"),
	TEXT("ac.ActionBar.Input cast <slot> | tab next|previous|first|last | trace [frames] -- cast a spell slot, or step ")
	TEXT("the open spell tab as retail's tab keys do, without the OS keyboard; trace logs the bar's frame each frame."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&RunActionBarInputCommand));

static FAutoConsoleCommandWithWorldAndArgs GActionBarSpellDragCommand(
	TEXT("ac.ActionBar.SpellDrag"),
	TEXT("ac.ActionBar.SpellDrag place <spell> <index> | preview <spell> <index> | clear | move <slot> <index> | ")
	TEXT("tab <spell> <tab> | tabpreview <spell> <tab> | slottab <slot> <tab> | ")
	TEXT("window <from> <slot> <to> <index> | cells <window> | cell <from> <slot> <to> <cell> | cellpreview <from> <slot> <to> <cell> | ")
	TEXT("feedback <result>|timeout | ")
	TEXT("off <slot> | escape <slot> -- drive the action bar's spell drag and drop without the OS pointer."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&RunSpellDragCommand));

#endif
