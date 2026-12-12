#include "AcChat.h"

#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcChatDomain.h"
#include "AcChatRetailLayout.h"
#include "AcChatRetailSurface.h"
#include "AcRetailUiDomain.h"
#include "AcRynthPanelsDomain.h"
#include "Components/EditableTextBox.h"
#include "Engine/GameInstance.h"
#include "MattekarFeedbackSubsystem.h"

bool UAcChatWidget::HandleLocalChatCommand(UEditableTextBox& Entry, const FString& Draft)
{
	FString Text = Draft.TrimStartAndEnd();
	if (!OwnerDomain || Text.IsEmpty() || (Text[0] != TEXT('/') && Text[0] != TEXT('@')))
	{
		return false;
	}
	TArray<FString> Words;
	Text.Mid(1).ParseIntoArrayWS(Words);
	if (Words.IsEmpty())
	{
		return false;
	}
	// #7423: /feedback and /bug open the feedback window, the rest of the line in its text area. Only with a
	// slash: an @ line is the server's.
	const bool bFeedback = Words[0].Equals(TEXT("feedback"), ESearchCase::IgnoreCase);
	const bool bBug = Words[0].Equals(TEXT("bug"), ESearchCase::IgnoreCase);
	if ((bFeedback || bBug) && Text[0] == TEXT('/'))
	{
		UWorld* World = GetWorld();
		UGameInstance* GameInstance = GetGameInstance();
		UMattekarFeedbackSubsystem* Feedback = GameInstance ? GameInstance->GetSubsystem<UMattekarFeedbackSubsystem>() : nullptr;
		Words.RemoveAt(0);
		FText WhyNot = NSLOCTEXT("MattekarFeedback", "NotAvailable", "Feedback is not available in this version of the game.");
		if (!World || !Feedback ||
			!Feedback->OpenWindow(*World, bBug ? EAcFeedbackKind::Bug : EAcFeedbackKind::Feedback, FString::Join(Words, TEXT(" ")), WhyNot))
		{
			OwnerDomain->AddLocalCommandText(WhyNot.ToString(), INDEX_NONE, RetailWindow ? FString() : GetShownTabId());
		}
		return true;
	}
	// RynthLink's panels: /rui turns them off and on, as the AC:Unreal client's does.
	if (Text[0] == TEXT('/') && Words.Num() == 1 && Words[0].Equals(TEXT("rui"), ESearchCase::IgnoreCase))
	{
		UAcRynthPanelsDomain::TogglePanels();
		return true;
	}
	const bool bClear = Words[0].Equals(TEXT("clear"), ESearchCase::IgnoreCase);
	const bool bTitle = Words[0].Equals(TEXT("title"), ESearchCase::IgnoreCase);
	if (!bClear && !bTitle)
	{
		return false;
	}
	int32 FloatingIndex = INDEX_NONE;
	for (int32 Index = 0; Index < RetailFloatingSurfaces.Num(); ++Index)
	{
		if (const UAcChatRetailSurface* Surface = RetailFloatingSurfaces[Index]; Surface && Surface->AdoptedEntry == &Entry)
		{
			FloatingIndex = Index;
			break;
		}
	}
	if (bClear)
	{
		OwnerDomain->ClearChatView(GetShownTabId(), RetailWindow ? TOptional<int32>(FloatingIndex) : TOptional<int32>(),
			Words.IsValidIndex(1) && Words[1].Equals(TEXT("all"), ESearchCase::IgnoreCase));
		return true;
	}
	// The retail-backed command stays with its client. Native has the same title in its player-module archive.
	if (const FAcBridgeReader* Reader = OwnerDomain->Subsystem ? OwnerDomain->Subsystem->GetReader() : nullptr;
		Reader && !Reader->IsNative())
	{
		return false;
	}
	FString Error;
	if (!RetailWindow || FloatingIndex == INDEX_NONE)
	{
		Error = TEXT("This command must be issued from a popup chat window.");
	}
	else if (Words.Num() == 1)
	{
		Error = TEXT("You must provide a new title for the window.");
	}
	else
	{
		Words.RemoveAt(0);
		const FString Title = FString::Join(Words, TEXT(" "));
		if (Title.Len() > 98)
		{
			Error = TEXT("Window title length cannot exceed 100 characters.");
		}
		else if (!RetailHostedOn || !RetailHostedOn->SetChatWindowTitle(FloatingIndex + 2, Title))
		{
			Error = TEXT("The window title could not be changed.");
		}
	}
	if (!Error.IsEmpty())
	{
		OwnerDomain->AddLocalCommandText(Error, FloatingIndex, RetailWindow ? FString() : GetShownTabId());
	}
	return true;
}

TArray<FAcChatLogLine> UAcChatDomain::SelectChatLines(const FString& TabId, TConstArrayView<FString> Filters) const
{
	TArray<FAcChatLogLine> Lines = ChatLog.SelectLines(Filters);
	const uint64* TabSerial = ClearedTabSerials.Find(TabId);
	const uint64 Serial = FMath::Max(AllTabsClearedSerial, TabSerial ? *TabSerial : uint64{0});
	Lines.RemoveAll([Serial, &TabId](const FAcChatLogLine& Line)
	{
		return Line.Serial <= Serial || (Line.LocalCommandTab && *Line.LocalCommandTab != TabId);
	});
	const FAcLayoutChatTab* Tab = FindTab(TabId);
	if (Tab && Tab->bShowTimestamps)
	{
		const uint64* StampSerial = TimestampTabSerials.Find(TabId);
		for (FAcChatLogLine& Line : Lines)
		{
			if (!StampSerial || Line.Serial >= *StampSerial)
			{
				Line = Line.WithTimestamp();
			}
		}
	}
	return Lines;
}

bool UAcChatDomain::IsRetailLineVisible(const FAcChatLogLine& Line, int32 FloatingIndex) const
{
	const uint64* Serial = ClearedRetailSerials.Find(FloatingIndex);
	return (!Serial || Line.Serial > *Serial) && IsRetailLineAfterHistory(Line) &&
		AcChatRetail::SelectsWindowText(FloatingIndex, Line);
}

void UAcChatDomain::ClearChatView(const FString& TabId, TOptional<int32> RetailWindowIndex, bool bAll)
{
	const uint64 Serial = ChatLog.GetLines().IsEmpty() ? 0 : ChatLog.GetLines().Last().Serial;
	if (bAll)
	{
		AllTabsClearedSerial = Serial;
		for (const FAcLayoutChatTab& Tab : Tabs)
		{
			ClearedTabSerials.Add(Tab.Id, Serial);
		}
		for (int32 Index = INDEX_NONE; Index < AcChatRetail::FloatingCount; ++Index)
		{
			ClearedRetailSerials.Add(Index, Serial);
		}
		UnreadCounts.Reset();
		TellAlertTabIds.Reset();
	}
	else if (RetailWindowIndex)
	{
		ClearedRetailSerials.Add(*RetailWindowIndex, Serial);
	}
	else
	{
		ClearedTabSerials.Add(TabId, Serial);
		UnreadCounts.Remove(TabId);
		TellAlertTabIds.Remove(TabId);
	}
	const auto Refresh = [&](UAcChatWidget* Window)
	{
		if (Window)
		{
			if (bAll || (!RetailWindowIndex && Window->GetShownTabId() == TabId))
			{
				Window->ClearRemasteredLogSelection();
			}
			Window->SyncFromDomain();
		}
	};
	Refresh(MainChatWidget);
	for (const auto& Pair : DetachedWindows)
	{
		Refresh(Pair.Value);
	}
	if (MainChatWidget)
	{
		MainChatWidget->RefreshRetailHistory(true);
	}
}

void UAcChatDomain::AddLocalCommandText(const FString& Text, int32 FloatingIndex, const FString& TabId)
{
	ChatLog.AddLocalCommand(Text, TabId);
	AnnounceNewestLine({}, TabId.IsEmpty() ? static_cast<uint8>(1u << (FloatingIndex + 1)) : uint8{0});
}
