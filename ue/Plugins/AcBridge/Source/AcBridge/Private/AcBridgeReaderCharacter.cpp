#include "AcBridgeReader.h"
#include "AcBridgeReaderScratch.h"
#include "AcLobbyDomain.h"
#include "AcLobbyNativeProgression.h"
#include "AcNativeCharacterData.h"

#include "HAL/PlatformMisc.h"

bool FAcBridgeReader::ReadBridgeCharacter(
	uint32& InOutLastSeq, FAcCharacterSnapshotState& Out) const
{
	if (Shared == nullptr)
	{
		return false;
	}

	const AcCharacterSnapshot& SharedSnapshot =
		Shared->character_extension.snapshot;
	const uint32 S0 = SharedSnapshot.header.seq;
	if (S0 == 0u || (S0 & 1u) != 0u || S0 == InOutLastSeq)
	{
		return false;
	}
	FPlatformMisc::MemoryBarrier();
	AcCharacterSnapshot* Snapshot = GetScratch().GetCharacter();
	FMemory::Memcpy(Snapshot, &SharedSnapshot, sizeof(AcCharacterSnapshot));
	FPlatformMisc::MemoryBarrier();
	if (SharedSnapshot.header.seq != S0 || Snapshot->header.seq != S0)
	{
		return false;
	}

	const AcCharacterSnapshotHeader& Header = Snapshot->header;
	auto FailClosed = [&]() -> bool
	{
		Out = FAcCharacterSnapshotState();
		InOutLastSeq = S0;
		return true; // consume coherent malformed state; never retain stale character data
	};
	constexpr uint32 KnownSnapshotFlags =
		AC_CHARACTER_SNAPSHOT_VALID |
		AC_CHARACTER_SNAPSHOT_COMPLETE |
		AC_CHARACTER_SNAPSHOT_OVERFLOW |
		AC_CHARACTER_SNAPSHOT_MALFORMED |
		AC_CHARACTER_SNAPSHOT_UNSUPPORTED_STATE |
		AC_CHARACTER_SNAPSHOT_VITAE;
	constexpr uint32 KnownRecordFlags =
		AC_CHARACTER_RECORD_VALID |
		AC_CHARACTER_RECORD_CAN_RAISE_1 |
		AC_CHARACTER_RECORD_CAN_RAISE_10 |
		AC_CHARACTER_RECORD_CAPPED |
		AC_CHARACTER_RECORD_TRAINABLE |
		AC_CHARACTER_RECORD_UNAVAILABLE;
	const bool bValid =
		(Header.flags & AC_CHARACTER_SNAPSHOT_VALID) != 0u;
	const bool bComplete =
		(Header.flags & AC_CHARACTER_SNAPSHOT_COMPLETE) != 0u;
	const uint32 FailureFlags =
		AC_CHARACTER_SNAPSHOT_OVERFLOW |
		AC_CHARACTER_SNAPSHOT_MALFORMED |
		AC_CHARACTER_SNAPSHOT_UNSUPPORTED_STATE;
	const uint64 Generation =
		static_cast<uint64>(Header.generation_lo) |
		(static_cast<uint64>(Header.generation_hi) << 32);
	if (Header.schema != AC_CHARACTER_SNAPSHOT_SCHEMA ||
		(Header.flags & ~KnownSnapshotFlags) != 0u ||
		(Header.ordering_flags & ~AC_CHARACTER_ORDER_SKILLS_EXPLICIT) != 0u ||
		Header.primary_count > AC_CHARACTER_PRIMARY_COUNT ||
		Header.vital_count > AC_CHARACTER_VITAL_COUNT ||
		Header.skill_count > AC_CHARACTER_MAX_SKILLS ||
		Header.augmentation_count > AC_CHARACTER_MAX_AUGMENTATIONS ||
		Header._reserved[0] != 0u)
	{
		return FailClosed();
	}
	// v148 (#3311): the vitae words carry a penalty (a multiplier below 1.0) only with their flag.
	const bool bVitae = (Header.flags & AC_CHARACTER_SNAPSHOT_VITAE) != 0u;
	if (bVitae ? !(Header.vitae > 0.0f && Header.vitae < 1.0f)
		: (Header.vitae != 0.0f || Header.vitae_cp_pool != 0u || Header.vitae_cp_threshold != 0u))
	{
		return FailClosed();
	}
	if ((!bValid &&
			(bComplete || Header.primary_count != 0u ||
			 Header.vital_count != 0u || Header.skill_count != 0u ||
			 Header.augmentation_count != 0u)) ||
		(bValid &&
			(!bComplete || (Header.flags & FailureFlags) != 0u ||
			 Header.player_iid == 0u || Header.bridge_epoch == 0u ||
			 Header.player_epoch == 0u || Generation == 0u ||
			 Header.invalid_reason != AC_CHARACTER_INVALID_NONE ||
			 Header.primary_count != AC_CHARACTER_PRIMARY_COUNT ||
			 Header.vital_count != AC_CHARACTER_VITAL_COUNT ||
			 Header.skill_count != 54u)))
	{
		return FailClosed();
	}

	for (uint32 Index = 0; Index < Header.primary_count; ++Index)
	{
		const AcCharacterStatRecord& Record = Snapshot->primaries[Index];
		if (Record.id != Index + 1u ||
			Record.kind != AC_CHARACTER_STAT_PRIMARY ||
			(Record.flags & ~KnownRecordFlags) != 0u ||
			(Record.flags & AC_CHARACTER_RECORD_VALID) == 0u ||
			(Record.flags &
				(AC_CHARACTER_RECORD_TRAINABLE |
				 AC_CHARACTER_RECORD_UNAVAILABLE)) != 0u)
		{
			return FailClosed();
		}
	}
	constexpr uint32 VitalIds[AC_CHARACTER_VITAL_COUNT] = {1u, 3u, 5u};
	for (uint32 Index = 0; Index < Header.vital_count; ++Index)
	{
		const AcCharacterStatRecord& Record = Snapshot->vitals[Index];
		if (Record.id != VitalIds[Index] ||
			Record.kind != AC_CHARACTER_STAT_VITAL ||
			(Record.flags & ~KnownRecordFlags) != 0u ||
			(Record.flags & AC_CHARACTER_RECORD_VALID) == 0u ||
			(Record.flags &
				(AC_CHARACTER_RECORD_TRAINABLE |
				 AC_CHARACTER_RECORD_UNAVAILABLE)) != 0u)
		{
			return FailClosed();
		}
	}

	TSet<uint32> SeenIds;
	SeenIds.Reserve(AC_CHARACTER_MAX_SKILLS);
	for (uint32 Index = 0; Index < Header.skill_count; ++Index)
	{
		const AcCharacterSkillRecord& Record = Snapshot->skills[Index];
		const bool bUnavailable =
			(Record.flags & AC_CHARACTER_RECORD_UNAVAILABLE) != 0u;
		if (Record.id == 0u || (bValid && Record.id > 54u) ||
			SeenIds.Contains(Record.id) ||
			(Record.flags & ~KnownRecordFlags) != 0u ||
			(Record.flags & AC_CHARACTER_RECORD_VALID) == 0u ||
			Record.advancement_class > AC_CHARACTER_CLASS_SPECIALIZED ||
			Record._reserved0 != 0u ||
			((Header.ordering_flags &
			  AC_CHARACTER_ORDER_SKILLS_EXPLICIT) == 0u &&
			 Record.display_order != 0u) ||
			(bUnavailable !=
			 (Record.advancement_class == AC_CHARACTER_CLASS_UNAVAILABLE)) ||
			(Record.advancement_class != AC_CHARACTER_CLASS_UNTRAINED &&
			 (Record.train_credit_cost != 0u ||
			  (Record.flags & AC_CHARACTER_RECORD_TRAINABLE) != 0u)))
		{
			return FailClosed();
		}
		SeenIds.Add(Record.id);
	}

	SeenIds.Reset();
	for (uint32 Index = 0; Index < Header.augmentation_count; ++Index)
	{
		const AcCharacterAugmentationRecord& Record =
			Snapshot->augmentations[Index];
		constexpr uint32 RequiredFlags =
			AC_CHARACTER_AUGMENTATION_PRESENT |
			AC_CHARACTER_AUGMENTATION_VALID;
		if (Record.catalog_id == 0u || Record.rank == 0u ||
			SeenIds.Contains(Record.catalog_id) ||
			Record.flags != RequiredFlags)
		{
			return FailClosed();
		}
		SeenIds.Add(Record.catalog_id);
	}

	auto Join64 = [](uint32 Lo, uint32 Hi) -> uint64
	{
		return static_cast<uint64>(Lo) |
			(static_cast<uint64>(Hi) << 32);
	};
	auto CopyStat = [&Join64](const AcCharacterStatRecord& Record)
	{
		FAcCharacterStatState Copy;
		Copy.Id = Record.id;
		Copy.Kind = Record.kind;
		Copy.Flags = Record.flags;
		Copy.BaseValue = Record.base_value;
		Copy.EffectiveValue = Record.effective_value;
		Copy.CurrentValue = Record.current_value;
		Copy.InvestedXp =
			Join64(Record.invested_xp_lo, Record.invested_xp_hi);
		Copy.CostToRaise1 =
			Join64(Record.cost_to_raise_1_lo, Record.cost_to_raise_1_hi);
		Copy.CostToRaise10 =
			Join64(Record.cost_to_raise_10_lo, Record.cost_to_raise_10_hi);
		return Copy;
	};

	FAcCharacterSnapshotState Tmp;
	Tmp.bValid = bValid;
	Tmp.bComplete = bComplete;
	Tmp.Flags = Header.flags;
	Tmp.PlayerIid = Header.player_iid;
	Tmp.BridgeEpoch = Header.bridge_epoch;
	Tmp.PlayerEpoch = Header.player_epoch;
	Tmp.Generation = Generation;
	Tmp.TotalXp = Join64(Header.total_xp_lo, Header.total_xp_hi);
	Tmp.AvailableXp =
		Join64(Header.available_xp_lo, Header.available_xp_hi);
	Tmp.Level = Header.level;
	Tmp.AvailableSkillCredits = Header.available_skill_credits;
	Tmp.InvalidReason = Header.invalid_reason;
	Tmp.OrderingFlags = Header.ordering_flags;
	Tmp.Vitae = FAcCharacterVitae::FromBridge(bVitae, Header.vitae, Header.vitae_cp_pool, Header.vitae_cp_threshold);
	Tmp.Primaries.Reserve(static_cast<int32>(Header.primary_count));
	for (uint32 Index = 0; Index < Header.primary_count; ++Index)
	{
		Tmp.Primaries.Add(CopyStat(Snapshot->primaries[Index]));
	}
	Tmp.Vitals.Reserve(static_cast<int32>(Header.vital_count));
	for (uint32 Index = 0; Index < Header.vital_count; ++Index)
	{
		Tmp.Vitals.Add(CopyStat(Snapshot->vitals[Index]));
	}
	Tmp.Skills.Reserve(static_cast<int32>(Header.skill_count));
	for (uint32 Index = 0; Index < Header.skill_count; ++Index)
	{
		const AcCharacterSkillRecord& Record = Snapshot->skills[Index];
		FAcCharacterSkillState& Copy = Tmp.Skills.AddDefaulted_GetRef();
		Copy.Id = Record.id;
		Copy.Flags = Record.flags;
		Copy.AdvancementClass = Record.advancement_class;
		Copy.DisplayOrder = Record.display_order;
		Copy.BaseValue = Record.base_value;
		Copy.EffectiveValue = Record.effective_value;
		Copy.TrainCreditCost = Record.train_credit_cost;
		Copy.InvestedXp =
			Join64(Record.invested_xp_lo, Record.invested_xp_hi);
		Copy.CostToRaise1 =
			Join64(Record.cost_to_raise_1_lo, Record.cost_to_raise_1_hi);
		Copy.CostToRaise10 =
			Join64(Record.cost_to_raise_10_lo, Record.cost_to_raise_10_hi);
	}
	Tmp.Augmentations.Reserve(
		static_cast<int32>(Header.augmentation_count));
	for (uint32 Index = 0; Index < Header.augmentation_count; ++Index)
	{
		const AcCharacterAugmentationRecord& Record =
			Snapshot->augmentations[Index];
		FAcCharacterAugmentationState& Copy =
			Tmp.Augmentations.AddDefaulted_GetRef();
		Copy.CatalogId = Record.catalog_id;
		Copy.Rank = Record.rank;
		Copy.Flags = Record.flags;
	}

	Out = MoveTemp(Tmp);
	InOutLastSeq = S0;
	return true;
}

bool FAcBridgeReader::ReadBridgeCharacterBuffSplit(
	uint32& InOutLastSeq, FAcCharacterBuffSplitState& Out) const
{
	if (Shared == nullptr)
	{
		return false;
	}
	const AcCharacterBuffSplit& SharedSplit = Shared->character_buff_split;
	const uint32 S0 = SharedSplit.seq;
	if (S0 == 0u || (S0 & 1u) != 0u || S0 == InOutLastSeq)
	{
		return false;
	}
	FPlatformMisc::MemoryBarrier();
	AcCharacterBuffSplit Split;
	FMemory::Memcpy(&Split, &SharedSplit, sizeof(AcCharacterBuffSplit));
	FPlatformMisc::MemoryBarrier();
	if (SharedSplit.seq != S0 || Split.seq != S0)
	{
		return false;
	}
	FAcCharacterBuffSplitState Tmp;
	InOutLastSeq = S0;
	if (Split.schema != AC_CHARACTER_BUFF_SPLIT_SCHEMA ||
		Split.primary_count > AC_CHARACTER_PRIMARY_COUNT ||
		Split.vital_count > AC_CHARACTER_VITAL_COUNT ||
		Split.skill_count > AC_CHARACTER_MAX_SKILLS)
	{
		Out = MoveTemp(Tmp);
		return true;
	}
	Tmp.bValid = (Split.flags & AC_CHARACTER_BUFF_SPLIT_VALID) != 0u;
	Tmp.PlayerIid = Split.player_iid;
	Tmp.Generation = static_cast<uint64>(Split.generation_lo) |
		(static_cast<uint64>(Split.generation_hi) << 32);
	auto CopyRecords = [](const AcCharacterBuffSplitRecord* Records, uint32 Count,
		TArray<FAcCharacterBuffSplitRecordState>& OutRecords)
	{
		OutRecords.Reserve(static_cast<int32>(Count));
		for (uint32 Index = 0; Index < Count; ++Index)
		{
			const AcCharacterBuffSplitRecord& Record = Records[Index];
			FAcCharacterBuffSplitRecordState& Copy = OutRecords.AddDefaulted_GetRef();
			Copy.Id = Record.id;
			Copy.bValid = (Record.flags & AC_CHARACTER_BUFF_SPLIT_RECORD_VALID) != 0u;
			Copy.bExact = (Record.flags & AC_CHARACTER_BUFF_SPLIT_RECORD_EXACT) != 0u;
			Copy.NeutralValue = Record.neutral_value;
			Copy.HelpfulDelta = Record.helpful_delta;
			Copy.HarmfulDelta = Record.harmful_delta;
		}
	};
	if (Tmp.bValid)
	{
		CopyRecords(Split.primaries, Split.primary_count, Tmp.Primaries);
		CopyRecords(Split.vitals, Split.vital_count, Tmp.Vitals);
		CopyRecords(Split.skills, Split.skill_count, Tmp.Skills);
	}
	Out = MoveTemp(Tmp);
	return true;
}

bool FAcBridgeReader::ReadCharacterOperationResult(
	uint32& InOutLastSeq, FAcCharacterOperationResultState& Out) const
{
	if (NativeLobby)
	{
		FAcNativeCharacterAdvanceResult Result;
		uint32 Sequence = InOutLastSeq;
		if (!NativeEpoch || !AcLobbyNativeProgression::CopyCharacterAdvanceResult(*NativeLobby, Sequence, Result) ||
			Result.Request.SessionEpoch != NativeEpoch)
		{
			return false;
		}
		if (Result.State == AC_CHARACTER_TERMINAL_SUCCEEDED &&
			(!HasCoreCharacter() || CoreCharacter.Generation < Result.Revision))
		{
			return false;
		}
		InOutLastSeq = Sequence;
		Out = {};
		Out.PublishedSeq = Out.RequestSeq = Result.Sequence;
		Out.RequestId = Result.Request.RequestId;
		Out.SubmittedBridgeEpoch = Out.SubmittedPlayerEpoch = Result.Request.SessionEpoch;
		Out.PlayerIid = Result.Request.PlayerId;
		Out.ObservedGeneration = Result.Revision;
		Out.Operation = Result.Request.Operation;
		Out.TargetId = Result.Request.TargetId;
		Out.TerminalState = Result.State;
		Out.ErrorCode = Result.Error;
		if (Out.TerminalState == AC_CHARACTER_TERMINAL_SUCCEEDED)
		{
			const auto SameTarget = [Target = Out.TargetId](const auto& Record) { return Record.Id == Target; };
			if (Out.Operation >= AC_CHARACTER_OPERATION_RAISE_SKILL_1)
			{
				if (const FAcCharacterSkillState* Skill = CoreCharacter.Skills.FindByPredicate(SameTarget))
				{
					Out.AfterValue = Skill->BaseValue;
				}
			}
			else
			{
				const bool bVital = Out.Operation >= AC_CHARACTER_OPERATION_RAISE_VITAL_1;
				const TArray<FAcCharacterStatState>& Stats = bVital ? CoreCharacter.Vitals : CoreCharacter.Primaries;
				if (const FAcCharacterStatState* Stat = Stats.FindByPredicate(SameTarget))
				{
					Out.AfterValue = Stat->BaseValue;
				}
			}
		}
		return true;
	}
	if (Shared == nullptr)
	{
		return false;
	}
	const AcCharacterOperationResultControl& SharedControl =
		Shared->character_extension.result_control;
	const uint32 S0 = SharedControl.seq;
	if (S0 == 0u || (S0 & 1u) != 0u)
	{
		return false;
	}
	FPlatformMisc::MemoryBarrier();
	const AcCharacterOperationResultControl Control = SharedControl;
	const AcCharacterOperationResult Result =
		Shared->character_extension.result;
	FPlatformMisc::MemoryBarrier();
	const uint32 KnownFlags =
		AC_CHARACTER_RESULT_TERMINAL |
		AC_CHARACTER_RESULT_RECONCILED |
		AC_CHARACTER_RESULT_FOREIGN_CHANGE;
	if (SharedControl.seq != S0 ||
		Control.seq != S0 ||
		Control.schema != AC_CHARACTER_RESULT_SCHEMA ||
		(Control.flags & AC_CHARACTER_RESULT_TERMINAL) == 0u ||
		(Control.flags & ~KnownFlags) != 0u ||
		Control._reserved[0] != 0u ||
		Control._reserved[1] != 0u ||
		Control._reserved[2] != 0u ||
		Control.result_publish_seq == 0u ||
		Result.published_seq != Control.result_publish_seq ||
		Result.request_seq == 0u ||
		(Result.request_id_lo == 0u && Result.request_id_hi == 0u) ||
		Result.terminal_state < AC_CHARACTER_TERMINAL_SUCCEEDED ||
		Result.terminal_state > AC_CHARACTER_TERMINAL_INDETERMINATE ||
		Result.published_seq == InOutLastSeq)
	{
		return false;
	}
	auto Join64 = [](uint32 Lo, uint32 Hi)
	{
		return static_cast<uint64>(Lo) |
			(static_cast<uint64>(Hi) << 32);
	};
	FAcCharacterOperationResultState Tmp;
	Tmp.PublishedSeq = Result.published_seq;
	Tmp.RequestSeq = Result.request_seq;
	Tmp.RequestId = Join64(Result.request_id_lo, Result.request_id_hi);
	Tmp.Flags = Control.flags;
	Tmp.SubmittedBridgeEpoch = Result.submitted_bridge_epoch;
	Tmp.SubmittedPlayerEpoch = Result.submitted_player_epoch;
	Tmp.ObservedGeneration = Join64(
		Result.observed_generation_lo, Result.observed_generation_hi);
	Tmp.PlayerIid = Result.player_iid;
	Tmp.Operation = Result.operation;
	Tmp.TargetId = Result.target_id;
	Tmp.TerminalState = Result.terminal_state;
	Tmp.ErrorCode = Result.error_code;
	Tmp.NativeResult = Result.native_result;
	Tmp.BeforeValue = Result.before_value;
	Tmp.AfterValue = Result.after_value;
	Tmp.BeforeAdvancementClass = Result.before_advancement_class;
	Tmp.AfterAdvancementClass = Result.after_advancement_class;
	Tmp.BeforeAvailableXp = Join64(
		Result.before_available_xp_lo, Result.before_available_xp_hi);
	Tmp.AfterAvailableXp = Join64(
		Result.after_available_xp_lo, Result.after_available_xp_hi);
	Tmp.BeforeAvailableSkillCredits =
		Result.before_available_skill_credits;
	Tmp.AfterAvailableSkillCredits =
		Result.after_available_skill_credits;
	Out = Tmp;
	InOutLastSeq = Result.published_seq;
	return true;
}

bool FAcBridgeReader::ReadPreWorld(
	uint32& InOutLastSeq, FAcPreWorldSnapshotState& Out) const
{
	if (Shared == nullptr)
	{
		return false;
	}
	const AcPreWorldExtension& Extension = Shared->preworld_extension;
	const AcPreWorldExtensionHeader Directory0 = Extension.header;
	const bool bDirectoryValid =
		Directory0.magic == AC_PREWORLD_EXTENSION_MAGIC &&
		Directory0.schema == AC_PREWORLD_EXTENSION_SCHEMA &&
		Directory0.byte_size == sizeof(AcPreWorldExtension) &&
		Directory0.bridge_epoch != 0u &&
		Directory0.snapshot_offset == offsetof(AcPreWorldExtension, snapshot) &&
		Directory0.snapshot_size == sizeof(AcPreWorldSnapshot) &&
		Directory0.mailbox_offset == offsetof(AcPreWorldExtension, mailbox) &&
		Directory0.mailbox_size == sizeof(AcPreWorldOperationMailbox) &&
		Directory0.result_control_offset ==
			offsetof(AcPreWorldExtension, result_control) &&
		Directory0.result_control_size ==
			sizeof(AcPreWorldOperationResultControl) &&
		Directory0.result_offset == offsetof(AcPreWorldExtension, result) &&
		Directory0.result_size == sizeof(AcPreWorldOperationResult);
	if (!bDirectoryValid)
	{
		return false;
	}

	const AcPreWorldSnapshot& SharedSnapshot = Extension.snapshot;
	const uint32 S0 = SharedSnapshot.header.seq;
	if (S0 == 0u || (S0 & 1u) != 0u || S0 == InOutLastSeq)
	{
		return false;
	}
	FPlatformMisc::MemoryBarrier();
	AcPreWorldSnapshot* Snapshot = GetScratch().GetPreWorld();
	FMemory::Memcpy(Snapshot, &SharedSnapshot, sizeof(AcPreWorldSnapshot));
	FPlatformMisc::MemoryBarrier();
	if (SharedSnapshot.header.seq != S0 ||
		Snapshot->header.seq != S0 ||
		FMemory::Memcmp(
			&Directory0, &Extension.header,
			sizeof(Directory0)) != 0)
	{
		return false;
	}

	const AcPreWorldSnapshotHeader& Header = Snapshot->header;
	auto FailClosed = [&]() -> bool
	{
		FAcPreWorldSnapshotState Invalid;
		Invalid.Flags = Header.flags;
		Invalid.BridgeEpoch = Header.bridge_epoch;
		Invalid.Generation =
			static_cast<uint64>(Header.generation_lo) |
			(static_cast<uint64>(Header.generation_hi) << 32);
		Invalid.Mode = Header.mode <= AC_PREWORLD_MODE_IN_WORLD
			? Header.mode : AC_PREWORLD_MODE_UNAVAILABLE;
		Invalid.InvalidReason = Header.invalid_reason;
		Out = MoveTemp(Invalid);
		InOutLastSeq = S0;
		return true;
	};

	const uint32 KnownSnapshotFlags =
		AC_PREWORLD_SNAPSHOT_VALID |
		AC_PREWORLD_SNAPSHOT_COMPLETE |
		AC_PREWORLD_SNAPSHOT_STALE |
		AC_PREWORLD_SNAPSHOT_OVERFLOW |
		AC_PREWORLD_SNAPSHOT_MALFORMED;
	const uint32 FailureFlags =
		AC_PREWORLD_SNAPSHOT_OVERFLOW |
		AC_PREWORLD_SNAPSHOT_MALFORMED;
	const uint32 KnownAvailability =
		AC_PREWORLD_AVAILABLE_SELECT |
		AC_PREWORLD_AVAILABLE_ENTER |
		AC_PREWORLD_AVAILABLE_CREATE |
		AC_PREWORLD_AVAILABLE_DELETE |
		AC_PREWORLD_AVAILABLE_SHUTDOWN;
	const bool bValid =
		(Header.flags & AC_PREWORLD_SNAPSHOT_VALID) != 0u;
	const bool bComplete =
		(Header.flags & AC_PREWORLD_SNAPSHOT_COMPLETE) != 0u;
	if (Header.schema != AC_PREWORLD_SNAPSHOT_SCHEMA ||
		Header.bridge_epoch != Directory0.bridge_epoch ||
		(Header.flags & ~KnownSnapshotFlags) != 0u ||
		Header.mode > AC_PREWORLD_MODE_IN_WORLD ||
		(Header.availability & ~KnownAvailability) != 0u ||
		Header.identity_count > AC_PREWORLD_MAX_IDENTITIES ||
		Header.active_count > AC_PREWORLD_MAX_IDENTITIES ||
		Header.deleted_count > AC_PREWORLD_MAX_IDENTITIES ||
		Header.active_count + Header.deleted_count !=
			Header.identity_count)
	{
		return FailClosed();
	}
	for (uint32 Reserved : Header._reserved)
	{
		if (Reserved != 0u)
		{
			return FailClosed();
		}
	}
	if ((!bValid &&
			(bComplete || Header.identity_count != 0u ||
			 (Header.flags & AC_PREWORLD_SNAPSHOT_STALE) != 0u)) ||
		(bValid &&
			(!bComplete || (Header.flags & FailureFlags) != 0u ||
			 (Header.generation_lo == 0u &&
			  Header.generation_hi == 0u))))
	{
		return FailClosed();
	}

	const uint32 KnownIdentityFlags =
		AC_PREWORLD_IDENTITY_VALID |
		AC_PREWORLD_IDENTITY_DISPLAY_NAME_VALID |
		AC_PREWORLD_IDENTITY_ENTER_ELIGIBLE |
		AC_PREWORLD_IDENTITY_DELETE_ELIGIBLE |
		AC_PREWORLD_IDENTITY_SOFT_DELETED |
		AC_PREWORLD_IDENTITY_DELETED_SET;
	TSet<uint32> Seen;
	FAcPreWorldSnapshotState Tmp;
	Tmp.bValid = bValid;
	Tmp.bComplete = bComplete;
	Tmp.bStale =
		(Header.flags & AC_PREWORLD_SNAPSHOT_STALE) != 0u;
	Tmp.Flags = Header.flags;
	Tmp.BridgeEpoch = Header.bridge_epoch;
	Tmp.Generation =
		static_cast<uint64>(Header.generation_lo) |
		(static_cast<uint64>(Header.generation_hi) << 32);
	Tmp.Mode = Header.mode;
	Tmp.Availability = Header.availability;
	Tmp.SelectedGid = Header.selected_gid;
	Tmp.AllowedCharacters = Header.allowed_characters;
	Tmp.ActiveCount = Header.active_count;
	Tmp.DeletedCount = Header.deleted_count;
	Tmp.InvalidReason = Header.invalid_reason;
	Tmp.StaleTicks = Header.stale_ticks;
	Tmp.NativeSetStatus = Header.native_set_status;
	Tmp.Identities.Reserve(Header.identity_count);
	auto HasTerminator = [](const char* Value, SIZE_T Capacity)
	{
		for (SIZE_T Index = 0; Index < Capacity; ++Index)
		{
			if (Value[Index] == '\0')
			{
				return true;
			}
		}
		return false;
	};
	for (uint32 Index = 0; Index < Header.identity_count; ++Index)
	{
		const AcPreWorldIdentity& Identity = Snapshot->identities[Index];
		const bool bDeleted =
			(Identity.flags & AC_PREWORLD_IDENTITY_DELETED_SET) != 0u;
		const bool bSoftDeleted =
			(Identity.flags & AC_PREWORLD_IDENTITY_SOFT_DELETED) != 0u;
		const bool bRawTerminated =
			HasTerminator(
				Identity.raw_name, sizeof(Identity.raw_name));
		const bool bDisplayTerminated =
			HasTerminator(
				Identity.display_name,
				sizeof(Identity.display_name));
		if (Identity.gid == 0u || Seen.Contains(Identity.gid) ||
			(Identity.flags & ~KnownIdentityFlags) != 0u ||
			(Identity.flags & AC_PREWORLD_IDENTITY_VALID) == 0u ||
			Identity.roster_order != Index || !bRawTerminated ||
			((Identity.flags &
				AC_PREWORLD_IDENTITY_DISPLAY_NAME_VALID) != 0u &&
			 !bDisplayTerminated) ||
			(bDeleted && Identity.native_slot != UINT32_MAX) ||
			(!bDeleted && Identity.native_slot >= Header.active_count) ||
			(bSoftDeleted !=
				(Identity.greyed_seconds != 0u || bDeleted)))
		{
			return FailClosed();
		}
		for (uint32 Reserved : Identity._reserved)
		{
			if (Reserved != 0u)
			{
				return FailClosed();
			}
		}
		Seen.Add(Identity.gid);
		FAcPreWorldIdentityState Copy;
		Copy.Gid = Identity.gid;
		Copy.Flags = Identity.flags;
		Copy.RosterOrder = Identity.roster_order;
		Copy.NativeSlot = Identity.native_slot;
		Copy.GreyedSeconds = Identity.greyed_seconds;
		Copy.RawName = UTF8_TO_TCHAR(Identity.raw_name);
		if ((Identity.flags &
			AC_PREWORLD_IDENTITY_DISPLAY_NAME_VALID) != 0u)
		{
			Copy.DisplayName = UTF8_TO_TCHAR(Identity.display_name);
		}
		Tmp.Identities.Add(MoveTemp(Copy));
	}
	Out = MoveTemp(Tmp);
	InOutLastSeq = S0;
	return true;
}

bool FAcBridgeReader::ReadPreWorldCreationCatalog(
	uint32& InOutLastSeq,
	FAcPreWorldCreationCatalogState& Out) const
{
	if (Shared == nullptr)
	{
		return false;
	}
	const AcPreWorldExtension& Extension = Shared->preworld_extension;
	const AcPreWorldExtensionHeader Parent0 = Extension.header;
	const AcPreWorldCreationExtension& Creation = Extension.creation;
	const AcPreWorldCreationExtensionHeader Directory0 = Creation.header;
	const bool bDirectoryValid =
		Parent0.magic == AC_PREWORLD_EXTENSION_MAGIC &&
		Parent0.schema == AC_PREWORLD_EXTENSION_SCHEMA &&
		Parent0.byte_size == sizeof(AcPreWorldExtension) &&
		Parent0.bridge_epoch != 0u &&
		Directory0.magic == AC_PREWORLD_CREATION_EXTENSION_MAGIC &&
		Directory0.schema == AC_PREWORLD_CREATION_EXTENSION_SCHEMA &&
		Directory0.byte_size == sizeof(AcPreWorldCreationExtension) &&
		Directory0.bridge_epoch == Parent0.bridge_epoch &&
		Directory0.catalog_offset ==
			offsetof(AcPreWorldCreationExtension, catalog) &&
		Directory0.catalog_size == sizeof(AcPreWorldCreationCatalog) &&
		Directory0.state_offset ==
			offsetof(AcPreWorldCreationExtension, state) &&
		Directory0.state_size == sizeof(AcPreWorldCreationState) &&
		Directory0.request_offset ==
			offsetof(AcPreWorldCreationExtension, request) &&
		Directory0.request_size == sizeof(AcPreWorldCreationRequest) &&
		Directory0.result_offset ==
			offsetof(AcPreWorldCreationExtension, result) &&
		Directory0.result_size == sizeof(AcPreWorldCreationResultDetail);
	if (!bDirectoryValid)
	{
		return false;
	}
	for (uint32 Reserved : Directory0._reserved)
	{
		if (Reserved != 0u)
		{
			return false;
		}
	}

	const AcPreWorldCreationCatalog& SharedCatalog = Creation.catalog;
	const uint32 S0 = SharedCatalog.header.seq;
	if (S0 == 0u || (S0 & 1u) != 0u || S0 == InOutLastSeq)
	{
		return false;
	}
	FPlatformMisc::MemoryBarrier();
	AcPreWorldCreationCatalog* Catalog =
		GetScratch().GetPreWorldCatalog();
	FMemory::Memcpy(
		Catalog, &SharedCatalog,
		sizeof(AcPreWorldCreationCatalog));
	FPlatformMisc::MemoryBarrier();
	if (SharedCatalog.header.seq != S0 ||
		Catalog->header.seq != S0 ||
		FMemory::Memcmp(
			&Parent0, &Extension.header, sizeof(Parent0)) != 0 ||
		FMemory::Memcmp(
			&Directory0, &Creation.header,
			sizeof(Directory0)) != 0)
	{
		return false;
	}

	const AcPreWorldCreationCatalogHeader& Header = Catalog->header;
	const uint32 KnownFlags =
		AC_PREWORLD_CREATION_CATALOG_VALID |
		AC_PREWORLD_CREATION_CATALOG_COMPLETE |
		AC_PREWORLD_CREATION_CATALOG_OVERFLOW |
		AC_PREWORLD_CREATION_CATALOG_MALFORMED |
		AC_PREWORLD_CREATION_CATALOG_BARBER;
	const bool bValid =
		(Header.flags & AC_PREWORLD_CREATION_CATALOG_VALID) != 0u;
	const bool bComplete =
		(Header.flags & AC_PREWORLD_CREATION_CATALOG_COMPLETE) != 0u;
	if (Header.schema != AC_PREWORLD_CREATION_CATALOG_SCHEMA ||
		Header.bridge_epoch != Directory0.bridge_epoch ||
		(Header.flags & ~KnownFlags) != 0u ||
		Header.option_count > AC_PREWORLD_CREATION_MAX_OPTIONS ||
		Header.start_area_count > Header.option_count ||
		Header.heritage_count > Header.option_count ||
		Header.gender_count > Header.option_count ||
		Header.skill_count > AC_PREWORLD_CREATION_MAX_SKILLS ||
		!bValid || !bComplete ||
		(Header.flags &
			(AC_PREWORLD_CREATION_CATALOG_OVERFLOW |
			 AC_PREWORLD_CREATION_CATALOG_MALFORMED)) != 0u ||
		(Header.generation_lo == 0u &&
		 Header.generation_hi == 0u))
	{
		InOutLastSeq = S0;
		Out = FAcPreWorldCreationCatalogState();
		Out.Flags = Header.flags;
		Out.BridgeEpoch = Header.bridge_epoch;
		Out.InvalidReason = Header.invalid_reason;
		return true;
	}
	for (uint32 Reserved : Header._reserved)
	{
		if (Reserved != 0u)
		{
			return false;
		}
	}

	auto HasTerminator = [](const char* Value, SIZE_T Capacity)
	{
		for (SIZE_T Index = 0; Index < Capacity; ++Index)
		{
			if (Value[Index] == '\0')
			{
				return true;
			}
		}
		return false;
	};
	uint32 StartAreas = 0u;
	uint32 Heritages = 0u;
	uint32 Genders = 0u;
	FAcPreWorldCreationCatalogState Tmp;
	Tmp.bValid = true;
	Tmp.bComplete = true;
	Tmp.bBarber = (Header.flags & AC_PREWORLD_CREATION_CATALOG_BARBER) != 0u;
	Tmp.Flags = Header.flags;
	Tmp.BridgeEpoch = Header.bridge_epoch;
	Tmp.Generation =
		static_cast<uint64>(Header.generation_lo) |
		(static_cast<uint64>(Header.generation_hi) << 32);
	Tmp.ContentHash =
		static_cast<uint64>(Header.content_hash_lo) |
		(static_cast<uint64>(Header.content_hash_hi) << 32);
	Tmp.StartAreaCount = Header.start_area_count;
	Tmp.HeritageCount = Header.heritage_count;
	Tmp.GenderCount = Header.gender_count;
	Tmp.SkillCount = Header.skill_count;
	Tmp.InvalidReason = Header.invalid_reason;
	Tmp.Options.Reserve(Header.option_count);
	for (uint32 Index = 0; Index < Header.option_count; ++Index)
	{
		const AcPreWorldCreationOption& Option =
			Catalog->options[Index];
		if (Option.kind < AC_PREWORLD_CREATION_OPTION_START_AREA ||
			Option.kind >
				AC_PREWORLD_CREATION_OPTION_CLOTHING_COLOR ||
			(Option.flags &
			 ~(AC_PREWORLD_CREATION_OPTION_FLAG_LABEL_VALID |
			   AC_PREWORLD_CREATION_OPTION_FLAG_DATA_ID0_VALID |
			   AC_PREWORLD_CREATION_OPTION_FLAG_DATA_ID1_VALID |
			   AC_PREWORLD_CREATION_OPTION_FLAG_VALUE0_VALID |
			   AC_PREWORLD_CREATION_OPTION_FLAG_VALUE1_VALID |
			   AC_PREWORLD_CREATION_OPTION_FLAG_HERITAGE_DEFAULT)) != 0u ||
			((Option.flags &
			  AC_PREWORLD_CREATION_OPTION_FLAG_LABEL_VALID) != 0u &&
			 !HasTerminator(Option.label, sizeof(Option.label))))
		{
			return false;
		}
		for (uint32 Reserved : Option._reserved)
		{
			if (Reserved != 0u)
			{
				return false;
			}
		}
		StartAreas += Option.kind ==
			AC_PREWORLD_CREATION_OPTION_START_AREA ? 1u : 0u;
		Heritages += Option.kind ==
			AC_PREWORLD_CREATION_OPTION_HERITAGE ? 1u : 0u;
		Genders += Option.kind ==
			AC_PREWORLD_CREATION_OPTION_GENDER ? 1u : 0u;
		FAcPreWorldCreationOptionState Copy;
		Copy.Kind = Option.kind;
		Copy.NativeIndex = Option.native_index;
		Copy.HeritageKey = Option.heritage_key;
		Copy.GenderKey = Option.gender_key;
		Copy.Flags = Option.flags;
		Copy.DataId0 = Option.data_id0;
		Copy.DataId1 = Option.data_id1;
		Copy.Value0 = Option.value0;
		Copy.Value1 = Option.value1;
		if ((Option.flags &
			 AC_PREWORLD_CREATION_OPTION_FLAG_LABEL_VALID) != 0u)
		{
			Copy.Label = UTF8_TO_TCHAR(Option.label);
		}
		Tmp.Options.Add(MoveTemp(Copy));
	}
	if (StartAreas != Header.start_area_count ||
		Heritages != Header.heritage_count ||
		Genders != Header.gender_count)
	{
		return false;
	}
	Out = MoveTemp(Tmp);
	InOutLastSeq = S0;
	return true;
}

bool FAcBridgeReader::ReadPreWorldCreationState(
	uint32& InOutLastSeq,
	FAcPreWorldCreationStateState& Out) const
{
	if (Shared == nullptr)
	{
		return false;
	}
	const AcPreWorldExtension& Extension = Shared->preworld_extension;
	const AcPreWorldExtensionHeader Parent0 = Extension.header;
	const AcPreWorldCreationExtension& Creation = Extension.creation;
	const AcPreWorldCreationExtensionHeader Directory0 = Creation.header;
	if (Parent0.magic != AC_PREWORLD_EXTENSION_MAGIC ||
		Parent0.schema != AC_PREWORLD_EXTENSION_SCHEMA ||
		Parent0.byte_size != sizeof(AcPreWorldExtension) ||
		Parent0.bridge_epoch == 0u ||
		Directory0.magic != AC_PREWORLD_CREATION_EXTENSION_MAGIC ||
		Directory0.schema != AC_PREWORLD_CREATION_EXTENSION_SCHEMA ||
		Directory0.byte_size != sizeof(AcPreWorldCreationExtension) ||
		Directory0.bridge_epoch != Parent0.bridge_epoch ||
		Directory0.state_offset !=
			offsetof(AcPreWorldCreationExtension, state) ||
		Directory0.state_size != sizeof(AcPreWorldCreationState))
	{
		return false;
	}
	const AcPreWorldCreationState& SharedState = Creation.state;
	const uint32 S0 = SharedState.header.seq;
	if (S0 == 0u || (S0 & 1u) != 0u || S0 == InOutLastSeq)
	{
		return false;
	}
	FPlatformMisc::MemoryBarrier();
	AcPreWorldCreationState* State =
		GetScratch().GetPreWorldCreation();
	FMemory::Memcpy(
		State, &SharedState, sizeof(AcPreWorldCreationState));
	FPlatformMisc::MemoryBarrier();
	if (SharedState.header.seq != S0 ||
		State->header.seq != S0 ||
		FMemory::Memcmp(
			&Parent0, &Extension.header, sizeof(Parent0)) != 0 ||
		FMemory::Memcmp(
			&Directory0, &Creation.header,
			sizeof(Directory0)) != 0)
	{
		return false;
	}

	const AcPreWorldCreationStateHeader& Header = State->header;
	const uint32 KnownFlags =
		AC_PREWORLD_CREATION_STATE_VALID |
		AC_PREWORLD_CREATION_STATE_COMPLETE |
		AC_PREWORLD_CREATION_STATE_PREVIEW_VALID |
		AC_PREWORLD_CREATION_STATE_PREVIEW_OVERFLOW |
		AC_PREWORLD_CREATION_STATE_PRIVILEGE_REJECTED |
		AC_PREWORLD_CREATION_STATE_BARBER;
	const bool bValid =
		(Header.flags & AC_PREWORLD_CREATION_STATE_VALID) != 0u;
	const bool bComplete =
		(Header.flags & AC_PREWORLD_CREATION_STATE_COMPLETE) != 0u;
	const bool bPreviewValid =
		(Header.flags &
		 AC_PREWORLD_CREATION_STATE_PREVIEW_VALID) != 0u;
	const AcPreWorldCreationProposal& Echo = State->echo;
	auto HasTerminator = [](const char* Value, SIZE_T Capacity)
	{
		for (SIZE_T Index = 0; Index < Capacity; ++Index)
		{
			if (Value[Index] == '\0')
			{
				return true;
			}
		}
		return false;
	};
	if (Header.schema != AC_PREWORLD_CREATION_STATE_SCHEMA ||
		Header.bridge_epoch != Directory0.bridge_epoch ||
		(Header.flags & ~KnownFlags) != 0u ||
		Header.part_swap_count >
			AC_PREWORLD_CREATION_MAX_PART_SWAPS ||
		Header.texture_override_count >
			AC_PREWORLD_CREATION_MAX_TEXTURE_OVERRIDES ||
		Header.palette_shift_count >
			AC_PREWORLD_CREATION_MAX_PAL_SHIFTS ||
		Header.palette_count >
			AC_PREWORLD_CREATION_MAX_PALETTES ||
		!bValid || !bComplete ||
		(Header.flags &
			(AC_PREWORLD_CREATION_STATE_PREVIEW_OVERFLOW |
			 AC_PREWORLD_CREATION_STATE_PRIVILEGE_REJECTED)) != 0u ||
		Echo.schema != AC_PREWORLD_CREATION_PROPOSAL_SCHEMA ||
		Echo.flags != 0u ||
		Echo.skill_count > AC_PREWORLD_CREATION_MAX_SKILLS ||
		!HasTerminator(
			Echo.requested_name, sizeof(Echo.requested_name)) ||
		!FMath::IsFinite(Echo.skin_shade) ||
		!FMath::IsFinite(Echo.hair_shade) ||
		!FMath::IsFinite(Echo.headgear_shade) ||
		!FMath::IsFinite(Echo.shirt_shade) ||
		!FMath::IsFinite(Echo.trousers_shade) ||
		!FMath::IsFinite(Echo.footwear_shade) ||
		(bPreviewValid && Header.preview_setup_id == 0u))
	{
		InOutLastSeq = S0;
		Out = FAcPreWorldCreationStateState();
		Out.Flags = Header.flags;
		Out.BridgeEpoch = Header.bridge_epoch;
		Out.InvalidReason = Header.invalid_reason;
		return true;
	}
	for (uint32 Reserved : Header._reserved)
	{
		if (Reserved != 0u)
		{
			return false;
		}
	}
	for (uint32 Reserved : Echo._reserved)
	{
		if (Reserved != 0u)
		{
			return false;
		}
	}
	for (uint32 Index = 0; Index < Header.palette_count; ++Index)
	{
		if (State->palettes[Index].num_colors >
			AC_PALETTE_MAX_COLORS)
		{
			return false;
		}
	}
	for (uint32 Index = 0;
		 Index < Header.palette_shift_count; ++Index)
	{
		if (State->palette_shifts[Index].palette_index >=
			Header.palette_count)
		{
			return false;
		}
	}

	FAcPreWorldCreationStateState Tmp;
	Tmp.bValid = true;
	Tmp.bComplete = true;
	Tmp.bPreviewValid = bPreviewValid;
	Tmp.bBarber = (Header.flags & AC_PREWORLD_CREATION_STATE_BARBER) != 0u;
	Tmp.Flags = Header.flags;
	Tmp.BridgeEpoch = Header.bridge_epoch;
	Tmp.CatalogGeneration =
		static_cast<uint64>(Header.catalog_generation_lo) |
		(static_cast<uint64>(Header.catalog_generation_hi) << 32);
	Tmp.StateGeneration =
		static_cast<uint64>(Header.state_generation_lo) |
		(static_cast<uint64>(Header.state_generation_hi) << 32);
	Tmp.ContentHash =
		static_cast<uint64>(Header.content_hash_lo) |
		(static_cast<uint64>(Header.content_hash_hi) << 32);
	Tmp.TotalAttributeCredits = Header.total_attribute_credits;
	Tmp.RemainingAttributeCredits =
		Header.remaining_attribute_credits;
	Tmp.TotalSkillCredits = Header.total_skill_credits;
	Tmp.RemainingSkillCredits = Header.remaining_skill_credits;
	Tmp.VerificationState = Header.verification_state;
	Tmp.NameEntered = Header.name_entered;
	Tmp.PreviewSetupId = Header.preview_setup_id;
	Tmp.PreviewPartCount = Header.preview_part_count;
	Tmp.InvalidReason = Header.invalid_reason;
	Tmp.Echo = Echo;
	Tmp.PartSwaps.Append(
		State->part_swaps, Header.part_swap_count);
	Tmp.TextureOverrides.Append(
		State->texture_overrides,
		Header.texture_override_count);
	Tmp.PaletteShifts.Append(
		State->palette_shifts, Header.palette_shift_count);
	Tmp.Palettes.Append(
		State->palettes, Header.palette_count);
	Out = MoveTemp(Tmp);
	InOutLastSeq = S0;
	return true;
}

bool FAcBridgeReader::ReadPreWorldOperationResult(
	uint32& InOutLastSeq, FAcPreWorldOperationResultState& Out) const
{
	if (Shared == nullptr)
	{
		return false;
	}
	const AcPreWorldExtension& Extension = Shared->preworld_extension;
	const AcPreWorldExtensionHeader Directory0 = Extension.header;
	if (Directory0.magic != AC_PREWORLD_EXTENSION_MAGIC ||
		Directory0.schema != AC_PREWORLD_EXTENSION_SCHEMA ||
		Directory0.byte_size != sizeof(AcPreWorldExtension) ||
		Directory0.bridge_epoch == 0u)
	{
		return false;
	}
	const AcPreWorldOperationResultControl& SharedControl =
		Extension.result_control;
	const uint32 S0 = SharedControl.seq;
	if (S0 == 0u || (S0 & 1u) != 0u)
	{
		return false;
	}
	FPlatformMisc::MemoryBarrier();
	const AcPreWorldOperationResultControl Control = SharedControl;
	const AcPreWorldOperationResult Result = Extension.result;
	const AcPreWorldCreationResultDetail CreationResult =
		Extension.creation.result;
	FPlatformMisc::MemoryBarrier();
	const uint32 KnownFlags =
		AC_PREWORLD_RESULT_TERMINAL |
		AC_PREWORLD_RESULT_RECONCILED;
	if (SharedControl.seq != S0 || Control.seq != S0 ||
		FMemory::Memcmp(
			&Directory0, &Extension.header,
			sizeof(Directory0)) != 0 ||
		Control.schema != AC_PREWORLD_RESULT_SCHEMA ||
		(Control.flags & AC_PREWORLD_RESULT_TERMINAL) == 0u ||
		(Control.flags & ~KnownFlags) != 0u ||
		Control.bridge_epoch == 0u ||
		Control._reserved[0] != 0u ||
		Control._reserved[1] != 0u ||
		Control._reserved[2] != 0u ||
		Control.result_publish_seq == 0u ||
		Result.published_seq != Control.result_publish_seq ||
		Result.request_seq == 0u ||
		(Result.request_id_lo == 0u && Result.request_id_hi == 0u) ||
		Result.operation < AC_PREWORLD_OPERATION_SELECT ||
		Result.operation > AC_PREWORLD_OPERATION_DELETE ||
		((Result.operation == AC_PREWORLD_OPERATION_SELECT ||
		  Result.operation == AC_PREWORLD_OPERATION_ENTER ||
		  Result.operation == AC_PREWORLD_OPERATION_DELETE) &&
		 Result.target_gid == 0u) ||
		(Result.operation != AC_PREWORLD_OPERATION_SELECT &&
		 Result.operation != AC_PREWORLD_OPERATION_ENTER &&
		 Result.operation != AC_PREWORLD_OPERATION_DELETE &&
		 Result.target_gid != 0u) ||
		Result.terminal_state < AC_PREWORLD_TERMINAL_SUCCEEDED ||
		Result.terminal_state >
			AC_PREWORLD_TERMINAL_CANCELLED_BEFORE_DISPATCH ||
		Result.error_code >
			AC_PREWORLD_ERROR_NAME_CONFIRMATION_MISMATCH ||
		Result.observed_mode > AC_PREWORLD_MODE_IN_WORLD ||
		Result._reserved[0] != 0u ||
		Result._reserved[1] != 0u ||
		Result.published_seq == InOutLastSeq)
	{
		return false;
	}
	const bool bCreationOperation =
		Result.operation >= AC_PREWORLD_OPERATION_BEGIN_CREATE &&
		Result.operation <= AC_PREWORLD_OPERATION_CANCEL_CREATE;
	if (bCreationOperation)
	{
		const uint32 KnownCreationFlags =
			AC_PREWORLD_CREATION_RESULT_VALID |
			AC_PREWORLD_CREATION_RESULT_RETURNED_NAME_VALID |
			AC_PREWORLD_CREATION_RESULT_AUTOMATIC_ENTRY;
		bool bReturnedNameTerminated = false;
		for (SIZE_T Index = 0;
			 Index < sizeof(CreationResult.returned_name);
			 ++Index)
		{
			if (CreationResult.returned_name[Index] == '\0')
			{
				bReturnedNameTerminated = true;
				break;
			}
		}
		if (CreationResult.schema !=
				AC_PREWORLD_CREATION_RESULT_SCHEMA ||
			(CreationResult.flags &
			 AC_PREWORLD_CREATION_RESULT_VALID) == 0u ||
			(CreationResult.flags & ~KnownCreationFlags) != 0u ||
			CreationResult.request_id_lo != Result.request_id_lo ||
			CreationResult.request_id_hi != Result.request_id_hi ||
			CreationResult._reserved[0] != 0u ||
			CreationResult._reserved[1] != 0u ||
			((CreationResult.flags &
			  AC_PREWORLD_CREATION_RESULT_RETURNED_NAME_VALID) != 0u &&
			 !bReturnedNameTerminated))
		{
			return false;
		}
	}
	auto Join64 = [](uint32 Lo, uint32 Hi)
	{
		return static_cast<uint64>(Lo) |
			(static_cast<uint64>(Hi) << 32);
	};
	FAcPreWorldOperationResultState Tmp;
	Tmp.PublishedSeq = Result.published_seq;
	Tmp.RequestSeq = Result.request_seq;
	Tmp.RequestId = Join64(
		Result.request_id_lo, Result.request_id_hi);
	Tmp.Flags = Control.flags;
	Tmp.SubmittedBridgeEpoch = Result.submitted_bridge_epoch;
	Tmp.ObservedGeneration = Join64(
		Result.observed_generation_lo,
		Result.observed_generation_hi);
	Tmp.Operation = Result.operation;
	Tmp.TargetGid = Result.target_gid;
	Tmp.TerminalState = Result.terminal_state;
	Tmp.ErrorCode = Result.error_code;
	Tmp.NativeResult = Result.native_result;
	Tmp.ObservedMode = Result.observed_mode;
	Tmp.ObservedSelectedGid =
		Result.observed_selected_gid;
	if (bCreationOperation)
	{
		Tmp.CreationFlags = CreationResult.flags;
		Tmp.VerificationResponse =
			CreationResult.verification_response;
		Tmp.ResultGid = CreationResult.result_gid;
		if ((CreationResult.flags &
			 AC_PREWORLD_CREATION_RESULT_RETURNED_NAME_VALID) != 0u)
		{
			Tmp.ReturnedName =
				UTF8_TO_TCHAR(CreationResult.returned_name);
		}
	}
	Out = Tmp;
	InOutLastSeq = Result.published_seq;
	return true;
}
