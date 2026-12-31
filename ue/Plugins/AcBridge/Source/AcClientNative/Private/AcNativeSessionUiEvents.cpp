#include "AcNativeSessionWorker.h"

#include "AcNativeGameplay.h"
#include "AcNativeUiEvent.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/ScopeLock.h"

// Events already read that stay in the list.
static constexpr int32 MaxReadUiEvents = 64;
// Unread events: many seconds of play while the game thread is stalled, with a plugin's longest listing (#9330).
static constexpr int32 MaxUnreadUiEvents = 2048;
// Dropped at once, so a flood does not search the list for every line.
static constexpr int32 UiEventDropCount = 128;

// Something the game does once, and that text never pushes out.
static bool IsUiRequest(const FAcNativeUiEvent& Event)
{
	return std::holds_alternative<FAcNativeComponentRestockRef>(Event.Payload)
		|| std::holds_alternative<FAcNativeFrameRateToggle>(Event.Payload)
		|| std::holds_alternative<FAcNativeChatFileRequest>(Event.Payload)
		|| std::holds_alternative<FAcNativeDecalRestart>(Event.Payload);
}

template <typename PredicateType>
static int32 DropOldestUiEvents(TArray<FAcNativeUiEvent>& Events, PredicateType Predicate)
{
	int32 Dropped = 0;
	Events.RemoveAll([&](const FAcNativeUiEvent& Event)
	{
		if (Dropped >= UiEventDropCount || !Predicate(Event))
		{
			return false;
		}
		++Dropped;
		return true;
	});
	return Dropped;
}

void FAcNativeSessionWorker::ReadUiEvents(uint32& InOutLastSeq, TArray<FAcNativeUiEvent>& Out, uint32& OutDropped) const
{
	FScopeLock Lock(&UpdateMutex);
	OutDropped = 0;
	if (Update.Phase != EAcNativeSessionPhase::InWorld || bCloseRequested.load())
	{
		InOutLastSeq = ~0u;
		return;
	}
	TakeEntryReplayLocked(InOutLastSeq);
	if (InOutLastSeq != ~0u)
	{
		const uint32 Pending = UiEventSequence - InOutLastSeq;
		// Sequences wrap, so the age of each event is compared, not its number.
		int32 First = UiEvents.Num();
		while (First > 0 && UiEventSequence - UiEvents[First - 1].Sequence < Pending)
		{
			--First;
		}
		const int32 Count = UiEvents.Num() - First;
		OutDropped = Pending - static_cast<uint32>(Count);
		Out.Append(UiEvents.GetData() + First, Count);
	}
	InOutLastSeq = UiEventSequence;
	UiReadSequence = UiEventSequence;
}

// UpdateMutex protects the UI events and their cursors.
void FAcNativeSessionWorker::AppendUiEvent(FAcNativeUiEvent Event)
{
	const uint32 Unread = UiEventSequence - UiReadSequence;
	if (UiEvents.Num() >= MaxReadUiEvents && UiEventSequence - UiEvents[0].Sequence >= Unread)
	{
		UiEvents.RemoveAll([this, Unread](const FAcNativeUiEvent& Old) { return UiEventSequence - Old.Sequence >= Unread; });
	}
	// Still full: the game has not read for a while. Plugin lines go first, then the oldest text.
	if (UiEvents.Num() >= MaxUnreadUiEvents
		&& !DropOldestUiEvents(UiEvents, [](const FAcNativeUiEvent& Old) { return Old.bPluginLine; })
		&& !DropOldestUiEvents(UiEvents, [](const FAcNativeUiEvent& Old) { return !IsUiRequest(Old); }))
	{
		UiEvents.RemoveAt(0, EAllowShrinking::No);
	}
	Event.Sequence = ++UiEventSequence;
	UiEvents.Add(MoveTemp(Event));
}

void FAcNativeSessionWorker::PostGameplayNotice(const TCHAR* Text, bool bScreen, bool bGiftRefusal)
{
	if (!Text)
	{
		return;
	}
	FScopeLock Lock(&UpdateMutex);
	if (!bCloseRequested.load())
	{
		FAcNativeGameplayText Notice;
		Notice.Text = Text;
		Notice.ChatType = bScreen ? 0x1A : 0;
		Notice.bScreen = bScreen;
		Notice.bGiftRefusal = bGiftRefusal;
		AppendUiEvent({MoveTemp(Notice)});
	}
}
