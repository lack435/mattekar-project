#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcDatDownloadMessages.h"
#include "AcCore/AcDatOverlay.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Sockets.h"

#include <filesystem>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDatPatchSessionTest,
	"Mattekar.NativeCore.Session.DatPatchContinues",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeDatPatchSessionTest>
{
	static bool Run(FAcNativeDatPatchSessionTest& Test, const FString& Parameters);
};

bool FAcNativeDatPatchSessionTest::RunTest(const FString& Parameters)
{
	return TAcNativeSessionWorkerTestAccess<FAcNativeDatPatchSessionTest>::Run(*this, Parameters);
}

bool TAcNativeSessionWorkerTestAccess<FAcNativeDatPatchSessionTest>::Run(FAcNativeDatPatchSessionTest& Test, const FString& Parameters)
{
	(void)Parameters;
	ISocketSubsystem& Sockets = *ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	FUniqueSocket Peer = Sockets.CreateUniqueSocket(NAME_DGram, TEXT("Native DAT patch peer"),
		FNetworkProtocolTypes::IPv4);
	const TSharedRef<FInternetAddr> Address = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	Address->SetIp(0x7F000001u);
	Address->SetPort(0);
	if (!Test.TestTrue(TEXT("isolated loopback peer binds"), Peer && Peer->Bind(*Address)))
	{
		return false;
	}
	Peer->GetAddress(*Address);
	const uint16 Port = static_cast<uint16>(Address->GetPort());
	constexpr uint32 Player = 0x50001234;
	// The process has one active overlay: the fixture's own replaces any a live session opened.
	const FString OverlayRoot = FPaths::ConvertRelativePathToFull(
		FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("DatOverlay"), FGuid::NewGuid().ToString()));
	ON_SCOPE_EXIT
	{
		AcCore::DeactivateDatOverlay();
		IFileManager::Get().DeleteDirectory(*OverlayRoot, false, true);
	};
	if (!Test.TestTrue(TEXT("fixture overlay opens"),
		AcCore::ActivateDatOverlay(std::filesystem::path(*OverlayRoot), "fixture_1", std::filesystem::path())))
	{
		return false;
	}
	for (const bool bRosterFirst : {false, true})
	{
		const TSharedRef<FInternetAddr> Destination = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
		FString Password;
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
			Sockets, TEXT("127.0.0.1"), Port, TEXT("fixture"), Password, FString());
		Worker->Socket = Sockets.CreateUniqueSocket(NAME_DGram, TEXT("Native DAT patch client"),
			FNetworkProtocolTypes::IPv4);
		Worker->SendAddress = &Destination.Get();
		// The same synthetic transport challenge and sequenced confirmation as the logoff fixture.
		constexpr uint8 Challenge[] = {
			0, 0, 0, 0, 0, 0, 4, 0, 0x80, 0x96, 0xEC, 0x22, 11, 0, 5, 0, 32, 0, 7, 0,
			0, 0, 0, 0, 0, 0, 0x50, 0x40, 0x88, 0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11,
			0x33, 0x22, 0xBB, 0xAA, 0x78, 0x56, 0x34, 0x12, 0, 0, 0, 0, 1, 2, 3, 4
		};
		constexpr uint8 Confirm[] = {1, 0, 0, 0, 0, 0, 0, 0, 0xE9, 0x70, 0xFD, 0xBA, 11, 0, 5, 0, 0, 0, 7, 0};
		const AcCore::FTransportEndpoint Endpoint{{127, 0, 0, 1}, Port};
		const double Now = FPlatformTime::Seconds();
		if (!Test.TestTrue(TEXT("native transport connects"), Worker->Socket &&
			Worker->Connection.BeginLogin(Endpoint, {}, Now).State == AcCore::ETransportState::AwaitingConnect &&
			Worker->Connection.Receive(Endpoint, Challenge, sizeof(Challenge), Now).State ==
				AcCore::ETransportState::AwaitingConfirmation &&
			Worker->Connection.Receive(Endpoint, Confirm, sizeof(Confirm), Now).State == AcCore::ETransportState::Connected))
		{
			return false;
		}
		Worker->State = AcCore::ETransportState::Connected;
		Worker->Publish(EAcNativeSessionPhase::Connecting);
		const auto Receive = [&Worker](std::initializer_list<uint32> Values)
		{
			const std::vector<uint8> Bytes = FAcNativeSessionWorker::Words(Values);
			Worker->HandleMessage(Bytes.data(), Bytes.size(), 0, FPlatformTime::Seconds());
		};
		const auto Roster = [&Receive]()
		{
			// One active character named A, no deleted characters and an empty packed account.
			Receive({AcCore::CharacterListMessageType, 0, 1, Player, 0x00410001, 0, 0, 20, 0, 1, 1});
		};
		Receive({AcCore::DddBeginMessageType, 1024, 1});
		Test.TestFalse(TEXT("truncated negotiation cannot complete login"), Worker->bSentDatEnd);
		if (bRosterFirst)
		{
			Roster();
			Test.TestTrue(TEXT("early roster waits for negotiation"), Worker->PendingRoster.has_value() &&
				Worker->Phase == EAcNativeSessionPhase::Connecting);
		}
		// Offered bytes, one missing portal iteration, one record to download and one to purge.
		const uint64 Generation = AcCore::GetDatOverlayGeneration(AcCore::EDatOverlayFile::Portal);
		Receive({AcCore::DddBeginMessageType, 1024, 1, 0, 1, 5, 1, 0x01001234, 1, 0x01005678});
		Test.TestTrue(TEXT("a patch offer waits for its records without closing"), !Worker->bSentDatEnd &&
			Worker->State == AcCore::ETransportState::Connected && Worker->Error == EAcNativeSessionError::None);
		// Malformed stored records, including a missing payload, are dropped and complete nothing.
		Receive({AcCore::DddDataMessageType});
		Receive({AcCore::DddDataMessageType, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF});
		Test.TestFalse(TEXT("malformed records leave the offer pending"), Worker->bSentDatEnd);
		if (!bRosterFirst)
		{
			// Packed: stamp, type, id, iteration, a one-byte compressed flag, pack version, length + 4, payload.
			std::vector<uint8> Record = FAcNativeSessionWorker::Words({AcCore::DddDataMessageType, 0, 1, 6, 0x01001234, 5});
			Record.push_back(0);
			const std::vector<uint8> Pack = FAcNativeSessionWorker::Words({3, 7});
			Record.insert(Record.end(), Pack.begin(), Pack.end());
			Record.insert(Record.end(), {1, 2, 3});
			Worker->HandleMessage(Record.data(), Record.size(), 0, FPlatformTime::Seconds());
			const AcCore::FDatOverlayChanges Changes =
				AcCore::CollectDatOverlayChanges(AcCore::EDatOverlayFile::Portal, Generation);
			Test.TestTrue(TEXT("the last offered record ends the download"), Worker->bSentDatEnd);
			Test.TestTrue(TEXT("the record and the purge reach the overlay"), !Changes.bReset &&
				Changes.Ids == std::vector<uint32>{0x01001234, 0x01005678});
		}
		else
		{
			// An offer that stops arriving is ended after the stall limit instead of wedging the login.
			Worker->PumpDatPatch(FPlatformTime::Seconds() + 1.0);
			Test.TestFalse(TEXT("a slow offer keeps waiting"), Worker->bSentDatEnd);
			Worker->PumpDatPatch(FPlatformTime::Seconds() + FAcNativeSessionWorker::DatPatchStallSeconds + 1.0);
			Test.TestTrue(TEXT("a stalled offer ends the download"), Worker->bSentDatEnd);
		}
		Receive({AcCore::DddEndMessageType});
		if (!bRosterFirst)
		{
			Roster();
		}
		FAcNativeSessionUpdate Update;
		Worker->Poll(Update);
		Test.TestTrue(TEXT("either roster order reaches normal character selection without a patch notice"),
			Update.Phase == EAcNativeSessionPhase::CharacterList && Update.Error == EAcNativeSessionError::None &&
			Update.ErrorText.IsEmpty() && Update.Characters.Num() == 1 && Update.Characters[0].Id == Player &&
			!Worker->PendingRoster);
		Test.TestTrue(TEXT("world entry remains available"), Worker->RequestEnter(Player));
		Worker->PumpRequests(FPlatformTime::Seconds());
		Receive({AcCore::DddDataMessageType, 0xFFFFFFFF});
		Receive({AcCore::WorldInfoMessageType, 1, 0, 0x00580001});
		Test.TestTrue(TEXT("later session traffic is consumed after a malformed patch record"),
			Worker->Phase == EAcNativeSessionPhase::Entering && Worker->State == AcCore::ETransportState::Connected &&
			Worker->Error == EAcNativeSessionError::None && Worker->WorldState.GetWorldName() == "X");
		if (!bRosterFirst)
		{
			uint8 Datagram[AcCore::TransportMaxDatagramSize]{};
			int32 Read = 0;
			uint32 Pending = 0;
			while (Peer->HasPendingData(Pending) && Peer->Recv(Datagram, sizeof(Datagram), Read)) {}
			Worker->Publish(EAcNativeSessionPhase::InWorld);
			constexpr uint32 MissingCell = 0x86020100;
			Test.TestTrue(TEXT("both loads wait for the same EnvCell"),
				AcCore::RequestWorldDatRecord(MissingCell) == AcCore::EWorldDatRequest::Pending &&
				AcCore::RequestWorldDatRecord(MissingCell) == AcCore::EWorldDatRequest::Pending);
			Worker->PumpWorldDatRequests();
			// The fragment's final header word is its queue, followed by the 12-byte request.
			const std::vector<uint8> Expected = FAcNativeSessionWorker::Words({0xF7E3, 3, MissingCell});
			Test.TestTrue(TEXT("0xF7E3 sends the qualified EnvCell ID on the database queue"),
				Peer->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromSeconds(1)) &&
				Peer->Recv(Datagram, sizeof(Datagram), Read) && Read >= static_cast<int32>(Expected.size() + 2) &&
				Datagram[Read - Expected.size() - 2] == FAcNativeSessionWorker::DatabaseQueue &&
				Datagram[Read - Expected.size() - 1] == 0 &&
				FMemory::Memcmp(Datagram + Read - Expected.size(), Expected.data(), Expected.size()) == 0);
			Worker->PumpWorldDatRequests();
			Test.TestFalse(TEXT("the same request sends no second datagram"), Peer->HasPendingData(Pending));
			Receive({AcCore::DddErrorMessageType, 2, MissingCell, 1});
			Test.TestTrue(TEXT("an error for the wrong type leaves the request pending"),
				AcCore::GetWorldDatRequest(MissingCell) == AcCore::EWorldDatRequest::Pending);
			Receive({AcCore::DddErrorMessageType, 3, MissingCell, 1});
			Test.TestTrue(TEXT("the matching error fails only the cell load, with no retry"),
				AcCore::RequestWorldDatRecord(MissingCell) == AcCore::EWorldDatRequest::Failed &&
				AcCore::TakeWorldDatRequests().empty() && Worker->Phase == EAcNativeSessionPhase::InWorld &&
				Worker->Error == EAcNativeSessionError::None);
			Worker->Publish(EAcNativeSessionPhase::ReturningToCharacterList);
		}
	}
	return true;
}

#endif
