#include "AcNativeGameplay.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcNativeLocalCommands.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeServerFeaturesTest, "Mattekar.NativeCore.Gameplay.UnsupportedCommands",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeServerFeaturesTest::RunTest(const FString&)
{
	using AcCore::EServerFeature;
	const TPair<const TCHAR*, EServerFeature> Commands[] = {
		{TEXT("/friends"), EServerFeature::Friends},
		{TEXT("@friends add Bob"), EServerFeature::Friends},
		{TEXT("/squelch Bob"), EServerFeature::Squelch},
		{TEXT("/afk on"), EServerFeature::Afk},
		{TEXT("/consent on"), EServerFeature::CorpsePermits},
		{TEXT("/permit add Bob"), EServerFeature::CorpsePermits},
		{TEXT("/allegiance officer list"), EServerFeature::AllegianceManagement},
		{TEXT("/allegiance motd set Hello"), EServerFeature::AllegianceManagement},
		{TEXT("/house boot Bob"), EServerFeature::HouseBooting},
		{TEXT("/age"), EServerFeature::CharacterTimes},
		{TEXT("/pklite"), EServerFeature::PlayerKillerArenas},
		{TEXT("/society Hello"), EServerFeature::SocietyChat},
		{TEXT("/olthoi Hello"), EServerFeature::SocietyChat},
		// What a classic server answers, or needs nothing for.
		{TEXT("Hello friends"), EServerFeature::None},
		{TEXT("/say /friends"), EServerFeature::None},
		{TEXT("/general Hello"), EServerFeature::None},
		{TEXT("/f Hello"), EServerFeature::None},
		{TEXT("/tell Bob, Hello"), EServerFeature::None},
		{TEXT("/allegiance info Bob"), EServerFeature::None},
		{TEXT("/allegiance motd"), EServerFeature::None},
		{TEXT("/house open on"), EServerFeature::None},
		{TEXT("/house guest add Bob"), EServerFeature::None},
		{TEXT("/die"), EServerFeature::None},
		{TEXT("/marketplace"), EServerFeature::None},
	};
	for (const TPair<const TCHAR*, EServerFeature>& Command : Commands)
	{
		TestEqual(Command.Key, static_cast<uint32>(AcFindNativeCommandFeature(Command.Key)), static_cast<uint32>(Command.Value));
	}
	TestTrue(TEXT("Classic GDL lacks each of them, retail none"),
		!AcCore::ClassicGdlClientRules.Supports(EServerFeature::Friends) &&
		AcCore::ClassicGdlClientRules.Supports(EServerFeature::None) &&
		AcCore::RetailClientRules.Supports(EServerFeature::All));

	FAcNativeLocalCommand Help;
	Help.Kind = EAcNativeLocalCommand::Help;
	Help.Topic = TEXT("commands");
	FAcNativeLocalContext Context;
	const auto List = [&]()
	{
		const TArray<FAcNativeGameplayText> Lines = AcAnswerNativeLocalCommand(Help, Context);
		return Lines.IsEmpty() ? FString() : Lines.Last().Text;
	};
	const FString Retail = List();
	Context.Rules = &AcCore::ClassicGdlClientRules;
	const FString Classic = List();
	for (const TCHAR* Gone : {TEXT("\n@squelch"), TEXT("\n@afk"), TEXT("\n@permit")})
	{
		TestTrue(FString::Printf(TEXT("/help lists %s on retail only"), Gone), Retail.Contains(Gone) && !Classic.Contains(Gone));
	}
	TestTrue(TEXT("/help keeps what works"), Classic.Contains(TEXT("\n@tell")) && Classic.Contains(TEXT("\n@die")));
	return true;
}

#endif
