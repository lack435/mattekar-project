#include "AcNativeSession.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CoreGlobals.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "IPAddress.h"
#include "Misc/AutomationTest.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/ScopeLock.h"
#include "Misc/Timespan.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

namespace
{
/** Every line any thread logs while it lives. */
class FGdleLoginLog final : public FOutputDevice
{
public:
	FGdleLoginLog() { GLog->AddOutputDevice(this); }
	~FGdleLoginLog() override { GLog->RemoveOutputDevice(this); }
	void Serialize(const TCHAR* Line, ELogVerbosity::Type, const FName&) override
	{
		FScopeLock Scope(&Mutex);
		Text += Line;
		Text += TEXT("\n");
	}
	bool CanBeUsedOnAnyThread() const override { return true; }
	bool CanBeUsedOnMultipleThreads() const override { return true; }
	FString GetText()
	{
		GLog->Flush();
		FScopeLock Scope(&Mutex);
		return Text;
	}

private:
	FCriticalSection Mutex;
	FString Text;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeGdleLoginTest, "Mattekar.NativeCore.Login.GdleForm",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeGdleLoginTest::RunTest(const FString&)
{
	ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	const FUniqueSocket Server = Sockets->CreateUniqueSocket(NAME_DGram, TEXT("Login form test"), FNetworkProtocolTypes::IPv4);
	const TSharedRef<FInternetAddr> Address = Sockets->CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	Address->SetLoopbackAddress();
	Address->SetPort(0);
	if (!TestTrue(TEXT("Bind a loopback server"), Server && Server->Bind(*Address)))
	{
		return false;
	}
	Server->GetAddress(*Address);

	// An old GDL server's refusals: bad login (0) and full (5).
	const TArray<uint8> BadLogin{0, 0, 0, 0, 0, 0, 0x80, 0, 0xEC, 0x70, 0x76, 0xBB, 11, 0, 0, 0, 4, 0, 1, 0, 0, 0, 0, 0};
	const TArray<uint8> ServerFull{0, 0, 0, 0, 0, 0, 0x80, 0, 0xF1, 0x70, 0x76, 0xBB, 11, 0, 0, 0, 4, 0, 1, 0, 5, 0, 0, 0};
	const FString Secret = TEXT("zq:7secret");

	const auto Login = [&](const TCHAR* Account, bool bGdleServer, const TArray<uint8>& Reply, EAcNativeSessionError Expected,
		bool bKnownClassicGdl = false, bool bAnswerLate = false)
	{
		TArray<uint8> Logon;
		FGdleLoginLog Log;
		FString Password = Secret;
		const TUniquePtr<FAcNativeSession> Session = FAcNativeSession::Start(TEXT("127.0.0.1"),
			static_cast<uint16>(Address->GetPort()), Account, Password, FString(), false, FString(), false, bGdleServer, bKnownClassicGdl);
		TestTrue(TEXT("The caller's password is cleared"), Session.IsValid() && Password.IsEmpty());
		uint8 Buffer[512]{};
		int32 Received = 0;
		const TSharedRef<FInternetAddr> Client = Sockets->CreateInternetAddr(FNetworkProtocolTypes::IPv4);
		if (TestTrue(TEXT("The login reaches the server"),
			Server->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromSeconds(10)) &&
			Server->RecvFrom(Buffer, sizeof(Buffer), Received, *Client)))
		{
			Logon.Append(Buffer, Received);
			// Past retail's 2 s: the request comes again, unless the server is known to take that for a second login.
			bool bRepeated = false;
			const double Answer = FPlatformTime::Seconds() + (bAnswerLate ? 2.3 : 0.0);
			for (double Now = FPlatformTime::Seconds(); Now < Answer; Now = FPlatformTime::Seconds())
			{
				if (Server->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromSeconds(Answer - Now)) &&
					Server->RecvFrom(Buffer, sizeof(Buffer), Received, *Client))
				{
					bRepeated |= Received == Logon.Num();
				}
			}
			TestEqual(TEXT("Only a late answer from a server not known as classic gets the request again"),
				bRepeated, bAnswerLate && !bKnownClassicGdl);
			int32 Sent = 0;
			Server->SendTo(Reply.GetData(), Reply.Num(), Sent, *Client);
		}
		const double Deadline = FPlatformTime::Seconds() + 10.0;
		while (Session && !Session->IsFinished() && FPlatformTime::Seconds() < Deadline)
		{
			FPlatformProcess::Sleep(0.005f);
		}
		FAcNativeSessionUpdate Update;
		TestTrue(TEXT("The refusal ends the attempt"), Session && Session->Poll(Update) &&
			Update.Phase == EAcNativeSessionPhase::Failed);
		TestEqual(TEXT("The refusal says why"), Update.Error, Expected);
		const FString Text = Log.GetText();
		TestTrue(TEXT("The attempt is logged"), Text.Contains(TEXT("Native startup")));
		TestFalse(TEXT("The log holds no password"), Text.Contains(Secret));
		TestFalse(TEXT("The status text holds no password"), Update.ErrorText.Contains(Secret));
		return Logon;
	};

	// The whole datagram: header with its checksum, version, and the authenticator.
	const TArray<uint8> OldForm = Login(TEXT("acct"), true, BadLogin, EAcNativeSessionError::Authentication);
	const TArray<uint8> OldBody{4, 0, '1', '8', '0', '2', 0, 0, 40, 0, 0, 0,
		1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
		15, 0, 'a', 'c', 'c', 't', ':', 'z', 'q', ':', '7', 's', 'e', 'c', 'r', 'e', 't', 0, 0, 0,
		0, 0, 0, 0, 0, 0, 0, 0};
	TestTrue(TEXT("A GDLE server gets the account and password in one string"),
		OldForm.Num() > 20 && TArray<uint8>(OldForm.GetData() + 20, OldForm.Num() - 20) == OldBody);

	const TArray<uint8> AceForm = Login(TEXT("acct"), false, ServerFull, EAcNativeSessionError::ServerFull);
	const TArray<uint8> AceBody{4, 0, '1', '8', '0', '2', 0, 0, 39, 0, 0, 0,
		2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
		4, 0, 'a', 'c', 'c', 't', 0, 0,
		0, 0, 0, 0, 11, 0, 0, 0, 10, 'z', 'q', ':', '7', 's', 'e', 'c', 'r', 'e', 't'};
	TestTrue(TEXT("Any other server gets the form it had"),
		AceForm.Num() > 20 && TArray<uint8>(AceForm.GetData() + 20, AceForm.Num() - 20) == AceBody);

	for (const bool bKnownClassicGdl : {false, true})
	{
		Login(TEXT("acct"), true, BadLogin, EAcNativeSessionError::Authentication, bKnownClassicGdl, true);
	}

	const TArray<uint8> ColonForm = Login(TEXT("ac:ct"), true, BadLogin, EAcNativeSessionError::Authentication);
	TestTrue(TEXT("An account name with a colon keeps the separate form"), ColonForm.Num() > 32 && ColonForm[32] == 2);
	return true;
}

#endif
