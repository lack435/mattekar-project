#include "AcNativeSessionWorker.h"

#include "AcNativeDecalChannel.h"
#include "AcNativeSession.h"
#include "Misc/ScopeLock.h"
#include "ac_server_dialog_policy.h"

static bool IsServerQuestion(uint32 Type)
{
	return Type == 2 || Type == 3 || Type == 6 || Type == 7;
}

bool FAcNativeSessionWorker::CopyServerDialogs(uint32& InOutRevision, FAcNativeServerDialogSnapshot& Out) const
{
	FScopeLock Lock(&UpdateMutex);
	if (Update.Phase != EAcNativeSessionPhase::InWorld || ServerDialogs.seq == InOutRevision)
	{
		return false;
	}
	Out = ServerDialogs;
	InOutRevision = Out.seq;
	return true;
}

bool FAcNativeSessionWorker::AnswerServerDialog(uint32 Serial, bool bAccepted)
{
	FScopeLock Lock(&UpdateMutex);
	return !bCloseRequested.load() && AcServerDialog_FindOpen(ServerDialogs, Serial) &&
		GameplayCommands.Enqueue(FAcNativeServerDialogAnswer{Serial, bAccepted}) == EAcNativeGameplayResult::Queued;
}

void FAcNativeSessionWorker::ObserveServerPopup(const AcCore::FInboundMessage& Message)
{
	const AcCore::FCommunicationEvent* Event = std::get_if<AcCore::FCommunicationEvent>(&Message.Payload);
	if (!Event || (Event->Type != AcCore::ECommunicationEventType::PopUpString &&
		Event->Type != AcCore::ECommunicationEventType::PopUpStringAlias) || !PlayerId ||
		(Event->Envelope && Message.ObjectId != PlayerId))
	{
		return;
	}
	const std::string& Text = std::get<std::string>(Event->Payload);
	FScopeLock Lock(&UpdateMutex);
	AcServerDialog_Append(ServerDialogs, AC_SERVER_DIALOG_KIND_NOTICE, 0, 0,
		Text.data(), static_cast<uint32>(Text.size()));
	++ServerDialogs.seq;
}

bool FAcNativeSessionWorker::ObserveServerQuestion(const AcCore::FConfirmationEvent& Event, uint32 RecordSequence,
	double Now)
{
	const uint32 Type = Event.Type;
	if (!IsServerQuestion(Type))
	{
		return false;
	}
	FScopeLock Lock(&UpdateMutex);
	if (Decal)
	{
		// With no plugin host running nothing could answer the prompt, so it shows at once (#5934).
		Decal->ObserveConfirmation(Event, bDecalHostActive.load() ? RecordSequence : 0u, Now);
	}
	const FServerQuestion* Current = ServerQuestions.Find(Type);
	if (Event.Envelope.EventType == AcCore::ConfirmationDoneEventType)
	{
		if (Current && (!Event.Context || Current->Context == Event.Context))
		{
			if (Decal)
			{
				Decal->ConsumeConfirmation(Type);
			}
			ServerQuestions.Remove(Type);
			if (AcServerDialog_Close(ServerDialogs, Type, Event.Context))
			{
				++ServerDialogs.seq;
			}
		}
		return true;
	}
	std::string Prompt = Event.Prompt;
	if (Type != 7)
	{
		Prompt += " Continue?";
	}
	if (!Current || Current->Context != Event.Context || Current->Prompt != Prompt)
	{
		if (AcServerDialog_Close(ServerDialogs, Type, 0))
		{
			++ServerDialogs.seq;
		}
		ServerQuestions.Add(Type, FServerQuestion{Event.Context, 0, std::move(Prompt)});
	}
	if (!IsDecalPromptDeferred(Type, Event.Context))
	{
		PublishServerQuestion(Type, Event.Context);
	}
	return true;
}

// The callers hold UpdateMutex, including the sidecar's presentation callbacks.
void FAcNativeSessionWorker::PublishServerQuestion(uint32 Type, uint32 Context)
{
	FServerQuestion* Question = ServerQuestions.Find(Type);
	if (Question && Question->Context == Context && !Question->Serial)
	{
		Question->Serial = AcServerDialog_Append(ServerDialogs, AC_SERVER_DIALOG_KIND_YES_NO, Type, Context,
			Question->Prompt.data(), static_cast<uint32>(Question->Prompt.size()));
		++ServerDialogs.seq;
	}
}

void FAcNativeSessionWorker::SendServerDialogAnswer(const FAcNativeServerDialogAnswer& Answer)
{
	uint32 Type = 0;
	uint32 Context = 0;
	TOptional<FClientQuestion> Local;
	{
		FScopeLock Lock(&UpdateMutex);
		const AcServerDialogEntry* Entry = AcServerDialog_FindOpen(ServerDialogs, Answer.Serial);
		if (!Entry)
		{
			return;
		}
		Type = Entry->server_type;
		Context = Entry->server_context;
		if (Entry->kind == AC_SERVER_DIALOG_KIND_CLIENT_YES_NO)
		{
			if (!ClientQuestion || ClientQuestion->Serial != Answer.Serial)
			{
				return;
			}
			Local = ClientQuestion;
		}
	}
	const bool bAnswered = Local
		? AnswerClientQuestion(Local.GetValue(), Answer.bAccepted)
		: ReplyToServerQuestion(Type, Context, Answer.bAccepted) == AcDecal::EResult::Succeeded;
	if (!bAnswered)
	{
		FScopeLock Lock(&UpdateMutex);
		if (AcServerDialogEntry* Entry = AcServerDialog_FindOpen(ServerDialogs, Answer.Serial))
		{
			++Entry->answer_refusals;
			++ServerDialogs.seq;
		}
	}
	else if (Local)
	{
		FScopeLock Lock(&UpdateMutex);
		if (ClientQuestion && ClientQuestion->Serial == Answer.Serial)
		{
			ClientQuestion.Reset();
			AcServerDialog_CloseOfKind(ServerDialogs, AC_SERVER_DIALOG_KIND_CLIENT_YES_NO, 0, 0);
			++ServerDialogs.seq;
		}
	}
}

AcDecal::EResult FAcNativeSessionWorker::ReplyToServerQuestion(uint32 Type, uint32 Context, bool bAccepted)
{
	using AcDecal::EResult;
	if (!IsServerQuestion(Type))
	{
		return EResult::Unsupported;
	}
	{
		FScopeLock Lock(&UpdateMutex);
		const FServerQuestion* Question = ServerQuestions.Find(Type);
		if (!Question || Question->Context != Context)
		{
			return EResult::StaleConfirmation;
		}
	}
	if (!SendServerConfirmation(Type, Context, bAccepted))
	{
		return EResult::Unavailable;
	}
	FScopeLock Lock(&UpdateMutex);
	const FServerQuestion* Question = ServerQuestions.Find(Type);
	if (Question && Question->Context == Context)
	{
		ServerQuestions.Remove(Type);
		if (AcServerDialog_Close(ServerDialogs, Type, Context))
		{
			++ServerDialogs.seq;
		}
	}
	return EResult::Succeeded;
}

bool FAcNativeSession::CopyServerDialogs(uint32& InOutRevision, FAcNativeServerDialogSnapshot& Out) const
{
	return Worker && Worker->CopyServerDialogs(InOutRevision, Out);
}

bool FAcNativeSession::AnswerServerDialog(uint32 Serial, bool bAccepted)
{
	return Worker && Worker->AnswerServerDialog(Serial, bAccepted);
}
