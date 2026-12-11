// FAcBridgeReader panel readers (part 3/3): player-option-result ack, item
// details, inventory, external containers, and vendor. Split from the former
// single AcBridgeReaderUi.cpp.

#include "AcBridgeReader.h"
#include "AcBridgeReaderHelpers.h"
#include "AcBridgeReaderScratch.h"

#include "HAL/PlatformMisc.h"

bool FAcBridgeReader::ReadPlayerOptionResult(
	uint32& InOutLastSeq, FAcPlayerOptionResultState& Out) const
{
	if (Shared == nullptr)
	{
		return false;
	}
	const AcPlayerOptionResultControl& Source =
		Shared->player_option_extension.result_control;
	for (int32 Attempt = 0; Attempt < 8; ++Attempt)
	{
		const uint32 Seq0 = Source.seq;
		if (Seq0 == 0u || (Seq0 & 1u) != 0u)
		{
			return false;
		}
		FPlatformMisc::MemoryBarrier();
		const AcPlayerOptionResultControl Control = Source;
		const AcPlayerOptionResult Result =
			Shared->player_option_extension.result;
		FPlatformMisc::MemoryBarrier();
		if (Source.seq != Seq0)
		{
			continue;
		}
		if (Control.schema != AC_PLAYER_OPTION_RESULT_SCHEMA ||
			Control.byte_size != sizeof(AcPlayerOptionResult) ||
			Control.bridge_epoch == 0u ||
			(Control.flags & ~(AC_PLAYER_OPTION_RESULT_TERMINAL |
				AC_PLAYER_OPTION_RESULT_RECONCILED)) != 0u ||
			(Control.flags & AC_PLAYER_OPTION_RESULT_TERMINAL) == 0u ||
			Control.result_publish_seq == 0u ||
			Control.result_publish_seq == InOutLastSeq ||
			Result.published_seq != Control.result_publish_seq ||
			Result.request_seq == 0u ||
			(Result.request_id_lo == 0u && Result.request_id_hi == 0u) ||
			Result.option_id >= AC_PLAYER_OPTION_COUNT ||
			Result.desired_value > 1u || Result.before_value > 1u ||
			Result.after_value > 1u || Result.native_result > 1u ||
			Result.terminal_state < AC_PLAYER_OPTION_TERMINAL_SUCCEEDED ||
			Result.terminal_state > AC_PLAYER_OPTION_TERMINAL_INDETERMINATE ||
			Result.error_code > AC_PLAYER_OPTION_ERROR_TIMEOUT ||
			Result.submitted_bridge_epoch == 0u ||
			Result.submitted_player_epoch == 0u ||
			Result.submitted_player_iid == 0u ||
			(Result.submitted_generation_lo == 0u &&
			 Result.submitted_generation_hi == 0u) ||
			(Result.terminal_state == AC_PLAYER_OPTION_TERMINAL_SUCCEEDED &&
			 (Result.error_code != AC_PLAYER_OPTION_ERROR_NONE ||
			  (Result.flags & AC_PLAYER_OPTION_RESULT_RECONCILED) == 0u ||
			  Result.observed_bridge_epoch != Control.bridge_epoch ||
			  Result.observed_player_epoch == 0u ||
			  Result.observed_player_iid == 0u ||
			  (Result.observed_generation_lo == 0u &&
			   Result.observed_generation_hi == 0u))) ||
			(Result.terminal_state != AC_PLAYER_OPTION_TERMINAL_SUCCEEDED &&
			 (Result.error_code == AC_PLAYER_OPTION_ERROR_NONE ||
			  (Result.flags & AC_PLAYER_OPTION_RESULT_RECONCILED) != 0u)) ||
			Result.flags != Control.flags ||
			Control._reserved[0] != 0u || Control._reserved[1] != 0u ||
			Result._reserved[0] != 0u || Result._reserved[1] != 0u)
		{
			return false;
		}

		FAcPlayerOptionResultState Tmp;
		Tmp.PublishedSeq = Result.published_seq;
		Tmp.RequestSeq = Result.request_seq;
		Tmp.RequestId =
			(static_cast<uint64>(Result.request_id_hi) << 32) |
			Result.request_id_lo;
		Tmp.SubmittedBridgeEpoch = Result.submitted_bridge_epoch;
		Tmp.SubmittedPlayerEpoch = Result.submitted_player_epoch;
		Tmp.SubmittedPlayerIid = Result.submitted_player_iid;
		Tmp.SubmittedGeneration =
			(static_cast<uint64>(Result.submitted_generation_hi) << 32) |
			Result.submitted_generation_lo;
		Tmp.OptionId = Result.option_id;
		Tmp.bDesiredValue = Result.desired_value != 0u;
		Tmp.TerminalState = Result.terminal_state;
		Tmp.ErrorCode = Result.error_code;
		Tmp.NativeResult = Result.native_result;
		Tmp.Flags = Result.flags;
		Tmp.bBeforeValue = Result.before_value != 0u;
		Tmp.bAfterValue = Result.after_value != 0u;
		Tmp.ObservedBridgeEpoch = Result.observed_bridge_epoch;
		Tmp.ObservedPlayerEpoch = Result.observed_player_epoch;
		Tmp.ObservedPlayerIid = Result.observed_player_iid;
		Tmp.ObservedGeneration =
			(static_cast<uint64>(Result.observed_generation_hi) << 32) |
			Result.observed_generation_lo;
		Out = Tmp;
		InOutLastSeq = Result.published_seq;
		return true;
	}
	return false;
}

static FString ReadExamineText(const ANSICHAR* Text, int32 Capacity)
{
	const int32 Length = FCStringAnsi::Strnlen(Text, Capacity);
	return FString(Length, StringCast<TCHAR>(Text, Length).Get());
}

/** v161: a NUL-terminated UTF-8 field of Capacity bytes. */
static FString ReadUtf8Text(const ANSICHAR* Text, int32 Capacity)
{
	const FUTF8ToTCHAR Converted(Text, FCStringAnsi::Strnlen(Text, Capacity));
	return FString(Converted.Length(), Converted.Get());
}

bool FAcBridgeReader::ReadBridgeItemDetails(uint32& InOutLastSeq,
	FAcItemDetailSnapshotState& Out) const
{
	if (Shared == nullptr)
	{
		return false;
	}
	const AcInventoryExtension& Extension = Shared->inventory_extension;
	const AcInventoryExtensionHeader& Directory = Extension.header;
	// Same exact-schema directory gate every other channel uses: a producer that
	// disagrees about the layout is rejected rather than parsed optimistically.
	if (Directory.magic != AC_INVENTORY_EXTENSION_MAGIC ||
		Directory.schema != AC_INVENTORY_EXTENSION_SCHEMA ||
		Directory.detail_offset != offsetof(AcInventoryExtension, details) ||
		Directory.detail_size != sizeof(AcItemDetailSnapshot))
	{
		return false;
	}

	const AcItemDetailSnapshot& SharedSnapshot = Extension.details;
	const uint32 S0 = SharedSnapshot.seq;
	if ((S0 & 1u) != 0u || S0 == InOutLastSeq)
	{
		return false;
	}
	FPlatformMisc::MemoryBarrier();
	AcItemDetailSnapshot* Snapshot = GetScratch().GetItemDetails();
	FMemory::Memcpy(Snapshot, &SharedSnapshot, sizeof(AcItemDetailSnapshot));
	AcItemExamineTail* Examine = GetScratch().GetItemExamine();
	FMemory::Memcpy(Examine, &Shared->item_examine, sizeof(AcItemExamineTail));
	AcItemUseTail* Use = GetScratch().GetItemUse();
	FMemory::Memcpy(Use, &Shared->item_use, sizeof(AcItemUseTail));
	AcItemInscriptionTail* Inscription = GetScratch().GetItemInscription();
	FMemory::Memcpy(Inscription, &Shared->item_inscription, sizeof(AcItemInscriptionTail));
	AcItemLinesTail* Lines = GetScratch().GetItemLines();
	FMemory::Memcpy(Lines, &Shared->item_lines, sizeof(AcItemLinesTail));
	FPlatformMisc::MemoryBarrier();
	if (SharedSnapshot.seq != S0 || Snapshot->seq != S0)
	{
		return false;
	}
	if (Snapshot->schema != AC_ITEM_DETAIL_SCHEMA ||
		Snapshot->byte_size != sizeof(AcItemDetailSnapshot) ||
		Snapshot->count > AC_ITEM_DETAIL_MAX)
	{
		return false;
	}

	FAcItemDetailSnapshotState Tmp;
	Tmp.PlayerEpoch = Snapshot->player_epoch;
	Tmp.Generation = Snapshot->generation;
	Tmp.Flags = Snapshot->flags;
	Tmp.bOverflowed = (Snapshot->flags & AC_ITEM_DETAIL_SNAPSHOT_OVERFLOW) != 0u;
	Tmp.Records.Reserve(static_cast<int32>(Snapshot->count));
	for (uint32 Index = 0; Index < Snapshot->count; ++Index)
	{
		const AcItemDetailRecord& Record = Snapshot->records[Index];
		// A record whose spell count exceeds the declared capacity means the producer
		// and this reader disagree about the layout; reject the publish rather than
		// copying whatever happens to follow the array.
		if (Record.spell_count > AC_ITEM_DETAIL_MAX_SPELLS ||
			Record.spell_capacity != AC_ITEM_DETAIL_MAX_SPELLS ||
			Record.text_length >= AC_ITEM_DETAIL_TEXT_MAX)
		{
			return false;
		}
		FAcItemDetailRecordState State;
		State.Iid = Record.iid;
		State.PlayerEpoch = Record.player_epoch;
		State.DetailGeneration = Record.detail_generation;
		State.Flags = Record.flags;
		State.IdentityState = Record.identity_state;
		State.CombatState = Record.combat_state;
		State.ArmorState = Record.armor_state;
		State.MagicState = Record.magic_state;
		State.RestrictionState = Record.restriction_state;
		State.TextState = Record.text_state;
		State.ErrorCode = Record.error_code;
		State.ValuePresentMask = Record.value_present_mask;
		State.Values.Append(Record.values, AC_ITEM_DETAIL_VALUE_COUNT);
		State.Spells.Append(Record.spells, static_cast<int32>(Record.spell_count));
		State.EnchantState = Record.enchant_state;
		State.ArmorEnchantBits = Record.armor_enchant_bits;
		State.WeaponEnchantBits = Record.weapon_enchant_bits;
		State.ResistEnchantBits = Record.resist_enchant_bits;
		FAcItemDetailExtras& Extras = State.Extras;
		Extras.PresentMask = Record.extra_present_mask;
		Extras.ItemFlags = Record.item_flags & 0xFFFFu;
		Extras.Bonded = static_cast<int8>((Record.item_flags >> AC_ITEM_DETAIL_ITEM_BONDED_SHIFT) & 0xFFu);
		Extras.Attuned = static_cast<int8>((Record.item_flags >> AC_ITEM_DETAIL_ITEM_ATTUNED_SHIFT) & 0xFFu);
		Extras.RareId = Record.rare_id;
		Extras.ImbuedEffects = Record.imbued_effects;
		for (int32 Slot = 0; Slot < 3; ++Slot)
		{
			const AcItemDetailWieldRequirement& Source = Record.wield_requirements[Slot];
			Extras.Requirements[Slot].Kind = static_cast<int32>(Source.kind_and_skill & 0xFFu);
			Extras.Requirements[Slot].SkillType = static_cast<int32>(Source.kind_and_skill >> 8);
			Extras.Requirements[Slot].Difficulty = Source.difficulty;
		}
		Extras.MissileDefense = Record.missile_defense;
		Extras.MagicDefense = Record.magic_defense;
		Extras.ManaConversion = Record.mana_conversion;
		Extras.ElementalDamage = Record.elemental_damage;
		Extras.RatingMask = Record.rating_present_mask;
		for (int32 Rating = 0; Rating < static_cast<int32>(AC_ITEM_DETAIL_RATING_COUNT); ++Rating)
		{
			Extras.Ratings[Rating] = Record.ratings[Rating];
		}
		Extras.ItemLevel = Record.item_level;
		Extras.ItemMaxLevel = Record.item_max_level;
		Extras.CasterDamageType = Record.caster_damage_type;
		const AcItemExamineRecord& Source = Examine->records[Index];
		if (Source.iid == Record.iid && Source.player_epoch == Record.player_epoch &&
			Source.detail_generation == Record.detail_generation)
		{
			FAcItemExamine& Value = Extras.Examine;
			Value.Present = Source.present;
			Value.Truncated = Source.truncated;
			Value.Special = Source.special;
			Value.UniqueCount = Source.unique_count;
			Value.CleaveCount = Source.cleave_count;
			Value.ResistanceType = Source.resistance_type;
			Value.PlayerDamage = Source.player_damage;
			Value.TotalExperience = Source.total_xp;
			Value.NextLevelExperience = Source.next_level_xp;
			Value.CooldownSeconds = Source.cooldown_seconds;
			Value.SharedCooldown = Source.shared_cooldown;
			Value.Description = ReadExamineText(Source.description, AC_ITEM_EXAMINE_DESCRIPTION_MAX);
			Value.LastTinkeredBy = ReadExamineText(Source.last_tinkered_by, AC_ITEM_EXAMINE_NAME_MAX);
			Value.ImbuedBy = ReadExamineText(Source.imbued_by, AC_ITEM_EXAMINE_NAME_MAX);
			Value.Slayer = ReadExamineText(Source.slayer, AC_ITEM_EXAMINE_NAME_MAX);
			for (int32 Requirement = 0; Requirement < 4; ++Requirement)
			{
				Value.RequirementNames[Requirement] = ReadExamineText(Source.requirement_names[Requirement], AC_ITEM_EXAMINE_NAME_MAX);
			}
		}
		const AcItemUseRecord& UseSource = Use->records[Index];
		if (UseSource.iid == Record.iid && UseSource.player_epoch == Record.player_epoch &&
			UseSource.detail_generation == Record.detail_generation)
		{
			FAcItemUse& Value = Extras.Use;
			Value.Present = UseSource.present;
			Value.Truncated = UseSource.truncated;
			Value.MinLevel = UseSource.min_level;
			Value.MaxLevel = UseSource.max_level;
			Value.UseLevel = UseSource.use_level;
			Value.UseSkill = UseSource.use_skill;
			Value.UseSkillLevel = UseSource.use_skill_level;
			Value.SpecializedSkill = UseSource.specialized_skill;
			Value.BoosterVital = UseSource.booster_vital;
			Value.BoostValue = UseSource.boost_value;
			Value.RestorationPercent = UseSource.restoration_percent;
			Value.ItemsCapacity = UseSource.items_capacity;
			Value.ContainersCapacity = UseSource.containers_capacity;
			Value.PagesUsed = UseSource.pages_used;
			Value.PagesMax = UseSource.pages_max;
			Value.Locked = UseSource.locked;
			Value.LockResistance = UseSource.lock_resistance;
			Value.LockpickChance = UseSource.lockpick_chance;
			Value.StoredMana = UseSource.stored_mana;
			Value.EfficiencyPercent = UseSource.efficiency_percent;
			Value.DestroyPercent = UseSource.destroy_percent;
			Value.Keys = UseSource.keys;
			Value.Structure = UseSource.structure;
			Value.PortalBitmask = UseSource.portal_bitmask;
			Value.RemainingLifespan = UseSource.remaining_lifespan;
			Value.UseText = ReadExamineText(UseSource.use_text, AC_ITEM_USE_TEXT_MAX);
			Value.Destination = ReadExamineText(UseSource.destination, AC_ITEM_USE_NAME_MAX);
			Value.Craftsman = ReadExamineText(UseSource.craftsman, AC_ITEM_USE_NAME_MAX);
			Value.UseSkillName = ReadExamineText(UseSource.use_skill_name, AC_ITEM_USE_NAME_MAX);
			Value.SpecializedSkillName = ReadExamineText(UseSource.specialized_skill_name, AC_ITEM_USE_NAME_MAX);
		}
		const AcItemInscriptionRecord& InscriptionSource = Inscription->records[Index];
		if (InscriptionSource.iid == Record.iid && InscriptionSource.player_epoch == Record.player_epoch &&
			InscriptionSource.detail_generation == Record.detail_generation)
		{
			Extras.Inscription.Flags = InscriptionSource.flags;
			Extras.Inscription.ScribeName = ReadUtf8Text(InscriptionSource.scribe_name, AC_ITEM_INSCRIPTION_NAME_MAX);
		}
		const AcItemLinesRecord& LinesSource = Lines->records[Index];
		// A capture that faulted keeps what it had read but never sets READ: show none of it.
		if ((LinesSource.present & AC_ITEM_LINES_READ) != 0u && LinesSource.iid == Record.iid &&
			LinesSource.player_epoch == Record.player_epoch && LinesSource.detail_generation == Record.detail_generation)
		{
			FAcItemLines& Value = Extras.Lines;
			Value.Present = LinesSource.present;
			Value.ValidLocations = LinesSource.valid_locations;
			Value.AmmoType = LinesSource.ammo_type;
			Value.ElementalDamageBonus = LinesSource.elemental_damage_bonus;
			Value.SalvagedCount = LinesSource.salvaged_count;
			Value.AllegianceRank = LinesSource.allegiance_rank;
			Value.AttributeLevel = LinesSource.attribute_level;
			Value.VitalLevel = LinesSource.vital_level;
			Value.bVelocityEstimated = LinesSource.velocity_estimated != 0;
			Value.MaxVelocity = LinesSource.max_velocity;
			Value.HeritageName = ReadExamineText(LinesSource.heritage_name, AC_ITEM_LINES_NAME_MAX);
			Value.AttributeName = ReadExamineText(LinesSource.attribute_name, AC_ITEM_LINES_NAME_MAX);
			Value.VitalName = ReadExamineText(LinesSource.vital_name, AC_ITEM_LINES_NAME_MAX);
			Value.AllowedName = ReadExamineText(LinesSource.allowed_name, AC_ITEM_LINES_NAME_MAX);
		}
		if (Record.text_length > 0)
		{
			// Bounded by text_length rather than trusting a terminator inside the copy; UTF-8 since v161.
			const FUTF8ToTCHAR Converted(Record.text, static_cast<int32>(Record.text_length));
			State.Text = FString(Converted.Length(), Converted.Get());
		}
		Tmp.Records.Add(MoveTemp(State));
	}

	Out = MoveTemp(Tmp);
	InOutLastSeq = S0;
	return true;
}

bool FAcBridgeReader::ReadBridgeInventory(uint32& InOutLastSeq, FAcInventorySnapshotState& Out,
	AcInventorySnapshot* OutRawSnapshot, bool* bOutRejected) const
{
	if (bOutRejected)
	{
		*bOutRejected = false;
	}
	if (Shared == nullptr)
	{
		if (bOutRejected)
		{
			*bOutRejected = true;
		}
		return false;
	}

	const AcInventoryExtension& Extension = Shared->inventory_extension;
	const AcInventoryExtensionHeader& Directory = Extension.header;
	if (Directory.magic != AC_INVENTORY_EXTENSION_MAGIC ||
		Directory.schema != AC_INVENTORY_EXTENSION_SCHEMA ||
		Directory.byte_size != sizeof(AcInventoryExtension) ||
		Directory.bridge_epoch == 0u ||
		Directory.inventory_offset != offsetof(AcInventoryExtension, inventory) ||
		Directory.inventory_size != sizeof(AcInventorySnapshot) ||
		Directory.external_offset != offsetof(AcInventoryExtension, external) ||
		Directory.external_size != sizeof(AcExternalContainerSnapshot) ||
		Directory.vendor_offset != offsetof(AcInventoryExtension, vendor) ||
		Directory.vendor_size != sizeof(AcVendorSnapshot) ||
		Directory.detail_offset != offsetof(AcInventoryExtension, details) ||
		Directory.detail_size != sizeof(AcItemDetailSnapshot) ||
		Directory.mailbox_offset != offsetof(AcInventoryExtension, mailbox) ||
		Directory.mailbox_size != sizeof(AcInventoryOperationMailbox) ||
		Directory.results_offset != offsetof(AcInventoryExtension, results) ||
		Directory.results_size != sizeof(AcInventoryOperationResults))
	{
		if (bOutRejected)
		{
			*bOutRejected = true;
		}
		return false;
	}

	const AcInventorySnapshot& SharedSnapshot = Extension.inventory;
	const uint32 S0 = SharedSnapshot.header.seq;
	if ((S0 & 1u) != 0u || S0 == InOutLastSeq)
	{
		return false;
	}
	FPlatformMisc::MemoryBarrier();
	AcInventorySnapshot* Snapshot = GetScratch().GetInventory();
	FMemory::Memcpy(Snapshot, &SharedSnapshot, sizeof(AcInventorySnapshot));
	FPlatformMisc::MemoryBarrier();
	if (SharedSnapshot.header.seq != S0 || Snapshot->header.seq != S0)
	{
		return false;
	}

	if (!DecodeInventorySnapshot(*Snapshot, Directory.bridge_epoch, Out))
	{
		if (bOutRejected)
		{
			*bOutRejected = true;
		}
		return false;
	}
	if (OutRawSnapshot)
	{
		OutRawSnapshot->header = Snapshot->header;
		FMemory::Memcpy(OutRawSnapshot->nodes, Snapshot->nodes, Snapshot->header.node_count * sizeof(AcInventoryNode));
	}
	InOutLastSeq = S0;
	return true;
}

bool FAcBridgeReader::DecodeInventorySnapshot(const AcInventorySnapshot& Snapshot, uint32 BridgeEpoch,
	FAcInventorySnapshotState& Out)
{
	const AcInventorySnapshotHeader& Header = Snapshot.header;
	constexpr uint32 TraitFlags = AC_INVENTORY_SNAPSHOT_HERITAGE_KNOWN |
		AC_INVENTORY_SNAPSHOT_AETHERIA_KNOWN;
	constexpr uint32 IdentityFlags = AC_INVENTORY_SNAPSHOT_GENDER_KNOWN |
		AC_INVENTORY_SNAPSHOT_PLAYER_KILLER_STATUS_KNOWN;
	constexpr uint32 KnownFlags = AC_INVENTORY_SNAPSHOT_VALID |
		AC_INVENTORY_SNAPSHOT_COMPLETE | AC_INVENTORY_SNAPSHOT_OVERFLOW |
		AC_INVENTORY_SNAPSHOT_MALFORMED_GRAPH |
		AC_INVENTORY_SNAPSHOT_UNSUPPORTED_STATE | TraitFlags | IdentityFlags;
	if (Header.schema != AC_INVENTORY_SNAPSHOT_SCHEMA ||
		Header.byte_size != sizeof(AcInventorySnapshot) ||
		(Header.flags & ~KnownFlags) != 0u ||
		Header.node_count > AC_INVENTORY_MAX_NODES ||
		Header.declared_node_count < Header.node_count ||
		Header.direct_count + Header.equipped_count > Header.node_count ||
		Header.recursive_count > Header.node_count)
	{
		return false;
	}
	const bool bValid = (Header.flags & AC_INVENTORY_SNAPSHOT_VALID) != 0u;
	const bool bComplete = (Header.flags & AC_INVENTORY_SNAPSHOT_COMPLETE) != 0u;
	const uint32 IncompleteFlags = AC_INVENTORY_SNAPSHOT_OVERFLOW |
		AC_INVENTORY_SNAPSHOT_MALFORMED_GRAPH |
		AC_INVENTORY_SNAPSHOT_UNSUPPORTED_STATE;
	if ((!bValid && (Header.node_count != 0u || bComplete)) ||
		(bComplete && (Header.flags & IncompleteFlags) != 0u) ||
		(bComplete && Header.declared_node_count != Header.node_count) ||
		(bValid && Header.player_iid == 0u))
	{
		return false;
	}
	// v102: a trait value is published only behind its KNOWN bit; zero never
	// stands in for unknown, so a value without its bit (or a bit without a
	// heritage) is a torn or foreign header. The bridge publishes both bits together.
	if ((!bValid && (Header.flags & TraitFlags) != 0u) ||
		((Header.flags & TraitFlags) != 0u && (Header.flags & TraitFlags) != TraitFlags) ||
		((Header.flags & AC_INVENTORY_SNAPSHOT_HERITAGE_KNOWN) != 0u) != (Header.heritage_group != 0u) ||
		((Header.flags & AC_INVENTORY_SNAPSHOT_AETHERIA_KNOWN) == 0u && Header.aetheria_bitfield != 0u))
	{
		return false;
	}
	// v199: the same rule for the gender and PK status, each behind its own bit.
	if ((!bValid && (Header.flags & IdentityFlags) != 0u) ||
		((Header.flags & AC_INVENTORY_SNAPSHOT_GENDER_KNOWN) != 0u) != (Header.gender != 0u) ||
		((Header.flags & AC_INVENTORY_SNAPSHOT_PLAYER_KILLER_STATUS_KNOWN) != 0u) != (Header.player_killer_status != 0u))
	{
		return false;
	}

	TMap<uint32, uint32> IndexByIid;
	IndexByIid.Reserve(static_cast<int32>(Header.node_count));
	uint32 ObservedDirectCount = 0u;
	uint32 ObservedEquippedCount = 0u;
	uint32 ObservedRecursiveCount = 0u;
	for (uint32 Index = 0; Index < Header.node_count; ++Index)
	{
		const AcInventoryNode& Node = Snapshot.nodes[Index];
		if (Node.wielded > 1u ||
			Node.slot_kind == AC_INVENTORY_SLOT_NONE ||
			Node.slot_kind > AC_INVENTORY_SLOT_WIELDED ||
			(Node.wielded != 0u) != (Node.parent_kind == AC_INVENTORY_PARENT_WIELDER) ||
			(Node.wielded != 0u) != (Node.slot_kind == AC_INVENTORY_SLOT_WIELDED))
		{
			return false;
		}
		if (Node.iid == 0u || IndexByIid.Contains(Node.iid) ||
			Node.depth > AC_INVENTORY_MAX_DEPTH ||
			Node.parent_kind > AC_INVENTORY_PARENT_EXTERNAL ||
			((Node.metadata_flags & AC_INVENTORY_META_NAME) != 0u &&
			 ::memchr(Node.name, 0, AC_INVENTORY_NAME_MAX) == nullptr))
		{
			return false;
		}
		IndexByIid.Add(Node.iid, Index);
		ObservedDirectCount += Node.parent_kind == AC_INVENTORY_PARENT_PLAYER ? 1u : 0u;
		ObservedEquippedCount += Node.wielded;
		ObservedRecursiveCount += Node.wielded == 0u ? 1u : 0u;
	}
	if (ObservedDirectCount != Header.direct_count ||
		ObservedEquippedCount != Header.equipped_count ||
		ObservedRecursiveCount != Header.recursive_count)
	{
		return false;
	}

	for (uint32 Index = 0; Index < Header.node_count; ++Index)
	{
		const AcInventoryNode& Node = Snapshot.nodes[Index];
		if (Node.parent_kind == AC_INVENTORY_PARENT_CONTAINER)
		{
			const uint32* ParentIndex = IndexByIid.Find(Node.parent_iid);
			if (ParentIndex == nullptr ||
				Node.depth != Snapshot.nodes[*ParentIndex].depth + 1u)
			{
				return false;
			}
		}
		else if ((Node.parent_kind == AC_INVENTORY_PARENT_PLAYER ||
			Node.parent_kind == AC_INVENTORY_PARENT_WIELDER) &&
			(Node.parent_iid != Header.player_iid || Node.depth != 0u))
		{
			return false;
		}
		else if (Node.parent_kind == AC_INVENTORY_PARENT_EXTERNAL)
		{
			return false; // external ownership belongs in its separately versioned channel
		}
		else if (Node.parent_kind != AC_INVENTORY_PARENT_PLAYER &&
			Node.parent_kind != AC_INVENTORY_PARENT_WIELDER)
		{
			return false;
		}

		TSet<uint32> Ancestors;
		const AcInventoryNode* Cursor = &Node;
		for (uint32 Hop = 0; Cursor->parent_kind == AC_INVENTORY_PARENT_CONTAINER; ++Hop)
		{
			if (Hop >= AC_INVENTORY_MAX_DEPTH || Ancestors.Contains(Cursor->iid))
			{
				return false;
			}
			Ancestors.Add(Cursor->iid);
			const uint32* ParentIndex = IndexByIid.Find(Cursor->parent_iid);
			if (ParentIndex == nullptr)
			{
				return false;
			}
			Cursor = &Snapshot.nodes[*ParentIndex];
		}
	}

	FAcInventorySnapshotState Tmp;
	Tmp.bValid = bValid;
	Tmp.bComplete = bComplete;
	Tmp.BridgeEpoch = BridgeEpoch;
	Tmp.PlayerEpoch = Header.player_epoch;
	Tmp.Generation = (static_cast<uint64>(Header.generation_hi) << 32) |
		Header.generation_lo;
	Tmp.Flags = Header.flags;
	Tmp.DeclaredNodeCount = Header.declared_node_count;
	Tmp.DirectCount = Header.direct_count;
	Tmp.EquippedCount = Header.equipped_count;
	Tmp.RecursiveCount = Header.recursive_count;
	Tmp.PlayerIid = Header.player_iid;
	Tmp.CurrentBurden = Header.current_burden;
	Tmp.MaximumBurden = Header.maximum_burden;
	Tmp.EncumbranceState = Header.encumbrance_state;
	Tmp.MainPackFreeSlots = Header.main_pack_free_slots;
	Tmp.ContainerFreeSlots = Header.container_free_slots;
	Tmp.ItemCapacity = Header.item_capacity;
	Tmp.ContainerCapacity = Header.container_capacity;
	Tmp.HeritageGroup = Header.heritage_group;
	Tmp.AetheriaBitfield = Header.aetheria_bitfield;
	Tmp.Gender = Header.gender;
	Tmp.PlayerKillerStatus = Header.player_killer_status;
	Tmp.Nodes.Reserve(static_cast<int32>(Header.node_count));
	for (uint32 Index = 0; Index < Header.node_count; ++Index)
	{
		const AcInventoryNode& Node = Snapshot.nodes[Index];
		FAcInventoryNodeState& Copy = Tmp.Nodes.AddDefaulted_GetRef();
		Copy.Iid = Node.iid;
		Copy.Wcid = Node.wcid;
		Copy.ParentIid = Node.parent_iid;
		Copy.ParentKind = Node.parent_kind;
		Copy.SlotKind = Node.slot_kind;
		Copy.Ordinal = Node.ordinal;
		Copy.Depth = Node.depth;
		Copy.ItemType = Node.item_type;
		Copy.ClientFlags = Node.client_flags;
		Copy.bWielded = Node.wielded != 0u;
		Copy.CurrentWieldLocation = Node.current_wield_location;
		Copy.ValidWieldLocations = Node.valid_wield_locations;
		Copy.ItemCapacity = Node.item_capacity;
		Copy.ContainerCapacity = Node.container_capacity;
		Copy.StackSize = Node.stack_size;
		Copy.MaxStackSize = Node.max_stack_size;
		Copy.BaseBurden = Node.base_burden;
		Copy.BaseValue = Node.base_value;
		Copy.Material = Node.material;
		Copy.Workmanship = Node.workmanship;
		Copy.BaseIconDid = Node.base_icon_did;
		Copy.UnderlayIconDid = Node.underlay_icon_did;
		Copy.OverlayIconDid = Node.overlay_icon_did;
		Copy.Useability = Node.useability;
		Copy.ActionEligibility = Node.action_eligibility;
		Copy.MetadataFlags = Node.metadata_flags;
		Copy.UiEffects = Node.ui_effects;
		Copy.RareId = Node.rare_id;
		if ((Node.metadata_flags & AC_INVENTORY_META_STRUCTURE) != 0u)
		{
			Copy.Structure = Node.structure;
			Copy.MaxStructure = Node.max_structure;
		}
		if ((Node.metadata_flags & AC_INVENTORY_META_COOLDOWN) != 0u)
		{
			Copy.CooldownId = Node.cooldown_id;
		}
		if ((Node.metadata_flags & AC_INVENTORY_META_CLOTHING_PRIORITY) != 0u)
		{
			Copy.ClothingPriority = Node.clothing_priority;
		}
		if ((Node.metadata_flags & AC_INVENTORY_META_NAME) != 0u)
		{
			Copy.Name = AcCopyInlineName(Node.name, AC_INVENTORY_NAME_MAX);
		}
	}
	Out = MoveTemp(Tmp);
	return true;
}

bool FAcBridgeReader::ReadBridgeExternalContainer(uint32& InOutLastSeq,
	FAcExternalContainerSnapshotState& Out) const
{
	if (Shared == nullptr)
	{
		return false;
	}
	const AcInventoryExtension& Extension = Shared->inventory_extension;
	const AcInventoryExtensionHeader& Directory = Extension.header;
	if (Directory.magic != AC_INVENTORY_EXTENSION_MAGIC ||
		Directory.schema != AC_INVENTORY_EXTENSION_SCHEMA ||
		Directory.byte_size != sizeof(AcInventoryExtension) ||
		Directory.bridge_epoch == 0u ||
		Directory.external_offset != offsetof(AcInventoryExtension, external) ||
		Directory.external_size != sizeof(AcExternalContainerSnapshot))
	{
		return false;
	}

	const AcExternalContainerSnapshot& SharedSnapshot = Extension.external;
	const uint32 S0 = SharedSnapshot.header.seq;
	if ((S0 & 1u) != 0u || S0 == InOutLastSeq)
	{
		return false;
	}
	FPlatformMisc::MemoryBarrier();
	AcExternalContainerSnapshot* Snapshot = GetScratch().GetExternalContainer();
	FMemory::Memcpy(Snapshot, &SharedSnapshot, sizeof(AcExternalContainerSnapshot));
	FPlatformMisc::MemoryBarrier();
	if (SharedSnapshot.header.seq != S0 || Snapshot->header.seq != S0)
	{
		return false;
	}

	return DecodeExternalContainerSnapshot(Snapshot, Directory.bridge_epoch, InOutLastSeq, Out);
}

bool FAcBridgeReader::DecodeExternalContainerSnapshot(const AcExternalContainerSnapshot* Snapshot, uint32 BridgeEpoch,
	uint32& InOutLastSeq, FAcExternalContainerSnapshotState& Out)
{
	const AcExternalContainerSnapshotHeader& Header = Snapshot->header;
	const uint32 S0 = Header.seq;
	auto FailClosed = [&]() -> bool
	{
		Out = FAcExternalContainerSnapshotState();
		InOutLastSeq = S0;
		return true; // consume a coherent malformed publish; never retain a stale source pane
	};
	constexpr uint32 KnownSnapshotFlags = AC_INVENTORY_SNAPSHOT_VALID |
		AC_INVENTORY_SNAPSHOT_COMPLETE | AC_INVENTORY_SNAPSHOT_OVERFLOW |
		AC_INVENTORY_SNAPSHOT_MALFORMED_GRAPH |
		AC_INVENTORY_SNAPSHOT_UNSUPPORTED_STATE;
	constexpr uint32 KnownExternalFlags = AC_EXTERNAL_CONTAINER_ACTIVE |
		AC_EXTERNAL_CONTAINER_OPENING | AC_EXTERNAL_CONTAINER_HOUSE_STORAGE |
		AC_EXTERNAL_CONTAINER_HOUSE_HOOK;
	const bool bValid = (Header.flags & AC_INVENTORY_SNAPSHOT_VALID) != 0u;
	const bool bComplete = (Header.flags & AC_INVENTORY_SNAPSHOT_COMPLETE) != 0u;
	const bool bActive = (Header.external_flags & AC_EXTERNAL_CONTAINER_ACTIVE) != 0u;
	const bool bOpening = (Header.external_flags & AC_EXTERNAL_CONTAINER_OPENING) != 0u;
	const uint32 IncompleteFlags = AC_INVENTORY_SNAPSHOT_OVERFLOW |
		AC_INVENTORY_SNAPSHOT_MALFORMED_GRAPH |
		AC_INVENTORY_SNAPSHOT_UNSUPPORTED_STATE;
	if (Header.schema != AC_EXTERNAL_SNAPSHOT_SCHEMA ||
		Header.byte_size != sizeof(AcExternalContainerSnapshot) ||
		(Header.flags & ~KnownSnapshotFlags) != 0u ||
		(Header.external_flags & ~KnownExternalFlags) != 0u ||
		(bActive && bOpening) || Header.node_count > AC_EXTERNAL_MAX_NODES ||
		Header.declared_node_count < Header.node_count ||
		Header.direct_count > AC_EXTERNAL_MAX_DIRECT ||
		Header.direct_count > Header.node_count ||
		Header.recursive_count != Header.node_count - Header.direct_count ||
		Header.close_reason > AC_EXTERNAL_CLOSE_PLAYER_EPOCH ||
		(bComplete && (!bValid || (Header.flags & IncompleteFlags) != 0u ||
			Header.declared_node_count != Header.node_count)) ||
		(!bValid && (Header.node_count != 0u || bComplete)) ||
		(bActive != bValid) ||
		((bActive || bOpening) && (Header.player_iid == 0u || Header.player_epoch == 0u)) ||
		(bActive && (Header.root_iid == 0u || Header.close_reason != AC_EXTERNAL_CLOSE_NONE)) ||
		(bOpening && (Header.requested_iid == 0u || Header.root_iid != Header.requested_iid ||
			Header.close_reason != AC_EXTERNAL_CLOSE_NONE)) ||
		(!bActive && !bOpening && Header.close_reason != AC_EXTERNAL_CLOSE_NONE &&
			Header.root_iid == 0u) ||
		((bActive || bOpening || Header.close_reason != AC_EXTERNAL_CLOSE_NONE) &&
			Header.session_generation == 0u) ||
		(bActive && ::memchr(Header.name, 0, AC_INVENTORY_NAME_MAX) == nullptr))
	{
		return FailClosed();
	}

	TMap<uint32, uint32> IndexByIid;
	IndexByIid.Reserve(static_cast<int32>(Header.node_count));
	TMap<uint64, TArray<uint32>> OrdinalsByNamespace;
	uint32 ObservedDirectCount = 0u;
	for (uint32 Index = 0; Index < Header.node_count; ++Index)
	{
		const AcInventoryNode& Node = Snapshot->nodes[Index];
		if (Node.iid == 0u || Node.iid == Header.root_iid ||
			IndexByIid.Contains(Node.iid) || Node.wielded != 0u ||
			Node.depth > AC_INVENTORY_MAX_DEPTH ||
			(Node.slot_kind != AC_INVENTORY_SLOT_ITEM &&
			 Node.slot_kind != AC_INVENTORY_SLOT_CONTAINER) ||
			(Node.parent_kind != AC_INVENTORY_PARENT_EXTERNAL &&
			 Node.parent_kind != AC_INVENTORY_PARENT_CONTAINER) ||
			((Node.metadata_flags & AC_INVENTORY_META_NAME) != 0u &&
			 ::memchr(Node.name, 0, AC_INVENTORY_NAME_MAX) == nullptr))
		{
			return FailClosed();
		}
		IndexByIid.Add(Node.iid, Index);
		const uint64 OrdinalNamespace = static_cast<uint64>(Node.parent_iid) |
			(static_cast<uint64>(Node.parent_kind) << 32) |
			(static_cast<uint64>(Node.slot_kind) << 40);
		OrdinalsByNamespace.FindOrAdd(OrdinalNamespace).Add(Node.ordinal);
		ObservedDirectCount += Node.parent_kind == AC_INVENTORY_PARENT_EXTERNAL ? 1u : 0u;
	}
	if (ObservedDirectCount != Header.direct_count)
	{
		return FailClosed();
	}
	for (TPair<uint64, TArray<uint32>>& Pair : OrdinalsByNamespace)
	{
		Pair.Value.Sort();
		for (int32 Index = 0; Index < Pair.Value.Num(); ++Index)
		{
			if (Pair.Value[Index] != static_cast<uint32>(Index))
			{
				return FailClosed();
			}
		}
	}

	for (uint32 Index = 0; Index < Header.node_count; ++Index)
	{
		const AcInventoryNode& Node = Snapshot->nodes[Index];
		if (Node.parent_kind == AC_INVENTORY_PARENT_EXTERNAL)
		{
			if (Node.parent_iid != Header.root_iid || Node.depth != 0u)
			{
				return FailClosed();
			}
		}
		else
		{
			const uint32* ParentIndex = IndexByIid.Find(Node.parent_iid);
			if (ParentIndex == nullptr ||
				Node.depth != Snapshot->nodes[*ParentIndex].depth + 1u)
			{
				return FailClosed();
			}
		}

		TSet<uint32> Ancestors;
		const AcInventoryNode* Cursor = &Node;
		for (uint32 Hop = 0; Cursor->parent_kind == AC_INVENTORY_PARENT_CONTAINER; ++Hop)
		{
			if (Hop >= AC_INVENTORY_MAX_DEPTH || Ancestors.Contains(Cursor->iid))
			{
				return FailClosed();
			}
			Ancestors.Add(Cursor->iid);
			const uint32* ParentIndex = IndexByIid.Find(Cursor->parent_iid);
			if (ParentIndex == nullptr)
			{
				return FailClosed();
			}
			Cursor = &Snapshot->nodes[*ParentIndex];
		}
	}

	FAcExternalContainerSnapshotState Tmp;
	Tmp.bValid = bValid;
	Tmp.bComplete = bComplete;
	Tmp.bActive = bActive;
	Tmp.bOpening = bOpening;
	Tmp.BridgeEpoch = BridgeEpoch;
	Tmp.PlayerEpoch = Header.player_epoch;
	Tmp.Generation = (static_cast<uint64>(Header.generation_hi) << 32) |
		Header.generation_lo;
	Tmp.Flags = Header.flags;
	Tmp.ExternalFlags = Header.external_flags;
	Tmp.DeclaredNodeCount = Header.declared_node_count;
	Tmp.DirectCount = Header.direct_count;
	Tmp.RecursiveCount = Header.recursive_count;
	Tmp.PlayerIid = Header.player_iid;
	Tmp.RootIid = Header.root_iid;
	Tmp.RequestedIid = Header.requested_iid;
	Tmp.SessionGeneration = Header.session_generation;
	Tmp.CloseReason = Header.close_reason;
	Tmp.Wcid = Header.wcid;
	Tmp.ItemType = Header.item_type;
	Tmp.BaseIconDid = Header.base_icon_did;
	Tmp.UnderlayIconDid = Header.underlay_icon_did;
	Tmp.OverlayIconDid = Header.overlay_icon_did;
	Tmp.ClientFlags = Header.client_flags;
	Tmp.Useability = Header.useability;
	Tmp.UiEffects = Header.ui_effects;
	Tmp.ItemCapacity = Header.item_capacity;
	Tmp.ContainerCapacity = Header.container_capacity;
	Tmp.Name = AcCopyInlineName(Header.name, AC_INVENTORY_NAME_MAX);
	Tmp.Nodes.Reserve(static_cast<int32>(Header.node_count));
	for (uint32 Index = 0; Index < Header.node_count; ++Index)
	{
		const AcInventoryNode& Node = Snapshot->nodes[Index];
		FAcInventoryNodeState& Copy = Tmp.Nodes.AddDefaulted_GetRef();
		Copy.Iid = Node.iid;
		Copy.Wcid = Node.wcid;
		Copy.ParentIid = Node.parent_iid;
		Copy.ParentKind = Node.parent_kind;
		Copy.SlotKind = Node.slot_kind;
		Copy.Ordinal = Node.ordinal;
		Copy.Depth = Node.depth;
		Copy.ItemType = Node.item_type;
		Copy.ClientFlags = Node.client_flags;
		Copy.bWielded = false;
		Copy.CurrentWieldLocation = Node.current_wield_location;
		Copy.ValidWieldLocations = Node.valid_wield_locations;
		Copy.ItemCapacity = Node.item_capacity;
		Copy.ContainerCapacity = Node.container_capacity;
		Copy.StackSize = Node.stack_size;
		Copy.MaxStackSize = Node.max_stack_size;
		Copy.BaseBurden = Node.base_burden;
		Copy.BaseValue = Node.base_value;
		Copy.Material = Node.material;
		Copy.Workmanship = Node.workmanship;
		Copy.BaseIconDid = Node.base_icon_did;
		Copy.UnderlayIconDid = Node.underlay_icon_did;
		Copy.OverlayIconDid = Node.overlay_icon_did;
		Copy.Useability = Node.useability;
		Copy.ActionEligibility = Node.action_eligibility;
		Copy.MetadataFlags = Node.metadata_flags;
		Copy.UiEffects = Node.ui_effects;
		Copy.RareId = Node.rare_id;
		if ((Node.metadata_flags & AC_INVENTORY_META_STRUCTURE) != 0u)
		{
			Copy.Structure = Node.structure;
			Copy.MaxStructure = Node.max_structure;
		}
		if ((Node.metadata_flags & AC_INVENTORY_META_COOLDOWN) != 0u)
		{
			Copy.CooldownId = Node.cooldown_id;
		}
		if ((Node.metadata_flags & AC_INVENTORY_META_CLOTHING_PRIORITY) != 0u)
		{
			Copy.ClothingPriority = Node.clothing_priority;
		}
		if ((Node.metadata_flags & AC_INVENTORY_META_NAME) != 0u)
		{
			Copy.Name = AcCopyInlineName(Node.name, AC_INVENTORY_NAME_MAX);
		}
	}
	Out = MoveTemp(Tmp);
	InOutLastSeq = S0;
	return true;
}

bool FAcBridgeReader::ReadBridgeVendor(uint32& InOutLastSeq,
	FAcVendorSnapshotState& Out) const
{
	if (Shared == nullptr)
	{
		return false;
	}
	const AcInventoryExtension& Extension = Shared->inventory_extension;
	const AcInventoryExtensionHeader& Directory = Extension.header;
	if (Directory.magic != AC_INVENTORY_EXTENSION_MAGIC ||
		Directory.schema != AC_INVENTORY_EXTENSION_SCHEMA ||
		Directory.byte_size != sizeof(AcInventoryExtension) ||
		Directory.bridge_epoch == 0u ||
		Directory.vendor_offset != offsetof(AcInventoryExtension, vendor) ||
		Directory.vendor_size != sizeof(AcVendorSnapshot))
	{
		return false;
	}

	const AcVendorSnapshot& SharedSnapshot = Extension.vendor;
	const uint32 S0 = SharedSnapshot.header.seq;
	if ((S0 & 1u) != 0u || S0 == InOutLastSeq)
	{
		return false;
	}
	FPlatformMisc::MemoryBarrier();
	AcVendorSnapshot* Snapshot = GetScratch().GetVendor();
	FMemory::Memcpy(Snapshot, &SharedSnapshot, sizeof(AcVendorSnapshot));
	FPlatformMisc::MemoryBarrier();
	if (SharedSnapshot.header.seq != S0 || Snapshot->header.seq != S0)
	{
		return false;
	}

	return DecodeVendorSnapshot(Snapshot, Directory.bridge_epoch, InOutLastSeq, Out);
}

bool FAcBridgeReader::DecodeVendorSnapshot(const AcVendorSnapshot* Snapshot, uint32 BridgeEpoch,
	uint32& InOutLastSeq, FAcVendorSnapshotState& Out)
{
	const AcVendorSnapshotHeader& Header = Snapshot->header;
	const uint32 S0 = Header.seq;
	auto FailClosed = [&]() -> bool
	{
		Out = FAcVendorSnapshotState();
		InOutLastSeq = S0;
		return true;
	};
	constexpr uint32 KnownFlags = AC_VENDOR_SNAPSHOT_VALID |
		AC_VENDOR_SNAPSHOT_COMPLETE | AC_VENDOR_SNAPSHOT_ACTIVE |
		AC_VENDOR_SNAPSHOT_ALTERNATE_CURRENCY | AC_VENDOR_SNAPSHOT_OVERFLOW |
		AC_VENDOR_SNAPSHOT_MALFORMED | AC_VENDOR_SNAPSHOT_UNSUPPORTED_STATE;
	constexpr uint32 KnownItemFlags = AC_VENDOR_ITEM_STOCK |
		AC_VENDOR_ITEM_RECENTLY_SOLD | AC_VENDOR_ITEM_PLAYER_SELL_CANDIDATE |
		AC_VENDOR_ITEM_ACCEPTED | AC_VENDOR_ITEM_UNLIMITED |
		AC_VENDOR_ITEM_WIELDED | AC_VENDOR_ITEM_REJECTED_TYPE |
		AC_VENDOR_ITEM_REJECTED_RETAINED | AC_VENDOR_ITEM_REJECTED_NO_VALUE |
		AC_VENDOR_ITEM_REJECTED_BELOW_MIN | AC_VENDOR_ITEM_REJECTED_ABOVE_MAX |
		AC_VENDOR_ITEM_REJECTED_MAGIC;
	constexpr uint32 RejectionFlags = AC_VENDOR_ITEM_REJECTED_TYPE |
		AC_VENDOR_ITEM_REJECTED_RETAINED | AC_VENDOR_ITEM_REJECTED_NO_VALUE |
		AC_VENDOR_ITEM_REJECTED_BELOW_MIN | AC_VENDOR_ITEM_REJECTED_ABOVE_MAX |
		AC_VENDOR_ITEM_REJECTED_MAGIC;
	constexpr uint32 FailureFlags = AC_VENDOR_SNAPSHOT_OVERFLOW |
		AC_VENDOR_SNAPSHOT_MALFORMED | AC_VENDOR_SNAPSHOT_UNSUPPORTED_STATE;
	const bool bValid = (Header.flags & AC_VENDOR_SNAPSHOT_VALID) != 0u;
	const bool bComplete = (Header.flags & AC_VENDOR_SNAPSHOT_COMPLETE) != 0u;
	const bool bActive = (Header.flags & AC_VENDOR_SNAPSHOT_ACTIVE) != 0u;
	const bool bAlternateCurrency =
		(Header.flags & AC_VENDOR_SNAPSHOT_ALTERNATE_CURRENCY) != 0u;
	const uint64 ClassifiedItemCount =
		static_cast<uint64>(Header.stock_count) +
		static_cast<uint64>(Header.recently_sold_count) +
		static_cast<uint64>(Header.player_sell_candidate_count);
	if (Header.schema != AC_VENDOR_SNAPSHOT_SCHEMA ||
		Header.byte_size != sizeof(AcVendorSnapshot) ||
		(Header.flags & ~KnownFlags) != 0u ||
		Header.item_count > AC_VENDOR_MAX_ITEMS ||
		Header.declared_item_count < Header.item_count ||
		Header.accepts_magic > 1u ||
		!FMath::IsFinite(Header.buy_price_multiplier) ||
		!FMath::IsFinite(Header.sell_price_multiplier) ||
		(Header.flags & FailureFlags) != 0u ||
		ClassifiedItemCount != Header.item_count ||
		(bAlternateCurrency && Header.recently_sold_count != 0u) ||
		Header.close_reason > AC_VENDOR_CLOSE_PLAYER_EPOCH ||
		(bComplete && (!bValid ||
			Header.declared_item_count != Header.item_count)) ||
		(!bValid && (Header.item_count != 0u || bComplete || bActive)) ||
		(bActive && (!bValid || Header.vendor_iid == 0u ||
			Header.session_generation == 0u ||
			Header.response_generation == 0u ||
			Header.close_reason != AC_VENDOR_CLOSE_NONE ||
			Header.currency_wcid == 0u)) ||
		(!bActive && Header.item_count != 0u) ||
		(::memchr(Header.currency_name, 0, AC_VENDOR_NAME_MAX) == nullptr) ||
		(bActive && ::memchr(Header.vendor_name, 0, AC_VENDOR_NAME_MAX) == nullptr))
	{
		return FailClosed();
	}

	TSet<uint32> SeenIids;
	uint32 ObservedStock = 0u;
	uint32 ObservedRecent = 0u;
	uint32 ObservedCandidates = 0u;
	for (uint32 Index = 0; Index < Header.item_count; ++Index)
	{
		const AcVendorItem& Item = Snapshot->items[Index];
		const uint32 Category = Item.flags & (AC_VENDOR_ITEM_STOCK |
			AC_VENDOR_ITEM_RECENTLY_SOLD | AC_VENDOR_ITEM_PLAYER_SELL_CANDIDATE);
		const bool bStock = Category == AC_VENDOR_ITEM_STOCK;
		const bool bRecent = Category == AC_VENDOR_ITEM_RECENTLY_SOLD;
		const bool bCandidate = Category == AC_VENDOR_ITEM_PLAYER_SELL_CANDIDATE;
		const uint32 Reject = Item.flags & RejectionFlags;
		if (Item.iid == 0u || SeenIids.Contains(Item.iid) ||
			(Item.flags & ~KnownItemFlags) != 0u ||
			(!bStock && !bRecent && !bCandidate) ||
			Item.currency_wcid != Header.currency_wcid ||
			((Item.metadata_flags & AC_INVENTORY_META_NAME) != 0u &&
			 ::memchr(Item.name, 0, AC_VENDOR_NAME_MAX) == nullptr) ||
			((Item.flags & AC_VENDOR_ITEM_UNLIMITED) != 0u &&
			 (!bStock || Item.quantity != UINT32_MAX ||
			  Item.maximum_quantity != UINT32_MAX)) ||
			((Item.flags & AC_VENDOR_ITEM_UNLIMITED) == 0u &&
			 Item.quantity > Item.maximum_quantity) ||
			(bCandidate &&
			 (((Item.flags & AC_VENDOR_ITEM_ACCEPTED) != 0u) == (Reject != 0u))) ||
			(bCandidate && Header.accepts_magic == 0u &&
			 (Item.ui_effects & 0x00000001u) != 0u &&
			 (Item.flags & AC_VENDOR_ITEM_REJECTED_MAGIC) == 0u) ||
			(!bCandidate && ((Item.flags & (AC_VENDOR_ITEM_ACCEPTED |
				AC_VENDOR_ITEM_WIELDED | RejectionFlags)) != 0u)))
		{
			return FailClosed();
		}
		SeenIids.Add(Item.iid);
		ObservedStock += bStock ? 1u : 0u;
		ObservedRecent += bRecent ? 1u : 0u;
		ObservedCandidates += bCandidate ? 1u : 0u;
	}
	if (ObservedStock != Header.stock_count ||
		ObservedRecent != Header.recently_sold_count ||
		ObservedCandidates != Header.player_sell_candidate_count)
	{
		return FailClosed();
	}

	FAcVendorSnapshotState Tmp;
	Tmp.bValid = bValid;
	Tmp.bComplete = bComplete;
	Tmp.bActive = bActive;
	Tmp.bAlternateCurrency = bAlternateCurrency;
	Tmp.BridgeEpoch = BridgeEpoch;
	Tmp.PlayerEpoch = Header.player_epoch;
	Tmp.Generation = (static_cast<uint64>(Header.generation_hi) << 32) |
		Header.generation_lo;
	Tmp.Flags = Header.flags;
	Tmp.DeclaredItemCount = Header.declared_item_count;
	Tmp.StockCount = Header.stock_count;
	Tmp.RecentlySoldCount = Header.recently_sold_count;
	Tmp.PlayerSellCandidateCount = Header.player_sell_candidate_count;
	Tmp.VendorIid = Header.vendor_iid;
	Tmp.CurrencyWcid = Header.currency_wcid;
	Tmp.SessionGeneration = Header.session_generation;
	Tmp.ResponseGeneration = Header.response_generation;
	Tmp.CloseReason = Header.close_reason;
	Tmp.AvailableCurrency = Header.available_currency;
	Tmp.AcceptedItemTypes = Header.accepted_item_types;
	Tmp.MinimumValue = Header.minimum_value;
	Tmp.MaximumValue = Header.maximum_value;
	Tmp.bAcceptsMagic = Header.accepts_magic != 0u;
	Tmp.BuyPriceMultiplier = Header.buy_price_multiplier;
	Tmp.SellPriceMultiplier = Header.sell_price_multiplier;
	Tmp.CurrencyName = AcCopyInlineName(Header.currency_name, AC_VENDOR_NAME_MAX);
	Tmp.VendorName = AcCopyInlineName(Header.vendor_name, AC_VENDOR_NAME_MAX);
	Tmp.Items.Reserve(static_cast<int32>(Header.item_count));
	for (uint32 Index = 0; Index < Header.item_count; ++Index)
	{
		const AcVendorItem& Item = Snapshot->items[Index];
		FAcVendorItemState& Copy = Tmp.Items.AddDefaulted_GetRef();
		Copy.Iid = Item.iid;
		Copy.Wcid = Item.wcid;
		Copy.StockOrdinal = Item.stock_ordinal;
		Copy.Flags = Item.flags;
		Copy.Quantity = Item.quantity;
		Copy.MaximumQuantity = Item.maximum_quantity;
		Copy.UnitPrice = Item.unit_price;
		Copy.UnitValue = Item.unit_value;
		Copy.TotalPrice = Item.total_price;
		Copy.CurrencyWcid = Item.currency_wcid;
		Copy.BaseIconDid = Item.base_icon_did;
		Copy.UnderlayIconDid = Item.underlay_icon_did;
		Copy.OverlayIconDid = Item.overlay_icon_did;
		Copy.ItemType = Item.item_type;
		Copy.MetadataFlags = Item.metadata_flags;
		Copy.ClientFlags = Item.client_flags;
		Copy.UiEffects = Item.ui_effects;
		if ((Item.metadata_flags & AC_INVENTORY_META_NAME) != 0u)
		{
			Copy.Name = AcCopyInlineName(Item.name, AC_VENDOR_NAME_MAX);
		}
	}
	Out = MoveTemp(Tmp);
	InOutLastSeq = S0;
	return true;
}
