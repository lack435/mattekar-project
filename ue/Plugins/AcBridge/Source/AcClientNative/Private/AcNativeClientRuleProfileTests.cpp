#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcByteReader.h"
#include "AcCore/AcCharacterCreation.h"
#include "AcCore/AcClientRuleProfile.h"
#include "AcCore/AcPlayerDescription.h"
#include "AcCore/AcTransportConnection.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeClientRuleProfileTest,
	"Mattekar.Native.ClientRuleProfile",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeClientRuleProfileTest::RunTest(const FString&)
{
	const auto CheckLogon = [&](std::string_view Host, uint16 Port, std::string_view Expected, bool bDarkDestinyDats = false)
	{
		AcCore::FTransportLogon Auth;
		Auth.Version = AcCore::FindClientRuleProfile(Host, Port, bDarkDestinyDats).LogonVersion;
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
	CheckLogon("10.0.0.5", 9000, "i104", true);
	CheckLogon("10.0.0.5", 9000, "1802", false);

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
	const AcCore::FCharacterCreationRules Expanded = Stock.GetCreationRules(true);
	const AcCore::FCharacterCreationRules Plain = Stock.GetCreationRules(false);
	TestTrue(TEXT("Retail follows the server's expansion flag"), Expanded.IsHeritageOffered(4) &&
		Expanded.IsHeritageOffered(13) && !Plain.IsHeritageOffered(4) && Plain.IsHeritageOffered(5));
	const AcCore::FCharacterCreationRules Classic = AcCore::ClassicGdlClientRules.GetCreationRules(true);
	TestTrue(TEXT("Classic GDL offers three heritages and no Sanamar, whatever the flag says"),
		Classic.IsHeritageOffered(1) && Classic.IsHeritageOffered(3) && !Classic.IsHeritageOffered(4) &&
		!Classic.IsHeritageOffered(5) && !Classic.bAllowHeritageFourAndSanamar);
	const AcCore::FClientRuleProfile Combined = AcCore::MakeClassicGdlRules(Rules);
	TestTrue(TEXT("Classic GDL keeps what the DATs set"), Combined.bOriginalHeritagesOnly &&
		Combined.CombatBand.SkillId == Rules.CombatBand.SkillId);
	TestEqual(TEXT("Retail has no appraisal spacing"), Stock.AppraisalInterval, 0.0);
	TestTrue(TEXT("Only Classic GDL pauses attacks after a swing"),
		Stock.AttackPause == 0.0 && Combined.AttackPause > 1.0);
	TestTrue(TEXT("Only Classic GDL refuses a logoff when busy"), !Stock.bRefusesWhenBusy && Combined.bRefusesWhenBusy);
	TestTrue(TEXT("Classic GDL spaces appraisals past 0.5 s"),
		AcCore::ClassicGdlClientRules.AppraisalInterval > 0.5 && Combined.AppraisalInterval > 0.5);
	TestTrue(TEXT("Only Classic GDL leaves a salvage and a refused bag unexplained"),
		Stock.bSendsSalvageResult && Stock.bExplainsCraftingRefusals && Rules.bSendsSalvageResult &&
		!Combined.bSendsSalvageResult && !Combined.bExplainsCraftingRefusals);
	TestTrue(TEXT("The starting town gets its display label"), Rules.GetStartingAreaLabel("Sanamar") == "Random");
	TestTrue(TEXT("Retail keeps the DAT label"), Stock.GetStartingAreaLabel("Sanamar") == "Sanamar");
	return true;
}

#endif
