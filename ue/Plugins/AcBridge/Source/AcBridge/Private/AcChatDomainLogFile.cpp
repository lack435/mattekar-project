#include "AcChatDomain.h"

#include "AcChatRetailLayout.h"
#include "AcNativeDatDirectory.h"
#include "HAL/PlatformProcess.h"

// `/log` (#5984): stock copies each line its chat shows into a file (re/wire/ui-chat.md, "Logging chat to a file").
// Every shown line passes AnnounceNewestLine after squelch and the Decal plugins, so the file gets what the player saw.

void UAcChatDomain::HandleLogCommand(const FString& Argument)
{
	const FString Requested = Argument.TrimStartAndEnd();
	if (Requested.IsEmpty())
	{
		if (LogFile.IsOpen())
		{
			CloseLogFile(/*bAnnounce=*/true);
			PostLogNotice(TEXT("Chat output now directed only to the screen."));
		}
		else
		{
			PostLogNotice(TEXT("Please specify a file to append chat messages to."));
		}
		return;
	}
	const FString Name = FAcChatLogFile::WithDefaultExtension(Requested);
	CloseLogFile(/*bAnnounce=*/true);
	// /loadfile's rule (re/wire/native-gameplay-input.md "Chat scripts"): a relative name in the player's AC folder, stock's
	// working folder; a full path only inside it or their documents, links and junctions followed. Anywhere else fails
	// as an unopenable file does.
	const FString GameFolder = LogFolderForTesting.IsEmpty() ? AcResolveSessionDatDirectory(Subsystem) : LogFolderForTesting;
	const FString Path = FAcChatScript::ResolveRealPath(Name, GameFolder, FPlatformProcess::UserDir());
	if (LogFile.Open(Path))
	{
		LogFileName = Name;
		// After the open, so it is the file's first line.
		PostLogNotice(FString::Printf(TEXT("Copying chat to %s.  Run command again with no arguments to turn off logging."), *Name));
	}
	else
	{
		PostLogNotice(FString::Printf(TEXT("Failed to redirect to file %s!"), *Name));
	}
}

void UAcChatDomain::WriteToLogFile(const FAcChatLogLine& Line)
{
	// Retail's scroll writes what it prints, never a centre-screen line; a Mattekar-only line it would not print either.
	if (!LogFile.IsOpen() || Line.RetailTextType == AcChatRetail::NoTextType || Line.RetailTextType == AcChatRetail::ScreenTextType)
	{
		return;
	}
	// The sentence the log shows (speech and tells as retail writes them), its line feeds at either end stripped.
	FString Text = Line.RetailText.IsEmpty() ? Line.Line : Line.RetailText;
	int32 First = 0;
	int32 Last = Text.Len();
	while (First < Last && Text[First] == TEXT('\n'))
	{
		++First;
	}
	while (Last > First && Text[Last - 1] == TEXT('\n'))
	{
		--Last;
	}
	if (!LogFile.WriteLine(Line.RetailTimestamp + Text.Mid(First, Last - First)))
	{
		// A file that stops taking lines (a full disk, a removed drive) is closed and said so, once.
		const FString Name = LogFileName;
		LogFile.Close();
		LogFileName.Reset();
		PostLogNotice(FString::Printf(TEXT("Failed to redirect to file %s!"), *Name));
	}
}

void UAcChatDomain::CloseLogFile(bool bAnnounce)
{
	if (!LogFile.IsOpen())
	{
		return;
	}
	// Stock prints the closing line while the file is open, so it is the file's last.
	const FString Closing = FString::Printf(TEXT("Chat log %s closed."), *LogFileName);
	if (bAnnounce)
	{
		PostLogNotice(Closing);
	}
	else
	{
		LogFile.WriteLine(Closing);
	}
	LogFile.Close();
	LogFileName.Reset();
}

void UAcChatDomain::PostLogNotice(const FString& Text)
{
	FAcUiSystemMessage Notice;
	Notice.Text = Text;
	Notice.ChatType = 0;
	Notice.bLocal = true;
	if (ChatLog.AddSystem(Notice))
	{
		AnnounceNewestLine();
	}
}
