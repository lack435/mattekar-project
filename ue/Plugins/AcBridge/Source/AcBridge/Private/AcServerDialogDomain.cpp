#include "AcServerDialogDomain.h"

#include "AcBridgeInputWriter.h"
#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcLegacyViewDomain.h"
#include "AcLobbyDomain.h"
#include "AcLobbyNativeServerDialog.h"
#include "AcNotificationsDomain.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailUiDomain.h"
#include "AcServerDialogWidget.h"
#include "AcUiWindowManager.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "MattekarSettingsSubsystem.h"

#define LOCTEXT_NAMESPACE "MattekarServerDialog"

void UAcServerDialogDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	// Notifications registers before this domain (AcBridgeSubsystem.cpp): a refused answer is said there.
	Notifications = Owner.GetDomain<UAcNotificationsDomain>();
	if (UGameInstance* GameInstance = Owner.GetWorld() ? Owner.GetWorld()->GetGameInstance() : nullptr)
	{
		SettingsSubsystem = GameInstance->GetSubsystem<UMattekarSettingsSubsystem>();
	}
}

void UAcServerDialogDomain::Deinitialize()
{
	OnBridgeLost();
	TeardownPrompt();
	Notifications = nullptr;
	SettingsSubsystem = nullptr;
	Subsystem = nullptr;
}

void UAcServerDialogDomain::OnBridgeLost()
{
	// A new bridge publishes from serial 1 under its own epoch; this one's dialogs went with it.
	Queue.Reset();
	Answered.Reset();
	LastSnapshotSeq = 0u;
	BridgeEpoch = 0u;
	LastSerial = 0u;
	bBaselined = false;
	bInWorld = false;
	RefreshPrompt();
}

void UAcServerDialogDomain::TickDomain(const FAcFrameContextV2& Ctx, float)
{
	if (!Subsystem)
	{
		return;
	}
	if (bInWorld && !Ctx.bInWorld)
	{
		// Leaving the world ends this character's dialogs: an unread popup is not the next character's.
		Queue.Reset();
		Answered.Reset();
	}
	bInWorld = Ctx.bInWorld;
	// The reader, not the writer: under the UI gallery the writer opens no section (#3021).
	const FAcBridgeReader* Reader = Subsystem->GetReader();
	FAcServerDialogSnapshotState Snapshot;
	if (Reader && Reader->ReadServerDialogs(LastSnapshotSeq, Snapshot))
	{
		ApplySnapshot(Snapshot);
	}
	else
	{
		RefreshPrompt();
	}
	SyncRetailPrompt();
}

void UAcServerDialogDomain::SyncRetailPrompt()
{
	if (!Prompt)
	{
		return;
	}
	// Original View draws retail's own dialog on its retail UI host (#5387, re/wire/ui-dialogs.md).
	const UAcLegacyViewDomain* Legacy = Subsystem->GetDomain<UAcLegacyViewDomain>();
	const bool bRetail = Legacy && Legacy->IsRetailUiHosted();
	const TSharedPtr<const IAcOriginalViewUiAppearance> Appearance =
		bRetail ? Legacy->GetNativeUiPreviewAppearance() : nullptr;
	Prompt->SyncRetailDialog(bRetail ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr, Appearance.Get());
}

void UAcServerDialogDomain::ApplySnapshot(const FAcServerDialogSnapshotState& Snapshot)
{
	const bool bNewBridge = !bBaselined || Snapshot.BridgeEpoch != BridgeEpoch || Snapshot.LatestSerial < LastSerial;
	if (bNewBridge)
	{
		// The first read (or a reinjected bridge): earlier popups are history, an open question is still asked.
		Queue.Reset();
		Answered.Reset();
		BridgeEpoch = Snapshot.BridgeEpoch;
		LastSerial = 0u;
		bBaselined = true;
	}
	for (const FAcServerDialogEntry& Entry : Snapshot.Entries)
	{
		if (Entry.Serial <= LastSerial)
		{
			continue;
		}
		// v149 (#3326): the client's own questions (/die, ...) are asked and answered as the server's are.
		const bool bQuestion = Entry.Kind == AC_SERVER_DIALOG_KIND_YES_NO || Entry.Kind == AC_SERVER_DIALOG_KIND_CLIENT_YES_NO;
		if ((bQuestion && Entry.bOpen) || (!bQuestion && (!bNewBridge || Snapshot.bFromNativeSession)))
		{
			if (!bQuestion)
			{
				// Retail keeps one popup: a new one replaces the one up (a question has its own dialog there).
				Queue.RemoveAll([](const FQueuedDialog& Queued) { return !Queued.bQuestion; });
			}
			FQueuedDialog& Dialog = Queue.AddDefaulted_GetRef();
			Dialog.Serial = Entry.Serial;
			Dialog.bQuestion = bQuestion;
			Dialog.AnswerRefusals = Entry.AnswerRefusals;
			Dialog.Text = Entry.Text;
		}
	}
	LastSerial = FMath::Max(LastSerial, Snapshot.LatestSerial);
	auto FindEntry = [&Snapshot](uint32 Serial)
	{
		return Snapshot.Entries.FindByPredicate(
			[Serial](const FAcServerDialogEntry& Candidate) { return Candidate.Serial == Serial; });
	};
	// A question the bridge closed (withdrawn, answered, the player left the world, overwritten) leaves the queue.
	Queue.RemoveAll([&FindEntry](FQueuedDialog& Dialog)
	{
		if (!Dialog.bQuestion)
		{
			return false;
		}
		const FAcServerDialogEntry* Entry = FindEntry(Dialog.Serial);
		if (Entry && Entry->bOpen)
		{
			Dialog.AnswerRefusals = Entry->AnswerRefusals;
			return false;
		}
		return true;
	});
	// An answered question the client refused to send is still open: ask it again, now.
	bool bRefused = false;
	for (int32 Index = Answered.Num() - 1; Index >= 0; --Index)
	{
		const FAcServerDialogEntry* Entry = FindEntry(Answered[Index].Serial);
		if (!Entry || !Entry->bOpen)
		{
			Answered.RemoveAt(Index);
		}
		else if (Entry->AnswerRefusals > Answered[Index].AnswerRefusals)
		{
			FQueuedDialog Dialog = Answered[Index];
			Dialog.AnswerRefusals = Entry->AnswerRefusals;
			Answered.RemoveAt(Index);
			Queue.Add(MoveTemp(Dialog));
			bRefused = true;
		}
	}
	if (bRefused && Notifications)
	{
		Notifications->Post(LOCTEXT("AnswerRefused", "The game didn't take that answer. Try again."),
			EAcNotificationSeverity::Warning);
	}
	RefreshPrompt();
}

void UAcServerDialogDomain::Answer(bool bAccept)
{
	if (Queue.IsEmpty() || !bInWorld)
	{
		return;
	}
	const FQueuedDialog Shown = Queue.Last();
	if (Shown.bQuestion && !SendAnswer(Shown.Serial, bAccept))
	{
		// The bridge has not taken an answer yet (one a moment ago), or is gone: keep asking.
		if (Notifications)
		{
			Notifications->Post(LOCTEXT("AnswerFailed", "The game didn't take that answer. Try again."),
				EAcNotificationSeverity::Warning);
		}
		return;
	}
	if (Shown.bQuestion)
	{
		Answered.Add(Shown);
	}
	Queue.Pop();
	RefreshPrompt();
}

bool UAcServerDialogDomain::IsShowingDialog() const
{
	return Prompt && Prompt->IsShowingDialog();
}

bool UAcServerDialogDomain::DismissForEscape()
{
	if (!IsShowingDialog())
	{
		return false;
	}
	// OK for a popup; No for a question, which leaves the player where they were.
	Answer(false);
	return true;
}

bool UAcServerDialogDomain::SendAnswer(uint32 Serial, bool bYes)
{
#if WITH_DEV_AUTOMATION_TESTS
	if (AnswerSinkForTesting)
	{
		return AnswerSinkForTesting(BridgeEpoch, Serial, bYes);
	}
#endif
	UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	if (Lobby && Lobby->IsNativeBackend())
	{
		return AcLobbyNativeServerDialog::AnswerServerDialog(*Lobby, BridgeEpoch, Serial, bYes);
	}
	FAcBridgeInputWriter* Writer = Subsystem ? Subsystem->GetInputWriter() : nullptr;
	return Writer && Writer->EnsureOpen() && Writer->SubmitServerDialogResponse(BridgeEpoch, Serial, bYes);
}

void UAcServerDialogDomain::RefreshPrompt()
{
	const bool bShow = bInWorld && !Queue.IsEmpty();
	if (bShow)
	{
		EnsurePrompt();
	}
	if (Prompt)
	{
		Prompt->ShowDialog(bShow, bShow ? Queue.Last().Text : FString(), bShow && Queue.Last().bQuestion);
	}
	SetEscapeRegistered(bShow && Prompt != nullptr);
	if (!bInWorld && !bPromptInjected)
	{
		TeardownPrompt();
	}
}

void UAcServerDialogDomain::EnsurePrompt()
{
	if (Prompt)
	{
		return;
	}
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (!World || !GEngine || !GEngine->GameViewport)
	{
		return;
	}
	Prompt = CreateWidget<UAcServerDialogWidget>(World, UAcServerDialogWidget::StaticClass());
	if (Prompt)
	{
		Prompt->SetServerDialogDomain(this);
		UAcUiWindowManager::PresentIn(Subsystem, Prompt);
	}
}

void UAcServerDialogDomain::TeardownPrompt()
{
	SetEscapeRegistered(false);
	if (Prompt && !bPromptInjected)
	{
		Prompt->RemoveFromParent();
		Prompt->SetServerDialogDomain(nullptr);
		Prompt = nullptr;
	}
}

void UAcServerDialogDomain::SetEscapeRegistered(bool bRegister)
{
	if (bRegister == bEscapeRegistered || !SettingsSubsystem)
	{
		return;
	}
	if (bRegister)
	{
		SettingsSubsystem->RegisterEscapeDismissable(this);
	}
	else
	{
		SettingsSubsystem->UnregisterEscapeDismissable(this);
	}
	bEscapeRegistered = bRegister;
}

#if WITH_DEV_AUTOMATION_TESTS
void UAcServerDialogDomain::ConnectForTesting(UAcServerDialogWidget& InPrompt, UAcNotificationsDomain* InNotifications,
	TFunction<bool(uint32 BridgeEpoch, uint32 Serial, bool bYes)> AnswerSink)
{
	Prompt = &InPrompt;
	Prompt->SetServerDialogDomain(this);
	bPromptInjected = true;
	Notifications = InNotifications;
	AnswerSinkForTesting = MoveTemp(AnswerSink);
}

void UAcServerDialogDomain::ApplySnapshotForTesting(const FAcServerDialogSnapshotState& Snapshot, bool bInWorldNow)
{
	bInWorld = bInWorldNow;
	ApplySnapshot(Snapshot);
}
#endif

#undef LOCTEXT_NAMESPACE
