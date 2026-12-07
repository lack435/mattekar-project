#include "AcBridgeReader.h"
#include "AcBridgeReaderHelpers.h"
#include "AcBridgeReaderScratch.h"
#include "AcCore/AcSpellRules.h"
#include "AcLobbyDomain.h"
#include "AcLobbyNativeMagic.h"
#include "AcNativeSpellbook.h"
#include "HAL/PlatformMisc.h"

#include <cstring>

static bool ReadNativeMagic(const UAcLobbyDomain& Lobby, uint32& InOutLastSeq, FAcMagicSnapshotState& Out)
{
	FAcNativeSpellbook Native;
	if (!AcLobbyNativeMagic::CopySpellbook(Lobby, InOutLastSeq, Native))
	{
		return false;
	}
	FAcMagicSnapshotState Snapshot;
	Snapshot.bValid = Native.PlayerId != 0;
	Snapshot.bComplete = Snapshot.bValid;
	Snapshot.PlayerIid = Native.PlayerId;
	Snapshot.Generation = InOutLastSeq;
	Snapshot.Spells.Reserve(Native.Spells.Num());
	for (const FAcNativeKnownSpell& Entry : Native.Spells)
	{
		const AcCore::FSpellBase& Definition = Entry.Definition;
		FAcMagicSpellState& Spell = Snapshot.Spells.AddDefaulted_GetRef();
		Spell.SpellId = Entry.Id;
		Spell.IconId = Definition.Icon;
		Spell.Flags = AC_MAGIC_SPELL_METADATA_VALID;
		Spell.bLearned = Entry.bLearned;
		if (Entry.bLearned)
		{
			Spell.Flags |= AC_MAGIC_SPELL_LEARNED;
			++Snapshot.SourceSpellCount;
		}
		Spell.School = Definition.School;
		Spell.Category = Definition.Category;
		Spell.Bitfield = Definition.Flags;
		Spell.TargetType = Definition.NonComponentTargetType;
		Spell.BaseMana = Definition.BaseMana;
		Spell.Power = Definition.Power;
		Spell.DisplayOrder = Definition.DisplayOrder;
		Spell.ScarabLevel = AcCore::GetSpellScarabLevel(Definition);
		Spell.IconPowerLevel = Spell.ScarabLevel >= 9 ? Spell.ScarabLevel - 2 :
			Spell.ScarabLevel >= 7 ? Spell.ScarabLevel - 1 : Spell.ScarabLevel;
		Spell.Name = ANSI_TO_TCHAR(Definition.Name.c_str());
		Spell.Description = ANSI_TO_TCHAR(Definition.Description.c_str());
	}
	Snapshot.SourceEffectCount = static_cast<uint32>(Native.Effects.Num());
	Snapshot.Effects.Reserve(Native.Effects.Num());
	for (const AcMagicEffect& Source : Native.Effects)
	{
		FAcMagicEffectState& Effect = Snapshot.Effects.AddDefaulted_GetRef();
		Effect.RawEnchantmentId = Source.raw_enchantment_id;
		Effect.SpellId = Source.spell_id;
		Effect.SpellSetId = Source.spell_set_id;
		Effect.SourceIid = Source.source_iid;
		Effect.Flags = Source.flags;
		Effect.Category = Source.category;
		Effect.PowerLevel = Source.power_level;
		Effect.StatType = Source.stat_type;
		Effect.StatKey = Source.stat_key;
		Effect.StatValue = Source.stat_value;
		Effect.DurationSeconds = Source.duration_seconds;
		Effect.RemainingSeconds = Source.remaining_seconds;
		Effect.bHelpful = (Source.flags & AC_MAGIC_EFFECT_HELPFUL) != 0u;
		Effect.bHarmful = (Source.flags & AC_MAGIC_EFFECT_HARMFUL) != 0u;
		Effect.bTimed = (Source.flags & AC_MAGIC_EFFECT_TIMING_VALID) != 0u;
		Effect.bSourceSustained = (Source.flags & AC_MAGIC_EFFECT_SOURCE_SUSTAINED) != 0u;
		Snapshot.HelpfulCount += Effect.bHelpful ? 1u : 0u;
		Snapshot.HarmfulCount += Effect.bHarmful ? 1u : 0u;
	}
	Out = MoveTemp(Snapshot);
	return true;
}

bool FAcBridgeReader::ReadMagicChannel(
	uint32& InOutLastSeq, FAcMagicSnapshotState& Out,
	bool* OutRejected) const
{
	if (OutRejected != nullptr) *OutRejected = false;
	if (NativeLobby)
	{
		return ReadNativeMagic(*NativeLobby, InOutLastSeq, Out);
	}
	if (Shared == nullptr) return false;
	if (Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		if (OutRejected != nullptr) *OutRejected = true;
		return false;
	}
	const AcMagicSnapshot& Source = Shared->magic_extension.snapshot;
	for (int32 Attempt = 0; Attempt < 8; ++Attempt)
	{
		const uint32 Seq0 = Source.seq;
		if (Seq0 == 0u || (Seq0 & 1u) != 0u || Seq0 == InOutLastSeq)
			return false;
		FPlatformMisc::MemoryBarrier();
		AcMagicSnapshot* Copy = GetScratch().GetMagic();
		FMemory::Memcpy(Copy, &Source, sizeof(AcMagicSnapshot));
		FPlatformMisc::MemoryBarrier();
		if (Source.seq != Seq0 || Copy->seq != Seq0) continue;

		constexpr uint32 KnownFlags = AC_MAGIC_VALID | AC_MAGIC_COMPLETE | AC_MAGIC_OBSERVED_TIME_VALID;
		const bool bObservedTimeValid = (Copy->flags & AC_MAGIC_OBSERVED_TIME_VALID) != 0u;
		if (Copy->schema != AC_MAGIC_SCHEMA ||
			Copy->byte_size != sizeof(AcMagicSnapshot) ||
			(Copy->flags & ~KnownFlags) != 0u ||
			(!bObservedTimeValid && Copy->observed_client_ms != 0u) ||
			Copy->spell_count > AC_MAGIC_MAX_SPELLS ||
			Copy->source_spell_count > 4096u ||
			Copy->source_spell_count > Copy->spell_count ||
			Copy->effect_count > AC_MAGIC_MAX_EFFECTS ||
			Copy->source_effect_count > AC_MAGIC_MAX_EFFECTS)
		{
			if (OutRejected != nullptr) *OutRejected = true;
			return false;
		}

		FAcMagicSnapshotState Tmp;
		Tmp.bValid = (Copy->flags & AC_MAGIC_VALID) != 0u;
		Tmp.bComplete = (Copy->flags & AC_MAGIC_COMPLETE) != 0u;
		Tmp.Flags = Copy->flags;
		Tmp.PlayerIid = Copy->player_iid;
		Tmp.Generation = (static_cast<uint64>(Copy->generation_hi) << 32) |
			Copy->generation_lo;
		Tmp.ObservedFrame = (static_cast<uint64>(Copy->observed_frame_hi) << 32) |
			Copy->observed_frame_lo;
		Tmp.bObservedTimeValid = bObservedTimeValid;
		Tmp.ObservedClientMs = Copy->observed_client_ms;
		Tmp.SourceSpellCount = Copy->source_spell_count;
		Tmp.SourceEffectCount = Copy->source_effect_count;
		Tmp.HelpfulCount = Copy->helpful_count;
		Tmp.HarmfulCount = Copy->harmful_count;
		if ((Tmp.bValid && (!Tmp.bComplete || Tmp.PlayerIid == 0u ||
			Tmp.Generation == 0u ||
			Copy->source_effect_count != Copy->effect_count ||
			Copy->helpful_count + Copy->harmful_count != Copy->effect_count)) ||
			(!Tmp.bValid && (Tmp.PlayerIid != 0u || Copy->spell_count != 0u ||
			Copy->source_spell_count != 0u || Copy->effect_count != 0u ||
			Copy->source_effect_count != 0u || Copy->helpful_count != 0u ||
			Copy->harmful_count != 0u)))
		{
			if (OutRejected != nullptr) *OutRejected = true;
			return false;
		}

		constexpr uint32 KnownSpellFlags = AC_MAGIC_SPELL_METADATA_VALID |
			AC_MAGIC_SPELL_NAME_TRUNCATED |
			AC_MAGIC_SPELL_DESCRIPTION_TRUNCATED | AC_MAGIC_SPELL_LEARNED;
		TSet<uint32> SeenSpellIds;
		uint32 LearnedCount = 0u;
		Tmp.Spells.Reserve(static_cast<int32>(Copy->spell_count));
		for (uint32 Index = 0u; Index < Copy->spell_count; ++Index)
		{
			const AcMagicSpell& SourceSpell = Copy->spells[Index];
			if (SourceSpell.spell_id == 0u ||
				(SourceSpell.flags & ~KnownSpellFlags) != 0u ||
				(SourceSpell.flags & AC_MAGIC_SPELL_METADATA_VALID) == 0u ||
				std::memchr(SourceSpell.name, 0, AC_MAGIC_SPELL_NAME_MAX) == nullptr ||
				std::memchr(SourceSpell.description, 0, AC_MAGIC_SPELL_DESC_MAX) == nullptr ||
				SeenSpellIds.Contains(SourceSpell.spell_id))
			{
				if (OutRejected != nullptr) *OutRejected = true;
				return false;
			}
			SeenSpellIds.Add(SourceSpell.spell_id);
			FAcMagicSpellState Spell;
			Spell.SpellId = SourceSpell.spell_id;
			Spell.IconId = SourceSpell.icon_id;
			Spell.IconPowerLevel = SourceSpell.icon_power_level;
			Spell.Flags = SourceSpell.flags;
			Spell.School = SourceSpell.school;
			Spell.Category = SourceSpell.category;
			Spell.Bitfield = SourceSpell.bitfield;
			Spell.TargetType = SourceSpell.target_type;
			Spell.BaseMana = SourceSpell.base_mana;
			Spell.Power = SourceSpell.power;
			Spell.DisplayOrder = SourceSpell.display_order;
			Spell.ScarabLevel = SourceSpell.scarab_level <= 10u ? SourceSpell.scarab_level : 0u;
			Spell.bLearned = (SourceSpell.flags & AC_MAGIC_SPELL_LEARNED) != 0u;
			LearnedCount += Spell.bLearned ? 1u : 0u;
			Spell.Name = AcCopyInlineName(SourceSpell.name, AC_MAGIC_SPELL_NAME_MAX);
			Spell.Description = AcCopyInlineName(
				SourceSpell.description, AC_MAGIC_SPELL_DESC_MAX);
			// A description the bridge cut at its field's width says so, rather than stopping mid-word.
			if ((SourceSpell.flags & AC_MAGIC_SPELL_DESCRIPTION_TRUNCATED) != 0u && !Spell.Description.IsEmpty())
			{
				Spell.Description.TrimEndInline();
				Spell.Description += TEXT("...");
			}
			Tmp.Spells.Add(MoveTemp(Spell));
		}
		if (LearnedCount != Copy->source_spell_count)
		{
			if (OutRejected != nullptr) *OutRejected = true;
			return false;
		}

		constexpr uint32 KnownEffectFlags = AC_MAGIC_EFFECT_HELPFUL |
			AC_MAGIC_EFFECT_HARMFUL | AC_MAGIC_EFFECT_TIMING_VALID |
			AC_MAGIC_EFFECT_SOURCE_SUSTAINED;
		uint32 HelpfulCount = 0u;
		uint32 HarmfulCount = 0u;
		Tmp.Effects.Reserve(static_cast<int32>(Copy->effect_count));
		for (uint32 Index = 0u; Index < Copy->effect_count; ++Index)
		{
			const AcMagicEffect& SourceEffect = Copy->effects[Index];
			const bool bHelpful = (SourceEffect.flags & AC_MAGIC_EFFECT_HELPFUL) != 0u;
			const bool bHarmful = (SourceEffect.flags & AC_MAGIC_EFFECT_HARMFUL) != 0u;
			const bool bTimed = (SourceEffect.flags & AC_MAGIC_EFFECT_TIMING_VALID) != 0u;
			const bool bSustained =
				(SourceEffect.flags & AC_MAGIC_EFFECT_SOURCE_SUSTAINED) != 0u;
			if (SourceEffect.raw_enchantment_id == 0u || SourceEffect.spell_id == 0u ||
				(SourceEffect.flags & ~KnownEffectFlags) != 0u ||
				bHelpful == bHarmful || bTimed == bSustained ||
				!SeenSpellIds.Contains(SourceEffect.spell_id) ||
				!FMath::IsFinite(SourceEffect.stat_value) ||
				!FMath::IsFinite(SourceEffect.duration_seconds) ||
				!FMath::IsFinite(SourceEffect.remaining_seconds) ||
				(bTimed && (SourceEffect.duration_seconds < 0.0f ||
					SourceEffect.remaining_seconds < 0.0f ||
					SourceEffect.remaining_seconds > SourceEffect.duration_seconds + 0.01f)) ||
				(bSustained && (SourceEffect.duration_seconds != 0.0f ||
					SourceEffect.remaining_seconds != 0.0f)))
			{
				if (OutRejected != nullptr) *OutRejected = true;
				return false;
			}
			HelpfulCount += bHelpful ? 1u : 0u;
			HarmfulCount += bHarmful ? 1u : 0u;
			FAcMagicEffectState Effect;
			Effect.RawEnchantmentId = SourceEffect.raw_enchantment_id;
			Effect.SpellId = SourceEffect.spell_id;
			Effect.SpellSetId = SourceEffect.spell_set_id;
			Effect.SourceIid = SourceEffect.source_iid;
			Effect.Flags = SourceEffect.flags;
			Effect.Category = SourceEffect.category;
			Effect.PowerLevel = SourceEffect.power_level;
			Effect.StatType = SourceEffect.stat_type;
			Effect.StatKey = SourceEffect.stat_key;
			Effect.StatValue = SourceEffect.stat_value;
			Effect.DurationSeconds = SourceEffect.duration_seconds;
			Effect.RemainingSeconds = SourceEffect.remaining_seconds;
			Effect.bHelpful = bHelpful;
			Effect.bHarmful = bHarmful;
			Effect.bTimed = bTimed;
			Effect.bSourceSustained = bSustained;
			Tmp.Effects.Add(MoveTemp(Effect));
		}
		if (HelpfulCount != Copy->helpful_count || HarmfulCount != Copy->harmful_count)
		{
			if (OutRejected != nullptr) *OutRejected = true;
			return false;
		}
		Out = MoveTemp(Tmp);
		InOutLastSeq = Seq0;
		return true;
	}
	return false;
}
