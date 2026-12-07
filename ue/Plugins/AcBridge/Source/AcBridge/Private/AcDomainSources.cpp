#include "AcDomainSources.h"

#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcMessageShadowDomain.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Logging/LogMacros.h"
#include "Misc/CommandLine.h"
#include "Misc/OutputDevice.h"
#include "Misc/Parse.h"

DEFINE_LOG_CATEGORY_STATIC(LogAcDomainSources, Log, All);

struct FAcStoredDomainSetting
{
	const TCHAR* Name = nullptr;
	const TCHAR* DefaultSource = TEXT("bridge");
	IConsoleVariable* Variable = nullptr;
	bool bUsesCore = false;
};

static FAcStoredDomainSetting DomainSettings[] = {
	{TEXT("Inventory"), TEXT("core")},
	{TEXT("Character"), TEXT("core")},
	{TEXT("Fellowship"), TEXT("core")},
	{TEXT("Social")},
	{TEXT("Friends"), TEXT("core")},
	{TEXT("Vendor"), TEXT("core")},
	{TEXT("Trade"), TEXT("core")},
	{TEXT("Housing"), TEXT("core")},
	{TEXT("Books"), TEXT("core")},
	{TEXT("Contracts"), TEXT("core")},
	{TEXT("Titles"), TEXT("core")},
	{TEXT("Magic"), TEXT("core")},
	{TEXT("SpellBars"), TEXT("core")},
	{TEXT("Allegiance"), TEXT("core")},
	{TEXT("Settings"), TEXT("core")},
};
static_assert(UE_ARRAY_COUNT(DomainSettings) == static_cast<int32>(EAcStoredDomain::Count));

void AcDomainSources::ApplyLaunchOptions()
{
	IConsoleManager& Console = IConsoleManager::Get();
	for (FAcStoredDomainSetting& Setting : DomainSettings)
	{
		const FString VariableName = FString::Printf(TEXT("ac.DomainSource.%s"), Setting.Name);
		Setting.Variable = Console.RegisterConsoleVariable(*VariableName, Setting.DefaultSource,
			TEXT("Stored-state source on the retail backend (bridge or core)."));
		Setting.bUsesCore = Setting.Variable->GetString().Equals(TEXT("core"), ESearchCase::IgnoreCase);
		Setting.Variable->SetOnChangedCallback(FConsoleVariableDelegate::CreateLambda(
			[&Setting](IConsoleVariable* Variable)
			{
				const FString Value = Variable->GetString();
				Setting.bUsesCore = Value.Equals(TEXT("core"), ESearchCase::IgnoreCase);
				if (!Setting.bUsesCore && !Value.Equals(TEXT("bridge"), ESearchCase::IgnoreCase))
				{
					UE_LOG(LogAcDomainSources, Warning, TEXT("Invalid %s source '%s'. Using bridge."),
						Setting.Name, *Value);
				}
			}));

		const FString LaunchKey = FString::Printf(TEXT("Mattekar%sSource="), Setting.Name);
		FString Source;
		if (!FParse::Value(FCommandLine::Get(), *LaunchKey, Source))
		{
			continue;
		}
		if (Source.Equals(TEXT("core"), ESearchCase::IgnoreCase) ||
			Source.Equals(TEXT("bridge"), ESearchCase::IgnoreCase))
		{
			Setting.Variable->Set(
				Source.Equals(TEXT("core"), ESearchCase::IgnoreCase) ? TEXT("core") : TEXT("bridge"),
				ECVF_SetByCommandline);
		}
		else
		{
			UE_LOG(LogAcDomainSources, Warning, TEXT("Invalid %s%s. Expected bridge or core."),
				*LaunchKey, *Source);
		}
	}
}

void AcDomainSources::Unregister()
{
	for (FAcStoredDomainSetting& Setting : DomainSettings)
	{
		if (Setting.Variable)
		{
			IConsoleManager::Get().UnregisterConsoleObject(Setting.Variable);
			Setting.Variable = nullptr;
		}
		Setting.bUsesCore = false;
	}
}

bool AcDomainSources::UsesCore(EAcStoredDomain Domain)
{
	return DomainSettings[static_cast<uint8>(Domain)].bUsesCore;
}

static void PrintDomainSources(const TArray<FString>&, UWorld* World, FOutputDevice& Output)
{
	const UAcBridgeSubsystem* Subsystem = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const FAcBridgeReader* Reader = Subsystem ? Subsystem->GetReader() : nullptr;
	const UAcMessageShadowDomain* Shadow = Subsystem ? Subsystem->GetDomain<UAcMessageShadowDomain>() : nullptr;
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(DomainSettings); ++Index)
	{
		const EAcStoredDomain Domain = static_cast<EAcStoredDomain>(Index);
		const FAcStoredDomainSetting& Setting = DomainSettings[Index];
		const bool bCore = AcDomainSources::UsesCore(Domain);
		const bool bAvailable = Reader && (bCore
			? (Domain == EAcStoredDomain::Inventory && Reader->HasCoreInventory()) ||
				(Domain == EAcStoredDomain::Character && Reader->HasCoreCharacter()) ||
				(Domain == EAcStoredDomain::Fellowship && Reader->HasCoreFellowship()) ||
				(Domain == EAcStoredDomain::Friends && Reader->HasCoreFriends()) ||
				(Domain == EAcStoredDomain::Vendor && Reader->HasCoreVendor()) ||
				(Domain == EAcStoredDomain::Trade && Reader->HasCoreTrade()) ||
				(Domain == EAcStoredDomain::Titles && Reader->HasCoreTitles()) ||
				(Domain == EAcStoredDomain::Magic && Reader->HasCoreMagic()) ||
				(Domain == EAcStoredDomain::SpellBars && Reader->HasCoreSpellBars()) ||
				(Domain == EAcStoredDomain::Allegiance && Reader->HasCoreAllegiance()) ||
				(Domain == EAcStoredDomain::Housing && Reader->HasCoreHousing()) ||
				(Domain == EAcStoredDomain::Books && Reader->HasCoreBook()) ||
				(Domain == EAcStoredDomain::Contracts && Reader->HasCoreJournal()) ||
				(Domain == EAcStoredDomain::Settings && Shadow && Shadow->HasCorePlayerOptions())
			: !Reader->OpenedName().IsEmpty());
		const bool bBridgeFallback = Reader && bCore &&
			(Domain == EAcStoredDomain::Inventory || Domain == EAcStoredDomain::Character ||
				Domain == EAcStoredDomain::Fellowship ||
				Domain == EAcStoredDomain::Friends ||
				Domain == EAcStoredDomain::Vendor || Domain == EAcStoredDomain::Trade ||
				Domain == EAcStoredDomain::Magic || Domain == EAcStoredDomain::SpellBars ||
				Domain == EAcStoredDomain::Allegiance ||
				Domain == EAcStoredDomain::Titles || Domain == EAcStoredDomain::Housing ||
				Domain == EAcStoredDomain::Books || Domain == EAcStoredDomain::Contracts ||
				Domain == EAcStoredDomain::Settings) &&
			!bAvailable && !Reader->OpenedName().IsEmpty();
		Output.Logf(TEXT("%s=%s (%s)"), Setting.Name, bCore ? TEXT("core") : TEXT("bridge"),
			bAvailable ? TEXT("available") : bBridgeFallback ? TEXT("bridge fallback") : TEXT("unavailable"));
	}
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice DomainSourcesCommand(
	TEXT("ac.DomainSources"),
	TEXT("List the selected stored-state source for each domain and its availability."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&PrintDomainSources));
