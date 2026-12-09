#include "AcNativeSessionWorker.h"

#include "AcCore/AcCombatGameplay.h"
#include "AcCore/AcMagicCombatEvents.h"
#include "AcCore/AcSelectionCycle.h"
#include "AcNativeCasting.h"
#include "AcNativeCombat.h"
#include "AcNativeGameplay.h"
#include "HAL/PlatformTime.h"
#include "HAL/UnrealMemory.h"
#include "Misc/ScopeLock.h"

EAcNativeGameplayResult FAcNativeSessionWorker::RequestCombat(const FAcNativeCombatInput& Input)
{
	FScopeLock Lock(&UpdateMutex);
	if (bCloseRequested.load() || Update.Phase != EAcNativeSessionPhase::InWorld)
	{
		return EAcNativeGameplayResult::Unavailable;
	}
	FAcNativeCombatInput Command = Input;
	if (Command.Kind == EAcNativeCombatInputKind::Press &&
		AcCore::GetPlayerCombatMode(WorldState) == AcCore::ECombatMode::NonCombat &&
		GetPhysicalAttackBindingModeLocked(AcCore::ECombatMode::NonCombat) != AcCore::ECombatMode::Unknown)
	{
		Command.StanceAttackPressedAt = FPlatformTime::Seconds();
	}
	return GameplayCommands.Enqueue(Command);
}

AcCore::ECombatMode FAcNativeSessionWorker::GetPhysicalAttackBindingModeLocked(AcCore::ECombatMode Mode) const
{
	using AcCore::ECombatMode;
	if (Mode == ECombatMode::NonCombat)
	{
		// Key presses can follow the toggle before this worker has taken it from the queue.
		Mode = PublishedRequestedCombatMode;
		if (Mode == ECombatMode::Unknown && GameplayCommands.HasCombatToggle())
		{
			Mode = AcCore::GetDefaultCombatMode(WorldState);
		}
	}
	return Mode == ECombatMode::Melee || Mode == ECombatMode::Missile ? Mode : ECombatMode::Unknown;
}

uint32 FAcNativeSessionWorker::ReadPhysicalAttackBindingMode() const
{
	FScopeLock Lock(&UpdateMutex);
	return static_cast<uint32>(GetPhysicalAttackBindingModeLocked(AcCore::GetPlayerCombatMode(WorldState)));
}

uint32 FAcNativeSessionWorker::ReadRequestedCombatMode() const
{
	using AcCore::ECombatMode;
	FScopeLock Lock(&UpdateMutex);
	if (PublishedRequestedCombatMode != ECombatMode::Unknown)
	{
		return static_cast<uint32>(PublishedRequestedCombatMode);
	}
	// A toggle the worker has not taken from the queue yet is on its way too: to the default stance from peace, else
	// to peace (FAcNativeCombat::ApplyInput's Toggle).
	if (GameplayCommands.HasCombatToggle())
	{
		const ECombatMode Mode = AcCore::GetPlayerCombatMode(WorldState);
		return static_cast<uint32>(Mode == ECombatMode::NonCombat ? AcCore::GetDefaultCombatMode(WorldState)
			: ECombatMode::NonCombat);
	}
	return 0u;
}

EAcNativeGameplayResult FAcNativeSessionWorker::RequestSpellCast(uint32 SpellId)
{
	FScopeLock Lock(&UpdateMutex);
	if (bCloseRequested.load() || bCharacterLogoffRequested.load() || Update.Phase != EAcNativeSessionPhase::InWorld)
	{
		return EAcNativeGameplayResult::Unavailable;
	}
	return GameplayCommands.Enqueue(FAcNativeCastCommand{SpellId});
}

AcDecal::EResult FAcNativeSessionWorker::SendSpellCast(uint32 SpellId, uint32 Selection, uint64 DecalTicket)
{
	if (!bSpellDatReady)
	{
		PostGameplayNotice(TEXT("The installed spell tables are unavailable."));
		return AcDecal::EResult::Unavailable;
	}
	const AcCore::FSpellCastDecision Cast = AcCore::PlanKnownSpellCast(SpellDat, WorldState,
		SpellId, Selection, AccountBytes);
	if (const TCHAR* Refusal = AcNativeCastRefusal(Cast.Outcome))
	{
		PostGameplayNotice(Refusal);
		return AcDecal::EResult::Refused;
	}
	if (Decal)
	{
		// ACE uses the same uncorrelated UseDone event for spells and item use.
		FScopeLock Lock(&UpdateMutex);
		if (bInventoryQueued || bUseDoneUncertain)
		{
			return AcDecal::EResult::Busy;
		}
		bInventoryQueued = true;
		DecalSpellTicket = DecalTicket;
		SpellDeadline = FPlatformTime::Seconds() + InventoryResponseSeconds;
	}
	const uint32 Sequence = LastActionSequence.load() + 1u;
	std::vector<uint8> Bytes = Cast.Outcome == AcCore::ESpellCastOutcome::SendTargeted
		? AcCore::EncodeCastTargetedSpell(Sequence, Cast.TargetId, SpellId)
		: AcCore::EncodeCastUntargetedSpell(Sequence, SpellId);
	if (SendGameAction(Sequence, std::move(Bytes)))
	{
		if (Cast.bShowCastingNotice)
		{
			const auto Spell = SpellDat.Spells.find(SpellId);
			if (Spell != SpellDat.Spells.end())
			{
				const FString Name = AcDecodeNativeCombatNarrowText(Spell->second.Name);
				PostGameplayNotice(*FString::Printf(TEXT("Casting %s"), *Name));
			}
		}
		return AcDecal::EResult::Succeeded;
	}
	if (SpellDeadline)
	{
		FinishSpellCast(AcDecal::EResult::Unavailable);
	}
	return AcDecal::EResult::Unavailable;
}

void FAcNativeSessionWorker::ObserveCombatAutoTargetLocked(const AcCore::FInboundMessage& Message, double Now)
{
	const auto* Event = std::get_if<AcCore::FMagicCombatEvent>(&Message.Payload);
	using AcCore::EMagicCombatEventType;
	if (!Event || (Event->Envelope && Event->Envelope->ObjectId != PlayerId))
	{
		return;
	}
	if (Event->Type == EMagicCombatEventType::DefenderNotification ||
		Event->Type == EMagicCombatEventType::EvasionDefenderNotification)
	{
		LastDefendedAttackTime = Now;
		bCombatAutoTargetPending |= SelectedObjectId == 0;
	}
	else if (Event->Type == EMagicCombatEventType::PlayerDeath)
	{
		LastDefendedAttackTime.Reset();
		bCombatAutoTargetPending = false;
	}
}

void FAcNativeSessionWorker::PumpCombatAutoTargetLocked(double Now, bool bInPortal)
{
	if (bInPortal)
	{
		return;
	}
	using AcCore::ECombatMode;
	const ECombatMode Mode = AcCore::GetPlayerCombatMode(WorldState);
	const bool bModeChanged = Mode != AutoTargetMode;
	AutoTargetMode = Mode;
	const bool bSelectionTrigger = bCombatAutoTargetPending && !SelectedObjectId;
	bCombatAutoTargetPending = false;
	if ((!bModeChanged && !bSelectionTrigger) || (Mode != ECombatMode::Melee && Mode != ECombatMode::Missile))
	{
		return;
	}
	if (bModeChanged)
	{
		const uint32 AttackTarget = AcCore::ResolveCombatTarget(WorldState, SelectedObjectId);
		if (SelectedObjectId != PlayerId)
		{
			ChangeSelectionLocked(AttackTarget);
		}
		if (AttackTarget)
		{
			return;
		}
	}
	if (!IsPlayerOptionEnabled(AC_PLAYER_OPTION_AUTO_TARGET))
	{
		return;
	}
	AcCore::FSelectionKeyContext Context;
	Context.Player = PlayerMovement.GetSnapshot().Position;
	if (!Context.Player.CellId)
	{
		const auto& Objects = WorldState.GetObjects();
		if (const auto Player = Objects.find(PlayerId); Player != Objects.end())
		{
			Context.Player = Player->second.Description.Physics.Position;
		}
	}
	constexpr double RecentAttackerSeconds = 15.0;
	const bool bRecentAttack = LastDefendedAttackTime.IsSet() &&
		Now - LastDefendedAttackTime.GetValue() < RecentAttackerSeconds;
	if (const std::optional<uint32> Target = AcCore::FindCombatAutoTarget(WorldState, Context, bRecentAttack))
	{
		ChangeSelectionLocked(*Target);
	}
}

void FAcNativeSessionWorker::PumpCombat(double Now)
{
	uint32 Selection = 0;
	{
		FScopeLock Lock(&UpdateMutex);
		Selection = SelectedObjectId;
	}
	const uint32 Sequence = LastActionSequence.load() + 1u;
	const uint64 PlayerOptionBits = PlayerState ? AcCore::GetPlayerOptionBits(PlayerState->GetOptions()) : 0;
	FAcNativeCombatStep Step = Combat.Advance(WorldState, PlayerMovement.GetCombatMotion(WorldState),
		Selection, PlayerOptionBits, Sequence, Now);
	PostGameplayNotice(Step.Notice);
	const bool bSent = !Step.Bytes.empty() && !bCloseRequested.load() && Send(GameQueue, std::move(Step.Bytes));
	if (bSent)
	{
		LastActionSequence.store(Sequence);
		if (Step.SentMode != AcCore::ECombatMode::Unknown)
		{
			FScopeLock Lock(&UpdateMutex);
			AcCore::SetSentPlayerCombatMode(WorldState, Step.SentMode);
		}
	}
	const AcCore::ECombatMode Mode = AcCore::GetPlayerCombatMode(WorldState);
	const AcCombatBar Bar = Combat.MakeBar(Mode, Now, PlayerOptionBits, PlayerMovement.GetJumpCharge(Now));
	FScopeLock Lock(&UpdateMutex);
	if (bSent && Step.Attack.TargetId)
	{
		PublishedCombatSnapshot.LastAttack = Step.Attack;
	}
	PublishedCombatSnapshot.bAttackInProgress = Combat.IsAttacking();
	PublishedCombatSnapshot.bAwaitingAttackReply = Combat.IsAwaitingAttackReply();
	PublishedRequestedCombatMode = Combat.GetRequestedMode();
	if (PublishedCombatMode != static_cast<uint32>(Mode) ||
		FMemory::Memcmp(&PublishedCombatBar, &Bar, sizeof(Bar)) != 0)
	{
		PublishedCombatMode = static_cast<uint32>(Mode);
		PublishedCombatBar = Bar;
		ObserveSpellEndowment();
		++CombatRevision;
	}
}

bool FAcNativeSessionWorker::CopyCombatSnapshot(uint32 ExpectedPlayer, FAcNativeCombatSnapshot& Out) const
{
	FScopeLock Lock(&UpdateMutex);
	if (!ExpectedPlayer || Update.Phase != EAcNativeSessionPhase::InWorld || MovementSnapshot.ObjectId != ExpectedPlayer)
	{
		return false;
	}
	Out = PublishedCombatSnapshot;
	Out.MoveToTarget = MovementSnapshot.MoveToTarget;
	Out.bMoveToActive = MovementSnapshot.bMoveToActive;
	Out.bServerControlled = MovementSnapshot.bServerControlled;
	return true;
}
