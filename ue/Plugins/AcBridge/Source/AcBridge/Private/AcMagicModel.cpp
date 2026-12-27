#include "AcMagicModel.h"

#include "AcMagicSpellOrder.h"
#include "HAL/PlatformTime.h"

static constexpr int64 GAcItemSpellActiveFlag = 0x80000000ll;

/** LineName is not compared: the model derives it from the rest (AcMagicSpellOrder::Arrange). */
static bool SameLearnedSpell(const FAcMagicSpellValue& Left, const FAcMagicSpellValue& Right)
{
	return Left.SpellId == Right.SpellId && Left.IconId == Right.IconId && Left.Level == Right.Level &&
		Left.School == Right.School && Left.Power == Right.Power && Left.DisplayOrder == Right.DisplayOrder &&
		Left.Name == Right.Name && Left.Description == Right.Description &&
		Left.Bitfield == Right.Bitfield && Left.TargetType == Right.TargetType &&
		Left.ScarabLevel == Right.ScarabLevel && Left.Category == Right.Category;
}

/** Everything but the countdown, which the windows interpolate from the arrival time. */
static bool SameEffect(const FAcMagicEffectValue& Left, const FAcMagicEffectValue& Right)
{
	return Left.RawEnchantmentId == Right.RawEnchantmentId && Left.SpellId == Right.SpellId &&
		Left.SourceObjectId == Right.SourceObjectId && Left.Classification == Right.Classification &&
		Left.Lifetime == Right.Lifetime && Left.DurationSeconds == Right.DurationSeconds &&
		Left.Name == Right.Name && Left.Description == Right.Description && Left.IconId == Right.IconId &&
		Left.Bitfield == Right.Bitfield && Left.ScarabLevel == Right.ScarabLevel &&
		Left.Category == Right.Category && Left.PowerLevel == Right.PowerLevel;
}

/** The learned spells of both lists, in order, are the same (definitions the book does not list are skipped). */
static bool SameLearnedSpells(const TArray<FAcMagicSpellValue>& Left, const TArray<FAcMagicSpellValue>& Right)
{
	int32 RightIndex = 0;
	for (const FAcMagicSpellValue& Spell : Left)
	{
		if (!Spell.bLearned)
		{
			continue;
		}
		while (Right.IsValidIndex(RightIndex) && !Right[RightIndex].bLearned)
		{
			++RightIndex;
		}
		if (!Right.IsValidIndex(RightIndex) || !SameLearnedSpell(Spell, Right[RightIndex]))
		{
			return false;
		}
		++RightIndex;
	}
	while (Right.IsValidIndex(RightIndex) && !Right[RightIndex].bLearned)
	{
		++RightIndex;
	}
	return !Right.IsValidIndex(RightIndex);
}

static bool SameEffects(const TArray<FAcMagicEffectValue>& Left, const TArray<FAcMagicEffectValue>& Right)
{
	if (Left.Num() != Right.Num())
	{
		return false;
	}
	for (int32 Index = 0; Index < Left.Num(); ++Index)
	{
		if (!SameEffect(Left[Index], Right[Index]))
		{
			return false;
		}
	}
	return true;
}

void UAcMagicModel::ReplaceSnapshot(
	uint32 InPlayerIid, uint64 InGeneration,
	TArray<FAcMagicSpellValue>&& InSpells,
	TArray<FAcMagicEffectValue>&& InEffects, double AgeSeconds, bool bInEffectsAvailable)
{
	bLastChangeCatalogOnly = bValid && PlayerObjectId == static_cast<int64>(InPlayerIid) &&
		bEffectsAvailable == bInEffectsAvailable &&
		SameLearnedSpells(Spells, InSpells) && SameEffects(Effects, InEffects);
	bConnected = true;
	bValid = true;
	bEffectsAvailable = bInEffectsAvailable;
	PlayerObjectId = static_cast<int64>(InPlayerIid);
	Generation = static_cast<int64>(InGeneration);
	Spells = MoveTemp(InSpells);
	Effects = MoveTemp(InEffects);
	SpellIndex.Reset();
	SpellIndex.Reserve(Spells.Num());
	for (int32 Index = 0; Index < Spells.Num(); ++Index)
	{
		SpellIndex.Add(Spells[Index].SpellId, Index);
	}
	AcMagicSpellOrder::Arrange(Spells, SpellbookOrder);
	ObservedSeconds = FPlatformTime::Seconds() - FMath::Max(0.0, AgeSeconds);
	StatusMessage.Reset();
	OnMagicChanged.Broadcast();
}

void UAcMagicModel::RebaseEffectCountdowns(double AgeSeconds)
{
	ObservedSeconds = FPlatformTime::Seconds() - FMath::Max(0.0, AgeSeconds);
}

void UAcMagicModel::SetDisplayEffectDurations(bool bDisplay)
{
	if (bDisplayEffectDurations != bDisplay)
	{
		bDisplayEffectDurations = bDisplay;
		bLastChangeCatalogOnly = false;
		OnMagicChanged.Broadcast();
	}
}

void UAcMagicModel::SetUnavailable(const FString& Message)
{
	const bool bChanged = bConnected || bValid || PlayerObjectId != 0 ||
		Generation != 0 || !Spells.IsEmpty() || !Effects.IsEmpty() ||
		StatusMessage != Message;
	bConnected = false;
	bValid = false;
	bEffectsAvailable = false;
	PlayerObjectId = 0;
	Generation = 0;
	Spells.Reset();
	Effects.Reset();
	SpellIndex.Reset();
	SourcedSpells.Reset();
	SpellbookOrder.Reset();
	bLastChangeCatalogOnly = false;
	StatusMessage = Message;
	if (bChanged) OnMagicChanged.Broadcast();
}

const FAcMagicSpellValue* UAcMagicModel::FindSpell(int64 SpellId) const
{
	const int32* Index = SpellIndex.Find(SpellId);
	if (Index && Spells.IsValidIndex(*Index))
	{
		return &Spells[*Index];
	}
	if (const TUniquePtr<FAcMagicSpellValue>* Sourced = SourcedSpells.Find(SpellId))
	{
		return Sourced->Get();
	}
	FAcMagicSpellValue Value;
	if (!bValid || !SpellSource || !SpellSource(SpellId, Value))
	{
		return nullptr;
	}
	return SourcedSpells.Add(SpellId, MakeUnique<FAcMagicSpellValue>(MoveTemp(Value))).Get();
}

TArray<const FAcMagicEffectValue*> UAcMagicModel::FindEffects(int64 SpellId) const
{
	TArray<const FAcMagicEffectValue*> Found;
	for (const FAcMagicEffectValue& Effect : Effects)
	{
		if (Effect.SpellId == SpellId)
		{
			Found.Add(&Effect);
		}
	}
	return Found;
}

FAcItemSpellStatus UAcMagicModel::DescribeItemSpell(int64 ItemIid, int64 ListedSpell, bool bItemWielded) const
{
	FAcItemSpellStatus Status;
	Status.bEnchantment = (ListedSpell & GAcItemSpellActiveFlag) != 0;
	Status.SpellId = ListedSpell & (GAcItemSpellActiveFlag - 1);
	Status.Spell = FindSpell(Status.SpellId);
	if (Status.bEnchantment)
	{
		// The server lists an enchantment on the item only while it is in force. One cast on the
		// item itself (a bane, Impenetrability) has no effect on the player and so no timer here; an
		// aura the wielder carries does.
		Status.Activity = EAcItemSpellActivity::Active;
		if (bItemWielded)
		{
			for (const FAcMagicEffectValue* Effect : FindEffects(Status.SpellId))
			{
				if (Effect->Lifetime == EAcMagicEffectLifetime::Timed &&
					(!Status.bTimed || Effect->RemainingSeconds > Status.RemainingSeconds))
				{
					Status.bTimed = true;
					Status.RemainingSeconds = Effect->RemainingSeconds;
				}
			}
		}
		return Status;
	}
	// An item's own spell works while the item sustains its effect on the player (a worn item's
	// cantrips); anything else is not known either way.
	for (const FAcMagicEffectValue* Effect : FindEffects(Status.SpellId))
	{
		if (ItemIid != 0 && Effect->SourceObjectId == ItemIid)
		{
			Status.Activity = EAcItemSpellActivity::Active;
			break;
		}
	}
	return Status;
}
