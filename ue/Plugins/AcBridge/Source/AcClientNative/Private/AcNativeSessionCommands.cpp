#include "AcNativeSessionWorker.h"

#include "AcNativeActionPipe.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Guid.h"

// The native command endpoint (#6564, re/wire/native-command-endpoint.md): a local tool submits a typed line to the
// logged-in character without Decal, as the release rehearsal's teleports do. The line is never offered to plugins.

void FAcNativeSessionWorker::OpenCommandEndpoint()
{
	Commands = MakeUnique<FAcNativeActionPipe>();
	CommandEndpoint = FString::Printf(TEXT("%u.%s"), FPlatformProcess::GetCurrentProcessId(),
		*FGuid::NewGuid().ToString(EGuidFormats::Digits));
	if (!Commands->Open(FString(AcDecal::CommandsPrefix) + CommandEndpoint))
	{
		UE_LOG(LogAcNativeSession, Warning, TEXT("Could not open the local native command endpoint."));
		Commands.Reset();
		CommandEndpoint.Reset();
	}
}

void FAcNativeSessionWorker::PumpCommandEndpoint()
{
	if (!Commands)
	{
		return;
	}
	AcDecal::FRequest Request{};
	uint64 Ticket = 0;
	if (Commands->Receive(Request, Ticket))
	{
		Commands->Reply(Ticket, AnswerCommandRequest(Request, Commands->GetRequestText()));
	}
}

AcDecal::EResult FAcNativeSessionWorker::AnswerCommandRequest(const AcDecal::FRequest& Request, const FString& Line)
{
	using AcDecal::EResult;
	if (Request.Action != AcDecal::EAction::RunCommand)
	{
		return EResult::Unsupported;
	}
	if (bCloseRequested.load() || Phase != EAcNativeSessionPhase::InWorld || !PlayerId || Request.PlayerId != PlayerId
		|| bCharacterLogoffRequested.load())
	{
		return EResult::StaleSession;
	}
	if (Request.First || Request.Second || Request.Third || Request.ConfirmationRecord || Request.Quantity
		|| Request.AutoStack)
	{
		return EResult::InvalidArgument;
	}
	return RunDecalCommand(Line);
}
