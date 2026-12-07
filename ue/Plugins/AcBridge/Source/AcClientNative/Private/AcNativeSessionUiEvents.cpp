#include "AcNativeSessionWorker.h"

#include "AcNativeGameplay.h"
#include "AcNativeUiEvent.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/ScopeLock.h"

static constexpr int32 MaxUiEvents = 64;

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
		const uint32 Count = FMath::Min(Pending, static_cast<uint32>(UiEvents.Num()));
		OutDropped = Pending - Count;
		if (Count)
		{
			Out.Append(UiEvents.GetData() + UiEvents.Num() - Count, static_cast<int32>(Count));
		}
	}
	InOutLastSeq = UiEventSequence;
}

// UpdateMutex protects the UI event cursor and its ring.
void FAcNativeSessionWorker::AppendUiEvent(FAcNativeUiEvent Event)
{
	if (UiEvents.Num() >= MaxUiEvents)
	{
		UiEvents.RemoveAt(0, EAllowShrinking::No);
	}
	UiEvents.Add(MoveTemp(Event));
	++UiEventSequence;
}

void FAcNativeSessionWorker::PostGameplayNotice(const TCHAR* Text, bool bScreen)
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
		AppendUiEvent({MoveTemp(Notice)});
	}
}
