#include "AcNativeOperationHistory.h"
#include "AcNativeOperationText.h"

#include "AcCore/AcGameEnvelopes.h"
#include "HAL/UnrealMemory.h"
#include "Logging/LogMacros.h"
#include "Misc/ScopeLock.h"

DEFINE_LOG_CATEGORY_STATIC(LogAcOperations, Log, All);

FAcOperationHistory::FAcOperationHistory(int32 InCapacity)
	: Capacity(FMath::Max(1, InCapacity))
{
	Entries.Reserve(Capacity);
}

void FAcOperationHistory::Record(const FString& Text, const FDateTime& When)
{
	FScopeLock Lock(&Mutex);
	if (Entries.Num() < Capacity)
	{
		Entries.Add({When, Text});
		return;
	}
	Entries[Next] = {When, Text};
	Next = (Next + 1) % Capacity;
}

TArray<FString> FAcOperationHistory::ReadLines() const
{
	FScopeLock Lock(&Mutex);
	TArray<FString> Lines;
	Lines.Reserve(Entries.Num());
	for (int32 Offset = 0; Offset < Entries.Num(); ++Offset)
	{
		const FEntry& Entry = Entries[(Next + Offset) % Entries.Num()];
		Lines.Add(Entry.When.ToString(TEXT("%Y-%m-%d %H:%M:%S.%s UTC ")) + Entry.Text);
	}
	return Lines;
}

FAcOperationHistory& FAcOperationHistory::Get()
{
	static FAcOperationHistory History;
	return History;
}

void FAcOperationHistory::Add(const FString& Text)
{
	Get().Record(Text, FDateTime::UtcNow());
	UE_LOG(LogAcOperations, Log, TEXT("%s"), *Text);
}

static bool ReadWord(const uint8* Data, size_t Size, size_t Index, uint32& OutWord)
{
	if (!Data || Size < (Index + 1) * sizeof(uint32))
	{
		return false;
	}
	FMemory::Memcpy(&OutWord, Data + Index * sizeof(uint32), sizeof(uint32));
	return true;
}

static const TCHAR* CombatModeName(uint32 Mode)
{
	switch (Mode)
	{
	case 1: return TEXT("peace");
	case 2: return TEXT("melee");
	case 4: return TEXT("missile");
	case 8: return TEXT("magic");
	default: return TEXT("unknown");
	}
}

// The game actions kept, and what their first words are. Chat, movement, attacks and item moves are left out: they
// are either private or so frequent they would push the rest out. A gift and a refused item move are neither.
struct FAcKeptGameAction
{
	uint32 Type = 0;
	const TCHAR* Name = nullptr;
	const TCHAR* FirstWord = nullptr;
	const TCHAR* SecondWord = nullptr;
};

static const FAcKeptGameAction GAcKeptGameActions[] = {
	{0x0035, TEXT("UseWithTarget"), TEXT("item"), TEXT("target")},
	{0x0036, TEXT("Use"), TEXT("object"), nullptr},
	{0x0044, TEXT("RaiseVital"), TEXT("vital"), TEXT("xp")},
	{0x0045, TEXT("RaiseAttribute"), TEXT("attribute"), TEXT("xp")},
	{0x0046, TEXT("RaiseSkill"), TEXT("skill"), TEXT("xp")},
	{0x0047, TEXT("TrainSkill"), TEXT("skill"), TEXT("credits")},
	{0x0048, TEXT("CastUntargetedSpell"), TEXT("spell"), nullptr},
	{0x004A, TEXT("CastTargetedSpell"), TEXT("target"), TEXT("spell")},
	{0x0053, TEXT("ChangeCombatMode"), nullptr, nullptr},
	{0x00CD, TEXT("GiveObject"), TEXT("target"), TEXT("item")},
	{0x0195, TEXT("StopViewingContents"), TEXT("container"), nullptr},
};

static FString DescribeWord(const TCHAR* Label, uint32 Word)
{
	// Raise costs and credits read as numbers; everything else is an id.
	const bool bAmount = FCString::Strcmp(Label, TEXT("xp")) == 0 || FCString::Strcmp(Label, TEXT("credits")) == 0;
	return bAmount ? FString::Printf(TEXT(" %s=%u"), Label, Word) : FString::Printf(TEXT(" %s=0x%08X"), Label, Word);
}

bool AcNativeOperationText::DescribeGameAction(const uint8* Data, size_t Size, FString& OutText)
{
	uint32 MessageType = 0;
	uint32 Sequence = 0;
	uint32 ActionType = 0;
	if (!ReadWord(Data, Size, 0, MessageType) || MessageType != AcCore::GameActionMessageType ||
		!ReadWord(Data, Size, 1, Sequence) || !ReadWord(Data, Size, 2, ActionType))
	{
		return false;
	}
	for (const FAcKeptGameAction& Kept : GAcKeptGameActions)
	{
		if (Kept.Type != ActionType)
		{
			continue;
		}
		OutText = FString::Printf(TEXT("Sent %s (action 0x%04X, seq %u)"), Kept.Name, ActionType, Sequence);
		uint32 Word = 0;
		if (ActionType == 0x0053 && ReadWord(Data, Size, 3, Word))
		{
			OutText += FString::Printf(TEXT(" mode=%s"), CombatModeName(Word));
		}
		if (Kept.FirstWord && ReadWord(Data, Size, 3, Word))
		{
			OutText += DescribeWord(Kept.FirstWord, Word);
		}
		if (Kept.SecondWord && ReadWord(Data, Size, 4, Word))
		{
			OutText += DescribeWord(Kept.SecondWord, Word);
		}
		if (ActionType == 0x00CD && ReadWord(Data, Size, 5, Word))
		{
			OutText += FString::Printf(TEXT(" amount=%u"), Word);
		}
		return true;
	}
	return false;
}

bool AcNativeOperationText::DescribeGameEvent(const uint8* Data, size_t Size, FString& OutText)
{
	uint32 MessageType = 0;
	uint32 EventType = 0;
	uint32 Word = 0;
	// A game event: type, the recipient, its sequence, the event's own type, then the event.
	if (!ReadWord(Data, Size, 0, MessageType) || MessageType != AcCore::GameEventMessageType ||
		!ReadWord(Data, Size, 3, EventType) || !ReadWord(Data, Size, 4, Word))
	{
		return false;
	}
	switch (EventType)
	{
	case 0x028A:
		OutText = FString::Printf(TEXT("Got WeenieError 0x%04X"), Word);
		return true;
	case 0x028B:
		// The string names whoever the error is about: only the code is kept.
		OutText = FString::Printf(TEXT("Got WeenieErrorWithString 0x%04X"), Word);
		return true;
	case 0x01C7:
		OutText = Word ? FString::Printf(TEXT("Got UseDone error 0x%04X"), Word) : FString(TEXT("Got UseDone (no error)"));
		return true;
	case 0x00A0:
	{
		uint32 Code = 0;
		OutText = FString::Printf(TEXT("Got InventoryServerSaveFailed item=0x%08X"), Word);
		if (ReadWord(Data, Size, 5, Code))
		{
			OutText += FString::Printf(TEXT(" error 0x%04X"), Code);
		}
		return true;
	}
	case 0x0196:
		OutText = FString::Printf(TEXT("Got ViewContents container=0x%08X"), Word);
		return true;
	case 0x0052:
		OutText = FString::Printf(TEXT("Got CloseContainer container=0x%08X"), Word);
		return true;
	default:
		return false;
	}
}
