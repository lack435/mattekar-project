#include "AcGamepadCursorDomain.h"

#include "AcActionBar.h"
#include "AcActionBarDomain.h"
#include "AcBridgeInput.h"
#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcGamepad.h"
#include "AcGamepadCrossWidget.h"
#include "AcGamepadSpellsDomain.h"
#include "AcGamepadStops.h"
#include "AcGamepadUseHintDomain.h"
#include "AcHudPanel.h"
#include "AcHudVisibility.h"
#include "AcInventoryDomain.h"
#include "AcInventoryWidget.h"
#include "AcSelectionIndicatorDomain.h"
#include "AcSelectionIndicatorLayout.h"
#include "AcShellGamepad.h"
#include "AcTargetedUseDomain.h"
#include "AcTooltipWidget.h"
#include "AcUiHudZones.h"
#include "AcUiPresentation.h"
#include "AcUiWindowManager.h"
#include "AcUiZBands.h"
#include "Kit/AcOnScreenKeyboard.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiContextMenu.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiWindowFrame.h"
#include "SAcGamepadCursor.h"

#include "Components/Border.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "Math/NumericLimits.h"
#include "Misc/App.h"
#include "Widgets/SViewport.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

#define LOCTEXT_NAMESPACE "MattekarGamepadCursor"

/** How long after its first place a new window may still move, as one that docks beside another does. */
static constexpr double WindowSettleSeconds = 0.6;
/** How long the free cursor waits at most to be shown in one that has no place yet. */
static constexpr double WindowPlaceSeconds = 0.6;

static FBox2D GetAbsoluteRect(const FGeometry& Geometry)
{
	const FVector2D Size(Geometry.GetAbsoluteSize());
	const FVector2D Corner(Geometry.GetAbsolutePosition());
	return Size.GetMin() > 1.0 ? FBox2D(Corner, Corner + Size) : FBox2D(ForceInit);
}

static FBox2D GetWindowRect(const UAcHudPanel* Panel)
{
	FVector2D Corner{FVector2D::ZeroVector};
	FVector2D Size{FVector2D::ZeroVector};
	return Panel && Panel->GetFrameScreenRect(Corner, Size) ? FBox2D(Corner, Corner + Size) : FBox2D(ForceInit);
}

/** Close under what the corner markers stand around, in absolute pixels. */
static FVector2D FindUnder(const FGeometry& Overlay, const FAcSelectionIndicatorPlacement& Mark)
{
	// Each corner is its marker's top left, 12 units from the other end.
	const FVector2f Low = (Mark.Corners.BottomLeft + Mark.Corners.BottomRight) * 0.5f;
	return Overlay.LocalToAbsolute(FVector2D(Low.X + 6.0, Low.Y + 12.0));
}

static UAcUiTabStrip* FindTabs(const UAcHudPanel* Panel)
{
	const UAcUiWindowFrame* Frame = Panel ? Panel->GetWindowFrame() : nullptr;
	UAcUiTabStrip* Tabs = Frame ? Frame->GetTabStrip() : nullptr;
	return Tabs && Tabs->IsVisible() && Tabs->GetTabCount() > 1 ? Tabs : nullptr;
}

static void StepTab(UAcUiTabStrip& Tabs, int32 Way)
{
	const int32 Count = Tabs.GetTabCount();
	int32 Tab = FMath::Max(Tabs.GetSelectedIndex(), 0);
	for (int32 Tried = 0; Tried < Count; ++Tried)
	{
		Tab = (Tab + (Way > 0 ? 1 : -1) + Count) % Count;
		if (Tabs.IsTabEnabled(Tab))
		{
			Tabs.SelectTab(Tab);
			return;
		}
	}
}

/** Pictures to point at, with little to step through. */
static bool UsesCursor(const UAcHudPanel& Panel)
{
	static const FName Pictures[] = {TEXT("MiniGame"), TEXT("Barber")};
	return MakeArrayView(Pictures).Contains(Panel.GetHudPanelId());
}

void UAcGamepadCursorDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	ActionBar = Owner.GetDomain<UAcActionBarDomain>();
	UseHint = Owner.GetDomain<UAcGamepadUseHintDomain>();
	Markers = Owner.GetDomain<UAcSelectionIndicatorDomain>();
}

void UAcGamepadCursorDomain::Deinitialize()
{
	Close();
	ActionBar = nullptr;
	UseHint = nullptr;
	Markers = nullptr;
	Subsystem = nullptr;
}

void UAcGamepadCursorDomain::OnBridgeLost()
{
	Close();
}

const UAcHudPanel* UAcGamepadCursorDomain::FindWindow(TConstArrayView<UAcHudPanel*> Stack, const FVector2D& Position)
{
	for (int32 Index = Stack.Num() - 1; Index >= 0; --Index)
	{
		const FBox2D Rect = GetWindowRect(Stack[Index]);
		if (Rect.bIsValid && Rect.IsInside(Position))
		{
			return Stack[Index];
		}
	}
	return Stack.IsEmpty() ? nullptr : Stack.Last();
}

void UAcGamepadCursorDomain::TickDomain(const FAcFrameContextV2& Ctx, float)
{
	UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	UGameViewportClient* Viewport = World ? World->GetGameViewport() : nullptr;
	const TSharedPtr<SViewport> Screen = Viewport ? Viewport->GetGameViewportWidget() : nullptr;
	if (!Input || !Screen || !AcGamepad::IsEnabled() || !Ctx.bInWorld)
	{
		Close();
		return;
	}
	const UAcUiWindowManager* Windows = UAcUiWindowManager::Get(World);
	const TArray<UAcHudPanel*> Stack = Windows ? Windows->GetStack() : TArray<UAcHudPanel*>();
	TArray<const void*, TInlineAllocator<16>> Open;
	for (const UAcHudPanel* Panel : Stack)
	{
		Open.Add(Panel);
	}
	FAcGamepadCursor& Cursor = Input->GetGamepadCursor();
	const bool bCanUse = Input->CanUseGamepadCursor();
	const bool bPadInUse = Input->GetLastInputDevice() == EAcInputDevice::Gamepad;
	const float DeltaSeconds = static_cast<float>(FApp::GetDeltaTime());
	FAcGamepadFocus& Focus = Input->GetGamepadFocus();
	FAcGamepadQuestion Question;
	Focus.Ask(Windows && Windows->FindGamepadQuestion(Question) ? &Question : nullptr,
		Cursor.IsPressed() || AcOnScreenKeyboard::IsOpen(), DeltaSeconds);
	const bool bWasInGame = !Cursor.IsOn();
	Cursor.Follow(bCanUse, bPadInUse, Open);
	bCameForQuestion &= Cursor.IsOn() && Stack.IsEmpty();
	if (bCameForQuestion && !Focus.GetQuestion() && !UAcUiContextMenu::GetOpenMenu())
	{
		bCameForQuestion = false;
		Cursor.Dismiss();
	}
	bCameForQuestion |= bWasInGame && Cursor.IsOn() && Stack.IsEmpty() && Focus.GetQuestion();
	// The target is chosen in the world: an open window would stand in front of it.
	const UAcTargetedUseDomain* const Aim = bCanUse && bPadInUse && !Cursor.IsOn() ? Input->FindGamepadAim() : nullptr;
	if (Markers)
	{
		Markers->SetAimedAt(0);
	}
	LookPast(Aim && Aim->DescribeGamepadAim(0u).bTakesWorld ? Stack : TArray<UAcHudPanel*>());
	const UAcHudPanel* Top = Stack.IsEmpty() ? nullptr : Stack.Last();
	Focus.Follow(Cursor, Open, Top && UsesCursor(*Top));
	UAcTooltipWidget::FGamepadView Tooltips;
	Tooltips.bFullDetail = Focus.IsOn() ? Focus.ShowsDetail() : Cursor.ShowsDetail();
	// While the pad plays the game the pointer is not shown, and points at nothing: not at a window that opens over it
	// either.
	Tooltips.bHidden = Input->IsWholePadWheelOpen() || Input->GetGamepadSpellPlacer().IsOn() || (bCanUse && bPadInUse && !Cursor.IsOn());
	for (const UAcHudPanel* Panel : Focus.IsOn() ? Stack : TArray<UAcHudPanel*>())
	{
		if (const FBox2D Rect = GetWindowRect(Panel); Rect.bIsValid)
		{
			Tooltips.Windows += Rect;
		}
	}
	if (const TOptional<FBox2D> Entry = Focus.IsInMenu() ? Focus.GetMark() : TOptional<FBox2D>())
	{
		// Why a menu's entry is off stands beside the menu.
		Tooltips.Windows = *Entry;
	}
	if (Focus.IsOn() && Overlay)
	{
		Tooltips.Hints = Overlay->GetHintsRect();
	}
	Tooltips.Mark = Focus.GetMark().Get(FBox2D(ForceInit));
	UAcTooltipWidget::SetGamepadView(Tooltips);
	if (!Cursor.IsOn())
	{
		FollowPane({});
		SAcGamepadCursor::FState State;
		bool bAtFoot = Aim != nullptr;
		bool bAims = false;
		if (Aim)
		{
			bAims = DescribeAimButtons(State.Hints);
		}
		else if (bCanUse && bPadInUse)
		{
			DescribeQuestionButtons(State.Hints);
			if (State.Hints.IsEmpty())
			{
				DescribeUseButton(State.Hints);
				const int32 Fading = State.Hints.Num();
				DescribePlayerButtons(State.Hints);
				DescribeAttackButtons(State.Hints);
				DescribeSpellButtons(State.Hints);
				State.HintsOpacity = State.Hints.Num() == Fading && UseHint ? UseHint->GetHint().GetLineOpacity() : 1.0f;
				bAtFoot = true;
			}
		}
		if (State.Hints.IsEmpty())
		{
			Hide();
			return;
		}
		if (bAtFoot)
		{
			bWasOn = false;
			FollowsWindowUntil = 0.0;
			PlaceOverlay(*Viewport);
			if (!FindFoot(State.Foot, State.Free))
			{
				State.Hints.Reset();
			}
			// The use line alone stands under what it is about; with other lines, or that thing out of view, at the foot.
			FAcSelectionIndicatorPlacement Mark;
			const FGeometry& Whole = Overlay->GetTickSpaceGeometry();
			if (!Aim && State.Hints.Num() == 1 && Markers && Whole.GetLocalSize().X > 1.0 &&
				(Markers->ResolveUseMark(FVector2f(Whole.GetLocalSize()), Mark) ||
					(Markers->GetTargetIid() == UseHint->GetHint().GetShown().ObjectId &&
						Markers->ResolvePlacement(FVector2f(Whole.GetLocalSize()), false, Mark) && Mark.bOnScreen)))
			{
				State.Under = FindUnder(Whole, Mark);
			}
			if (bAims && !State.Hints.IsEmpty() && FindAimPrompt(State.TargetUnder))
			{
				State.TargetHints.Add(State.Hints[0]);
				State.Hints.RemoveAt(0);
			}
			Overlay->Show(State, DeltaSeconds);
			return;
		}
		const FBox2D Plate = GetAbsoluteRect(Focus.GetQuestion()->Root->GetTickSpaceGeometry());
		State.Under = FVector2D(Plate.GetCenter().X, Plate.Max.Y);
		bWasOn = false;
		FollowsWindowUntil = 0.0;
		PlaceOverlay(*Viewport);
		Overlay->Show(State, DeltaSeconds);
		return;
	}
	if (FAcGamepadCrosses& Crosses = Input->GetGamepadCrosses(); Crosses.IsAnswerOver() && Focus.IsStepping(Input->GetStickDeadZone()))
	{
		// As a D-pad press does.
		Crosses.StopAsking();
	}
	if (Input->IsWholePadWheelOpen())
	{
		// The wheel has the pad; the mark or the cursor is where it was once it closes.
	}
	else if (Input->GetGamepadCrosses().IsAsking())
	{
		// Every button is an answer now; the mark waits where it is.
		bWasOn = false;
	}
	else if (Input->GetGamepadSpellPlacer().IsOn())
	{
		// The pad is on the spell bar; the window's mark waits for it.
		bWasOn = false;
	}
	else if (Focus.IsOn())
	{
		bWasOn = false;
		Focus.Tick([World]() { return FindScene(*World); }, Cursor, Input->GetStickDeadZone(), DeltaSeconds);
		if (!Cursor.IsOn())
		{
			// What was pressed went to the world: an item's Give, whose taker is chosen there.
			Hide();
			return;
		}
	}
	else
	{
		MoveCursor(Stack, GetAbsoluteRect(Screen->GetCachedGeometry()), DeltaSeconds);
	}
	if (IsAwaitingPlace(Focus))
	{
		// The pointer still lies where it was before the window came.
		Tooltips.bHidden = true;
		UAcTooltipWidget::SetGamepadView(Tooltips);
	}
	FollowPane(Stack);
	PlaceOverlay(*Viewport);
	Show(Stack, DeltaSeconds);
}

void UAcGamepadCursorDomain::PlaceOverlay(UGameViewportClient& Viewport)
{
	if (!Overlay || OverlayViewport.Get() != &Viewport)
	{
		RemoveOverlay();
		Overlay = SNew(SAcGamepadCursor);
		OverlayViewport = &Viewport;
		Viewport.AddViewportWidgetContent(Overlay.ToSharedRef(), AcUiZBands::GamepadCursor);
	}
	Overlay->SetRenderOpacity(AcHudVisibility::IsCleanFeedActive(Viewport.GetWorld()) ? 0.0f : 1.0f);
}

void UAcGamepadCursorDomain::DescribeQuestionButtons(TArray<FAcGamepadHint>& Out) const
{
	const UAcBridgeInput& Input = *Subsystem->GetInputSource();
	const FAcGamepadQuestion* Question = Input.GetGamepadFocus().GetQuestion();
	if (!Question || !Question->Root || !GetAbsoluteRect(Question->Root->GetTickSpaceGeometry()).bIsValid ||
		Input.IsAnyGamepadWheelOpen() || Input.GetGamepadCrosses().IsAsking() ||
		Input.GetGamepadCrosses().GetSet() != EAcGamepadCrossSet::None)
	{
		return;
	}
	// In the magic stance the spell bar has the cursor's button, and a tap of the wheel's goes there (SendTap).
	const FKey Cursor = Input.FindGamepadKeyNow(TEXT("gamepad.cursor"));
	if (const FKey Go = Cursor.IsValid() ? Cursor : Input.FindGamepadKey(TEXT("gamepad.windows"));
		Go.IsValid() && !Question->bNotice)
	{
		Out.Add({Go, LOCTEXT("Answer", "Answer")});
	}
	if (const FKey Cancel = Input.FindGamepadKey(TEXT("gamepad.cancel")); Cancel.IsValid() && Question->bCancelDeclines)
	{
		Out.Add({Cancel, Question->DeclineLabel});
	}
}

bool UAcGamepadCursorDomain::FindAimPrompt(FVector2D& OutUnder) const
{
	const UAcBridgeInput& Input = *Subsystem->GetInputSource();
	const FGeometry& Whole = Overlay->GetTickSpaceGeometry();
	if (!Markers || !UseHint || !Input.ShowsGamepadUseInWorld() || !UseHint->IsWorldAtHand() || Whole.GetLocalSize().X <= 1.0)
	{
		return false;
	}
	Markers->SetAimedAt(Input.GetGamepadAimTarget());
	FAcSelectionIndicatorPlacement Mark;
	if (!Markers->ResolveAimMark(FVector2f(Whole.GetLocalSize()), Mark))
	{
		return false;
	}
	OutUnder = FindUnder(Whole, Mark);
	return true;
}

bool UAcGamepadCursorDomain::DescribeAimButtons(TArray<FAcGamepadHint>& Out) const
{
	const UAcBridgeInput& Input = *Subsystem->GetInputSource();
	const UAcTargetedUseDomain* Aim = Input.FindGamepadAim();
	if (!Aim || Input.IsAnyGamepadWheelOpen() || Input.GetGamepadCrosses().GetSet() != EAcGamepadCrossSet::None)
	{
		return false;
	}
	const UAcTargetedUseDomain::FGamepadAim Can = Aim->DescribeGamepadAim(Input.GetGamepadAimTarget());
	const auto Add = [&Out](const FKey& Key, const FText& Label)
	{
		if (Key.IsValid())
		{
			Out.Add({Key, Label});
		}
	};
	if (!Can.Press.IsEmpty())
	{
		Add(Input.FindGamepadKey(TEXT("gamepad.use")), Can.Press);
	}
	const bool bAims = !Out.IsEmpty();
	if (Can.bTakesPlayer)
	{
		Add(Input.FindGamepadAimSelfKey(), LOCTEXT("OnMe", "On Me"));
	}
	const FKey Next = Input.FindGamepadKey(TEXT("gamepad.target_next"));
	if (Can.bTakesWorld && Next.IsValid())
	{
		Out.Add({Input.FindGamepadKey(TEXT("gamepad.target_previous")), LOCTEXT("ChooseTarget", "Choose Target"), Next});
	}
	else if (!Can.bTakesWorld)
	{
		const FKey Inventory = Input.FindGamepadKeyNow(TEXT("ui.inventory"));
		Add(Inventory, LOCTEXT("ChooseItem", "Choose in the Inventory"));
		if (!Inventory.IsValid())
		{
			Add(Input.FindGamepadKey(TEXT("gamepad.windows")), LOCTEXT("ChooseItemByWheel", "Hold: Inventory"));
		}
	}
	Add(Input.FindGamepadKey(TEXT("gamepad.cancel")), LOCTEXT("CancelAim", "Cancel"));
	return bAims;
}

void UAcGamepadCursorDomain::DescribeSpellButtons(TArray<FAcGamepadHint>& Out) const
{
	const UAcBridgeInput& Input = *Subsystem->GetInputSource();
	const UAcActionBarDomain::FSpellInUse Now = ActionBar && Input.CanUseGamepadSpells()
		? ActionBar->FindSpellInUse() : UAcActionBarDomain::FSpellInUse();
	if (Now.Tab == INDEX_NONE || Input.IsAnyGamepadWheelOpen() ||
		Input.GetGamepadCrosses().GetSet() != EAcGamepadCrossSet::None)
	{
		return;
	}
	const UAcBridgeInput::FGamepadCast Helps = Input.FindGamepadCast();
	const auto NameTarget = [this, &Helps](uint32 Target)
	{
		if (Target == Helps.Choices[0])
		{
			return LOCTEXT("Yourself", "Yourself");
		}
		const UAcInventoryDomain* Inventory = Subsystem->GetInventoryDomain();
		const FString Found = Inventory ? Inventory->FindObjectName(Target) : FString();
		return Found.IsEmpty() ? LOCTEXT("TheTarget", "the Target") : FText::FromString(Found);
	};
	if (const FAcGamepadSpellAim& Aim = Input.GetGamepadSpellAim(); Aim.IsChoosing() && Now.Spell && Helps.Target != 0u)
	{
		const auto Add = [&Out](const FKey& Key, const FText& Label, const FKey& Second = FKey())
		{
			if (Key.IsValid())
			{
				Out.Add({Key, Label, Second});
			}
		};
		Add(Input.FindGamepadKey(TEXT("gamepad.use")), FText::Format(LOCTEXT("SpellOn", "{0} on {1}"),
			FText::FromString(Now.Spell->Name), NameTarget(Aim.GetTarget())));
		if (Aim.GetTarget() != Aim.GetCaster())
		{
			Add(Input.FindGamepadKey(TEXT("spell.cast_selected")), LOCTEXT("SpellOnMe", "On Yourself"));
		}
		Add(Input.FindGamepadKey(TEXT("gamepad.target_previous")), LOCTEXT("ChooseItemForSpell", "Choose Item"),
			Input.FindGamepadKey(TEXT("gamepad.target_next")));
		Add(Input.FindGamepadKey(TEXT("gamepad.cancel")), LOCTEXT("CancelSpell", "Cancel"));
		return;
	}
	const FText Name = Now.Spell ? FText::FromString(Now.Spell->Name) : LOCTEXT("NoSpell", "No Spell Chosen");
	const FKey Next = Input.FindGamepadKey(TEXT("gamepad.spell_next"));
	const FKey Previous = Input.FindGamepadKey(TEXT("gamepad.spell_previous"));
	if (Next.IsValid() || Previous.IsValid())
	{
		Out.Add({Previous.IsValid() ? Previous : Next, Name, Previous.IsValid() ? Next : FKey(), false, true});
	}
	const FText Tab = FText::AsNumber(Now.Tab + 1);
	if (const FKey Tabs = Input.FindGamepadKey(TEXT("gamepad.spell_tabs")); Tabs.IsValid())
	{
		Out.Add({Tabs, Now.bEndowment ? FText::Format(LOCTEXT("TabCaster", "Tab {0}, Your Caster's Own"), Tab)
			: FText::Format(LOCTEXT("TabOnly", "Tab {0}"), Tab), FKey(), false, true});
	}
	if (const FKey Cast = Input.FindGamepadKey(TEXT("spell.cast_selected")); Cast.IsValid() && Now.Spell)
	{
		Out.Add({Cast, Helps.Target == 0u ? LOCTEXT("Cast", "Cast")
			: FText::Format(LOCTEXT("CastOn", "Cast on {0}"), NameTarget(Helps.Target))});
		if (Helps.Choices.Num() > 1)
		{
			Out.Add({Cast, LOCTEXT("HoldForItem", "Hold: Choose Item")});
		}
	}
}

void UAcGamepadCursorDomain::DescribeUseButton(TArray<FAcGamepadHint>& Out) const
{
	const FAcNativeUseHint* const Shown = UseHint ? &UseHint->GetHint().GetShown() : nullptr;
	if (const FKey Use = Subsystem->GetInputSource()->FindGamepadKey(TEXT("gamepad.use"));
		Shown && Shown->ObjectId != 0 && !Shown->Name.IsEmpty() && Use.IsValid())
	{
		Out.Add({Use, UAcGamepadUseHintDomain::Describe(*Shown)});
	}
}

void UAcGamepadCursorDomain::DescribePlayerButtons(TArray<FAcGamepadHint>& Out) const
{
	const UAcBridgeInput& Input = *Subsystem->GetInputSource();
	if (Input.OffersGamepadUse() && Input.FindGamepadPlayer() != 0u)
	{
		Out.Add({Input.FindGamepadKey(TEXT("gamepad.use")), LOCTEXT("PlayerActions", "Hold: Player Actions")});
	}
}

void UAcGamepadCursorDomain::DescribeAttackButtons(TArray<FAcGamepadHint>& Out) const
{
	const UAcBridgeInput& Input = *Subsystem->GetInputSource();
	const uint32 Height = Input.FindGamepadAttackHeight();
	if (Height == 0u || Input.IsAnyGamepadWheelOpen() || Input.GetGamepadCrosses().GetSet() != EAcGamepadCrossSet::None)
	{
		return;
	}
	Out.Add({EKeys::Gamepad_DPad_Up, Height == AC_ATK_HEIGHT_HIGH ? LOCTEXT("AttackHigh", "Attack Height: High")
		: Height == AC_ATK_HEIGHT_LOW ? LOCTEXT("AttackLow", "Attack Height: Low")
		: LOCTEXT("AttackMedium", "Attack Height: Medium"), EKeys::Gamepad_DPad_Down});
	const FText Percent = FText::AsNumber(FMath::RoundToInt32(Input.GetGamepadAttackPower() * 100.0f));
	Out.Add({EKeys::Gamepad_DPad_Left, FText::Format(Input.GetCombatMode() == EAcInputCombatModes::Missile
		? LOCTEXT("AttackAccuracy", "Accuracy: {0}%") : LOCTEXT("AttackPower", "Power: {0}%"), Percent), EKeys::Gamepad_DPad_Right});
}

/** The domain while an item waits for its target: the cancel button ends that before it closes anything. */
static UAcTargetedUseDomain* FindArmedTargetMode(const UWorld& World)
{
	const UAcBridgeSubsystem* Bridge = World.GetSubsystem<UAcBridgeSubsystem>();
	UAcTargetedUseDomain* TargetedUse = Bridge ? Bridge->GetDomain<UAcTargetedUseDomain>() : nullptr;
	return TargetedUse && TargetedUse->IsArmed() ? TargetedUse : nullptr;
}

FAcGamepadFocus::FScene UAcGamepadCursorDomain::FindScene(UWorld& World)
{
	FAcGamepadFocus::FScene Scene;
	UAcTargetedUseDomain* Armed = FindArmedTargetMode(World);
	Scene.bCancelsFirst = Armed != nullptr;
	Scene.bAimsAtWorld = Armed && Armed->DescribeGamepadAim(0u).bTakesWorld;
	Scene.Viewport = World.GetGameViewport();
	UAcUiWindowManager* Windows = UAcUiWindowManager::Get(&World);
	for (UAcHudPanel* Panel : Windows ? Windows->GetStack() : TArray<UAcHudPanel*>())
	{
		const TSharedPtr<SWidget> Root = Panel->GetCachedWidget();
		if (!Root || !GetWindowRect(Panel).bIsValid)
		{
			continue;
		}
		FAcGamepadFocus::FWindow& Window = Scene.Windows.AddDefaulted_GetRef();
		Window.Id = Panel;
		Window.Name = Panel->GetHudPanelId();
		Window.Root = Root;
		Window.Place = GetWindowRect(Panel);
		FAcUiDockReport Dock;
		Window.bCameAlong = Windows->DescribeDock(Window.Name, Dock) && Dock.bOpenedByDocking;
		Window.Raise = [Windows, Name = Window.Name]() { Windows->BringForward(Name); };
		if (const UAcUiWindowFrame* Frame = Panel->GetWindowFrame())
		{
			for (const UWidget* Skipped : {static_cast<const UWidget*>(Frame->GetCloseButton()), static_cast<const UWidget*>(Frame->GetTabStrip())})
			{
				if (Skipped)
				{
					Window.Skipped.Add(Skipped->GetCachedWidget());
				}
			}
		}
		if (UAcUiTabStrip* Tabs = FindTabs(Panel))
		{
			Window.Tab = Tabs->GetSelectedIndex();
			Window.StepTab = [Tabs](int32 Way) { StepTab(*Tabs, Way); };
		}
		Panel->DescribeForGamepad(Window.Offer);
		if (Armed && !Panel->IsA<UAcInventoryWidget>())
		{
			// Only what the player carries is picked in a window: nothing is taken, bought or cast meanwhile.
			Window.Offer.ItemPress = [Armed](const UAcUiItemSlot&) { return Armed->DescribeRefusedPress(); };
			Window.Offer.RowPress = [Armed](const UAcUiListRow&) { return Armed->DescribeRefusedPress(); };
		}
		if (Window.Offer.Over)
		{
			Window.Root = Window.Offer.Over;
			Window.StepTab = nullptr;
		}
	}
	const UAcUiContextMenu* Menu = UAcUiContextMenu::GetOpenMenu();
	Scene.Menu = Menu && Menu->GetPlate() ? Menu->GetPlate()->GetCachedWidget() : nullptr;
	for (UAcUiConfirmation* Prompt : UAcUiConfirmation::FindPending())
	{
		const TSharedPtr<SWidget> Asked = Prompt->GetCachedWidget();
		if (const FAcGamepadFocus::FWindow* Asking = Scene.Windows.FindByPredicate([&Asked](const FAcGamepadFocus::FWindow& Window)
			{
				return AcGamepadStops::IsShownUnder(Asked, *Window.Root);
			}))
		{
			Scene.Prompt = Prompt;
			Scene.bPromptOnCancel = Asking->Offer.bAsksOnCancel;
		}
	}
	return Scene;
}

void UAcGamepadCursorDomain::MoveCursor(TConstArrayView<UAcHudPanel*> Stack, const FBox2D& View, float DeltaSeconds)
{
	UAcBridgeInput& Input = *Subsystem->GetInputSource();
	FAcGamepadCursor& Cursor = Input.GetGamepadCursor();
	const UAcHudPanel* Top = Stack.IsEmpty() ? nullptr : Stack.Last();
	if (!bWasOn || TopWindow.Get() != Top)
	{
		FollowsWindowUntil = Top ? TNumericLimits<double>::Max() : 0.0;
		ShowsCursorFrom = FPlatformTime::Seconds() + WindowPlaceSeconds;
		PlacedAt.Reset();
		TopWindowRect = FBox2D(ForceInit);
		if (!Top && View.bIsValid && !View.IsInside(Cursor.GetPosition()))
		{
			Cursor.PlaceAt(View.GetCenter());
		}
	}
	bWasOn = true;
	TopWindow = Top;
	if (FPlatformTime::Seconds() < FollowsWindowUntil)
	{
		// A new window's first layouts are not yet at its place, and one docked beside another moves once more: the cursor
		// goes with it until the player takes over.
		const FBox2D Rect = GetWindowRect(Top);
		const bool bSettled = Rect.bIsValid && Rect == TopWindowRect && View.bIsValid && View.IsInside(Rect.GetCenter());
		TopWindowRect = Rect;
		if (Cursor.IsPressed() || (PlacedAt && *PlacedAt != Cursor.GetPosition()))
		{
			FollowsWindowUntil = 0.0;
		}
		else if (bSettled)
		{
			// Counted from its first place: opening it can hold a frame up for longer than this.
			FollowsWindowUntil = FMath::Min(FollowsWindowUntil, FPlatformTime::Seconds() + WindowSettleSeconds);
			if (!Rect.IsInside(Cursor.GetPosition()))
			{
				PlacedAt = Rect.GetCenter();
				Cursor.PlaceAt(*PlacedAt);
			}
		}
	}
	Cursor.Move(View, Input.GetStickDeadZone(), DeltaSeconds);
	const int32 Step = Cursor.TakeTabStep();
	if (UAcUiTabStrip* Tabs = Step != 0 ? FindTabs(FindWindow(Stack, Cursor.GetPosition())) : nullptr)
	{
		StepTab(*Tabs, Step);
	}
}

bool UAcGamepadCursorDomain::IsAwaitingPlace(const FAcGamepadFocus& Focus) const
{
	return Focus.IsOn() ? Focus.IsArriving()
		: FollowsWindowUntil == TNumericLimits<double>::Max() && FPlatformTime::Seconds() < ShowsCursorFrom;
}

void UAcGamepadCursorDomain::FollowPane(TConstArrayView<UAcHudPanel*> Stack)
{
	const FAcGamepadFocus& Focus = Subsystem->GetInputSource()->GetGamepadFocus();
	UAcHudPanel* const* Found = Focus.IsOn() ? Stack.FindByPredicate(
		[&Focus](const UAcHudPanel* Panel) { return Panel == Focus.GetMarkedWindow(); }) : nullptr;
	UAcHudPanel* const Window = Found ? *Found : nullptr;
	const int32 NewPane = Window ? Focus.GetMarkedPane() : INDEX_NONE;
	if (PaneWindow.Get() == Window && Pane == NewPane)
	{
		return;
	}
	if (UAcHudPanel* Left = PaneWindow.Get(); Left && Left != Window)
	{
		Left->SetGamepadPane(INDEX_NONE);
	}
	PaneWindow = Window;
	Pane = NewPane;
	if (Window)
	{
		Window->SetGamepadPane(Pane);
	}
}

void UAcGamepadCursorDomain::DescribeCursorButtons(const UAcHudPanel* Window, TArray<FAcGamepadHint>& Out) const
{
	const UAcBridgeInput& Input = *Subsystem->GetInputSource();
	Out.Add({EKeys::Gamepad_FaceButton_Bottom, LOCTEXT("Select", "Select")});
	Out.Add({EKeys::Gamepad_FaceButton_Left, LOCTEXT("Options", "Options")});
	Out.Add({EKeys::Gamepad_FaceButton_Top, LOCTEXT("Use", "Use")});
	Out.Add({EKeys::Gamepad_Right2D, LOCTEXT("Scroll", "Scroll")});
	if (FindTabs(Window))
	{
		Out.Add({EKeys::Gamepad_LeftShoulder, LOCTEXT("Tab", "Tab"), EKeys::Gamepad_RightShoulder});
	}
	const bool bWindows = Input.GetGamepadFocus().HasWindows();
	if (const FKey Close = Input.FindGamepadKey(TEXT("gamepad.cancel")); Close.IsValid())
	{
		Out.Add({Close, FindArmedTargetMode(*Subsystem->GetWorld()) ? LOCTEXT("CancelAim", "Cancel") : LOCTEXT("Close", "Close")});
	}
	if (bWindows)
	{
		Out.Add({EKeys::Gamepad_LeftThumbstick, LOCTEXT("CursorOff", "Cursor Off")});
	}
	Out.Add({EKeys::Gamepad_Special_Left, LOCTEXT("BackToGame", "Back to Game")});
}

void UAcGamepadCursorDomain::Show(TConstArrayView<UAcHudPanel*> Stack, float DeltaSeconds)
{
	const UAcBridgeInput& Input = *Subsystem->GetInputSource();
	const FAcGamepadCursor& Cursor = Input.GetGamepadCursor();
	const FAcGamepadFocus& Focus = Input.GetGamepadFocus();
	SAcGamepadCursor::FState State;
	if (Input.IsWholePadWheelOpen())
	{
		Overlay->Show(State, DeltaSeconds);
		return;
	}
	if (const UAcGamepadSpellsDomain* const Spells = Input.GetGamepadSpellPlacer().IsOn()
		? Subsystem->GetDomain<UAcGamepadSpellsDomain>() : nullptr)
	{
		Spells->DescribePlacing(State.Mark, State.MarkOn, State.Hints);
		State.bCarrying = Input.GetGamepadSpellPlacer().GetHeld() != nullptr;
	}
	else if (IsAwaitingPlace(Focus))
	{
		// The line that was there spoke of another window; a menu's or a question's is known before its place is.
		if (Focus.IsInLayer())
		{
			Focus.DescribeButtons(FindScene(*Subsystem->GetWorld()), State.Hints);
		}
	}
	else if (Focus.IsOn())
	{
		const FAcGamepadFocus::FScene Scene = FindScene(*Subsystem->GetWorld());
		if (const TOptional<FAcGamepadRing> Ring = Focus.FindRing(Scene))
		{
			State.Ring = Ring->At;
			State.bRingOnPlace = Ring->bOnPlace;
			State.bRingOnPlayer = Ring->bOnPlayer;
			State.RingName = Ring->Name;
		}
		else
		{
			State.Mark = Focus.GetMark();
			State.MarkRoom = Focus.FindMarkRoom(Scene, SAcGamepadCursor::MarkReach * Overlay->GetTickSpaceGeometry().Scale);
		}
		State.MarkOn = Focus.GetMarkedWidget();
		State.CarriedFrom = Focus.GetCarriedFrom(Scene);
		State.bPressed = Focus.IsPressed();
		State.bCarrying = Focus.IsCarrying();
		State.MainHeld = Focus.GetMainHeld();
		Focus.DescribeButtons(Scene, State.Hints);
	}
	else
	{
		State.Cursor = Cursor.GetPosition();
		State.bPressed = Cursor.IsPressed();
		DescribeCursorButtons(FindWindow(Stack, Cursor.GetPosition()), State.Hints);
	}
	const FKey Wheel = Input.FindGamepadKey(TEXT("gamepad.windows"));
	if (Wheel.IsValid() && !State.Hints.IsEmpty())
	{
		State.Hints.Add({Wheel, LOCTEXT("Wheel", "Hold: Windows")});
	}
	if (AcOnScreenKeyboard::IsOpen() || Input.GetGamepadCrosses().IsAsking() ||
		Input.GetGamepadCrosses().GetSet() != EAcGamepadCrossSet::None)
	{
		State.Hints.Reset();
	}
	FindFoot(State.Foot, State.Free);
	Overlay->Show(State, DeltaSeconds);
}

bool UAcGamepadCursorDomain::FindFoot(FVector2D& OutFoot, FVector2D& OutFree) const
{
	const FVector2D View(Overlay->GetTickSpaceGeometry().GetLocalSize());
	if (View.GetMin() <= 1.0)
	{
		return false;
	}
	const FAcUiHudZoneOptions Options = UAcUiWindowManager::FindHudZoneOptions(Subsystem->GetWorld());
	OutFoot = UAcGamepadCrossWidget::FindFoot(ActionBar ? ActionBar->GetActionBarWidget() : nullptr, View, Options);
	// A long line would run into the chat or the menu bar beside it, but not into one that ends above it.
	constexpr double Gap = 8.0;
	const double LineBottom = View.Y - OutFoot.Y;
	const double LineTop = LineBottom - 40.0 * AcUiPresentation::GetTextScale();
	const double Center = View.X * 0.5 + OutFoot.X;
	OutFree = FVector2D(Gap, View.X - Gap);
	for (const FName Beside : {FName(TEXT("Chat")), FName(TEXT("MenuBar"))})
	{
		FBox2D Rect(ForceInit);
		if (!AcUiHudZones::FindReservedRect(Beside, View, Rect, Options) || LineBottom <= Rect.Min.Y || LineTop >= Rect.Max.Y)
		{
			continue;
		}
		if (Rect.Max.X < Center)
		{
			OutFree.X = FMath::Max(OutFree.X, Rect.Max.X + Gap);
		}
		else if (Rect.Min.X > Center)
		{
			OutFree.Y = FMath::Min(OutFree.Y, Rect.Min.X - Gap);
		}
	}
	return true;
}

void UAcGamepadCursorDomain::LookPast(TConstArrayView<UAcHudPanel*> Windows)
{
	for (const TWeakObjectPtr<UAcHudPanel>& Was : LookedPast)
	{
		if (UAcHudPanel* const Panel = Was.Get(); Panel && !Windows.Contains(Panel))
		{
			Panel->SetLookedPast(false);
		}
	}
	LookedPast.Reset();
	for (UAcHudPanel* const Panel : Windows)
	{
		Panel->SetLookedPast(true);
		LookedPast.Add(Panel);
	}
}

void UAcGamepadCursorDomain::Hide()
{
	RemoveOverlay();
	bWasOn = false;
	FollowsWindowUntil = 0.0;
}

void UAcGamepadCursorDomain::RemoveOverlay()
{
	if (Overlay)
	{
		if (UGameViewportClient* Viewport = OverlayViewport.Get())
		{
			Viewport->RemoveViewportWidgetContent(Overlay.ToSharedRef());
		}
	}
	Overlay.Reset();
	OverlayViewport.Reset();
}

void UAcGamepadCursorDomain::Close()
{
	if (UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr)
	{
		Input->GetGamepadCursor().Follow(false, false, {});
		Input->GetGamepadCursor().Dismiss();
		Input->GetGamepadFocus().Ask(nullptr, false, 0.0f);
		Input->GetGamepadFocus().Follow(Input->GetGamepadCursor(), {}, false);
		FollowPane({});
		UAcTooltipWidget::SetGamepadView({});
	}
	if (Markers)
	{
		Markers->SetAimedAt(0);
	}
	LookPast({});
	Hide();
	bCameForQuestion = false;
	TopWindow = nullptr;
}

#undef LOCTEXT_NAMESPACE
