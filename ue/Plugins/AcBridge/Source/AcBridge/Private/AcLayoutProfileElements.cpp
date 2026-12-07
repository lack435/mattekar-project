#include "AcLayoutProfileStore.h"

#include "Dom/JsonValue.h"

// ADR 0046 P5-3 (#2304): a HUD element's look in the layout profile -- shown or hidden, its scale and its
// opacity -- its options (#2402: the Vitals' layout first) and Edit HUD's Reset element. Copy-on-write like a
// placement: the first own entry starts as what the element followed, so changing its look changes only that.

static double AcLayoutClampToSteps(double Value, double Minimum, double Maximum)
{
	if (!FMath::IsFinite(Value))
	{
		return 1.0;
	}
	// Steps per unit, divided rather than multiplied by the step, so 22 steps is the double nearest 1.1 (and the
	// file says 1.1, not 1.1000000000000001).
	const double StepsPerUnit = FMath::RoundToDouble(1.0 / AcLayoutProfileFormat::ElementStep);
	const double Stepped = FMath::RoundToDouble(FMath::Clamp(Value, Minimum, Maximum) * StepsPerUnit) / StepsPerUnit;
	// Rounded to the step can land a hair past a bound that is not a whole number of steps.
	return FMath::Clamp(Stepped, Minimum, Maximum);
}

double AcLayoutProfileFormat::ClampElementScale(double Value)
{
	return AcLayoutClampToSteps(Value, MinElementScale, MaxElementScale);
}

double AcLayoutProfileFormat::ClampElementOpacity(double Value)
{
	return AcLayoutClampToSteps(Value, MinElementOpacity, MaxElementOpacity);
}

static bool AcLayoutIsOptionText(const FString& Text, bool bKey)
{
	if (Text.IsEmpty() || Text.Len() > AcLayoutProfileFormat::MaxElementOptionLength || (bKey && !FChar::IsAlpha(Text[0])))
	{
		return false;
	}
	for (const TCHAR Character : Text)
	{
		const bool bAllowed = (Character < 128 && FChar::IsAlnum(Character)) || Character == TEXT('_') ||
			(!bKey && Character == TEXT('-'));
		if (!bAllowed)
		{
			return false;
		}
	}
	return true;
}

bool AcLayoutProfileFormat::IsValidElementOptionKey(const FString& Key)
{
	return AcLayoutIsOptionText(Key, true);
}

bool AcLayoutProfileFormat::IsValidElementOptionValue(const FString& Value)
{
	return AcLayoutIsOptionText(Value, false);
}

FString FAcLayoutEntry::FindOption(const FString& Key) const
{
	// A string only: a number or a boolean would read as its text, and it is the default instead.
	const TSharedPtr<FJsonValue> Value = Options->TryGetField(Key);
	return Value.IsValid() && Value->Type == EJson::String ? Value->AsString() : FString();
}

bool FAcLayoutEntry::HasPlaceOrLook() const
{
	return bHasAnchor || bHasSize || bHasVisible || bHasScale || bHasOpacity || Options->Values.Num() > 0;
}

void FAcLayoutEntry::ClearPlaceAndLook()
{
	bHasAnchor = false;
	Anchor = FVector2D::ZeroVector;
	bHasSize = false;
	Size = FVector2D::ZeroVector;
	bHasVisible = false;
	bVisible = true;
	bHasScale = false;
	Scale = 1.0;
	bHasOpacity = false;
	Opacity = 1.0;
	Options = MakeShared<FJsonObject>();
}

bool FAcLayoutProfileStore::SetPanelVisible(FName Id, bool bVisible, double Now)
{
	const FString Key = Id.ToString();
	if (!IsActive() || !AcLayoutProfileFormat::IsValidPanelKey(Key))
	{
		return false;
	}
	const FAcLayoutEntry* Resolved = Find(Id);
	if ((!Resolved || !Resolved->bHasVisible || Resolved->bVisible) == bVisible)
	{
		return true;
	}
	FAcLayoutEntry Entry = ResolveForEdit(Key);
	// Shown is the default: the field goes rather than saying so.
	Entry.bHasVisible = !bVisible;
	Entry.bVisible = bVisible;
	Character.Panels.Add(Key, MoveTemp(Entry));
	MarkCharacterChanged(Now);
	return true;
}

bool FAcLayoutProfileStore::SetPanelScale(FName Id, double Scale, double Now)
{
	const FString Key = Id.ToString();
	if (!IsActive() || !AcLayoutProfileFormat::IsValidPanelKey(Key))
	{
		return false;
	}
	const double Clamped = AcLayoutProfileFormat::ClampElementScale(Scale);
	const FAcLayoutEntry* Resolved = Find(Id);
	const double Current = Resolved && Resolved->bHasScale
		? AcLayoutProfileFormat::ClampElementScale(Resolved->Scale) : 1.0;
	if (FMath::IsNearlyEqual(Current, Clamped) && (!Resolved || !Resolved->bHasScale ||
		FMath::IsNearlyEqual(Resolved->Scale, Clamped)))
	{
		return true;
	}
	FAcLayoutEntry Entry = ResolveForEdit(Key);
	Entry.bHasScale = !FMath::IsNearlyEqual(Clamped, 1.0);
	Entry.Scale = Clamped;
	Character.Panels.Add(Key, MoveTemp(Entry));
	MarkCharacterChanged(Now);
	return true;
}

bool FAcLayoutProfileStore::SetPanelOpacity(FName Id, double Opacity, double Now)
{
	const FString Key = Id.ToString();
	if (!IsActive() || !AcLayoutProfileFormat::IsValidPanelKey(Key))
	{
		return false;
	}
	const double Clamped = AcLayoutProfileFormat::ClampElementOpacity(Opacity);
	const FAcLayoutEntry* Resolved = Find(Id);
	const double Current = Resolved && Resolved->bHasOpacity
		? AcLayoutProfileFormat::ClampElementOpacity(Resolved->Opacity) : 1.0;
	if (FMath::IsNearlyEqual(Current, Clamped) && (!Resolved || !Resolved->bHasOpacity ||
		FMath::IsNearlyEqual(Resolved->Opacity, Clamped)))
	{
		return true;
	}
	FAcLayoutEntry Entry = ResolveForEdit(Key);
	Entry.bHasOpacity = !FMath::IsNearlyEqual(Clamped, 1.0);
	Entry.Opacity = Clamped;
	Character.Panels.Add(Key, MoveTemp(Entry));
	MarkCharacterChanged(Now);
	return true;
}

bool FAcLayoutProfileStore::SetPanelOption(FName Id, const FString& Key, const FString& Value, double Now)
{
	const FString PanelKey = Id.ToString();
	if (!IsActive() || !AcLayoutProfileFormat::IsValidPanelKey(PanelKey) ||
		!AcLayoutProfileFormat::IsValidElementOptionKey(Key) ||
		(!Value.IsEmpty() && !AcLayoutProfileFormat::IsValidElementOptionValue(Value)))
	{
		return false;
	}
	// Unchanged: the default with no member, or the same string (a member this build cannot read is replaced).
	const FAcLayoutEntry* Resolved = Find(Id);
	const bool bUnchanged = Value.IsEmpty() ? !(Resolved && Resolved->Options->HasField(Key))
		: Resolved && Resolved->Options->HasTypedField<EJson::String>(Key) && Resolved->FindOption(Key) == Value;
	if (bUnchanged)
	{
		return true;
	}
	FAcLayoutEntry Entry = ResolveForEdit(PanelKey);
	if (Value.IsEmpty())
	{
		// The default: the member goes rather than saying so (and `options` with its last one).
		Entry.Options->RemoveField(Key);
	}
	else
	{
		Entry.Options->SetStringField(Key, Value);
	}
	Character.Panels.Add(PanelKey, MoveTemp(Entry));
	MarkCharacterChanged(Now);
	return true;
}

bool FAcLayoutProfileStore::HasCharacterEntry(FName Id) const
{
	return IsActive() && bHasCharacter && Character.Panels.Contains(Id.ToString());
}

EAcLayoutSource FAcLayoutProfileStore::FindResetSource(FName Id) const
{
	const bool bInherits = !bHasCharacter || Character.bInherits;
	return IsActive() && bInherits && bHasAccountDefault && AccountDefault.Panels.Contains(Id.ToString())
		? EAcLayoutSource::Account : EAcLayoutSource::Game;
}

/** A and B (null: none) give the same place and look: `anchor`, `size`, `visible`, `scale`, `opacity`, `options`. */
static bool AcLayoutSamePlaceAndLook(const FAcLayoutEntry& A, const FAcLayoutEntry* B)
{
	const FAcLayoutEntry None;
	const FAcLayoutEntry& Other = B ? *B : None;
	return A.bHasAnchor == Other.bHasAnchor && (!A.bHasAnchor || A.Anchor.Equals(Other.Anchor, 0.0)) &&
		A.bHasSize == Other.bHasSize && (!A.bHasSize || A.Size.Equals(Other.Size, 0.0)) &&
		A.bHasVisible == Other.bHasVisible && (!A.bHasVisible || A.bVisible == Other.bVisible) &&
		A.bHasScale == Other.bHasScale && (!A.bHasScale || A.Scale == Other.Scale) &&
		A.bHasOpacity == Other.bHasOpacity && (!A.bHasOpacity || A.Opacity == Other.Opacity) &&
		FJsonValue::CompareEqual(FJsonValueObject(A.Options), FJsonValueObject(Other.Options));
}

const FAcLayoutEntry* FAcLayoutProfileStore::FindResetTarget(FName Id) const
{
	return FindResetSource(Id) == EAcLayoutSource::Account ? AccountDefault.Panels.Find(Id.ToString()) : nullptr;
}

bool FAcLayoutProfileStore::CanResetPanelElement(FName Id) const
{
	if (!HasCharacterEntry(Id))
	{
		return false;
	}
	// An entry kept for Chat's tabs, effect pins, a `detached` flag or fields this build does not know has nothing to
	// reset once its place and look are what Reset element gives it (none, or the account default's).
	const FAcLayoutEntry& Entry = Character.Panels.FindChecked(Id.ToString());
	return !KeepsEntryOnReset(Entry) || !AcLayoutSamePlaceAndLook(Entry, FindResetTarget(Id));
}

bool FAcLayoutProfileStore::KeepsEntryOnReset(const FAcLayoutEntry& Entry)
{
	return Entry.bHasChatTabs || Entry.bHasEffectPins || Entry.bHasDetached || Entry.Extra->Values.Num() > 0;
}

bool FAcLayoutProfileStore::ResetPanelElement(FName Id, double Now)
{
	if (!CanResetPanelElement(Id))
	{
		return false;
	}
	FAcLayoutEntry& Entry = Character.Panels.FindChecked(Id.ToString());
	if (!KeepsEntryOnReset(Entry))
	{
		Character.Panels.Remove(Id.ToString());
		MarkCharacterChanged(Now);
		return true;
	}
	// Chat's tab list, the effect pins (#2190), a tab's or contextual window's `detached` and a field this build does
	// not know (a later build's, #2402) are not the element's place or look: they stay, and the entry loses only those
	// (its options too). With the entry kept, it can no longer follow the account default by having none, so it takes
	// a copy of the place and look the account default gives (a snapshot, as copy-on-write takes), or none.
	Entry.ClearPlaceAndLook();
	if (const FAcLayoutEntry* AccountEntry = FindResetTarget(Id))
	{
		Entry.bHasAnchor = AccountEntry->bHasAnchor;
		Entry.Anchor = AccountEntry->Anchor;
		Entry.bHasSize = AccountEntry->bHasSize;
		Entry.Size = AccountEntry->Size;
		Entry.bHasVisible = AccountEntry->bHasVisible;
		Entry.bVisible = AccountEntry->bVisible;
		Entry.bHasScale = AccountEntry->bHasScale;
		Entry.Scale = AccountEntry->Scale;
		Entry.bHasOpacity = AccountEntry->bHasOpacity;
		Entry.Opacity = AccountEntry->Opacity;
		Entry.Options = AccountEntry->Clone().Options;
	}
	MarkCharacterChanged(Now);
	return true;
}
