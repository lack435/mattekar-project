#include "AcNativeSessionWorker.h"

#include "AcCore/AcCreateObject.h"

static constexpr int32 MaximumSoundScriptsPerOwner = 256;
static constexpr int32 MaximumSoundScriptStepsPerUpdate = 256;
static constexpr float ImmediateSoundScriptPause = 0.0002f;

static bool IsPlacedSoundScriptOwner(const AcCore::FShadowState& World, const AcCore::FCreateObject& Owner)
{
	const auto Item = World.GetItems().find(Owner.ObjectId);
	return Owner.Physics.Position.CellId && !Owner.Physics.Parent.ObjectId &&
		(Item == World.GetItems().end() || !Item->second.ParentId);
}

const AcCore::FDatSoundScript& FAcNativeSessionWorker::LoadScriptSoundProgram(uint32 ScriptId)
{
	if (const AcCore::FDatSoundScript* Program = ScriptSoundPrograms.Find(ScriptId))
	{
		return *Program;
	}
	AcCore::FDatSoundScript Program;
	if (PlayerMovement.LoadScriptSounds(ScriptId, Program))
	{
		return ScriptSoundPrograms.Add(ScriptId, MoveTemp(Program));
	}
	static const AcCore::FDatSoundScript Empty{};
	return Empty;
}

bool FAcNativeSessionWorker::DoesScriptPlaySound(uint32 ScriptId)
{
	if (const bool* bAudible = AudibleScriptRoots.Find(ScriptId))
	{
		return *bAudible;
	}
	bool bPlaysSound = false;
	TArray<uint32> Pending({ScriptId});
	TSet<uint32> Visited;
	while (!Pending.IsEmpty())
	{
		const uint32 Current = Pending.Pop(EAllowShrinking::No);
		if (Visited.Contains(Current))
		{
			continue;
		}
		Visited.Add(Current);
		for (const AcCore::FDatTimedSound& Hook : LoadScriptSoundProgram(Current).Hooks)
		{
			if (const AcCore::FDatSoundScriptCall* Call = std::get_if<AcCore::FDatSoundScriptCall>(&Hook.Operation))
			{
				Pending.Add(Call->ScriptId);
			}
			else
			{
				bPlaysSound = true;
			}
		}
	}
	AudibleScriptRoots.Add(ScriptId, bPlaysSound);
	return bPlaysSound;
}

void FAcNativeSessionWorker::StartPlacedScriptSoundsLocked(uint32 ObjectId, double Now)
{
	const auto Found = WorldState.GetObjects().find(ObjectId);
	if (ObjectId == PlayerId || Found == WorldState.GetObjects().end())
	{
		return;
	}
	const AcCore::FCreateObject& Owner = Found->second.Description;
	if (!IsPlacedSoundScriptOwner(WorldState, Owner))
	{
		return;
	}
	const uint16 Instance = Owner.Physics.Timestamps[8];
	const uint32 SetupId = Owner.Physics.SetupId;
	if (const FAcNativeScriptSoundQueue* Current = ScriptSoundQueues.Find(ObjectId); Current && Current->DefaultSetupId)
	{
		if (Current->Instance == Instance && Current->DefaultSetupId == SetupId)
		{
			return;
		}
		ScriptSoundQueues.Remove(ObjectId);
	}
	const uint32 Root = PlayerMovement.FindSetupDefaultScript(SetupId);
	if (Root && DoesScriptPlaySound(Root))
	{
		QueueScriptSoundsLocked(ObjectId, Instance, Root, Now);
		ScriptSoundQueues.FindChecked(ObjectId).DefaultSetupId = SetupId;
	}
}

void FAcNativeSessionWorker::QueueScriptSoundsLocked(uint32 ObjectId, uint16 Instance, uint32 ScriptId, double Now)
{
	FAcNativeScriptSoundQueue& Queue = ScriptSoundQueues.FindOrAdd(ObjectId);
	if (Queue.Instance != Instance)
	{
		Queue = {};
		Queue.Instance = Instance;
	}
	AppendSoundScript(Queue, ScriptId, Now);
}

void FAcNativeSessionWorker::AppendSoundScript(FAcNativeScriptSoundQueue& Queue, uint32 ScriptId, double Now)
{
	const AcCore::FDatSoundScript& Program = LoadScriptSoundProgram(ScriptId);
	if (Queue.Scripts.Num() >= MaximumSoundScriptsPerOwner || (Program.Hooks.empty() && Program.Length <= 0.0))
	{
		return;
	}
	// Silent hooks still hold time before the next script on this owner.
	const double Start = Queue.Scripts.IsEmpty() ? Now : FMath::Max(Now, Queue.Scripts.Last().EndTime);
	Queue.Scripts.Add({ScriptId, Start, Start + Program.Length, 0});
}

void FAcNativeSessionWorker::AdvanceSoundScripts(FAcNativeScriptSoundQueue& Queue, uint32 ObjectId, double Now,
	const AcCore::FDatPlacedSound* LocalPlacement)
{
	// Bound malformed immediate cycles without limiting the number of repeats of a timed loop.
	for (int32 Step = 0; Step < MaximumSoundScriptStepsPerUpdate && !Queue.Scripts.IsEmpty(); ++Step)
	{
		FAcNativeQueuedSoundScript& Script = Queue.Scripts[0];
		const AcCore::FDatSoundScript& Program = ScriptSoundPrograms.FindChecked(Script.Id);
		if (Script.NextHook == Program.Hooks.size())
		{
			if (Now < Script.EndTime)
			{
				break;
			}
			Queue.Scripts.RemoveAt(0, 1, EAllowShrinking::No);
			continue;
		}
		const AcCore::FDatTimedSound& Hook = Program.Hooks[Script.NextHook];
		if (Now < Script.StartTime + Hook.Time)
		{
			break;
		}
		++Script.NextHook;
		if (const AcCore::FHookSound* Sound = std::get_if<AcCore::FHookSound>(&Hook.Operation))
		{
			AcCore::FHookSound OnOwner = *Sound;
			OnOwner.ObjectId = ObjectId;
			PlayHookSoundLocked(OnOwner, LocalPlacement);
		}
		else
		{
			const AcCore::FDatSoundScriptCall Call = std::get<AcCore::FDatSoundScriptCall>(Hook.Operation);
			if (Call.Pause < ImmediateSoundScriptPause)
			{
				AppendSoundScript(Queue, Call.ScriptId, Now);
			}
			else if (Queue.Calls.Num() < MaximumSoundScriptsPerOwner)
			{
				Queue.Calls.Add({Call.ScriptId, Now + SoundRandom.FRandRange(0.0f, Call.Pause)});
			}
		}
	}
	// Retail advances delayed calls after the current update's hooks.
	Queue.Calls.RemoveAll([this, &Queue, Now](const FAcNativeDelayedSoundScript& Call)
	{
		if (Now < Call.ReadyTime)
		{
			return false;
		}
		AppendSoundScript(Queue, Call.Id, Now);
		return true;
	});
}

void FAcNativeSessionWorker::PlayDueScriptSoundsLocked(double Now)
{
	// World-entry creates may arrive before the worker opens the installed DATs.
	for (const uint32 ObjectId : NewPlacedScriptOwners)
	{
		StartPlacedScriptSoundsLocked(ObjectId, Now);
	}
	NewPlacedScriptOwners.Reset();
	for (auto It = ScriptSoundQueues.CreateIterator(); It; ++It)
	{
		FAcNativeScriptSoundQueue& Queue = It.Value();
		const auto Owner = WorldState.GetObjects().find(It.Key());
		if (Owner == WorldState.GetObjects().end() || Owner->second.Description.Physics.Timestamps[8] != Queue.Instance ||
			(Queue.DefaultSetupId && !IsPlacedSoundScriptOwner(WorldState, Owner->second.Description)))
		{
			It.RemoveCurrent();
			continue;
		}
		AdvanceSoundScripts(Queue, It.Key(), Now);
		if (!Queue.DefaultSetupId && Queue.Scripts.IsEmpty() && Queue.Calls.IsEmpty())
		{
			It.RemoveCurrent();
		}
	}
	PlayLocalPlacementSoundsLocked(Now);
}

void FAcNativeSessionWorker::PlayLocalPlacementSoundsLocked(double Now)
{
	const uint32 CellId = MovementSnapshot.Position.CellId;
	if (!CellId || TeleportHold.GetState().bActive)
	{
		return;
	}
	const uint32 ScopeCellId = (CellId & 0xFFFFu) >= 0x0100u ? CellId : (CellId & 0xFFFF0000u);
	if (!LocalSoundScopeCell.IsSet() || LocalSoundScopeCell.GetValue() != ScopeCellId)
	{
		if (!RefreshLocalPlacementSoundsLocked(CellId, Now))
		{
			return;
		}
		LocalSoundScopeCell = ScopeCellId;
	}
	for (TPair<uint64, FLocalPlacementSoundQueue>& Entry : LocalPlacementSoundQueues)
	{
		// Local instances have no network object id. Their pose still supplies directional gain.
		AdvanceSoundScripts(Entry.Value.Queue, 0, Now, &Entry.Value.Placement);
	}
}

bool FAcNativeSessionWorker::RefreshLocalPlacementSoundsLocked(uint32 CellId, double Now)
{
	std::vector<AcCore::FDatPlacedSound> Placements;
	if (!PlayerMovement.CopyResidentSoundPlacements(CellId, Placements))
	{
		LocalSoundScopeCell.Reset();
		LocalPlacementSoundQueues.Reset();
		return false;
	}
	TMap<uint64, FLocalPlacementSoundQueue> Resident;
	for (const AcCore::FDatPlacedSound& Placement : Placements)
	{
		if (FLocalPlacementSoundQueue* Current = LocalPlacementSoundQueues.Find(Placement.Key))
		{
			Resident.Add(Placement.Key, MoveTemp(*Current));
		}
		else if (DoesScriptPlaySound(Placement.ScriptId))
		{
			FLocalPlacementSoundQueue& Entry = Resident.Add(Placement.Key);
			Entry.Placement = Placement;
			AppendSoundScript(Entry.Queue, Placement.ScriptId, Now);
		}
	}
	LocalPlacementSoundQueues = MoveTemp(Resident);
	return true;
}
