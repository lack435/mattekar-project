#include "AcNativeAppraisalPacer.h"

#include "Math/UnrealMathUtility.h"

void FAcNativeAppraisalPacer::Reset()
{
	*this = FAcNativeAppraisalPacer();
}

bool FAcNativeAppraisalPacer::IsInFlightUnanswered(uint32 ObjectId, double Now) const
{
	if (!ObjectId)
	{
		return false;
	}
	if (ObjectId == LastSentId && !bLastSentAnswered && (Now - LastSentAt) < PlayerRetrySeconds)
	{
		return true;
	}
	if (ObjectId == AwaitingPlayerId && (Now - AwaitingPlayerSentAt) < PlayerRetrySeconds)
	{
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

	if (IsInFlightUnanswered(ObjectId, Now))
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
				AwaitingPlayerSentAt = ObjectId == LastSentId ? LastSentAt : Now;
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

TOptional<FAcNativeAppraisalPacer::FNextRequest> FAcNativeAppraisalPacer::TakeNext(
	double Now, double MinIntervalSeconds)
{
	if (MinIntervalSeconds > 0.0 && (Now + 1.0e-9) < (LastSendAt + MinIntervalSeconds))
	{
		return {};
	}

	if (PendingPlayerId != 0)
	{
		const uint32 Id = PendingPlayerId;
		PendingPlayerId = 0;
		ConsecutivePluginSends = 0;
		return FNextRequest{Id, EAcNativeAppraisePriority::Player, false};
	}

	if (IsPlayerRetryDue(Now))
	{
		ConsecutivePluginSends = 0;
		return FNextRequest{AwaitingPlayerId, EAcNativeAppraisePriority::Player, true};
	}

	if (PendingHoverId != 0)
	{
		const uint32 Id = PendingHoverId;
		PendingHoverId = 0;
		ConsecutivePluginSends = 0;
		return FNextRequest{Id, EAcNativeAppraisePriority::Hover, false};
	}

	if (!PendingPlugins.IsEmpty())
	{
		if (PendingBackgroundId != 0 && ConsecutivePluginSends >= PluginFairnessStreak)
		{
			const uint32 Id = PendingBackgroundId;
			PendingBackgroundId = 0;
			ConsecutivePluginSends = 0;
			return FNextRequest{Id, EAcNativeAppraisePriority::Background, false};
		}
		const uint32 Id = PendingPlugins[0];
		PendingPlugins.RemoveAt(0, EAllowShrinking::No);
		++ConsecutivePluginSends;
		return FNextRequest{Id, EAcNativeAppraisePriority::Plugin, false};
	}

	if (PendingBackgroundId != 0)
	{
		const uint32 Id = PendingBackgroundId;
		PendingBackgroundId = 0;
		ConsecutivePluginSends = 0;
		return FNextRequest{Id, EAcNativeAppraisePriority::Background, false};
	}

	return {};
}

void FAcNativeAppraisalPacer::NoteSent(const FNextRequest& Request, double Now)
{
	LastSendAt = Now;
	LastSentId = Request.ObjectId;
	LastSentAt = Now;
	bLastSentAnswered = false;

	if (Request.Priority == EAcNativeAppraisePriority::Player)
	{
		if (Request.bIsRetry)
		{
			bPlayerRetried = true;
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
	RecentSends.Add({Request.ObjectId, Now});
}

void FAcNativeAppraisalPacer::NoteAppraisal(uint32 ObjectId)
{
	if (!ObjectId)
	{
		return;
	}
	if (ObjectId == LastSentId)
	{
		bLastSentAnswered = true;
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
	return ObjectId == PendingPlayerId || ObjectId == PendingHoverId ||
		ObjectId == PendingBackgroundId || PendingPlugins.Contains(ObjectId);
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
		// An in-flight send that deduplicated a newer request for the same object serves that caller too.
		if ((ObjectId == LastSentId && !bLastSentAnswered && Entry.SentAt == LastSentAt) ||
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
	if (PendingPlayerId != 0 || PendingHoverId != 0 || PendingBackgroundId != 0 || !PendingPlugins.IsEmpty())
	{
		return LastSendAt + MinIntervalSeconds;
	}
	if (AwaitingPlayerId != 0 && !bPlayerRetried)
	{
		return FMath::Max(LastSendAt + MinIntervalSeconds, AwaitingPlayerSentAt + PlayerRetrySeconds);
	}
	return 1.0e30;
}

bool FAcNativeAppraisalPacer::HasPendingWork() const
{
	return PendingPlayerId != 0 || PendingHoverId != 0 || PendingBackgroundId != 0 ||
		!PendingPlugins.IsEmpty() || (AwaitingPlayerId != 0 && !bPlayerRetried);
}
