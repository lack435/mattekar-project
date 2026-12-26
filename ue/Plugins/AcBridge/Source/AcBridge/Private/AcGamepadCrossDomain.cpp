#include "AcGamepadCrossDomain.h"

#include "AcActionBar.h"
#include "AcActionBarDomain.h"
#include "AcActionBarSlotWidget.h"
#include "AcActionBarSpellDrop.h"
#include "AcBridgeInput.h"
#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcGamepad.h"
#include "AcGamepadCrossWidget.h"
#include "AcItemShortcut.h"
#include "AcItemShortcutDomain.h"
#include "AcMagicDomain.h"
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
	const FAcUiActionBarState* Bar = ActionBar ? ActionBar->GetActionBarState() : nullptr;
	const bool bMagicStance = Bar && Bar->bValid && Bar->bSpellsValid && Bar->Presentation == EAcUiActionBarPresentation::Spell;
	Crosses.SetMagicStance(bMagicStance);
	for (const FAcGamepadCrosses::FPress& Press : Crosses.TakePresses())
	{
		RunPress(Press, bMagicStance);
	}
	Show(Crosses, bMagicStance);
}

void UAcGamepadCrossDomain::RunPress(const FAcGamepadCrosses::FPress& Press, bool bMagicStance)
{
	constexpr double LitSeconds = 0.18;
	LastPress = Press;
	LitUntil = FPlatformTime::Seconds() + LitSeconds;
	if (Press.Button >= FAcGamepadCrosses::SlotCount)
	{
		if (bMagicStance)
		{
			ActionBar->StepSpellTab(Press.Button == FAcGamepadCrosses::PreviousTab
				? EAcSpellTabStep::Previous : EAcSpellTabStep::Next);
		}
		return;
	}
	const FAcGamepadCrossPlace Place = FAcGamepadCrosses::PlaceOf(Press.Set, Press.Button, bMagicStance);
	if (Place.Index == INDEX_NONE)
	{
		return;
	}
	// An item waiting for its target is no use on the next one a trigger set has: the player changed their mind.
	if (UAcTargetedUseDomain* Aim = Subsystem->GetDomain<UAcTargetedUseDomain>(); Aim && Aim->IsArmed())
	{
		const TArray<FAcItemShortcutSlotState>* Slots = !Place.bSpell && Shortcuts ? &Shortcuts->GetState().Slots : nullptr;
		const bool bSame = Slots && Slots->IsValidIndex(Place.Index) &&
			static_cast<int64>((*Slots)[Place.Index].ObjectIid) == Aim->GetSourceIid();
		Aim->Cancel();
		if (bSame)
		{
			return;
		}
	}
	if (!Place.bSpell)
	{
		if (Shortcuts)
		{
			Shortcuts->UseSlot(Place.Index);
		}
	}
	else if (UAcActionBarWidget* SpellBar = ActionBar->GetActionBarWidget())
	{
		SpellBar->CastKeySlot(Place.Index);
	}
}

const UAcUiItemSlot* UAcGamepadCrossDomain::FindTile(const FAcGamepadCrossPlace& Place) const
{
	if (!Place.bSpell)
	{
		const UAcItemShortcutWidget* Bar = Shortcuts ? Shortcuts->GetWidget() : nullptr;
		return Bar ? Bar->GetTile(Place.Index) : nullptr;
	}
	const UAcActionBarWidget* Bar = ActionBar ? ActionBar->GetActionBarWidget() : nullptr;
	const UAcActionBarSlotWidget* Slot = Bar ? Bar->GetSpellSlot(Bar->FindKeySlot(Place.Index)) : nullptr;
	return Slot ? Slot->GetTile() : nullptr;
}

void UAcGamepadCrossDomain::Show(const FAcGamepadCrosses& Crosses, bool bMagicStance)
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
	FAcGamepadCrossHeading Heading = MakeHeading(Set);
	const UAcActionBarWidget* Bar = ActionBar ? ActionBar->GetActionBarWidget() : nullptr;
	if (bMagicStance && Set != EAcGamepadCrossSet::Left && Bar)
	{
		Heading.SpellTab = Bar->GetShownSpellTab();
		Heading.bMoreSpells = Set == EAcGamepadCrossSet::Right &&
			FindTile(FAcGamepadCrosses::PlaceOf(EAcGamepadCrossSet::Both, 0, true)) != nullptr;
	}
	Widget->ShowHeading(Heading);
	Widget->ShowAsk(nullptr, FKey());
	const bool bJustPressed = FPlatformTime::Seconds() < LitUntil && LastPress.Set == Set;
	for (int32 Slot = 0; Slot < FAcGamepadCrosses::SlotCount; ++Slot)
	{
		const FAcGamepadCrossPlace Place = FAcGamepadCrosses::PlaceOf(Set, Slot, bMagicStance);
		Widget->ShowSlot(Slot, Place.Index != INDEX_NONE, FindTile(Place),
			Crosses.IsDown(Slot) || (bJustPressed && LastPress.Button == Slot));
	}
	Widget->PlaceOnScreen(Bar);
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

bool UAcGamepadCrossDomain::CanAskForButton() const
{
	return ActionBar && ActionBar->GetKeyedTab() != INDEX_NONE && Subsystem->GetInputSource() &&
		Subsystem->GetInputSource()->FindGamepadKey(TEXT("gamepad.cross_right")).IsValid();
}

void UAcGamepadCrossDomain::AskForButton(const UAcHudPanel& Asker, int64 SpellId, const FString& Name)
{
	if (!CanAskForButton())
	{
		return;
	}
	AskedBy = &Asker;
	Ask.Start(SpellId, Name, *ActionBar);
	for (int64& Each : AskSpells)
	{
		Each = INDEX_NONE;
	}
	Subsystem->GetInputSource()->GetGamepadCrosses().Ask();
}

bool UAcGamepadCrossDomain::TickAsk(FAcGamepadCrosses& Crosses)
{
	const UAcBridgeInput& Input = *Subsystem->GetInputSource();
	const double Now = FPlatformTime::Seconds();
	for (const FAcGamepadCrosses::FPress& Press : Crosses.TakePresses())
	{
		Ask.Press(Press, *ActionBar, Now);
	}
	if (Ask.IsAnswered())
	{
		Crosses.SetAnswered();
	}
	const UAcHudPanel* Asker = AskedBy.Get();
	if (Ask.IsOver(Now) || !Asker || !Asker->IsEffectivelyShown() || !Input.GetGamepadFocus().IsOn() ||
		Input.GetLastInputDevice() != EAcInputDevice::Gamepad || ActionBar->GetKeyedTab() == INDEX_NONE)
	{
		if (Ask.IsOver(Now) && Ask.HasFailed(*ActionBar))
		{
			ActionBar->PostFavoriteRefusal(NSLOCTEXT("MattekarGamepadCross", "PutFailed", "The spell couldn't be put on that button."));
		}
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
	const EAcGamepadCrossSet Set = Ask.FindShownSet(Crosses.GetSet());
	FAcGamepadCrossHeading Heading = MakeHeading(Set);
	Heading.SpellTab = Ask.GetTab();
	Heading.bMoreSpells = Set == EAcGamepadCrossSet::Right && Ask.IsOffered(EAcGamepadCrossSet::Both, 0, *ActionBar);
	Widget->ShowHeading(Heading);
	const FAcGamepadCrossAsk Words{Ask.GetTitle(), Ask.GetNote(), Crosses.GetSet() == Set};
	Widget->ShowAsk(&Words, Heading.RightTrigger);
	const uint64 Generation = Subsystem->GetDomain<UAcMagicDomain>()->GetSpellIconResidencyGeneration();
	const FAcUiActionBarState* Bar = ActionBar->GetActionBarState();
	TArray<int32> Spells;
	ActionBar->GetKeyedSpells(Ask.GetTab(), Spells);
	for (int32 Slot = 0; Slot < FAcGamepadCrosses::SlotCount; ++Slot)
	{
		const int32 Key = FAcGamepadCrosses::PlaceOf(Set, Slot, true).Index;
		const int64 SpellId = Spells.IsValidIndex(Key) ? Spells[Key] : 0;
		if (AskSpells[Slot] != SpellId || AskArtGeneration != Generation)
		{
			AskSpells[Slot] = SpellId;
			const FAcUiActionBarSpell* Spell = SpellId == 0 ? nullptr : Bar->Tabs[Ask.GetTab()].Spells.FindByPredicate(
				[SpellId](const FAcUiActionBarSpell& Each) { return Each.SpellId == SpellId; });
			const FAcUiItemArt Art = Spell
				? ActionBar->SpellArt(Spell->IconId, Spell->IconPowerLevel, Spell->Bitfield) : FAcUiItemArt();
			Widget->SetSlotArt(Slot, Spell ? &Art : nullptr);
		}
		Widget->MarkSlot(Slot, Ask.IsOffered(Set, Slot, *ActionBar),
			Crosses.IsDown(Slot) || (Ask.IsAnswered() && Ask.GetAnswer().Button == Slot));
	}
	AskArtGeneration = Generation;
	Widget->PlaceOnScreen(ActionBar->GetActionBarWidget());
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
