#include "AcChatLogFile.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcChatDomain.h"
#include "AcUiModel.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

// #5984: `/log` copies the chat the player sees into a file as stock does (re/wire/ui-chat.md, "Logging chat to a
// file"). Every file here is under the automation transient folder, with made-up names.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatLogFileRulesTest, "Mattekar.UI.Chat.LogFile.Rules",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatLogFileRulesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	TestEqual(TEXT("a name with no extension gets .txt"), FAcChatLogFile::WithDefaultExtension(TEXT("session")),
		FString(TEXT("session.txt")));
	TestEqual(TEXT("one with an extension keeps it"), FAcChatLogFile::WithDefaultExtension(TEXT("chat.log")),
		FString(TEXT("chat.log")));
	TestEqual(TEXT("a folder's dot is not the name's extension"),
		FAcChatLogFile::WithDefaultExtension(TEXT("logs.old/session")), FString(TEXT("logs.old/session.txt")));

	const FString Text = FString(TEXT("Ann ")) + TCHAR(0x00E9) + TCHAR(0x201C) + TCHAR(0x4E2D) + TCHAR(0xD83D) + TCHAR(0xDE00);
	const TArray<uint8> Bytes = FAcChatLogFile::ToWindows1252(Text);
	const TArray<uint8> Expected = {'A', 'n', 'n', ' ', 0xE9, 0x93, '?', '?'};
	TestTrue(TEXT("Latin-1, the code page's own high punctuation, and one '?' for each character it lacks"), Bytes == Expected);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatLogFileCommandTest, "Mattekar.UI.Chat.LogFile.Command",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatLogFileCommandTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FString Folder = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("ChatLogFile"),
		FGuid::NewGuid().ToString(EGuidFormats::Digits));
	IFileManager::Get().MakeDirectory(*Folder, true);
	UAcUiModel* Model = NewObject<UAcUiModel>();
	UAcChatDomain* Domain = NewObject<UAcChatDomain>();
	Domain->BindUiModel(Model);
	Domain->SetLogFolderForTesting(Folder);
	const auto Newest = [Domain]() { return Domain->GetChatLog().GetLines().Last().Line; };
	const auto Speech = [Domain](const TCHAR* Text)
	{
		FAcUiChatMessage Message;
		Message.SenderName = TEXT("Ann");
		Message.SenderIid = 0x50000031;
		Message.Text = Text;
		Domain->AddToolingChat(Message);
	};
	const FString Path = FPaths::Combine(Folder, TEXT("session.txt"));
	const auto Written = [&Path]()
	{
		FString Content;
		FFileHelper::LoadFileToString(Content, *Path);
		return Content;
	};

	Domain->HandleLogCommand(FString());
	TestEqual(TEXT("a bare /log with no file asks for one"), Newest(),
		FString(TEXT("Please specify a file to append chat messages to.")));

	// As the native session hands /log over (the line after the command, as typed).
	FAcUiChatFileRequest Request;
	Request.Kind = EAcUiChatFileRequest::Log;
	Request.Argument = TEXT(" session");
	Domain->HandleChatFileRequest(Request);
	TestEqual(TEXT("/log names the file it copies to, with retail's .txt"), Newest(),
		FString(TEXT("Copying chat to session.txt.  Run command again with no arguments to turn off logging.")));
	Speech(TEXT("hi"));
	Domain->AddToolingLine(EAcChatKind::Screen, 0x1A, TEXT("You are too encumbered!"));
	Domain->AddToolingLine(EAcChatKind::System, -1, TEXT("A Mattekar-only line"));
	Domain->HandleLogCommand(TEXT("  "));
	TestEqual(TEXT("a bare /log turns logging off"), Newest(), FString(TEXT("Chat output now directed only to the screen.")));
	Speech(TEXT("after"));
	const FString First = FString(TEXT("Copying chat to session.txt.  Run command again with no arguments to turn off logging.\r\n"))
		+ TEXT("Ann says, \"hi\"\r\n") + TEXT("Chat log session.txt closed.\r\n");
	TestEqual(TEXT("the file holds the start, retail's sentence and the close; no centre-screen, Mattekar-only or later line"),
		Written(), First);

	Domain->HandleLogCommand(TEXT("session.txt"));
	Speech(TEXT("again"));
	Domain->HandleLogCommand(TEXT("other"));
	TestEqual(TEXT("another /log closes the first file into its last line"), Written(), First
		+ TEXT("Copying chat to session.txt.  Run command again with no arguments to turn off logging.\r\n")
		+ TEXT("Ann says, \"again\"\r\n") + TEXT("Chat log session.txt closed.\r\n"));

	Domain->HandleLogCommand(TEXT("missing/session"));
	TestEqual(TEXT("a file that cannot be opened is reported"), Newest(),
		FString(TEXT("Failed to redirect to file missing/session.txt!")));
	Domain->HandleLogCommand(TEXT("C:/Windows/session.txt"));
	TestEqual(TEXT("a full path outside the AC folder and documents is refused"), Newest(),
		FString(TEXT("Failed to redirect to file C:/Windows/session.txt!")));
	Domain->HandleLogCommand(FString());
	TestEqual(TEXT("and leaves nothing open"), Newest(), FString(TEXT("Please specify a file to append chat messages to.")));

#if PLATFORM_WINDOWS
	// A junction inside the AC folder that leads out of it: its real place is checked, so nothing is written there.
	const FString Outside = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::AutomationTransientDir(),
		TEXT("ChatLogFileOutside"), FGuid::NewGuid().ToString(EGuidFormats::Digits)));
	IFileManager::Get().MakeDirectory(*Outside, true);
	const FString Junction = FPaths::ConvertRelativePathToFull(FPaths::Combine(Folder, TEXT("away")));
	FString Out;
	FString Error;
	int32 ReturnCode = -1;
	FPlatformProcess::ExecProcess(TEXT("cmd.exe"), *FString::Printf(TEXT("/c mklink /J \"%s\" \"%s\""),
		*Junction.Replace(TEXT("/"), TEXT("\\")), *Outside.Replace(TEXT("/"), TEXT("\\"))), &ReturnCode, &Out, &Error);
	if (ReturnCode == 0)
	{
		Domain->HandleLogCommand(TEXT("away/escape"));
		TestEqual(TEXT("a name through a junction out of the AC folder is refused"), Newest(),
			FString(TEXT("Failed to redirect to file away/escape.txt!")));
		TestFalse(TEXT("and nothing is made where it leads"), FPaths::FileExists(FPaths::Combine(Outside, TEXT("escape.txt"))));
		IFileManager::Get().DeleteDirectory(*Junction, false, false);
	}
	else
	{
		AddWarning(FString::Printf(TEXT("mklink /J failed (%d), the junction case is skipped: %s"), ReturnCode, *Error));
	}
	// A link to nowhere in the AC folder cannot be resolved, so it is refused rather than taken for a new file (opening it
	// would follow the link out). A junction needs no privilege, so this case always runs.
	const FString DanglingJunction = FPaths::ConvertRelativePathToFull(FPaths::Combine(Folder, TEXT("nowhere.txt")));
	ReturnCode = -1;
	FPlatformProcess::ExecProcess(TEXT("cmd.exe"), *FString::Printf(TEXT("/c mklink /J \"%s\" \"%s\""),
		*DanglingJunction.Replace(TEXT("/"), TEXT("\\")), *FPaths::Combine(Outside, TEXT("missing")).Replace(TEXT("/"), TEXT("\\"))),
		&ReturnCode, &Out, &Error);
	if (TestEqual(TEXT("a junction to a missing folder is made"), ReturnCode, 0))
	{
		TestTrue(TEXT("a name that is a link to nowhere does not resolve"),
			FAcChatScript::ResolveRealPath(TEXT("nowhere.txt"), Folder, FString()).IsEmpty());
		IFileManager::Get().DeleteDirectory(*DanglingJunction, false, false);
	}
	// The same for a file link to a file outside that is not there yet (needs Developer Mode or elevation to make).
	const FString Dangling = FPaths::ConvertRelativePathToFull(FPaths::Combine(Folder, TEXT("dangle.txt")));
	const FString Target = FPaths::Combine(Outside, TEXT("target.txt"));
	ReturnCode = -1;
	FPlatformProcess::ExecProcess(TEXT("cmd.exe"), *FString::Printf(TEXT("/c mklink \"%s\" \"%s\""),
		*Dangling.Replace(TEXT("/"), TEXT("\\")), *Target.Replace(TEXT("/"), TEXT("\\"))), &ReturnCode, &Out, &Error);
	if (ReturnCode == 0)
	{
		Domain->HandleLogCommand(TEXT("dangle.txt"));
		TestEqual(TEXT("a file link to a missing file outside the AC folder is refused"), Newest(),
			FString(TEXT("Failed to redirect to file dangle.txt!")));
		TestFalse(TEXT("and its target is not made"), FPaths::FileExists(Target));
		IFileManager::Get().Delete(*Dangling, false, true, true);
	}
	else
	{
		AddInfo(FString::Printf(TEXT("mklink (a file symbolic link, which needs Developer Mode or elevation) failed (%d); "
			"the dangling file link case is skipped: %s"), ReturnCode, *Error));
	}
	IFileManager::Get().DeleteDirectory(*Outside, false, true);
#endif

	Domain->HandleLogCommand(TEXT("shutdown"));
	Domain->Deinitialize();
	FString Shutdown;
	FFileHelper::LoadFileToString(Shutdown, *FPaths::Combine(Folder, TEXT("shutdown.txt")));
	TestTrue(TEXT("the end of play writes the closing line and closes the file"),
		Shutdown.EndsWith(TEXT("Chat log shutdown.txt closed.\r\n")));
	IFileManager::Get().DeleteDirectory(*Folder, false, true);
	return true;
}

#endif
