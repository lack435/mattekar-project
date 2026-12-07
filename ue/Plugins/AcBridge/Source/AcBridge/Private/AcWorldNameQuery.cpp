#include "AcWorldNameQuery.h"

void FAcWorldNameQuery::SetEpoch(uint32 BridgeEpoch)
{
	if (BridgeEpoch != Epoch)
	{
		Reset();
		Epoch = BridgeEpoch;
	}
}

void FAcWorldNameQuery::Reset()
{
	Entries.Reset();
	ClearInFlight();
	Epoch = 0u;
	LastStackSignal = 0u;
	StackRevision = 0u;
	bUnavailable = false;
}

const FAcWorldNameEntry* FAcWorldNameQuery::Find(uint32 Iid) const
{
	return Iid != 0u ? Entries.Find(Iid) : nullptr;
}

bool FAcWorldNameQuery::ShouldRequest(uint32 Iid, double Now) const
{
	if (Iid == 0u || Epoch == 0u || bUnavailable || InFlightIid != 0u)
	{
		return false;
	}
	const FAcWorldNameEntry* Entry = Entries.Find(Iid);
	return Entry == nullptr || Entry->bStale
		|| (!Entry->IsNamed() && Now - Entry->AnsweredSeconds >= UnknownRetrySeconds);
}

void FAcWorldNameQuery::NoteRequested(uint32 Iid, uint32 Seq, double Now)
{
	if (Iid == 0u || Seq == 0u)
	{
		return;
	}
	InFlightIid = Iid;
	InFlightSeq = Seq;
	InFlightSince = Now;
	InFlightStackRevision = StackRevision;
}

bool FAcWorldNameQuery::ObserveAck(const FAcWorldNameAckState& Ack, double Now,
	TConstArrayView<AcObject> WorldObjects)
{
	if (InFlightSeq == 0u || Ack.RequestSeq != InFlightSeq || Ack.Iid != InFlightIid ||
		Epoch == 0u || Ack.BridgeEpoch != Epoch)
	{
		return false;
	}
	const uint32 Iid = InFlightIid;
	const bool bSignalMoved = HasStackSignalMovedSinceRequest();
	ClearInFlight();
	switch (Ack.Result)
	{
	case AC_WORLD_NAME_NAMED:
		if (!Ack.Name.IsEmpty())
		{
			FAcWorldNameEntry& Entry = Entries.FindOrAdd(Iid);
			Entry.Name = Ack.Name;
			Entry.ItemType = Ack.ItemType;
			Entry.Wcid = Ack.Wcid;
			if (Entry.Wcid == 0u)
			{
				if (const AcObject* Object = WorldObjects.FindByPredicate([Iid](const AcObject& Candidate)
					{ return Candidate.object_id == Iid; }))
				{
					Entry.Wcid = Object->weenie_class_id;
				}
			}
			Entry.StackSize = Ack.StackSize;
			Entry.MaxStackSize = Ack.MaxStackSize;
			Entry.AnsweredSeconds = Now;
			// The inventory changed while this was in flight: the answer may predate it, so ask once more.
			Entry.bStale = bSignalMoved;
			KeepArt(Iid, Ack);
			break;
		}
		RecordUnknown(Iid, Ack.ItemType, Now);
		KeepArt(Iid, Ack);
		break;
	case AC_WORLD_NAME_UNAVAILABLE:
	case AC_WORLD_NAME_FAULTED:
		bUnavailable = true;
		break;
	default:
		// UNKNOWN, NOT_IN_WORLD, INVALID: nothing to show now; asked again after the retry interval.
		RecordUnknown(Iid, Ack.ItemType, Now);
		KeepArt(Iid, Ack);
		break;
	}
	return true;
}

void FAcWorldNameQuery::Tick(double Now)
{
	if (InFlightIid != 0u && Now - InFlightSince >= TimeoutSeconds)
	{
		const uint32 Iid = InFlightIid;
		const bool bSignalMoved = HasStackSignalMovedSinceRequest();
		ClearInFlight();
		// A stale name's re-ask went unanswered: keep the name it had, asked once more only when the
		// inventory changed again meanwhile.
		if (FAcWorldNameEntry* Entry = Entries.Find(Iid); Entry && Entry->bStale)
		{
			Entry->bStale = bSignalMoved;
			return;
		}
		RecordUnknown(Iid, 0u, Now);
	}
}

void FAcWorldNameQuery::PruneToFrame(TFunctionRef<bool(uint32)> IsPresent, double Now)
{
	for (auto It = Entries.CreateIterator(); It; ++It)
	{
		const FAcWorldNameEntry& Entry = It.Value();
		const bool bExpired = Entry.IsNamed() || Now - Entry.AnsweredSeconds >= UnknownRetrySeconds;
		if (bExpired && !IsPresent(It.Key()))
		{
			It.RemoveCurrent();
		}
	}
}

void FAcWorldNameQuery::ObserveStackSignal(uint64 InventoryGeneration)
{
	if (InventoryGeneration == 0u || InventoryGeneration == LastStackSignal)
	{
		return;
	}
	if (LastStackSignal != 0u)
	{
		for (TPair<uint32, FAcWorldNameEntry>& Pair : Entries)
		{
			Pair.Value.bStale = Pair.Value.IsNamed();
		}
		++StackRevision;
	}
	LastStackSignal = InventoryGeneration;
}

void FAcWorldNameQuery::KeepArt(uint32 Iid, const FAcWorldNameAckState& Ack)
{
	// #3490: a name-less answer may still carry the weenie's type and icon, which a drag of it shows, and
	// (#3516) whether it is stuck, which keeps a drag from starting on it.
	FAcWorldNameEntry& Entry = Entries.FindOrAdd(Iid);
	Entry.IconDid = Ack.IconDid;
	Entry.UnderlayIconDid = Ack.UnderlayIconDid;
	Entry.OverlayIconDid = Ack.OverlayIconDid;
	// Like the item type RecordUnknown keeps, only an answer with the weenie's data replaces it: an answer
	// without a weenie must not clear a stuck object's bit while its type still offers the drag.
	if (Ack.ItemType != 0u)
	{
		Entry.WeenieBitfield = Ack.WeenieBitfield;
	}
}

void FAcWorldNameQuery::RecordUnknown(uint32 Iid, uint32 ItemType, double Now)
{
	FAcWorldNameEntry& Entry = Entries.FindOrAdd(Iid);
	Entry.Name.Reset();
	Entry.ItemType = ItemType != 0u ? ItemType : Entry.ItemType;
	Entry.StackSize = 0u;
	Entry.MaxStackSize = 0u;
	Entry.AnsweredSeconds = Now;
	Entry.bStale = false;
}

bool FAcWorldNameQuery::HasStackSignalMovedSinceRequest() const
{
	return InFlightStackRevision != StackRevision;
}

void FAcWorldNameQuery::ClearInFlight()
{
	InFlightIid = 0u;
	InFlightSeq = 0u;
	InFlightSince = 0.0;
	InFlightStackRevision = 0u;
}
