#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcByteReader.h"
#include "AcCore/AcClientRuleProfile.h"
#include "AcCore/AcPlayerDescription.h"
#include "AcCore/AcTransportConnection.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeClientRuleProfileTest,
	"Mattekar.Native.ClientRuleProfile",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeClientRuleProfileTest::RunTest(const FString&)
{
	const auto CheckLogon = [&](std::string_view Host, uint16 Port, std::string_view Expected, uint32 PortalIteration = 0)
	{
		AcCore::FTransportLogon Auth;
		Auth.Version = AcCore::FindClientRuleProfile(Host, Port, PortalIteration).LogonVersion;
		AcCore::FTransportConnection Connection;
		const AcCore::FTransportStep Login = Connection.BeginLogin({{127, 0, 0, 1}, Port}, Auth, 0.0);
		if (TestTrue(TEXT("Native writes a logon datagram"), Login.bAccepted && Login.Datagrams.size() == 1))
		{
			const std::vector<uint8>& Bytes = Login.Datagrams.front().Bytes;
			if (TestTrue(TEXT("Logon packet contains the version field"),
				Bytes.size() >= AcCore::TransportHeaderSize + sizeof(uint16) + Expected.size()))
			{
				AcCore::FByteReader Reader(Bytes.data() + AcCore::TransportHeaderSize, Bytes.size() - AcCore::TransportHeaderSize);
				uint16 Length = 0;
				const uint8* Version = nullptr;
				TestTrue(TEXT("Logon version on the wire"),
					Reader.ReadU16(Length) && Reader.ReadBytes(Length, Version) &&
					std::string_view(reinterpret_cast<const char*>(Version), Length) == Expected);
			}
		}
	};
	CheckLogon("DARKDESTINY.xyz", 9000, "i104");
	CheckLogon("darkdestiny.xyz", 9001, "1802");
	CheckLogon("darkdestiny.xyz.example", 9000, "1802");
	CheckLogon("127.0.0.1", 9000, "1802");
	// A Dark Destiny server reached by address is recognized by the player's Dark Destiny DATs (#7832).
	CheckLogon("10.0.0.5", 9000, "i104", 10086);
	CheckLogon("10.0.0.5", 9000, "i104", AcCore::DarkDestinyFirstPortalIteration);
	CheckLogon("10.0.0.5", 9000, "1802", AcCore::DarkDestinyFirstPortalIteration - 1);
	CheckLogon("10.0.0.5", 9000, "1802", 2072);

	const AcCore::FClientRuleProfile& Rules = AcCore::FindClientRuleProfile("darkdestiny.xyz", 9000);
	const AcCore::FClientRuleProfile& Stock = AcCore::FindClientRuleProfile("example.com", 9000);
	AcCore::FPlayerDescriptionQualities Qualities;
	auto& Skills = Qualities.Skills.Entries;
	Skills[50].AdvancementClass = 2;
	Skills[24].AdvancementClass = 3;
	TestTrue(TEXT("Retail shows the band for trained Recklessness"), Stock.CombatBand.IsVisible(Qualities));
	TestFalse(TEXT("Dark Destiny hides the band for ordinary skill classes"), Rules.CombatBand.IsVisible(Qualities));
	Skills[24].AdvancementClass = 5;
	TestTrue(TEXT("Dark Destiny reads the designated skill and threshold"), Rules.CombatBand.IsVisible(Qualities));
	Skills.erase(24);
	TestFalse(TEXT("Dark Destiny hides the band when the skill is missing"), Rules.CombatBand.IsVisible(Qualities));
	TestEqual(TEXT("Retail expansion accounts can roll the fourth heritage"), Stock.GetRandomHeritageCount(true), 4);
	TestEqual(TEXT("Dark Destiny rolls only the first three heritages"), Rules.GetRandomHeritageCount(true), 3);
	TestTrue(TEXT("The starting town gets its display label"), Rules.GetStartingAreaLabel("Sanamar") == "Random");
	TestTrue(TEXT("Retail keeps the DAT label"), Stock.GetStartingAreaLabel("Sanamar") == "Sanamar");
	return true;
}

#endif
