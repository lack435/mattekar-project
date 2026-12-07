#include "AcBridgeReader.h"
#include "AcBridgeReaderHelpers.h"
#include "AcLobbyDomain.h"

#include "HAL/PlatformMisc.h"

void FAcBridgeReader::DrainUiEventsOutOfWorld(uint32& InOutLastSeq) const
{
	// The native session gives nothing outside its own world and restarts its reader there; reading it here would spend
	// an entry's first read, the one that carries the entry's held server text (the MOTD, #5871), before the world frame
	// is ready. The bridge's ring is drained, so a character-select line never reaches the next login's chat.
	if (IsNative())
	{
		return;
	}
	TArray<FAcUiEvent> Discarded;
	uint32 Dropped = 0;
	ReadUiEvents(InOutLastSeq, Discarded, Dropped);
}

uint32 FAcBridgeReader::ReadUiEvents(uint32& InOutLastSeq, TArray<FAcUiEvent>& OutEvents,
	uint32& OutDropped) const
{
	OutDropped = 0;
	if (IsNative())
	{
		return ReadNativeUiEvents(InOutLastSeq, OutEvents, OutDropped);
	}
	if (Shared == nullptr)
	{
		return 0;
	}
	const AcUiEvents& Ring = Shared->ui_events;
	const uint32 Seq = Ring.seq; // writer bumps AFTER storing the slot (release on x86)
	if (InOutLastSeq == ~0u)
	{
		InOutLastSeq = Seq; // baseline on first read; don't replay a stale ring
		return 0;
	}
	if (Seq == InOutLastSeq)
	{
		return 0;
	}
	FPlatformMisc::MemoryBarrier(); // acquire: read slots only after the seq load
	uint32 First = InOutLastSeq;
	const uint32 Pending = Seq - First; // monotonic cursor; wraps correctly in uint32
	if (Pending > AC_BRIDGE_MAX_UI_EVENTS)
	{
		OutDropped = Pending - AC_BRIDGE_MAX_UI_EVENTS;
		First = Seq - AC_BRIDGE_MAX_UI_EVENTS; // oldest slot still valid
	}
	uint32 Emitted = 0;
	for (uint32 I = First; I != Seq; ++I)
	{
		const int32 NextOut = OutEvents.Num();
		const AcUiEvent& Ev = Ring.events[I % AC_BRIDGE_MAX_UI_EVENTS];
		if (Ev.type == AC_UI_EVENT_COMBAT)
		{
			FAcUiEvent& OutEvent = OutEvents.AddDefaulted_GetRef();
			OutEvent.Kind = EAcUiEventKind::Combat;
			FAcUiCombatEvent& C = OutEvent.Combat;
			C.bOutgoing = (Ev.flags & AC_UI_COMBAT_OUTGOING) != 0u;
			C.bCritical = (Ev.flags & AC_UI_COMBAT_CRITICAL) != 0u;
			C.bEvasion = (Ev.flags & AC_UI_COMBAT_EVASION) != 0u;
			C.bText = (Ev.flags & AC_UI_COMBAT_TEXT) != 0u;
			C.OtherIid = Ev.u.combat.other_iid;
			C.DamageType = Ev.u.combat.damage_type;
			C.Amount = Ev.u.combat.amount;
			C.HealthFraction = Ev.u.combat.health_fraction;
			C.HitPart = Ev.u.combat.hit_part;
			C.AttackConditions = Ev.u.combat.attack_conditions & AC_UI_COMBAT_CONDITION_MASK;
			C.Name = AcCopyInlineName(Ev.u.combat.name, AC_UI_NAME_MAX);
			if (C.bText)
			{
				C.Text = AcCopyInlineName(Ev.u.combat.text, AC_UI_COMBAT_TEXT_MAX);
			}
			// v126 (#2376): a magic drain says which vital it came out of.
			C.Vital = (Ev.flags & AC_UI_COMBAT_STAMINA) != 0u ? AC_UI_VITAL_STAMINA
				: (Ev.flags & AC_UI_COMBAT_MANA) != 0u ? AC_UI_VITAL_MANA : AC_UI_VITAL_HEALTH;
			++Emitted;
		}
		else if (Ev.type == AC_UI_EVENT_APPRAISAL)
		{
			FAcUiEvent& OutEvent = OutEvents.AddDefaulted_GetRef();
			OutEvent.Kind = EAcUiEventKind::Appraisal;
			FAcUiAppraisalEvent& A = OutEvent.Appraisal;
			A.Iid = Ev.u.appraisal.iid;
			A.Flags = Ev.u.appraisal.flags;
			A.ItemType = Ev.u.appraisal.item_type;
			A.Value = Ev.u.appraisal.value;
			A.Encumbrance = Ev.u.appraisal.encumbrance;
			A.Workmanship = Ev.u.appraisal.workmanship;
			A.ArmorLevel = Ev.u.appraisal.armor_level;
			A.DamageType = Ev.u.appraisal.damage_type;
			A.WeaponSkill = Ev.u.appraisal.weapon_skill;
			A.WeaponDamage = Ev.u.appraisal.weapon_damage;
			A.WeaponTime = Ev.u.appraisal.weapon_time;
			A.DamageVariance = Ev.u.appraisal.damage_variance;
			A.DamageMod = Ev.u.appraisal.damage_mod;
			A.WeaponOffense = Ev.u.appraisal.weapon_offense;
			A.WeaponDefense = Ev.u.appraisal.weapon_defense;
			A.CreatureHealth = Ev.u.appraisal.creature_health;
			A.CreatureHealthMax = Ev.u.appraisal.creature_health_max;
			A.CreatureStamina = Ev.u.appraisal.creature_stamina;
			A.CreatureStaminaMax = Ev.u.appraisal.creature_stamina_max;
			A.CreatureMana = Ev.u.appraisal.creature_mana;
			A.CreatureManaMax = Ev.u.appraisal.creature_mana_max;
			A.CreatureStrength = Ev.u.appraisal.creature_strength;
			A.CreatureEndurance = Ev.u.appraisal.creature_endurance;
			A.CreatureCoordination = Ev.u.appraisal.creature_coordination;
			A.CreatureQuickness = Ev.u.appraisal.creature_quickness;
			A.CreatureFocus = Ev.u.appraisal.creature_focus;
			A.CreatureSelf = Ev.u.appraisal.creature_self;
			A.CreatureLevel = Ev.u.appraisal.creature_level;
			FMemory::Memcpy(A.ArmorMods, Ev.u.appraisal.armor_mods, sizeof(A.ArmorMods));
			A.Name = AcCopyInlineName(Ev.u.appraisal.name, AC_UI_APPRAISAL_NAME_MAX);
			if ((Ev.u.appraisal.flags & AC_APPRAISAL_HAS_EXAMINE_TEXT) != 0u)
			{
				AcDecodeExamineText(Ev.u.appraisal.examine_text, Ev.u.appraisal.examine_bytes,
					Ev.u.appraisal.examine_count, A.Examine);
			}
			++Emitted;
		}
		else if (Ev.type == AC_UI_EVENT_CHAT)
		{
			FAcUiEvent& OutEvent = OutEvents.AddDefaulted_GetRef();
			OutEvent.Kind = EAcUiEventKind::Chat;
			FAcUiChatEvent& C = OutEvent.Chat;
			C.bDirect = (Ev.flags & AC_UI_CHAT_DIRECT) != 0u;
			C.bSecret = (Ev.flags & AC_UI_CHAT_SECRET) != 0u;
			C.SenderIid = Ev.u.chat.sender_iid;
			C.TargetIid = Ev.u.chat.target_iid;
			C.ChatType = Ev.u.chat.chat_type;
			C.SecretFlags = Ev.u.chat.secret_flags;
			C.SenderName = AcCopyInlineName(Ev.u.chat.sender_name, AC_UI_CHAT_NAME_MAX);
			C.Text = AcCopyInlineName(Ev.u.chat.text, AC_UI_CHAT_TEXT_MAX);
			++Emitted;
		}
		else if (Ev.type == AC_UI_EVENT_SYSTEM_TEXT)
		{
			FAcUiEvent& OutEvent = OutEvents.AddDefaulted_GetRef();
			OutEvent.Kind = EAcUiEventKind::SystemText;
			FAcUiSystemTextEvent& S = OutEvent.SystemText;
			S.ChatType = Ev.u.system_text.chat_type;
			S.bScreen = (Ev.flags & AC_UI_SYSTEM_TEXT_SCREEN) != 0u;
			S.Text = AcCopyInlineName(Ev.u.system_text.text, AC_UI_SYSTEM_TEXT_MAX);
			// v118: a room line's speaker, its byte span as the FString's characters. A centre-screen line
			// never carries one; a span that does not land on the text is dropped.
			if ((Ev.flags & AC_UI_SYSTEM_TEXT_SPEAKER) != 0u && !S.bScreen)
			{
				int32 SpeakerStart = 0;
				int32 SpeakerLength = 0;
				const FString SpeakerName = AcCopyInlineName(Ev.u.system_text.speaker_name, AC_UI_CHAT_NAME_MAX);
				if (!SpeakerName.IsEmpty() && AcUtf8SpanToTchar(Ev.u.system_text.text, AC_UI_SYSTEM_TEXT_MAX,
					Ev.u.system_text.speaker_offset, Ev.u.system_text.speaker_length, SpeakerStart, SpeakerLength))
				{
					S.SpeakerStart = SpeakerStart;
					S.SpeakerLength = SpeakerLength;
					S.SpeakerIid = Ev.u.system_text.speaker_iid;
					S.SpeakerName = SpeakerName;
				}
			}
			++Emitted;
		}
		else if (Ev.type == AC_UI_EVENT_VITAL_CHANGE)
		{
			// v126 (#2341 S3): a heal, restore or periodic tick.
			FAcUiEvent& OutEvent = OutEvents.AddDefaulted_GetRef();
			OutEvent.Kind = EAcUiEventKind::VitalChange;
			FAcUiVitalChangeEvent& V = OutEvent.VitalChange;
			V.Vital = Ev.u.vital_change.vital;
			V.Amount = Ev.u.vital_change.amount;
			V.bOutgoing = (Ev.flags & AC_UI_VITAL_CHANGE_OUTGOING) != 0u;
			V.bRestore = (Ev.flags & AC_UI_VITAL_CHANGE_RESTORE) != 0u;
			V.bPeriodic = (Ev.flags & AC_UI_VITAL_CHANGE_PERIODIC) != 0u;
			V.bCritical = (Ev.flags & AC_UI_VITAL_CHANGE_CRITICAL) != 0u;
			V.Name = AcCopyInlineName(Ev.u.vital_change.name, AC_UI_NAME_MAX);
			++Emitted;
		}
		// unknown future types: skipped (forward-compatible)
		if (OutEvents.Num() > NextOut)
		{
			OutEvents[NextOut].RetailSequence = I;
		}
	}
	InOutLastSeq = Seq;
	return Emitted;
}

uint32 FAcBridgeReader::ReadScriptEvents(uint32& InOutLastSeq, TArray<AcScriptEvent>& Out,
	FScriptEventReadResult& OutResult) const
{
	OutResult = FScriptEventReadResult{};
	OutResult.SequenceBefore = InOutLastSeq;
	if (IsNative())
	{
		// #5818: the native session keeps the same ring; read a copy of it the same way.
		AcScriptEvents Ring{};
		return NativeLobby->CopyNativeScriptEvents(Ring) ? CopyScriptEvents(Ring, InOutLastSeq, Out, OutResult) : 0;
	}
	if (Shared == nullptr)
	{
		return 0;
	}
	return CopyScriptEvents(Shared->script_events, InOutLastSeq, Out, OutResult);
}

uint32 FAcBridgeReader::CopyScriptEvents(const AcScriptEvents& Ring, uint32& InOutLastSeq, TArray<AcScriptEvent>& Out,
	FScriptEventReadResult& OutResult)
{
	OutResult = FScriptEventReadResult{};
	OutResult.SequenceBefore = InOutLastSeq;
	const uint32 Seq = Ring.seq; // writer bumps AFTER storing the slot (release on x86)
	OutResult.SequenceAfter = Seq;
	if (InOutLastSeq == ~0u)
	{
		InOutLastSeq = Seq; // baseline on first read; don't replay a stale ring
		OutResult.bDiscontinuity = true;
		return 0;
	}
	if (Seq == InOutLastSeq)
	{
		return 0;
	}
	const bool bBackward = Seq < InOutLastSeq;
	OutResult.bValidWrap = bBackward &&
		InOutLastSeq >= MAX_uint32 - AC_BRIDGE_MAX_SCRIPT_EVENTS &&
		Seq <= AC_BRIDGE_MAX_SCRIPT_EVENTS;
	if (bBackward && !OutResult.bValidWrap)
	{
		InOutLastSeq = Seq;
		OutResult.bDiscontinuity = true;
		return 0;
	}
	FPlatformMisc::MemoryBarrier(); // acquire: read slots only after the seq load
	uint32 First = InOutLastSeq;
	const uint32 Pending = Seq - First;
	if (Pending > AC_BRIDGE_MAX_SCRIPT_EVENTS)
	{
		OutResult.Dropped = Pending;
		OutResult.bDiscontinuity = true;
		InOutLastSeq = Seq;
		return 0;
	}
	uint32 Read = 0;
	for (uint32 I = First; I != Seq; ++I, ++Read)
	{
		Out.Add(Ring.events[I % AC_BRIDGE_MAX_SCRIPT_EVENTS]);
	}
	InOutLastSeq = Seq;
	return Read;
}

uint32 FAcBridgeReader::ReadScriptTypeEvents(uint32& InOutLastSeq, TArray<AcScriptTypeEvent>& Out,
	uint32& OutDropped) const
{
	OutDropped = 0;
	if (IsNative())
	{
		AcScriptTypeEvents Ring{};
		return NativeLobby->CopyNativeScriptTypeEvents(Ring) ? CopyScriptTypeEvents(Ring, InOutLastSeq, Out, OutDropped)
			: 0;
	}
	if (Shared == nullptr)
	{
		return 0;
	}
	return CopyScriptTypeEvents(Shared->script_type_events, InOutLastSeq, Out, OutDropped);
}

uint32 FAcBridgeReader::CopyScriptTypeEvents(const AcScriptTypeEvents& Ring, uint32& InOutLastSeq,
	TArray<AcScriptTypeEvent>& Out, uint32& OutDropped)
{
	OutDropped = 0;
	const volatile uint32& SeqWord = Ring.seq;
	const uint32 Seq = SeqWord; // the writer bumps AFTER storing the slot
	if (InOutLastSeq == ~0u)
	{
		InOutLastSeq = Seq; // baseline: never replay what played before this reader
		return 0;
	}
	if (Seq == InOutLastSeq)
	{
		return 0;
	}
	const uint32 Pending = Seq - InOutLastSeq; // unsigned: a valid 32-bit wrap stays small
	if (Pending > AC_BRIDGE_MAX_SCRIPT_TYPE_EVENTS)
	{
		// Lapped, or a backward seq (the bridge reloaded): what was missed is gone.
		OutDropped = Seq > InOutLastSeq ? Pending : 0u;
		InOutLastSeq = Seq;
		return 0;
	}
	FPlatformMisc::MemoryBarrier(); // acquire: read slots only after the seq load
	const int32 FirstOut = Out.Num();
	for (uint32 Ordinal = InOutLastSeq; Ordinal != Seq; ++Ordinal)
	{
		Out.Add(Ring.events[Ordinal % AC_BRIDGE_MAX_SCRIPT_TYPE_EVENTS]);
	}
	FPlatformMisc::MemoryBarrier();
	// The writer may have stored past the ring while we copied: a slot whose ordinal is MAX or more behind the
	// seq now may hold a newer event, so it is dropped rather than delivered mixed.
	const uint32 SeqAfter = SeqWord;
	uint32 Torn = 0;
	for (uint32 Ordinal = InOutLastSeq; Ordinal != Seq; ++Ordinal)
	{
		if (SeqAfter - Ordinal >= AC_BRIDGE_MAX_SCRIPT_TYPE_EVENTS)
		{
			++Torn;
		}
	}
	if (Torn > 0u)
	{
		Out.RemoveAt(FirstOut, static_cast<int32>(Torn));
		OutDropped = Torn;
	}
	InOutLastSeq = Seq;
	return static_cast<uint32>(Out.Num() - FirstOut);
}

bool FAcBridgeReader::ReadAudioControl(FAcAudioControlState& Out) const
{
	Out = FAcAudioControlState();
	if (Shared == nullptr)
	{
		return false;
	}
	const AcAudioControl& Ctl = Shared->audio_control;
	// Seqlock snapshot: retry until we read across a stable EVEN write_seq. No dirty check --
	// the audio domain needs the CURRENT control every tick. Bounded retries: the two internal
	// writers (render tick + stall watchdog) are serialized bridge-side, so churn is brief.
	for (int Attempt = 0; Attempt < 8; ++Attempt)
	{
		const uint32 S0 = Ctl.write_seq;
		if ((S0 & 1u) != 0u)
		{
			continue; // writer mid-update
		}
		FPlatformMisc::MemoryBarrier(); // acquire: read fields only after the seq load
		FAcAudioControlState Tmp;
		Tmp.Epoch              = Ctl.epoch;
		Tmp.Generation         = Ctl.generation;
		Tmp.AckedModeGen       = Ctl.acked_mode_gen;
		Tmp.AckedMode          = Ctl.acked_mode;
		Tmp.Flags              = Ctl.flags;
		Tmp.FaultCode          = Ctl.fault_code;
		Tmp.SuppressCutoverSeq = Ctl.suppress_cutover_seq;
		FPlatformMisc::MemoryBarrier(); // finish the copy before re-checking seq
		if (Ctl.write_seq == S0)
		{
			Tmp.bValid = true;
			Out = Tmp;
			return true;
		}
	}
	return false; // writer churned across every retry (Out stays invalid) -- retry next tick
}

uint32 FAcBridgeReader::ReadSoundEvents(uint32& InOutLastSeq, uint32& InOutEpoch,
	TArray<AcSoundEvent>& Out, FAcSoundRingStats& OutStats) const
{
	OutStats = FAcSoundRingStats();
	if (IsNative())
	{
		// #5819: the native session keeps the same ring, with its own epoch; read an atomic copy of it the same way.
		// Out of world there is no ring: hold the cursor, as a disconnected bridge does.
		TUniquePtr<AcSoundEvents> Ring = MakeUnique<AcSoundEvents>();
		if (!NativeLobby->CopyNativeSoundEvents(*Ring))
		{
			return 0;
		}
		const int32 First = Out.Num();
		const uint32 Read = ReadSoundRing(*Ring, InOutLastSeq, InOutEpoch, Out, OutStats, true);
		// Give each event the native frame whose copy of the session's state first held it, as the bridge stamps its
		// own with the client's frame, for the audio domain's age and presentation-boundary checks.
		for (int32 Index = First; Index < Out.Num(); ++Index)
		{
			const uint32 Ordinal = OutStats.FirstOrdinal + static_cast<uint32>(Index - First);
			Out[Index].frame_index = FindNativeFrameAt(NativeFrameCopies, bNativeFrameCopiesTruncated, Ordinal);
		}
		return Read;
	}
	if (Shared == nullptr)
	{
		return 0;
	}
	return ReadSoundRing(Shared->sound_events, InOutLastSeq, InOutEpoch, Out, OutStats, false);
}

uint64 FAcBridgeReader::FindNativeFrameAt(const TArray<FNativeFrameCopy>& Copies, bool bTruncated, uint32 Ordinal)
{
	if (Copies.IsEmpty())
	{
		return 0;
	}
	for (int32 Index = 0; Index < Copies.Num(); ++Index)
	{
		// Sequences are ordinals in the session's ring: compare by the wrapping difference.
		if (static_cast<int32>(Copies[Index].SoundSequence - Ordinal) > 0)
		{
			const uint64 FrameIndex = Copies[Index].FrameIndex;
			return Index == 0 && bTruncated && FrameIndex > 1 ? FrameIndex - 1 : FrameIndex;
		}
	}
	return Copies.Last().FrameIndex + 1;
}

uint32 FAcBridgeReader::ReadSoundRing(const AcSoundEvents& Ring, uint32& InOutLastSeq, uint32& InOutEpoch,
	TArray<AcSoundEvent>& Out, FAcSoundRingStats& OutStats, bool bAtomicCopy)
{
	// An atomic copy (the native session's ring, copied under its lock) has no writer to race: a new epoch is a new
	// session whose ring is read from its start, the whole ring is readable, and the post-copy checks are moot.
	// --- v62 epoch guard (AcSoundEvents carries an epoch; script events do not) ---
	const uint32 Epoch0 = Ring.epoch;
	FPlatformMisc::MemoryBarrier(); // acquire epoch before seq/events
	if (Epoch0 == 0u)
	{
		// Reset in progress: seq/events cannot be trusted. Force a re-baseline once a
		// valid (nonzero) epoch is published.
		InOutEpoch = 0u;
		InOutLastSeq = ~0u;
		return 0;
	}
	if (Epoch0 != InOutEpoch)
	{
		// A new install epoch (bridge (re)load): re-baseline to the current seq so the
		// prior epoch's ring is never replayed. Verify the epoch is stable across the read.
		const uint32 SeqNow = Ring.seq;
		FPlatformMisc::MemoryBarrier();
		if (Ring.epoch != Epoch0)
		{
			return 0; // torn across the reset; the next tick retries
		}
		InOutEpoch = Epoch0;
		InOutLastSeq = bAtomicCopy ? 0u : SeqNow;
		return 0;
	}

	const uint32 Seq = Ring.seq; // writer bumps AFTER storing the slot (release on x86)
	// RE-VALIDATE the epoch AFTER the seq read (rv-19824-13). The bridge resets epoch (to 0) then
	// seq during a reload, so if a reload landed between the epoch check above and this seq read,
	// Seq would be a NEW-epoch (reset) value paired with the OLD-epoch InOutLastSeq -- every ordinal
	// subtraction below (Pending, the copy bounds, SeqAfter-First) would then underflow. Epochs are
	// monotonic and never reused, so "epoch still == Epoch0 here" proves Seq is an Epoch0 value.
	FPlatformMisc::MemoryBarrier();
	if (Ring.epoch != Epoch0)
	{
		// A reload landed mid-read: don't derive anything from this cross-epoch Seq. Re-baseline.
		InOutEpoch = Ring.epoch;
		InOutLastSeq = ~0u;
		return 0;
	}
	// Producer cumulative per-epoch counters, captured coherently under the stable epoch. The
	// consumer tracks their deltas; a slightly-stale read only defers a delta by one tick.
	OutStats.Epoch = Epoch0;
	OutStats.RingDropped = Ring.dropped;
	OutStats.RingBackstop = Ring.backstop_count;
	OutStats.RingNested = Ring.nested_count;
	OutStats.bValid = true;
	if (InOutLastSeq == ~0u)
	{
		InOutLastSeq = bAtomicCopy ? 0u : Seq; // baseline on the first read of this epoch; don't replay a stale ring
		return 0;
	}
	if (Seq == InOutLastSeq)
	{
		return 0;
	}
	FPlatformMisc::MemoryBarrier(); // acquire: read slots only after the seq load
	uint32 First = InOutLastSeq;
	const uint32 Pending = Seq - First; // monotonic cursor; wraps correctly in uint32
	// Leave a 1-slot safety margin from the producer's write head: the producer stores a slot
	// BEFORE it bumps seq, so ordinal (Seq - MAX) is already under overwrite once seq == Seq.
	// Reading a FULL window [Seq-MAX, Seq) would race that oldest slot even before the copy, and
	// the post-copy seq re-read cannot see it (seq not yet bumped). So resync at Pending >= MAX to
	// the newest MAX-1 slots and count the skipped ordinals as reader loss (rv-19824-12 finding 4). An atomic copy
	// has no write head, so all MAX slots are readable.
	const uint32 Safe = bAtomicCopy ? AC_BRIDGE_MAX_SOUND_EVENTS : AC_BRIDGE_MAX_SOUND_EVENTS - 1u;
	if (Pending > Safe)
	{
		OutStats.ReaderDropped = Pending - Safe; // the newest Safe slots are guaranteed not under overwrite
		First = Seq - Safe;
	}
	OutStats.FirstOrdinal = First;
	const int32 StartIdx = Out.Num();
	uint32 Read = 0;
	for (uint32 I = First; I != Seq; ++I, ++Read)
	{
		Out.Add(Ring.events[I % AC_BRIDGE_MAX_SOUND_EVENTS]);
	}
	if (bAtomicCopy)
	{
		InOutLastSeq = Seq;
		return Read;
	}

	// --- zero-loss-detectable copy (ADR 0025 P3 principle 7) ---
	// Re-read seq FIRST, then barrier, then read + validate epoch -- the SAME safe ordering the
	// pre-copy guard uses (rv-19824-14). Reading epoch before seq would let a reload land between
	// them: epoch still Epoch0 but seq already the new-epoch reset 0, so SeqAfter - First would
	// underflow. With seq read first, "epoch still == Epoch0" proves SeqAfter is an Epoch0 value.
	FPlatformMisc::MemoryBarrier();
	const uint32 SeqAfter = Ring.seq;
	FPlatformMisc::MemoryBarrier();
	const uint32 EpochAfter = Ring.epoch;
	if (EpochAfter != Epoch0)
	{
		// A reload landed DURING the copy: the new-epoch seq is not comparable to our Epoch0
		// ordinals. Discard the copied span and force a full re-baseline; count only the KNOWN
		// copied span as reader loss (never a cross-epoch subtraction).
		Out.SetNum(StartIdx);
		OutStats.ReaderDropped += Read;
		OutStats.FirstOrdinal = 0;
		InOutEpoch = EpochAfter;
		InOutLastSeq = ~0u;
		return 0;
	}
	// SeqAfter was read while the epoch was still Epoch0 (verified above) -> subtraction is safe.
	if ((SeqAfter - First) >= AC_BRIDGE_MAX_SOUND_EVENTS)
	{
		// Same epoch, producer lapped the oldest slot we copied (>= closes the store-before-bump
		// window): DISCARD the span, count the whole discarded [First,Seq) + skipped [Seq,SeqAfter)
		// range as loss (rv-19824-12 finding 5), and resync past the churn.
		Out.SetNum(StartIdx);
		OutStats.ReaderDropped += (SeqAfter - First);
		OutStats.FirstOrdinal = 0;
		InOutLastSeq = SeqAfter;
		return 0;
	}

	InOutLastSeq = Seq;
	return Read;
}
