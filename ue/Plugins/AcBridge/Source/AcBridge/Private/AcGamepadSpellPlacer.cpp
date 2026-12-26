#include "AcGamepadSpellPlacer.h"

#include "Math/UnrealMathUtility.h"

/** The bar shows a change within a frame or two; after this long it never will. */
static constexpr float AnswerSeconds = 1.0f;

/** A stick pushed less than this is at rest. */
static constexpr double RestPush = 0.3;

static bool IsWay(const FKey& Key)
{
	return Key == EKeys::Gamepad_DPad_Left || Key == EKeys::Gamepad_DPad_Right || Key == EKeys::Gamepad_DPad_Up ||
		Key == EKeys::Gamepad_DPad_Down;
}

void FAcGamepadSpellPlacer::Start(int64 SpellId, const FString& Name)
{
	Stop();
	bOn = true;
	Held = FHeld{SpellId, Name};
}

void FAcGamepadSpellPlacer::Browse(int32 InPlace)
{
	Stop();
	bOn = true;
	Place = InPlace;
}

void FAcGamepadSpellPlacer::Stop()
{
	// A button still down is heard to its release, and does nothing more.
	const TSet<FKey> Down = MoveTemp(Taken);
	const FVector2D Pushed = LeftStick;
	const bool bHeld = HoldsSticks() && !Pushed.IsNearlyZero(RestPush);
	*this = FAcGamepadSpellPlacer();
	Taken = Down;
	LeftStick = Pushed;
	bStickHeld = bHeld;
}

bool FAcGamepadSpellPlacer::Press(const FKey& Key, bool bRepeat)
{
	if (bRepeat)
	{
		return Taken.Contains(Key);
	}
	Taken.Remove(Key);
	if (!bOn)
	{
		return false;
	}
	Taken.Add(Key);
	Queue.Add(Key);
	if (IsWay(Key))
	{
		HeldWay = Key;
		Repeat.Start();
	}
	return true;
}

bool FAcGamepadSpellPlacer::Release(const FKey& Key)
{
	if (HeldWay == Key)
	{
		HeldWay = FKey();
	}
	return Taken.Remove(Key) > 0;
}

void FAcGamepadSpellPlacer::NoteStick(const FKey& Key, float Value)
{
	if (Key == EKeys::Gamepad_LeftX || Key == EKeys::Gamepad_LeftY)
	{
		(Key == EKeys::Gamepad_LeftX ? LeftStick.X : LeftStick.Y) = Value;
		bStickHeld &= !LeftStick.IsNearlyZero(RestPush);
	}
}

void FAcGamepadSpellPlacer::AwaitTab(int32 Tab)
{
	AwaitedTab = Tab;
	AwaitedSeconds = 0.0f;
}

void FAcGamepadSpellPlacer::NoteRefused()
{
	AwaitedTab = INDEX_NONE;
	AwaitedChange.Reset();
	Queue.Reset();
}

void FAcGamepadSpellPlacer::Follow(const FBar& Bar)
{
	const int32 Last = Held ? Bar.Spells.Num() : FMath::Max(Bar.Spells.Num() - 1, 0);
	if (Bar.Tab != ShownTab)
	{
		// The first tab seen is the one it began on.
		if (ShownTab != INDEX_NONE || Place == INDEX_NONE)
		{
			Place = Held ? Last : 0;
		}
		ShownTab = Bar.Tab;
	}
	Place = FMath::Clamp(Place, 0, Last);
}

void FAcGamepadSpellPlacer::StepPlace(const FBar& Bar, bool bNext)
{
	const int32 Count = Held ? Bar.Spells.Num() + 1 : Bar.Spells.Num();
	TArray<int32> Places = Bar.Order;
	// The place after the spell in hand is the one it already has.
	const int32 Own = Held ? Bar.Spells.IndexOfByKey(Held->SpellId) : INDEX_NONE;
	const int32 Same = Own != INDEX_NONE && Place != Own + 1 ? Own + 1 : INDEX_NONE;
	Places.RemoveAll([Count, Same](int32 Each) { return Each >= Count || Each == Same; });
	const int32 At = Places.IndexOfByKey(Place);
	if (const int32 To = At + (bNext ? 1 : -1); At != INDEX_NONE && Places.IsValidIndex(To))
	{
		Place = Places[To];
	}
}

TOptional<FAcGamepadSpellPlacer::FOrder> FAcGamepadSpellPlacer::Act(const FKey& Key, const FBar& Bar)
{
	if (Key == EKeys::Gamepad_DPad_Left || Key == EKeys::Gamepad_DPad_Right)
	{
		StepPlace(Bar, Key == EKeys::Gamepad_DPad_Right);
	}
	else if (Key == EKeys::Gamepad_DPad_Up || Key == EKeys::Gamepad_DPad_Down)
	{
		if (Bar.TabCount > 1)
		{
			AwaitedTab = (Bar.Tab + (Key == EKeys::Gamepad_DPad_Down ? 1 : Bar.TabCount - 1)) % Bar.TabCount;
			return FOrder{EOrder::OpenTab, AwaitedTab};
		}
	}
	else if (Key == EKeys::Gamepad_FaceButton_Bottom && Held)
	{
		const FOrder Order{EOrder::Put, Bar.Tab, Place, *Held};
		if (Held->FromTab == INDEX_NONE)
		{
			Stop();
			return Order;
		}
		// It was taken out from before the place it goes to.
		const bool bLater = Held->FromTab == Bar.Tab && Held->FromPlace < Place;
		Place -= bLater ? 1 : 0;
		Held.Reset();
		AwaitedChange = Bar.Spells;
		return Order;
	}
	else if (Key == EKeys::Gamepad_FaceButton_Bottom && Bar.Spells.IsValidIndex(Place))
	{
		Held = FHeld{Bar.Spells[Place], FString(), Bar.Tab, Place};
	}
	else if (Key == EKeys::Gamepad_FaceButton_Top && !Held && Bar.Spells.IsValidIndex(Place))
	{
		AwaitedChange = Bar.Spells;
		return FOrder{EOrder::TakeOff, Bar.Tab, Place, FHeld{Bar.Spells[Place], FString(), Bar.Tab, Place}};
	}
	else if (Key == EKeys::Gamepad_FaceButton_Right && Held && Held->FromTab != INDEX_NONE)
	{
		// Back to where it was, which is still its place.
		const FHeld Back = *Held;
		Held.Reset();
		if (Back.FromTab != Bar.Tab)
		{
			ShownTab = INDEX_NONE;
			AwaitedTab = Back.FromTab;
			Place = Back.FromPlace;
			return FOrder{EOrder::OpenTab, Back.FromTab};
		}
		Place = Back.FromPlace;
	}
	else if (Key == EKeys::Gamepad_FaceButton_Right || (Key == EKeys::Gamepad_LeftTrigger && !Held))
	{
		Stop();
	}
	return {};
}

TOptional<FAcGamepadSpellPlacer::FOrder> FAcGamepadSpellPlacer::Tick(const FBar& Bar, float DeltaSeconds)
{
	if (!bOn || Bar.Tab == INDEX_NONE)
	{
		return {};
	}
	// Told before anything else, so that a stick at rest is seen to be, whatever is awaited.
	bool bRepeated = false;
	const FKey Pushed = Stick.Update(LeftStick, DeltaSeconds, bRepeated);
	bStickRested |= LeftStick.IsNearlyZero(RestPush);
	if (bStickRested && Pushed.IsValid() && (!bRepeated || Queue.IsEmpty()))
	{
		Queue.Add(Pushed);
	}
	if (HeldWay.IsValid() && Repeat.Advance(DeltaSeconds) && Queue.IsEmpty())
	{
		Queue.Add(HeldWay);
	}
	AwaitedSeconds += DeltaSeconds;
	const bool bAwaits = (AwaitedTab != INDEX_NONE && AwaitedTab != Bar.Tab) || (AwaitedChange && *AwaitedChange == Bar.Spells);
	if (Bar.bWaits || (bAwaits && AwaitedSeconds < AnswerSeconds))
	{
		return {};
	}
	if (AwaitedTab != INDEX_NONE && AwaitedTab != Bar.Tab)
	{
		// The tab never came: what was pressed since was meant for it, not for the one still shown.
		Queue.Reset();
	}
	AwaitedTab = INDEX_NONE;
	AwaitedChange.Reset();
	Follow(Bar);
	while (bOn && !Queue.IsEmpty())
	{
		const FKey Key = Queue[0];
		Queue.RemoveAt(0);
		if (const TOptional<FOrder> Order = Act(Key, Bar))
		{
			AwaitedSeconds = 0.0f;
			return Order;
		}
	}
	return {};
}
