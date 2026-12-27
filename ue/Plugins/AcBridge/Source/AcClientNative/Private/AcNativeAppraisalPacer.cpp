#include "AcNativeAppraisalPacer.h"

#include "Math/UnrealMathUtility.h"

void FAcNativeAppraisalPacer::Reset()
{
	const uint64 NextGeneration = Generation + 1u;
	*this = FAcNativeAppraisalPacer();
	Generation = NextGeneration;
}

bool FAcNativeAppraisalPacer::FindInFlightUnansweredSentAt(uint32 ObjectId, double Now, double& OutSentAt) const
{
	if (!ObjectId)
	{
		return false;
	}
	for (int32 Index = RecentSends.Num() - 1; Index >= 0; --Index)
	{
		const FRecentSend& Entry = RecentSends[Index];
		if (Entry.ObjectId == ObjectId)
		{
			if (!Entry.bAnswered && (Now - Entry.SentAt) < PlayerRetrySeconds)
			{
				OutSentAt = Entry.SentAt;
				return true;
			}
			break;
		}
	}
	if (ObjectId == AwaitingPlayerId && (Now - AwaitingPlayerSentAt) < PlayerRetrySeconds)
	{
		OutSentAt = AwaitingPlayerSentAt;
		return true;
	}
	return false;
}

bool FAcNativeAppraisalPacer::IsPlayerRetryDue(double Now) const
{
	return AwaitingPlayerId != 0 && !bPlayerRetried && (Now + 1.0e-9) >= (AwaitingPlayerSentAt + PlayerRetrySeconds);
}

bool FAcNativeAppraisalPacer::Enqueue(uint32 ObjectId, EAcNativeAppraisePriority Priority, double Now)
{
	if (!ObjectId)
	{
		return false;
	}

	if (InFlightSend && InFlightSend->ObjectId == ObjectId)
	{
		if (static_cast<uint8>(Priority) < static_cast<uint8>(InFlightSend->Priority))
		{
			InFlightSend->Priority = Priority;
		}
		if (Priority == EAcNativeAppraisePriority::Player)
		{
			InFlightSend->bIsRetry = false;
			PendingPlayerId = 0;
			if (AwaitingPlayerId != ObjectId)
			{
				AwaitingPlayerId = 0;
				bPlayerRetried = false;
			}
		}
		return true;
	}

	double InFlightSentAt = 0.0;
	if (FindInFlightUnansweredSentAt(ObjectId, Now, InFlightSentAt))
	{
		if (PendingHoverId == ObjectId)
		{
			PendingHoverId = 0;
		}
		if (PendingBackgroundId == ObjectId)
		{
			PendingBackgroundId = 0;
		}
		PendingPlugins.Remove(ObjectId);

		if (Priority == EAcNativeAppraisePriority::Player)
		{
			PendingPlayerId = 0;
			if (AwaitingPlayerId != ObjectId)
			{
				AwaitingPlayerId = ObjectId;
				AwaitingPlayerSentAt = InFlightSentAt;
				bPlayerRetried = false;
			}
		}
		return true;
	}

	switch (Priority)
	{
	case EAcNativeAppraisePriority::Player:
		if (PendingHoverId == ObjectId)
		{
			PendingHoverId = 0;
		}
		if (PendingBackgroundId == ObjectId)
		{
			PendingBackgroundId = 0;
		}
		PendingPlugins.Remove(ObjectId);
		PendingPlayerId = ObjectId;
		AwaitingPlayerId = 0;
		bPlayerRetried = false;
		return true;

	case EAcNativeAppraisePriority::Hover:
		if (PendingPlayerId == ObjectId)
		{
			return true;
		}
		if (PendingBackgroundId == ObjectId)
		{
			PendingBackgroundId = 0;
		}
		PendingPlugins.Remove(ObjectId);
		PendingHoverId = ObjectId;
		return true;

	case EAcNativeAppraisePriority::Plugin:
		if (PendingPlayerId == ObjectId || PendingHoverId == ObjectId || PendingPlugins.Contains(ObjectId))
		{
			return true;
		}
		if (PendingBackgroundId == ObjectId)
		{
			PendingBackgroundId = 0;
		}
		if (PendingPlugins.Num() >= MaxPluginQueue)
		{
			return false;
		}
		PendingPlugins.Add(ObjectId);
		return true;

	case EAcNativeAppraisePriority::Background:
		if (PendingPlayerId == ObjectId || PendingHoverId == ObjectId || PendingPlugins.Contains(ObjectId))
		{
			return true;
		}
		PendingBackgroundId = ObjectId;
		return true;
	}
	return false;
}

TOptional<FAcNativeAppraisalPacer::FNextRequest> FAcNativeAppraisalPacer::SelectNextPending(
	double Now, double MinIntervalSeconds) const
{
	const double SpacingDue = MinIntervalSeconds > 0.0 ? LastSendAt + MinIntervalSeconds : -1.0e9;
	const double NextAllowed = FMath::Max(SpacingDue, RetryNotBefore);
	if ((Now + 1.0e-9) < NextAllowed)
	{
		return {};
	}

	if (PendingPlayerId != 0)
	{
		return FNextRequest{PendingPlayerId, EAcNativeAppraisePriority::Player, false};
	}

	if (IsPlayerRetryDue(Now))
	{
		return FNextRequest{AwaitingPlayerId, EAcNativeAppraisePriority::Player, true};
	}

	if (PendingHoverId != 0)
	{
		return FNextRequest{PendingHoverId, EAcNativeAppraisePriority::Hover, false};
	}

	if (!PendingPlugins.IsEmpty())
	{
		if (PendingBackgroundId != 0 && ConsecutivePluginSends >= PluginFairnessStreak)
		{
			return FNextRequest{PendingBackgroundId, EAcNativeAppraisePriority::Background, false};
		}
		return FNextRequest{PendingPlugins[0], EAcNativeAppraisePriority::Plugin, false};
	}

	if (PendingBackgroundId != 0)
	{
		return FNextRequest{PendingBackgroundId, EAcNativeAppraisePriority::Background, false};
	}

	return {};
}

void FAcNativeAppraisalPacer::RemoveFromPending(const FNextRequest& Request)
{
	switch (Request.Priority)
	{
	case EAcNativeAppraisePriority::Player:
		if (!Request.bIsRetry && PendingPlayerId == Request.ObjectId)
		{
			PendingPlayerId = 0;
		}
		break;

	case EAcNativeAppraisePriority::Hover:
		if (PendingHoverId == Request.ObjectId)
		{
			PendingHoverId = 0;
		}
		break;

	case EAcNativeAppraisePriority::Plugin:
		PendingPlugins.RemoveSingle(Request.ObjectId);
		break;

	case EAcNativeAppraisePriority::Background:
		if (PendingBackgroundId == Request.ObjectId)
		{
			PendingBackgroundId = 0;
		}
		break;
	}
}

TOptional<FAcNativeAppraisalPacer::FNextRequest> FAcNativeAppraisalPacer::BeginSend(
	double Now, double MinIntervalSeconds, uint64* OutGeneration)
{
	if (OutGeneration)
	{
		*OutGeneration = Generation;
	}
	if (InFlightSend)
	{
		return {};
	}
	const TOptional<FNextRequest> Next = SelectNextPending(Now, MinIntervalSeconds);
	if (!Next)
	{
		return {};
	}
	RemoveFromPending(*Next);
	InFlightSend = *Next;
	return Next;
}

void FAcNativeAppraisalPacer::FinishSend(bool bSucceeded, double Now, double MinIntervalSeconds, uint64 ExpectedGeneration)
{
	if (Generation != ExpectedGeneration || !InFlightSend)
	{
		return;
	}
	const FNextRequest Active = *InFlightSend;
	InFlightSend.Reset();
	if (bSucceeded)
	{
		RetryNotBefore = -1.0e9;
		ConsecutivePluginSends = Active.Priority == EAcNativeAppraisePriority::Plugin ? ConsecutivePluginSends + 1 : 0;
		NoteSent(Active, Now);
		return;
	}
	RetryNotBefore = Now + FMath::Max(MinIntervalSeconds, 0.0);
	if (Active.bIsRetry)
	{
		return;
	}
	switch (Active.Priority)
	{
	case EAcNativeAppraisePriority::Player:
		if (PendingPlayerId == 0)
		{
			PendingPlayerId = Active.ObjectId;
		}
		break;

	case EAcNativeAppraisePriority::Hover:
		if (PendingHoverId == 0 && PendingPlayerId != Active.ObjectId)
		{
			PendingHoverId = Active.ObjectId;
		}
		break;

	case EAcNativeAppraisePriority::Plugin:
		if (PendingPlayerId != Active.ObjectId && PendingHoverId != Active.ObjectId &&
			!PendingPlugins.Contains(Active.ObjectId) && PendingPlugins.Num() < MaxPluginQueue)
		{
			PendingPlugins.Insert(Active.ObjectId, 0);
		}
		break;

	case EAcNativeAppraisePriority::Background:
		if (PendingBackgroundId == 0 && PendingPlayerId != Active.ObjectId &&
			PendingHoverId != Active.ObjectId && !PendingPlugins.Contains(Active.ObjectId))
		{
			PendingBackgroundId = Active.ObjectId;
		}
		break;
	}
}

TOptional<FAcNativeAppraisalPacer::FNextRequest> FAcNativeAppraisalPacer::TakeNext(
	double Now, double MinIntervalSeconds)
{
	if (InFlightSend)
	{
		return {};
	}
	const TOptional<FNextRequest> Next = SelectNextPending(Now, MinIntervalSeconds);
	if (Next)
	{
		RemoveFromPending(*Next);
		ConsecutivePluginSends = Next->Priority == EAcNativeAppraisePriority::Plugin ? ConsecutivePluginSends + 1 : 0;
	}
	return Next;
}

void FAcNativeAppraisalPacer::NoteSent(const FNextRequest& Request, double Now)
{
	LastSendAt = Now;

	if (Request.Priority == EAcNativeAppraisePriority::Player)
	{
		if (Request.bIsRetry)
		{
			if (AwaitingPlayerId == Request.ObjectId)
			{
				bPlayerRetried = true;
			}
		}
		else
		{
			AwaitingPlayerId = Request.ObjectId;
			AwaitingPlayerSentAt = Now;
			bPlayerRetried = false;
		}
	}

	if (RecentSends.Num() >= RecentSendsCapacity)
	{
		RecentSends.RemoveAt(0, EAllowShrinking::No);
	}
	RecentSends.Add({Request.ObjectId, Now, false});
}

void FAcNativeAppraisalPacer::NoteAppraisal(uint32 ObjectId)
{
	if (!ObjectId)
	{
		return;
	}
	for (FRecentSend& Entry : RecentSends)
	{
		if (Entry.ObjectId == ObjectId)
		{
			Entry.bAnswered = true;
		}
	}
	if (ObjectId == AwaitingPlayerId)
	{
		AwaitingPlayerId = 0;
		bPlayerRetried = false;
	}
}

bool FAcNativeAppraisalPacer::IsQueued(uint32 ObjectId) const
{
	if (!ObjectId)
	{
		return false;
	}
	return (InFlightSend && InFlightSend->ObjectId == ObjectId) || ObjectId == PendingPlayerId ||
		ObjectId == PendingHoverId || ObjectId == PendingBackgroundId || PendingPlugins.Contains(ObjectId);
}

bool FAcNativeAppraisalPacer::FindSent(uint32 ObjectId, double AfterSeconds, double& OutSentAt) const
{
	if (!ObjectId)
	{
		return false;
	}
	for (int32 Index = RecentSends.Num() - 1; Index >= 0; --Index)
	{
		const FRecentSend& Entry = RecentSends[Index];
		if (Entry.ObjectId != ObjectId)
		{
			continue;
		}
		if (Entry.SentAt >= AfterSeconds)
		{
			OutSentAt = Entry.SentAt;
			return true;
		}
		// An unanswered in-flight send that deduplicated a newer request for the same object serves that caller too.
		if ((!Entry.bAnswered && (AfterSeconds - Entry.SentAt) < PlayerRetrySeconds) ||
			(ObjectId == AwaitingPlayerId && Entry.SentAt == AwaitingPlayerSentAt))
		{
			OutSentAt = Entry.SentAt;
			return true;
		}
		return false;
	}
	return false;
}

double FAcNativeAppraisalPacer::GetNextWakeSeconds(double MinIntervalSeconds) const
{
	const double NextSpacing = FMath::Max(LastSendAt + MinIntervalSeconds, RetryNotBefore);
	if (PendingPlayerId != 0 || PendingHoverId != 0 || PendingBackgroundId != 0 || !PendingPlugins.IsEmpty())
	{
		return NextSpacing;
	}
	if (AwaitingPlayerId != 0 && !bPlayerRetried)
	{
		return FMath::Max(NextSpacing, AwaitingPlayerSentAt + PlayerRetrySeconds);
	}
	return 1.0e30;
}

bool FAcNativeAppraisalPacer::HasPendingWork() const
{
	return InFlightSend.IsSet() || PendingPlayerId != 0 || PendingHoverId != 0 || PendingBackgroundId != 0 ||
		!PendingPlugins.IsEmpty() || (AwaitingPlayerId != 0 && !bPlayerRetried);
}
