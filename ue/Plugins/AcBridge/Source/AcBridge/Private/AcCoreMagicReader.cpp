#include "AcBridgeReader.h"

#include "AcCore/AcPlayerStateActions.h"
#include "AcCore/AcShadowState.h"
#include "AcDomainSources.h"
#include "Containers/Set.h"

void FAcBridgeReader::ClearCoreMagic()
{
	MagicBridgeEpoch = 0;
	CoreMagic.bValid = false;
	CoreSpellBars.bValid = false;
}

void FAcBridgeReader::SampleRetailMagic(uint32 BridgeEpoch)
{
	if (MagicBridgeEpoch != BridgeEpoch)
	{
		ClearCoreMagic();
		MagicBridgeEpoch = BridgeEpoch;
		RetailMagicSequence = 0;
		RetailSpellBarsSequence = 0;
		RetailMagic = {};
		RetailSpellBars = {};
	}
	if (AcDomainSources::UsesCore(EAcStoredDomain::Magic))
	{
		bool bRejected = false;
		if (ReadMagicChannel(RetailMagicSequence, RetailMagic, &bRejected) || bRejected)
		{
			CoreMagic.bValid = false;
		}
		if (bRejected)
		{
			RetailMagic = {};
		}
	}
	else
	{
		CoreMagic.bValid = false;
	}
	if (!AcDomainSources::UsesCore(EAcStoredDomain::SpellBars) ||
		ReadActionBarChannel(RetailSpellBarsSequence, RetailSpellBars))
	{
		CoreSpellBars.bValid = false;
	}
}

bool FAcBridgeReader::HasCoreMagic() const
{
	return Shared && CoreMagic.bValid && Shared->magic_extension.snapshot.seq == RetailMagicSequence;
}

bool FAcBridgeReader::HasCoreSpellBars() const
{
	return Shared && CoreSpellBars.bValid && Shared->action_bar.seq == RetailSpellBarsSequence;
}

bool FAcBridgeReader::TryPublishCoreMagic(const AcCore::FShadowState& State, TOptional<uint32> PendingUpdateMs)
{
	if (!AcDomainSources::UsesCore(EAcStoredDomain::Magic) || CoreMagic.bValid || !MagicBridgeEpoch ||
		!RetailMagic.bValid || !RetailMagic.bComplete || RetailMagic.PlayerIid != State.GetPlayerId() ||
		!State.GetQualities())
	{
		return false;
	}
	// The message tap and snapshot use the same client clock. A receive in
	// the same tick can precede the retail handler, so wait for a later tick.
	if (PendingUpdateMs.IsSet() && (!RetailMagic.bObservedTimeValid ||
		AcBridge_ClientClockAgeSeconds(RetailMagic.ObservedClientMs, PendingUpdateMs.GetValue()) <= 0.0))
	{
		return false;
	}
	const auto& Learned = State.GetQualities()->Spellbook.Entries;
	if (Learned.size() != RetailMagic.SourceSpellCount)
	{
		return false;
	}
	FAcMagicSnapshotState Projected = RetailMagic;
	uint32 LearnedCount = 0;
	for (FAcMagicSpellState& Spell : Projected.Spells)
	{
		Spell.bLearned = Learned.count(Spell.SpellId) != 0;
		Spell.Flags &= ~AC_MAGIC_SPELL_LEARNED;
		if (Spell.bLearned)
		{
			Spell.Flags |= AC_MAGIC_SPELL_LEARNED;
			++LearnedCount;
		}
	}
	if (LearnedCount != Learned.size())
	{
		return false;
	}

	const auto& WireEffects = State.GetEnchantments();
	TSet<uint32> Published;
	for (FAcMagicEffectState& Effect : Projected.Effects)
	{
		const uint32 Id = Effect.RawEnchantmentId;
		const auto Found = WireEffects.find(Id);
		if (Found == WireEffects.end() || State.IsCooldownOrVitae(Id) || Published.Contains(Id))
		{
			return false;
		}
		Published.Add(Id);
		const AcCore::FPlayerDescriptionEnchantment& Wire = Found->second;
		const bool bSustained = Wire.Duration == -1.0;
		if (bSustained != Effect.bSourceSustained ||
			(!bSustained && (!FMath::IsFinite(Wire.Duration) || Wire.Duration < 0.0 ||
				Wire.Duration > static_cast<double>(MAX_flt) ||
				Effect.RemainingSeconds > static_cast<float>(Wire.Duration) + 0.01f)) ||
			!FMath::IsFinite(Wire.StatModifierValue))
		{
			return false;
		}
		Effect.SpellId = Id & 0xFFFFu;
		Effect.SpellSetId = Wire.SpellSetId.value_or(Effect.SpellSetId);
		Effect.SourceIid = Wire.CasterId;
		Effect.Category = Wire.SpellCategory;
		Effect.PowerLevel = Wire.PowerLevel;
		Effect.StatType = Wire.StatModifierType;
		Effect.StatKey = Wire.StatModifierKey;
		// Retail may age a degrading modifier between wire updates.
		if (Wire.DegradationModifier == 0.0f)
		{
			Effect.StatValue = Wire.StatModifierValue;
		}
		Effect.DurationSeconds = bSustained ? 0.0f : static_cast<float>(Wire.Duration);
	}
	for (const auto& [Id, Wire] : WireEffects)
	{
		// Timed effects can expire on the retail clock before any removal arrives.
		if (Wire.Duration == -1.0 && !State.IsCooldownOrVitae(Id) && !Published.Contains(Id))
		{
			return false;
		}
	}
	CoreMagic = MoveTemp(Projected);
	return true;
}

void FAcBridgeReader::PublishCoreSpellBars(const AcCore::FPlayerStateActions& PlayerState)
{
	static_assert(AcCore::SpellFavoriteBarCount == AC_ACTION_BAR_TAB_COUNT);
	if (!AcDomainSources::UsesCore(EAcStoredDomain::SpellBars) || CoreSpellBars.bValid || !MagicBridgeEpoch ||
		!RetailSpellBars.bValid || !RetailSpellBars.bSpellsValid || RetailSpellBars.bTruncated ||
		RetailSpellBars.Tabs.Num() != AC_ACTION_BAR_TAB_COUNT)
	{
		return;
	}
	const auto& Favorites = PlayerState.GetOptions().SpellFavorites;
	FAcActionBarState Projected = RetailSpellBars;
	for (int32 Bar = 0; Bar < AC_ACTION_BAR_TAB_COUNT; ++Bar)
	{
		FAcActionBarTabState& Tab = Projected.Tabs[Bar];
		const auto& Ids = Favorites[Bar];
		if (Ids.size() != Tab.SourceCount || Ids.size() != static_cast<size_t>(Tab.Spells.Num()))
		{
			return;
		}
		// The retail snapshot decorates the wire roster. Match its current slot
		// order before pairing it with the local selection and action context.
		const TArray<FAcActionBarSpellState>& RetailSpells = RetailSpellBars.Tabs[Bar].Spells;
		Tab.Spells.Reset(RetailSpells.Num());
		for (const uint32 SpellId : Ids)
		{
			const FAcActionBarSpellState& Metadata = RetailSpells[Tab.Spells.Num()];
			if (Metadata.SpellId != SpellId)
			{
				return;
			}
			Tab.Spells.Add(Metadata);
		}
		Tab.SourceCount = static_cast<uint32>(Ids.size());
	}
	CoreSpellBars = MoveTemp(Projected);
}
