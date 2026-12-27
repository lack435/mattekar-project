#include "AcGamepadCrossDomain.h"

#include "AcActionBar.h"
#include "AcActionBarDomain.h"
#include "AcBridgeInput.h"
#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcGamepad.h"
#include "AcGamepadCrossWidget.h"
#include "AcItemShortcut.h"
#include "AcItemShortcutDomain.h"
#include "AcTargetedUseDomain.h"
#include "AcUiModel.h"
#include "AcUiWindowManager.h"

#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"

void UAcGamepadCrossDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	Shortcuts = Owner.GetDomain<UAcItemShortcutDomain>();
	ActionBar = Owner.GetDomain<UAcActionBarDomain>();
}

void UAcGamepadCrossDomain::Deinitialize()
{
	Close();
	ActionBar = nullptr;
	Shortcuts = nullptr;
	Subsystem = nullptr;
}

void UAcGamepadCrossDomain::OnBridgeLost()
{
	Close();
}

void UAcGamepadCrossDomain::TickDomain(const FAcFrameContextV2& Ctx, float)
{
	UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	if (!Input || !AcGamepad::IsEnabled() || !Ctx.bInWorld)
	{
		Close();
		return;
	}
	FAcGamepadCrosses& Crosses = Input->GetGamepadCrosses();
	if (Crosses.IsAsking() && TickAsk(Crosses))
	{
		return;
	}
	if (!Input->CanUseGamepadCrosses())
	{
		Crosses.LetGo();
	}
	for (const FAcGamepadCrosses::FPress& Press : Crosses.TakePresses())
	{
		RunPress(Press);
	}
	Show(Crosses);
}

void UAcGamepadCrossDomain::RunPress(const FAcGamepadCrosses::FPress& Press)
{
	constexpr double LitSeconds = 0.18;
	LastPress = Press;
	LitUntil = FPlatformTime::Seconds() + LitSeconds;
	const int32 Index = FAcGamepadCrosses::ShortcutOf(Press.Set, Press.Button);
	if (Index == INDEX_NONE || !Shortcuts)
	{
		return;
	}
	// An item waiting for its target is no use on the next one a trigger set has: the player changed their mind.
	if (UAcTargetedUseDomain* Aim = Subsystem->GetDomain<UAcTargetedUseDomain>(); Aim && Aim->IsArmed())
	{
		const TArray<FAcItemShortcutSlotState>& Slots = Shortcuts->GetState().Slots;
		const bool bSame = Slots.IsValidIndex(Index) && static_cast<int64>(Slots[Index].ObjectIid) == Aim->GetSourceIid();
		Aim->Cancel();
		if (bSame)
		{
			return;
		}
	}
	Shortcuts->UseSlot(Index);
}

const UAcUiItemSlot* UAcGamepadCrossDomain::FindTile(EAcGamepadCrossSet Set, int32 Slot) const
{
	const UAcItemShortcutWidget* Bar = Shortcuts ? Shortcuts->GetWidget() : nullptr;
	const int32 Index = FAcGamepadCrosses::ShortcutOf(Set, Slot);
	return Bar && Index != INDEX_NONE ? Bar->GetTile(Index) : nullptr;
}

void UAcGamepadCrossDomain::Show(const FAcGamepadCrosses& Crosses)
{
	const EAcGamepadCrossSet Set = Crosses.GetSet();
	if (Set == EAcGamepadCrossSet::None)
	{
		if (Widget)
		{
			Widget->SetVisibility(ESlateVisibility::Collapsed);
		}
		return;
	}
	if (!EnsureWidget())
	{
		return;
	}
	Widget->ShowHeading(MakeHeading(Set));
	Widget->ShowAsk(nullptr, FKey());
	const bool bJustPressed = FPlatformTime::Seconds() < LitUntil && LastPress.Set == Set;
	for (int32 Slot = 0; Slot < FAcGamepadCrosses::SlotCount; ++Slot)
	{
		Widget->ShowSlot(Slot, FAcGamepadCrosses::ShortcutOf(Set, Slot) != INDEX_NONE, FindTile(Set, Slot),
			Crosses.IsDown(Slot) || (bJustPressed && LastPress.Button == Slot));
	}
	Widget->PlaceOnScreen(ActionBar ? ActionBar->GetActionBarWidget() : nullptr);
	Widget->SetVisibility(ESlateVisibility::HitTestInvisible);
}

UAcGamepadCrossWidget* UAcGamepadCrossDomain::EnsureWidget()
{
	UWorld* World = Subsystem->GetWorld();
	if (!Widget && World && GEngine && GEngine->GameViewport)
	{
		Widget = CreateWidget<UAcGamepadCrossWidget>(World, UAcGamepadCrossWidget::StaticClass());
		if (Widget)
		{
			UAcUiWindowManager::PresentIn(Subsystem, Widget);
		}
	}
	return Widget;
}

FAcGamepadCrossHeading UAcGamepadCrossDomain::MakeHeading(EAcGamepadCrossSet Set) const
{
	const UAcBridgeInput& Input = *Subsystem->GetInputSource();
	FAcGamepadCrossHeading Heading;
	Heading.LeftTrigger = Input.FindGamepadKey(TEXT("gamepad.cross_left"));
	Heading.RightTrigger = Input.FindGamepadKey(TEXT("gamepad.cross_right"));
	Heading.Set = Set;
	return Heading;
}

bool UAcGamepadCrossDomain::HelpsOthers(const FAcUiActionBarSpell& Spell)
{
	// The spell table's flags, and the target types a creature takes: its own, and the items it wears or carries.
	constexpr uint32 Beneficial = 0x4u;
	constexpr uint32 SelfTargeted = 0x8u;
	constexpr uint32 OnOthers = 0x10u | 0x8107u;
	return Spell.bMetadataValid && (static_cast<uint32>(Spell.Bitfield) & (Beneficial | SelfTargeted)) == Beneficial &&
		(static_cast<uint32>(Spell.TargetType) & OnOthers) != 0u;
}

bool UAcGamepadCrossDomain::IsHelpingOthers() const
{
	const FAcUiActionBarSpell* Spell = AcGamepad::IsEnabled() && ActionBar ? ActionBar->FindSpellInUse().Spell : nullptr;
	return Spell && HelpsOthers(*Spell);
}

bool UAcGamepadCrossDomain::CanAskForItemButton(const UAcBridgeInput& Input, bool bShortcutsValid)
{
	return AcGamepad::IsEnabled() && Input.GetLastInputDevice() == EAcInputDevice::Gamepad &&
		Input.GetGamepadFocus().IsOn() && bShortcutsValid &&
		(Input.FindGamepadKey(TEXT("gamepad.cross_left")).IsValid() ||
			Input.FindGamepadKey(TEXT("gamepad.cross_right")).IsValid());
}

bool UAcGamepadCrossDomain::CanAskForItemButton() const
{
	const UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	return Input && CanAskForItemButton(*Input, Shortcuts && Shortcuts->GetState().bValid);
}

void UAcGamepadCrossDomain::AskForItemButton(const UAcHudPanel& Asker, int64 Iid, const FString& Name)
{
	if (!CanAskForItemButton())
	{
		return;
	}
	UAcBridgeInput& Input = *Subsystem->GetInputSource();
	AskedBy = &Asker;
	ItemAsk.Start(Iid, Name, Input.FindGamepadKey(TEXT("gamepad.cross_left")).IsValid()
		? EAcGamepadCrossSet::Left : EAcGamepadCrossSet::Right);
	Input.GetGamepadCrosses().Ask();
}

bool UAcGamepadCrossDomain::TickAsk(FAcGamepadCrosses& Crosses)
{
	const UAcBridgeInput& Input = *Subsystem->GetInputSource();
	const double Now = FPlatformTime::Seconds();
	const TArray<FAcGamepadCrosses::FPress> Presses = Crosses.TakePresses();
	const UAcHudPanel* Asker = AskedBy.Get();
	if (!Shortcuts->GetState().bValid || !Asker || !Asker->IsEffectivelyShown() || !Input.GetGamepadFocus().IsOn() ||
		Input.GetLastInputDevice() != EAcInputDevice::Gamepad)
	{
		// What was pressed goes with the question.
		Crosses.StopAsking();
		return false;
	}
	for (const FAcGamepadCrosses::FPress& Press : Presses)
	{
		ItemAsk.Press(Press, *Shortcuts, Now);
	}
	if (ItemAsk.IsAnswered())
	{
		Crosses.SetAnswered();
	}
	if (ItemAsk.IsOver(Now))
	{
		// The shortcut bar says by itself why an edit of it failed.
		Crosses.StopAsking();
		return false;
	}
	ShowAsk(Crosses);
	return true;
}

void UAcGamepadCrossDomain::ShowAsk(const FAcGamepadCrosses& Crosses)
{
	if (!EnsureWidget())
	{
		return;
	}
	const EAcGamepadCrossSet Set = ItemAsk.FindShownSet(Crosses.GetSet());
	FAcGamepadCrossHeading Heading = MakeHeading(Set);
	Heading.bMore = Crosses.GetSet() == EAcGamepadCrossSet::None && !ItemAsk.IsAnswered() &&
		Heading.LeftTrigger.IsValid() && Heading.RightTrigger.IsValid();
	Widget->ShowHeading(Heading);
	const FAcGamepadCrossAsk Words{ItemAsk.GetTitle(), ItemAsk.GetNote(), Crosses.GetSet() == Set};
	Widget->ShowAsk(&Words, Set == EAcGamepadCrossSet::Left ? Heading.LeftTrigger : Heading.RightTrigger);
	for (int32 Slot = 0; Slot < FAcGamepadCrosses::SlotCount; ++Slot)
	{
		// The bar's own tile, so the item shows on its new button as soon as the bar has it.
		Widget->ShowSlot(Slot, FAcGamepadItemAsk::IsOffered(Set, Slot, *Shortcuts),
			FindTile(Set, Slot),
			Crosses.IsDown(Slot) || (ItemAsk.IsAnswered() && ItemAsk.GetAnswer().Button == Slot));
	}
	Widget->PlaceOnScreen(ActionBar ? ActionBar->GetActionBarWidget() : nullptr);
	Widget->SetVisibility(ESlateVisibility::HitTestInvisible);
}

void UAcGamepadCrossDomain::Close()
{
	// A trigger held through the end of play must not open its set when play resumes.
	if (UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr)
	{
		Input->GetGamepadCrosses().StopAsking();
	}
	if (Widget)
	{
		Widget->RemoveFromParent();
		Widget = nullptr;
	}
	LastPress = {};
	LitUntil = 0.0;
}
