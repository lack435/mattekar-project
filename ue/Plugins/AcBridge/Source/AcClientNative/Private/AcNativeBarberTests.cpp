#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcBarberMessages.h"
#include "AcCore/AcCharacterCreationAppearance.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>
#include <string_view>
#include <vector>

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

namespace AcNativeBarberTestDat
{
	constexpr size_t BlockSize = 512;
	constexpr size_t DirectorySize = 1716;
	constexpr size_t EntryStart = 252;

	template<typename ValueType>
	static void Append(std::vector<uint8_t>& Bytes, const ValueType& Value)
	{
		const uint8_t* Data = reinterpret_cast<const uint8_t*>(&Value);
		Bytes.insert(Bytes.end(), Data, Data + sizeof(Value));
	}

	static void PutWord(std::vector<uint8_t>& Bytes, size_t Offset, uint32_t Value)
	{
		for (size_t Byte = 0; Byte < 4; ++Byte)
		{
			Bytes.at(Offset + Byte) = static_cast<uint8_t>(Value >> (8 * Byte));
		}
	}

	static void Words(std::vector<uint8_t>& Bytes, std::initializer_list<uint32_t> Values)
	{
		for (uint32_t Value : Values)
		{
			Append(Bytes, Value);
		}
	}

	static void Align(std::vector<uint8_t>& Bytes)
	{
		Bytes.resize((Bytes.size() + 3u) & ~size_t{3}, 0xCC);
	}

	static void ArchiveText(std::vector<uint8_t>& Bytes, std::string_view Text)
	{
		Bytes.push_back(static_cast<uint8_t>(Text.size()));
		Bytes.insert(Bytes.end(), Text.begin(), Text.end());
	}

	static void BaseAppearance(std::vector<uint8_t>& Bytes)
	{
		Align(Bytes);
		Bytes.push_back(0x11);
		Bytes.insert(Bytes.end(), {0, 0, 0});
		Align(Bytes);
	}

	static void ObjDescLayer(std::vector<uint8_t>& Bytes, uint8_t PartIndex, uint16_t PartId,
		uint16_t OldTexture, uint16_t NewTexture)
	{
		Align(Bytes);
		Bytes.push_back(0x11);
		Bytes.push_back(0);
		Bytes.push_back(OldTexture ? 1 : 0);
		Bytes.push_back(PartId ? 1 : 0);
		if (OldTexture)
		{
			Bytes.push_back(PartIndex);
			Append(Bytes, OldTexture);
			Append(Bytes, NewTexture);
		}
		if (PartId)
		{
			Bytes.push_back(PartIndex);
			Append(Bytes, PartId);
		}
		Align(Bytes);
	}

	static uint32_t AppendChain(std::vector<uint8_t>& File, const std::vector<uint8_t>& Bytes)
	{
		const uint32_t Start = static_cast<uint32_t>(File.size());
		size_t Read = 0;
		while (Read < Bytes.size())
		{
			const size_t Offset = File.size();
			File.resize(Offset + BlockSize);
			const size_t Take = std::min(BlockSize - 4, Bytes.size() - Read);
			std::copy_n(Bytes.data() + Read, Take, File.data() + Offset + 4);
			Read += Take;
			if (Read < Bytes.size())
			{
				PutWord(File, Offset, static_cast<uint32_t>(File.size()));
			}
		}
		return Start;
	}

	static bool WriteMinimalPortalDat(const std::filesystem::path& Path)
	{
		std::vector<uint8_t> CharGen;
		Words(CharGen, {0x0E000002, 0x0E000002});
		CharGen.push_back(1);
		ArchiveText(CharGen, "Town");
		CharGen.push_back(1);
		Words(CharGen, {0x12340102});
		for (float Value : {1.0f, 2.0f, 3.0f, 1.0f, 0.0f, 0.0f, 0.0f})
		{
			Append(CharGen, Value);
		}
		CharGen.insert(CharGen.end(), {2, 1});
		Words(CharGen, {7u});
		ArchiveText(CharGen, "Heritage");
		Words(CharGen, {20, 21, 22, 330, 50});
		CharGen.push_back(1);
		Words(CharGen, {0});
		CharGen.push_back(1);
		Words(CharGen, {0xFFFFFFFF});
		CharGen.push_back(1);
		Words(CharGen, {3, 0, 6});
		CharGen.push_back(1);
		ArchiveText(CharGen, "Profession");
		Words(CharGen, {23, 24, 55, 40, 45, 50, 70, 70});
		CharGen.push_back(1);
		Words(CharGen, {3});
		CharGen.push_back(1);
		Words(CharGen, {10});
		CharGen.insert(CharGen.end(), {2, 1});
		Words(CharGen, {2u});
		ArchiveText(CharGen, "Gender");
		Words(CharGen, {100, 0x02000030, 31, 32, 33, 34, 35, 36, 37});
		BaseAppearance(CharGen);
		CharGen.push_back(2); // Hair palette sets.
		Words(CharGen, {38, 39});
		CharGen.push_back(2); // Hair styles.
		Words(CharGen, {40});
		CharGen.push_back(0);
		Words(CharGen, {0x02000040});
		ObjDescLayer(CharGen, 0x10, 0x0010, 0x0100, 0x0101);
		Words(CharGen, {41});
		CharGen.push_back(0);
		Words(CharGen, {0x02000041});
		ObjDescLayer(CharGen, 0x10, 0x0011, 0x0100, 0x0102);
		CharGen.push_back(2); // Eye colors.
		Words(CharGen, {0x04000041, 0x04000042});
		CharGen.push_back(2); // Eye strips.
		Words(CharGen, {42, 43});
		ObjDescLayer(CharGen, 0x10, 0, 0x0200, 0x0201);
		ObjDescLayer(CharGen, 0x10, 0, 0x0200, 0x0211);
		Words(CharGen, {44, 45});
		ObjDescLayer(CharGen, 0x10, 0, 0x0200, 0x0202);
		ObjDescLayer(CharGen, 0x10, 0, 0x0200, 0x0212);
		CharGen.push_back(2); // Nose strips.
		Words(CharGen, {46});
		ObjDescLayer(CharGen, 0x10, 0, 0x0300, 0x0301);
		Words(CharGen, {47});
		ObjDescLayer(CharGen, 0x10, 0, 0x0300, 0x0302);
		CharGen.push_back(2); // Mouth strips.
		Words(CharGen, {48});
		ObjDescLayer(CharGen, 0x10, 0, 0x0400, 0x0401);
		Words(CharGen, {49});
		ObjDescLayer(CharGen, 0x10, 0, 0x0400, 0x0402);
		for (uint32_t StartingItem : {50u, 51u, 52u, 53u})
		{
			CharGen.push_back(1);
			ArchiveText(CharGen, "Style");
			Words(CharGen, {0x10000001, StartingItem});
		}
		CharGen.push_back(1);
		Words(CharGen, {11});

		std::map<uint32_t, std::vector<uint8_t>> Records;
		Records[AcCore::CharacterGenerationDatId] = std::move(CharGen);
		Words(Records[34], {34, 2, 0x04000010, 0x04000011});
		Words(Records[38], {38, 2, 0x04000020, 0x04000021});
		Words(Records[39], {39, 2, 0x04000030, 0x04000031});

		std::vector<uint8_t> File(BlockSize);
		PutWord(File, 0x140, 0x5442);
		PutWord(File, 0x144, BlockSize);
		std::vector<uint8_t> Directory(DirectorySize);
		PutWord(Directory, 248, static_cast<uint32_t>(Records.size()));
		size_t Index = 0;
		for (const auto& [Id, Record] : Records)
		{
			const size_t Base = EntryStart + Index++ * 24;
			PutWord(Directory, Base, 0);
			PutWord(Directory, Base + 4, Id);
			PutWord(Directory, Base + 8, AppendChain(File, Record));
			PutWord(Directory, Base + 12, static_cast<uint32_t>(Record.size()));
			PutWord(Directory, Base + 16, 42);
			PutWord(Directory, Base + 20, 9);
		}
		PutWord(File, 0x160, AppendChain(File, Directory));
		std::ofstream Output(Path, std::ios::binary);
		Output.write(reinterpret_cast<const char*>(File.data()), static_cast<std::streamsize>(File.size()));
		Output.close();
		return static_cast<bool>(Output);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeBarberPreserveUnmatchedTest,
	"Mattekar.NativeCore.Gameplay.Barber.PreservesUnmatched",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeBarberPreserveUnmatchedTest>
{
	static bool Run(FAcNativeBarberPreserveUnmatchedTest& Test);
};

bool FAcNativeBarberPreserveUnmatchedTest::RunTest(const FString&)
{
	return TAcNativeSessionWorkerTestAccess<FAcNativeBarberPreserveUnmatchedTest>::Run(*this);
}

bool TAcNativeSessionWorkerTestAccess<FAcNativeBarberPreserveUnmatchedTest>::Run(
	FAcNativeBarberPreserveUnmatchedTest& Test)
{
	constexpr uint32 Player = 0x50001234;
	const std::filesystem::path TempDir = std::filesystem::temp_directory_path() /
		("mattekar-native-barber-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
	std::filesystem::create_directories(TempDir);
	const bool bDatOk = AcNativeBarberTestDat::WriteMinimalPortalDat(TempDir / "client_portal.dat");
	if (!Test.TestTrue(TEXT("synthetic portal dat written"), bDatOk))
	{
		std::filesystem::remove_all(TempDir);
		return false;
	}

	bool bResult = true;
	{
		ISocketSubsystem& Sockets = *ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
		FUniqueSocket Peer = Sockets.CreateUniqueSocket(NAME_DGram, TEXT("Barber test peer"), FNetworkProtocolTypes::IPv4);
		TSharedRef<FInternetAddr> PeerAddress = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
		PeerAddress->SetIp(0x7F000001u);
		PeerAddress->SetPort(0);
		TSharedRef<FInternetAddr> Destination = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
		FString Password;
		FAcNativeSessionWorker Worker(Sockets, TEXT("127.0.0.1"), 9000, TEXT("fixture"), Password,
			FString(TempDir.wstring().c_str()));
		Worker.PlayerId = Player;
		Worker.Socket = Sockets.CreateUniqueSocket(NAME_DGram, TEXT("Barber test client"), FNetworkProtocolTypes::IPv4);
		Worker.SendAddress = &Destination.Get();
		if (!Test.TestTrue(TEXT("loopback sockets bound"), Peer && Peer->Bind(*PeerAddress) && Worker.Socket))
		{
			std::filesystem::remove_all(TempDir);
			return false;
		}
		PeerAddress->SetPort(Peer->GetPortNo());
		constexpr uint8 Challenge[] = {
			0, 0, 0, 0, 0, 0, 4, 0, 0x80, 0x96, 0xEC, 0x22, 11, 0, 5, 0, 32, 0, 7, 0,
			0, 0, 0, 0, 0, 0, 0x50, 0x40, 0x88, 0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11,
			0x33, 0x22, 0xBB, 0xAA, 0x78, 0x56, 0x34, 0x12, 0, 0, 0, 0, 1, 2, 3, 4
		};
		constexpr uint8 Confirm[] = {1, 0, 0, 0, 0, 0, 0, 0, 0xE9, 0x70, 0xFD, 0xBA, 11, 0, 5, 0, 0, 0, 7, 0};
		const AcCore::FTransportEndpoint Endpoint{{127, 0, 0, 1}, static_cast<uint16>(PeerAddress->GetPort())};
		const double Now = FPlatformTime::Seconds();
		Worker.Connection.BeginLogin(Endpoint, {}, Now);
		Worker.Connection.Receive(Endpoint, Challenge, sizeof(Challenge), Now);
		bResult &= Test.TestTrue(TEXT("transport connected"),
			Worker.Connection.Receive(Endpoint, Confirm, sizeof(Confirm), Now).State == AcCore::ETransportState::Connected);

		Worker.Publish(EAcNativeSessionPhase::Entering);
		const uint32 Login[] = {0xF7B0, Player, 1, 0x13, 0, 1, 3, Player, 1, 0, 90, 0,
			0x00080001, 6, 0x00010000, 2, 0, 5, 0, 0, 0, 0, 0, 0, 0, 0};
		Worker.HandleMessage(reinterpret_cast<const uint8*>(Login), sizeof(Login), 0, Now);
		Worker.Publish(EAcNativeSessionPhase::InWorld);
		uint8 PropertySeq = 1;
		const auto SetIntProperty = [&Worker, &PropertySeq, Player, Now](uint32 Key, uint32 Value)
		{
			TArray<uint8> Packet;
			const uint32 Opcode = 0x02CE;
			Packet.Append(reinterpret_cast<const uint8*>(&Opcode), sizeof(Opcode));
			Packet.Add(PropertySeq++);
			for (const uint32 Word : {Player, Key, Value})
			{
				Packet.Append(reinterpret_cast<const uint8*>(&Word), sizeof(Word));
			}
			Worker.HandleMessage(Packet.GetData(), Packet.Num(), 0, Now);
		};
		SetIntProperty(188u, 7u);
		SetIntProperty(113u, 2u);

		constexpr uint32 ServerBasePal = 0x04000905;
		constexpr uint32 ServerHead = 0x01000999;
		constexpr uint32 ServerHairTex = 0x05000901;
		constexpr uint32 ServerEyesTex = 0x05000902;
		constexpr uint32 ServerNoseTex = 0x05000903;
		constexpr uint32 ServerMouthTex = 0x05000904;
		constexpr uint32 ServerSkinPal = 0x04000910;
		constexpr uint32 ServerHairPal = 0x04000920;
		constexpr uint32 ServerEyePal = 0x04000930;
		constexpr uint32 ServerSetup = 0x02000999;
		const uint32 StartBarberPacket[] = {
			0xF7B0, Player, 2, AcCore::StartBarberEventType,
			ServerBasePal, ServerHead,
			ServerHairTex, 0x05000100,
			ServerEyesTex, 0x05000200,
			ServerNoseTex, 0x05000300,
			ServerMouthTex, 0x05000400,
			ServerSkinPal, ServerHairPal, ServerEyePal,
			ServerSetup, 0u, 0u
		};

		const auto HasPart = [](const AcCore::FObjDesc& Parts, uint32 PartId)
		{
			return std::any_of(Parts.AnimationPartChanges.begin(), Parts.AnimationPartChanges.end(),
				[PartId](const AcCore::FAnimationPartChange& Change) { return Change.PartId == PartId; });
		};
		const auto HasTexture = [](const AcCore::FObjDesc& Parts, uint32 OldId, uint32 NewId)
		{
			return std::any_of(Parts.TextureChanges.begin(), Parts.TextureChanges.end(),
				[OldId, NewId](const AcCore::FTextureMapChange& Change)
				{
					return Change.OldTextureId == OldId && Change.NewTextureId == NewId;
				});
		};
		const auto HasSubpalette = [](const AcCore::FObjDesc& Parts, uint32 PaletteId, uint16 Offset)
		{
			return std::any_of(Parts.Subpalettes.begin(), Parts.Subpalettes.end(),
				[PaletteId, Offset](const AcCore::FSubpalette& Sub)
				{
					return Sub.PaletteId == PaletteId && Sub.Offset == Offset;
				});
		};
		const auto DrainPeerCount = [&Peer]()
		{
			int32 Count = 0;
			uint32 Pending = 0;
			TArray<uint8> Scratch;
			Scratch.SetNumUninitialized(2048);
			while (Peer->HasPendingData(Pending) && Pending > 0)
			{
				int32 BytesRead = 0;
				if (!Peer->Recv(Scratch.GetData(), Scratch.Num(), BytesRead) || BytesRead <= 0)
				{
					break;
				}
				++Count;
			}
			return Count;
		};
		DrainPeerCount();

		// Open barber: preview must display the character's real unmatched look, not catalog index 0.
		Worker.ObserveBarber(reinterpret_cast<const uint8*>(StartBarberPacket), sizeof(StartBarberPacket));
		uint32 Revision = 0;
		FAcNativeBarberState State;
		bResult &= Test.TestTrue(TEXT("barber state published"), Worker.CopyBarber(Revision, State));
		bResult &= Test.TestTrue(TEXT("barber ready"), State.bReady);
		bResult &= Test.TestEqual(TEXT("preview keeps server base palette"), State.Preview.Parts.PaletteId, ServerBasePal);
		bResult &= Test.TestEqual(TEXT("preview keeps server setup"), State.SetupId, ServerSetup);
		bResult &= Test.TestTrue(TEXT("preview keeps server head"), HasPart(State.Preview.Parts, ServerHead));
		bResult &= Test.TestFalse(TEXT("preview does not fall back to hair 0"), HasPart(State.Preview.Parts, 0x01000010));
		bResult &= Test.TestTrue(TEXT("preview keeps server hair tex"), HasTexture(State.Preview.Parts, 0x05000100, ServerHairTex));
		bResult &= Test.TestTrue(TEXT("preview keeps server eyes tex"), HasTexture(State.Preview.Parts, 0x05000200, ServerEyesTex));
		bResult &= Test.TestTrue(TEXT("preview keeps server nose tex"), HasTexture(State.Preview.Parts, 0x05000300, ServerNoseTex));
		bResult &= Test.TestTrue(TEXT("preview keeps server mouth tex"), HasTexture(State.Preview.Parts, 0x05000400, ServerMouthTex));
		bResult &= Test.TestTrue(TEXT("preview keeps server skin palette"), HasSubpalette(State.Preview.Parts, ServerSkinPal, 0));
		bResult &= Test.TestTrue(TEXT("preview keeps server hair palette"), HasSubpalette(State.Preview.Parts, ServerHairPal, 192));
		bResult &= Test.TestTrue(TEXT("preview keeps server eye palette"), HasSubpalette(State.Preview.Parts, ServerEyePal, 256));

		// Edit only Eyes, then Cancel: Cancel must close locally and send nothing to the server.
		AcBarberRequest EditEyes{};
		EditEyes.session_generation = State.Session.session_generation;
		EditEyes.operation = AC_BARBER_OP_CHOOSE;
		EditEyes.target = AC_PREWORLD_CREATION_OPTION_EYES;
		EditEyes.value = 1;
		EditEyes.publish_seq = 1;
		Worker.ApplyBarberRequest(EditEyes);
		bResult &= Test.TestTrue(TEXT("eyes edit published"), Worker.CopyBarber(Revision, State));
		bResult &= Test.TestEqual(TEXT("eyes edit applied"), State.Session.last_result, uint32(AC_BARBER_RESULT_APPLIED));
		bResult &= Test.TestTrue(TEXT("preview updates edited eyes"), HasTexture(State.Preview.Parts, 0x05000200, 0x05000202));
		bResult &= Test.TestTrue(TEXT("preview still keeps server head"), HasPart(State.Preview.Parts, ServerHead));
		bResult &= Test.TestTrue(TEXT("preview still keeps server nose"), HasTexture(State.Preview.Parts, 0x05000300, ServerNoseTex));

		const uint32 SeqBeforeCancel = Worker.LastActionSequence.load();
		AcBarberRequest Cancel{};
		Cancel.session_generation = State.Session.session_generation;
		Cancel.operation = AC_BARBER_OP_CANCEL;
		Cancel.publish_seq = 2;
		Worker.ApplyBarberRequest(Cancel);
		bResult &= Test.TestTrue(TEXT("cancel published"), Worker.CopyBarber(Revision, State));
		bResult &= Test.TestFalse(TEXT("cancel closes barber"), (State.Session.flags & AC_BARBER_SESSION_OPEN) != 0);
		bResult &= Test.TestEqual(TEXT("cancel sends no game action"), Worker.LastActionSequence.load(), SeqBeforeCancel);
		bResult &= Test.TestEqual(TEXT("cancel sends no datagrams"), DrainPeerCount(), 0);

		// Reopen, edit only Eyes, and Apply: FinishBarber sends new Eyes while preserving every other unmatched field.
		Worker.ObserveBarber(reinterpret_cast<const uint8*>(StartBarberPacket), sizeof(StartBarberPacket));
		bResult &= Test.TestTrue(TEXT("second barber session published"), Worker.CopyBarber(Revision, State));
		EditEyes.session_generation = State.Session.session_generation;
		EditEyes.publish_seq = 3;
		Worker.ApplyBarberRequest(EditEyes);
		bResult &= Test.TestTrue(TEXT("second eyes edit published"), Worker.CopyBarber(Revision, State));

		const uint32 SeqBeforeApply = Worker.LastActionSequence.load();
		AcBarberRequest Apply{};
		Apply.session_generation = State.Session.session_generation;
		Apply.operation = AC_BARBER_OP_APPLY;
		Apply.publish_seq = 4;
		Worker.ApplyBarberRequest(Apply);
		bResult &= Test.TestTrue(TEXT("apply published"), Worker.CopyBarber(Revision, State));
		bResult &= Test.TestEqual(TEXT("apply succeeded"), State.Session.last_result, uint32(AC_BARBER_RESULT_APPLIED));
		bResult &= Test.TestFalse(TEXT("apply closes barber"), (State.Session.flags & AC_BARBER_SESSION_OPEN) != 0);
		bResult &= Test.TestEqual(TEXT("apply sent one game action"), Worker.LastActionSequence.load(), SeqBeforeApply + 1u);
		bResult &= Test.TestTrue(TEXT("apply sent datagram to peer"), DrainPeerCount() > 0);
		bResult &= Test.TestEqual(TEXT("applied eyes updated"), Worker.BarberAppearance.Eyes.TextureId, 0x05000202u);
		bResult &= Test.TestEqual(TEXT("applied base palette preserved"), Worker.BarberAppearance.BasePaletteId, ServerBasePal);
		bResult &= Test.TestEqual(TEXT("applied head preserved"), Worker.BarberAppearance.HeadObjectId, ServerHead);
		bResult &= Test.TestEqual(TEXT("applied hair preserved"), Worker.BarberAppearance.Hair.TextureId, ServerHairTex);
		bResult &= Test.TestEqual(TEXT("applied nose preserved"), Worker.BarberAppearance.Nose.TextureId, ServerNoseTex);
		bResult &= Test.TestEqual(TEXT("applied mouth preserved"), Worker.BarberAppearance.Mouth.TextureId, ServerMouthTex);
		bResult &= Test.TestEqual(TEXT("applied skin palette preserved"), Worker.BarberAppearance.SkinPaletteId, ServerSkinPal);
		bResult &= Test.TestEqual(TEXT("applied hair palette preserved"), Worker.BarberAppearance.HairPaletteId, ServerHairPal);
		bResult &= Test.TestEqual(TEXT("applied eye palette preserved"), Worker.BarberAppearance.EyesPaletteId, ServerEyePal);
		bResult &= Test.TestEqual(TEXT("applied setup preserved"), Worker.BarberAppearance.SetupId, ServerSetup);
	}
	std::filesystem::remove_all(TempDir);
	return bResult;
}

#endif
