#include "AcChatDomain.h"

#include "AcBridgeReaderUiEvents.h"
#include "AcNativeDatDirectory.h"
#include "HAL/PlatformProcess.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

// Retail's /loadfile (#5983; re/wire/native-gameplay-input.md "Chat scripts") on the native client: the session
// hands the command here, this reads the file from the player's AC folder (or their documents, by full path),
// and each line comes back through the chat entry's own submission, Decal first, one a frame.

void UAcChatDomain::HandleChatFileRequest(const FAcUiChatFileRequest& Request)
{
	switch (Request.Kind)
	{
	case EAcUiChatFileRequest::LoadFile:
		StartChatScript(Request.Argument);
		break;
	case EAcUiChatFileRequest::Log:
		HandleLogCommand(Request.Argument);
		break;
	}
}

void UAcChatDomain::StartChatScript(const FString& Name)
{
	if (!UiModel)
	{
		return;
	}
	if (Name.IsEmpty())
	{
		ChatScript.NoteLoadRequest();
		UiModel->ShowLocalNotice(TEXT("You must provide a file name."));
		return;
	}
	const FString Path = FAcChatScript::ResolveRealPath(Name, AcResolveSessionDatDirectory(Subsystem),
		FPlatformProcess::UserDir());
	// A script is a handful of typed lines; a file past MaxScriptBytes is not one, and reading it would stall the frame.
	constexpr int64 MaxScriptBytes = 1024 * 1024;
	TArray<FString> Lines;
	if (Path.IsEmpty() || IFileManager::Get().FileSize(*Path) > MaxScriptBytes ||
		!FFileHelper::LoadFileToStringArray(Lines, *Path))
	{
		ChatScript.NoteLoadRequest();
		UiModel->ShowLocalNotice(FString::Printf(TEXT("Cannot open file %s"), *Name));
		return;
	}
	if (!ChatScript.Start(Path, Lines, FPlatformTime::Seconds()))
	{
		UiModel->ShowLocalNotice(FString::Printf(TEXT("%s is already running."), *Name));
	}
}

void UAcChatDomain::TickChatScript(bool bInWorld)
{
	if (!bInWorld || !UiModel)
	{
		ChatScript.Clear();
		return;
	}
	bool bCapped = false;
	TOptional<FString> Line = ChatScript.TakeNextLine(FDateTime::Now(), FPlatformTime::Seconds(), bCapped);
	if (bCapped)
	{
		UiModel->ShowLocalNotice(FString::Printf(TEXT("The chat script stopped after %d lines."), FAcChatScript::MaxChainLines));
		return;
	}
	if (!Line)
	{
		return;
	}
	// Retail echoes each line to the chat window as it runs it.
	FAcUiSystemMessage Echo;
	Echo.Text = *Line;
	Echo.ChatType = 0;
	Echo.bLocal = true;
	if (ChatLog.AddSystem(Echo))
	{
		AnnounceNewestLine();
	}
	UiModel->SendChat(*Line);
}
