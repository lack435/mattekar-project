#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS && PLATFORM_WINDOWS

#include "AcNativeActionPipe.h"
#include "Misc/AutomationTest.h"
#include "SocketSubsystem.h"

#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
// windows.h's LoadImage macro would rename FAcNativeAllegianceTitles::LoadImage in a later unity file.
#undef LoadImage

// #6564: every native session opens a local command endpoint, Decal or not, that takes a typed line for the
// logged-in character (re/wire/native-command-endpoint.md).

using FAcNativeCommandEndpointTestAccess = TAcNativeSessionWorkerTestAccess<struct FAcNativeCommandEndpointTestAccessTag>;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeCommandEndpointTestAccessTag>
{
	static constexpr uint32 Player = 0x50001234;

	/** A session at the character list with its command endpoint open and no Decal endpoint. */
	static TUniquePtr<FAcNativeSessionWorker> MakeWorker()
	{
		FString Password;
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
			*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000,
			TEXT("fixture"), Password, FString());
		Worker->Publish(EAcNativeSessionPhase::CharacterList);
		Worker->OpenCommandEndpoint();
		return Worker->Commands ? MoveTemp(Worker) : nullptr;
	}

	static void EnterWorld(FAcNativeSessionWorker& Worker)
	{
		Worker.PlayerId = Player;
		Worker.GameplayCommands.Open();
		Worker.Publish(EAcNativeSessionPhase::InWorld);
	}

	static bool HasDecal(const FAcNativeSessionWorker& Worker) { return Worker.Decal.IsValid(); }
	static int32 GameplayCommandCount(const FAcNativeSessionWorker& Worker) { return Worker.GameplayCommands.Num(); }
	static void RequestLogoff(FAcNativeSessionWorker& Worker) { Worker.bCharacterLogoffRequested.store(true); }

	/** One request and its line through the endpoint's pipe, as a tool sends it, and the session's answer. */
	static AcDecal::EResult Exchange(FAcNativeSessionWorker& Worker, const TCHAR* Line, uint32 PlayerId = Player,
		AcDecal::EAction Action = AcDecal::EAction::RunCommand, uint32 First = 0)
	{
		Worker.PumpCommandEndpoint();
		const FString Pipe = FString(AcDecal::CommandsPrefix) + Worker.CommandEndpoint;
		const HANDLE Client = CreateFileW(*Pipe, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
		if (Client == INVALID_HANDLE_VALUE)
		{
			return AcDecal::EResult{};
		}
		AcDecal::FRequest Request;
		Request.RequestId = ++NextRequest;
		Request.PlayerId = PlayerId;
		Request.Action = Action;
		Request.First = First;
		Request.DeadlineMilliseconds = GetTickCount64() + 1000;
		TArray<uint8> Message;
		Message.Append(reinterpret_cast<const uint8*>(&Request), sizeof(Request));
		const FTCHARToUTF16 Text(Line);
		Message.Append(reinterpret_cast<const uint8*>(Text.Get()), Text.Length() * 2);
		AcDecal::FReply Reply{};
		DWORD Written = 0;
		DWORD Read = 0;
		if (WriteFile(Client, Message.GetData(), Message.Num(), &Written, nullptr) && Written == static_cast<DWORD>(Message.Num()))
		{
			Worker.PumpCommandEndpoint();
			DWORD Available = 0;
			if (!PeekNamedPipe(Client, nullptr, 0, nullptr, &Available, nullptr) || Available != sizeof(Reply)
				|| !ReadFile(Client, &Reply, sizeof(Reply), &Read, nullptr) || Reply.RequestId != Request.RequestId)
			{
				Reply = {};
			}
		}
		CloseHandle(Client);
		Worker.PumpCommandEndpoint();
		return Reply.Result;
	}

	static inline uint32 NextRequest = 0;
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeCommandEndpointTest,
	"Mattekar.NativeCore.Gameplay.CommandEndpoint", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeCommandEndpointTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeCommandEndpointTestAccess;
	using AcDecal::EAction;
	using AcDecal::EResult;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	if (!TestNotNull(TEXT("the command endpoint opens"), Worker.Get()))
	{
		return false;
	}
	TestFalse(TEXT("without any Decal endpoint"), Access::HasDecal(*Worker));
	TestEqual(TEXT("no character in the world yet"), Access::Exchange(*Worker, TEXT("/say Hi"), 0), EResult::StaleSession);

	Access::EnterWorld(*Worker);
	TestEqual(TEXT("a typed line is taken"), Access::Exchange(*Worker, TEXT("/say Hi")), EResult::Succeeded);
	TestEqual(TEXT("and queued as the chat box queues it"), Access::GameplayCommandCount(*Worker), 1);
	TestEqual(TEXT("another character's line is stale"),
		Access::Exchange(*Worker, TEXT("/say Hi"), Access::Player + 1), EResult::StaleSession);
	TestEqual(TEXT("argument words must be zero"),
		Access::Exchange(*Worker, TEXT("/say Hi"), Access::Player, EAction::RunCommand, 7), EResult::InvalidArgument);
	TestEqual(TEXT("a blank line is refused"), Access::Exchange(*Worker, TEXT("   ")), EResult::InvalidArgument);
	TestEqual(TEXT("only RunCommand is served"),
		Access::Exchange(*Worker, TEXT("/say Hi"), Access::Player, EAction::ChatText), EResult::Unsupported);
	TestEqual(TEXT("nothing else was queued"), Access::GameplayCommandCount(*Worker), 1);

	Access::RequestLogoff(*Worker);
	TestEqual(TEXT("a pending logoff makes it stale"), Access::Exchange(*Worker, TEXT("/say Hi")), EResult::StaleSession);
	return true;
}

#endif
