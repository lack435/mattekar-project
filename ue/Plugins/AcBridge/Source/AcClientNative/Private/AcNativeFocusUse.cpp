// The gamepad's use button (#9506): what it uses, pressed or only shown (#10023), and after its use has gone out: a busy
// server is asked again, and a step ends it.
#include "AcNativeSessionWorker.h"

#include "AcCore/AcInventoryGameplay.h"
#include "AcCore/AcSelectionCycle.h"
#include "AcNativeInventory.h"
#include "AcNativeSelectionIndicator.h"
#include "Containers/Array.h"
#include "Misc/ScopeLock.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

std::optional<uint32> FAcNativeSessionWorker::FindUsePickLocked(const TArray<uint32>& BehindWall, uint32 ShownId,
	bool bPressed, double Now) const
{
	if (IsInventoryBusyLocked())
	{
		return std::nullopt;
	}
	// Pressed again on the way to a container, or before its window shows. One the walk can't reach is given up on.
	// It keeps its mark as opened then, though another container ends its opening: unmarked, it would be the nearest
	// new corpse again after every other one. Chosen by the player, it still opens.
	constexpr double ApproachSeconds = 5.0;
	const bool bOnTheWay = bInventoryUseAwaitingDone && ExternalContainer.IsOpening(FocusUse.ItemId);
	if ((bOnTheWay || (FocusUse.ItemId && ExternalContainer.GetOpenId() == FocusUse.ItemId)) &&
		SelectedObjectId == FocusUse.ItemId && Now < FocusUse.SentAt + ApproachSeconds)
	{
		return std::nullopt;
	}
	AcCore::FSelectionKeyContext Context = MakeSelectionContextLocked();
	Context.BrokenOffAt = FocusUseBrokenOffAt;
	Context.IsBehindWall = [&BehindWall](uint32 ObjectId) { return BehindWall.Contains(ObjectId); };
	Context.ShownUse = ShownId;
	Context.bTakesShownUse = bPressed;
	const std::optional<uint32> Target = AcCore::FindUseTarget(WorldState, Context, [this](uint32 ObjectId)
	{
		return AcCore::PlanInventoryAction(WorldState, {AcCore::EInventoryIntent::Use, ObjectId},
			ExternalContainer.GetOpenId(), &Salvage).Refusal == AcCore::EInventoryRefusal::None;
	});
	return Target && FindSelectionDescriptionLocked(*Target) ? Target : std::nullopt;
}

void FAcNativeSessionWorker::AskUseHint(TArray<uint32> BehindWall, uint32 ShownId)
{
	FScopeLock Lock(&UpdateMutex);
	UseHintQuestion = FUseHintQuestion{MoveTemp(BehindWall), ShownId};
}

bool FAcNativeSessionWorker::CopyUseHint(uint32& InOutRevision, FAcNativeUseHint& Out) const
{
	FScopeLock Lock(&UpdateMutex);
	if (Update.Phase != EAcNativeSessionPhase::InWorld || InOutRevision == UseHintRevision)
	{
		return false;
	}
	Out = PublishedUseHint;
	InOutRevision = UseHintRevision;
	return true;
}

// Transport thread, which owns the player's movement and the Setup cache. Selects nothing and sends nothing.
void FAcNativeSessionWorker::TickUseHint(double Now)
{
	FUseHintQuestion Question;
	std::optional<uint32> Target;
	uint32 OpenId = 0;
	{
		FScopeLock Lock(&UpdateMutex);
		if (!UseHintQuestion)
		{
			return;
		}
		Question = MoveTemp(*UseHintQuestion);
		UseHintQuestion.Reset();
		Target = FindUsePickLocked(Question.BehindWall, Question.ShownId, /*bPressed=*/false, Now);
		OpenId = ExternalContainer.GetOpenId();
	}
	FAcNativeUseHint Hint;
	for (const uint32 Corpse : AcCore::FindUseCorpses(WorldState, MakeSelectionContextLocked().Player))
	{
		Hint.Corpses.Add(Corpse);
	}
	if (Target)
	{
		const AcCore::EInventoryActionType Type = AcCore::PlanInventoryAction(WorldState,
			{AcCore::EInventoryIntent::Use, *Target}, OpenId, &Salvage).Type;
		const bool bPicksUp = Type == AcCore::EInventoryActionType::PutInContainer ||
			Type == AcCore::EInventoryActionType::MergeStacks || Type == AcCore::EInventoryActionType::SplitToContainer;
		static_assert(static_cast<uint8>(AcCore::EUseKind::PickUp) == static_cast<uint8>(EAcNativeUseKind::PickUp));
		Hint.ObjectId = *Target;
		Hint.Kind = static_cast<EAcNativeUseKind>(AcCore::GetUseKind(WorldState, *Target, bPicksUp));
		FAcNativeWorldName Name;
		if (QueryWorldName(*Target, Name))
		{
			Hint.Name = MoveTemp(Name.Name);
		}
		const AcSelectionIndicator Markers = AcBuildNativeSelectionIndicator(WorldState, *Target, true,
			[this](uint32 SetupId) { return PlayerMovement.FindSelectionSphere(SetupId); });
		Hint.Color = FLinearColor(Markers.color_rgba[0], Markers.color_rgba[1], Markers.color_rgba[2], Markers.color_rgba[3]);
		Hint.SphereCenter = FVector3f(Markers.sphere_center.x, Markers.sphere_center.y, Markers.sphere_center.z);
		Hint.SphereRadius = Markers.sphere_radius;
	}
	FScopeLock Lock(&UpdateMutex);
	PublishedUseHint = MoveTemp(Hint);
	++UseHintRevision;
}

void FAcNativeSessionWorker::BreakOffFocusUse()
{
	FScopeLock Lock(&UpdateMutex);
	// Whatever it is used on: one the server is still to answer is not asked for again, and one held back is not sent.
	bFocusUsePending = false;
	const bool bHeld = DeferredItemUse && DeferredItemUse->bFocusUse;
	if (bHeld)
	{
		DeferredItemUse.Reset();
		bInventoryQueued = false;
	}
	if (!ExternalContainer.IsOpening(FocusUse.ItemId))
	{
		return;
	}
	ExternalContainer.ForgetOpening(FocusUse.ItemId);
	if (bHeld)
	{
		ExternalContainer.FailUse(FocusUse.ItemId, false);
	}
	FocusUse = {};
	FocusUseBrokenOffAt = MakeSelectionContextLocked().Player;
}

bool FAcNativeSessionWorker::RetryBusyFocusUse(double Now)
{
	if (!bFocusUsePending || PendingInventory.Type != AcCore::EInventoryActionType::Use ||
		PendingInventoryItem != FocusUse.ItemId || bPendingExternalClose || bUseDoneUncertain || SpellDeadline)
	{
		return false;
	}
	FScopeLock Lock(&UpdateMutex);
	// The character stands up from the last item for about a second, and the server refuses a use until then.
	constexpr double RetrySeconds = 2.0;
	const bool bRetry = Now < FocusUse.SentAt + RetrySeconds && SelectedObjectId == FocusUse.ItemId &&
		!bInventoryUseReplacementQueued && !DeferredItemUse && UnansweredUses.Num() <= 1; // else it may be another use's answer
	if (!bRetry)
	{
		ExternalContainer.ForgetOpening(FocusUse.ItemId);
		return false;
	}
	PendingInventory = {};
	PendingInventoryItem = 0;
	bInventoryUseAwaitingDone = false;
	bInventoryQueued = true;
	LastItemUse = Now;
	DeferredItemUse = FAcNativeInventoryCommand{.Intent = {AcCore::EInventoryIntent::Use, FocusUse.ItemId}, .bFocusUse = true};
	return true;
}

void FAcNativeSessionWorker::NoteUseSent(double Now)
{
	UnansweredUses.RemoveAll([Now](double SentAt) { return Now >= SentAt + InventoryResponseSeconds; });
	UnansweredUses.Add(Now);
}

void FAcNativeSessionWorker::NoteUseAnswered()
{
	if (!UnansweredUses.IsEmpty())
	{
		UnansweredUses.RemoveAt(0);
	}
}
