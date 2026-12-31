#include "AcUiChat.h"

#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcChatDomain.h"
#include "AcFrameContext.h"
#include "AcHudPanel.h"
#include "AcNativeSession.h"
#include "Algo/AnyOf.h"
#include "HAL/PlatformTime.h"
#include "Interfaces/IPluginManager.h"
#include "UObject/Package.h"

namespace
{
	constexpr int32 MaxModDisplayNameLength = 32;

	/** UE-side local chat and Original View layout commands (AcChatLocalCommands.cpp, AcRetailUiLayout.cpp). */
	constexpr const TCHAR* UeLocalCommandVerbs[] = {
		TEXT("bug"), TEXT("clear"), TEXT("feedback"), TEXT("loadautoui"), TEXT("loadui"),
		TEXT("lockui"), TEXT("rui"), TEXT("saveautoui"), TEXT("saveui"), TEXT("title"),
	};

	/** Built-in @help topic names (AcNativeLocalCommands.cpp) that /help <topic> must never shadow. */
	constexpr const TCHAR* BuiltInHelpTopics[] = {
		TEXT("allegiances"), TEXT("channels"), TEXT("chatting"), TEXT("commands"), TEXT("death"),
		TEXT("emote"), TEXT("fillcomps"), TEXT("house"), TEXT("squelch"), TEXT("status"),
	};

	/**
	 * Non-console ACE server command verbs (mcp/ace_commands.json, first word lowercased, !console_only).
	 * tools/harness/test_ace_commands.py mirrors this list against the catalog so mods cannot hide stock
	 * server commands (player or staff).
	 */
	constexpr const TCHAR* AceServerCommandVerbs[] = {
		TEXT("accountcreate"), TEXT("acecommands"), TEXT("acehelp"), TEXT("aceversion"),
		TEXT("addallspells"), TEXT("addalltitles"), TEXT("addenc"), TEXT("additemspell"),
		TEXT("addspell"), TEXT("addtitle"), TEXT("adminhouse"), TEXT("adminui"),
		TEXT("adminvision"), TEXT("allstats"), TEXT("animation"), TEXT("attackable"),
		TEXT("auditobjectmaint"), TEXT("ban"), TEXT("banlist"), TEXT("barbershop"),
		TEXT("barrier-test"), TEXT("bestow"), TEXT("boot"), TEXT("bornagain"),
		TEXT("buff"), TEXT("bumpvelocity"), TEXT("cancel-shutdown"), TEXT("castmeter"),
		TEXT("castspell"), TEXT("chatdump"), TEXT("check-collision"), TEXT("ci"),
		TEXT("ciaetheria"), TEXT("ciloot"), TEXT("cirand"), TEXT("cisalvage"),
		TEXT("clearcache"), TEXT("clearphysicscaches"), TEXT("cloak"), TEXT("cm"),
		TEXT("comps"), TEXT("config"), TEXT("contract"), TEXT("copychar"),
		TEXT("crack"), TEXT("create"), TEXT("createinst"), TEXT("createliveops"),
		TEXT("createnamed"), TEXT("currency"), TEXT("damagehistory"), TEXT("database-shard-cache-npbrt"),
		TEXT("database-shard-cache-pbrt"), TEXT("databaseperftest"), TEXT("databasequeueinfo"), TEXT("de_n"),
		TEXT("de_s"), TEXT("deaf"), TEXT("deathxp"), TEXT("debugboard"),
		TEXT("debugcast"), TEXT("debugchess"), TEXT("debugdamage"), TEXT("debugemote"),
		TEXT("debugmove"), TEXT("debugspell"), TEXT("debugspellbook"), TEXT("delete"),
		TEXT("deletecharacter"), TEXT("delevel"), TEXT("destructionqueue"), TEXT("direct_emote_name"),
		TEXT("direct_emote_select"), TEXT("dispel"), TEXT("dist"), TEXT("draw"),
		TEXT("dumpattackers"), TEXT("dungeonname"), TEXT("echo"), TEXT("echoflags"),
		TEXT("effect"), TEXT("enable-aetheria"), TEXT("equiptest"), TEXT("event"),
		TEXT("export-json"), TEXT("export-json-folders"), TEXT("export-sql"), TEXT("export-sql-folders"),
		TEXT("faction"), TEXT("fast"), TEXT("fellow-dist"), TEXT("fellow-info"),
		TEXT("fellowbuff"), TEXT("fetchbool"), TEXT("fetchdouble"), TEXT("fetchlong"),
		TEXT("fetchstring"), TEXT("finger"), TEXT("fixbusy"), TEXT("fixcast"),
		TEXT("food"), TEXT("forcegc"), TEXT("forcegc2"), TEXT("forcelogoff"),
		TEXT("forcelogout"), TEXT("freeze"), TEXT("fumble"), TEXT("gag"),
		TEXT("gamecast"), TEXT("gamecastemote"), TEXT("gamecastlocal"), TEXT("gamecastlocalemote"),
		TEXT("gcstatus"), TEXT("generate-classnames"), TEXT("generatordump"), TEXT("getenchantments"),
		TEXT("getinfo"), TEXT("getproperty"), TEXT("givemana"), TEXT("god"),
		TEXT("gps"), TEXT("grantitemxp"), TEXT("grantluminance"), TEXT("grantxp"),
		TEXT("harmself"), TEXT("heal"), TEXT("home"), TEXT("house-select"),
		TEXT("housekeep"), TEXT("idlist"), TEXT("import-json"), TEXT("import-sql"),
		TEXT("import-sql-folders"), TEXT("inv"), TEXT("knownobjs"), TEXT("knownplayers"),
		TEXT("landblockperformance"), TEXT("landblockstats"), TEXT("lbgroupstats"), TEXT("lbinterval"),
		TEXT("lbthresh"), TEXT("limbo"), TEXT("listplayers"), TEXT("listpositions"),
		TEXT("loadalllandblocks"), TEXT("location"), TEXT("lootgen"), TEXT("lostest"),
		TEXT("magic"), TEXT("makeiou"), TEXT("mod"), TEXT("modifyattr"),
		TEXT("modifybool"), TEXT("modifydouble"), TEXT("modifylong"), TEXT("modifypropertydesc"),
		TEXT("modifyskill"), TEXT("modifystring"), TEXT("modifyvital"), TEXT("monsterspell"),
		TEXT("morph"), TEXT("movement"), TEXT("moveto"), TEXT("movetome"),
		TEXT("mrt"), TEXT("myiid"), TEXT("myloc"), TEXT("myquests"),
		TEXT("myserver"), TEXT("netstats"), TEXT("neversaydie"), TEXT("nudge"),
		TEXT("objsend"), TEXT("passwd"), TEXT("pk"), TEXT("pktimer"),
		TEXT("playsound"), TEXT("pop"), TEXT("portal_bypass"), TEXT("portalstorm"),
		TEXT("propertydump"), TEXT("pscript"), TEXT("purchase-house"), TEXT("qst"),
		TEXT("queryplugin"), TEXT("querypluginlist"), TEXT("radar"), TEXT("raise"),
		TEXT("rares"), TEXT("recordcast"), TEXT("regen"), TEXT("reload-landblock"),
		TEXT("reload-loot-tables"), TEXT("reloadsysmsg"), TEXT("remove"), TEXT("remove-vitae"),
		TEXT("removeenc"), TEXT("removeinst"), TEXT("removeitemspell"), TEXT("removespell"),
		TEXT("rename"), TEXT("repeat"), TEXT("reportbug"), TEXT("requirecomps"),
		TEXT("resist-info"), TEXT("resyncproperties"), TEXT("retaliatetargets"), TEXT("rip"),
		TEXT("rotate"), TEXT("rotate-x"), TEXT("rotate-y"), TEXT("rotate-z"),
		TEXT("run"), TEXT("safecomps"), TEXT("save"), TEXT("save-now"),
		TEXT("serverlist"), TEXT("serverperformance"), TEXT("serverstatus"), TEXT("set-accountaccess"),
		TEXT("set-accountpassword"), TEXT("set-characteraccess"), TEXT("set-shutdown-interval"), TEXT("setadvclass"),
		TEXT("setcoin"), TEXT("setglobalenviron"), TEXT("sethealth"), TEXT("setlbenviron"),
		TEXT("setposition"), TEXT("setproperty"), TEXT("setpurchasetime"), TEXT("setvital"),
		TEXT("show-allegiances"), TEXT("show-wielded-treasure"), TEXT("showprops"), TEXT("showsession"),
		TEXT("showstats"), TEXT("showtier"), TEXT("showvelocity"), TEXT("shutdown"),
		TEXT("slow"), TEXT("smite"), TEXT("snoop"), TEXT("spendallxp"),
		TEXT("spendxp"), TEXT("splits"), TEXT("sticky"), TEXT("stop-now"),
		TEXT("stormnumstormed"), TEXT("stormthresh"), TEXT("targetloc"), TEXT("tele"),
		TEXT("teleallto"), TEXT("teledist"), TEXT("teledungeon"), TEXT("teleloc"),
		TEXT("telepoi"), TEXT("telereturn"), TEXT("teleto"), TEXT("teletome"),
		TEXT("teletype"), TEXT("telexyz"), TEXT("testaim"), TEXT("testdeathitems"),
		TEXT("tiermobs"), TEXT("time"), TEXT("trainskill"), TEXT("trophies"),
		TEXT("trywield"), TEXT("turnto"), TEXT("unban"), TEXT("unfreeze"),
		TEXT("ungag"), TEXT("ungod"), TEXT("unlock"), TEXT("userlimit"),
		TEXT("usewith"), TEXT("vendordump"), TEXT("visibleobjs"), TEXT("visibleplayers"),
		TEXT("visibletargets"), TEXT("vloc2loc"), TEXT("watchmen"), TEXT("we"),
		TEXT("weapons"), TEXT("whoami"), TEXT("world"),
	};

	bool IsAsciiLetter(TCHAR Ch)
	{
		return (Ch >= TEXT('a') && Ch <= TEXT('z')) || (Ch >= TEXT('A') && Ch <= TEXT('Z'));
	}

	bool IsAsciiCommandBodyChar(TCHAR Ch)
	{
		return IsAsciiLetter(Ch) || (Ch >= TEXT('0') && Ch <= TEXT('9')) || Ch == TEXT('_') || Ch == TEXT('-');
	}

	bool IsBuiltInHelpTopic(FStringView Topic)
	{
		return Algo::AnyOf(BuiltInHelpTopics, [Topic](const TCHAR* Name)
		{
			return Topic.Equals(Name, ESearchCase::IgnoreCase);
		});
	}

	/**
	 * Flatten line breaks / control chars into single-line display text within a bounded inspection prefix
	 * so an oversized string cannot stall the game thread.
	 */
	bool SanitizeSingleLine(const FString& Raw, int32 MaxLength, FString& OutText)
	{
		OutText.Reset();
		if (Raw.IsEmpty() || MaxLength <= 0)
		{
			return false;
		}
		// Bound how many raw code units we inspect so a pathological multi-megabyte string stays O(1).
		const int32 InspectCap = FMath::Min(Raw.Len(), MaxLength * 4);
		bool bTruncated = Raw.Len() > InspectCap;

		FString Clean;
		Clean.Reserve(FMath::Min(InspectCap, MaxLength + 4));
		bool bLastWasSpace = false;
		for (int32 Index = 0; Index < InspectCap; ++Index)
		{
			const TCHAR Ch = Raw[Index];
			if (Ch == TEXT('\r') || Ch == TEXT('\n') || Ch == TEXT('\t'))
			{
				if (!Clean.IsEmpty() && !bLastWasSpace)
				{
					Clean.AppendChar(TEXT(' '));
					bLastWasSpace = true;
				}
				continue;
			}
			if (Ch < 0x20 || Ch == 0x7F)
			{
				continue;
			}
			if (Ch == TEXT(' '))
			{
				if (Clean.IsEmpty())
				{
					continue;
				}
				bLastWasSpace = true;
				Clean.AppendChar(Ch);
			}
			else
			{
				bLastWasSpace = false;
				Clean.AppendChar(Ch);
			}
			if (Clean.Len() > MaxLength)
			{
				bTruncated = true;
				break;
			}
		}

		Clean.TrimEndInline();
		if (Clean.IsEmpty())
		{
			return false;
		}
		if (bTruncated || Clean.Len() > MaxLength)
		{
			if (MaxLength >= 4)
			{
				Clean = Clean.Left(MaxLength - 3);
				Clean.TrimEndInline();
				Clean.Append(TEXT("..."));
			}
			else
			{
				Clean = Clean.Left(MaxLength);
			}
		}
		OutText = MoveTemp(Clean);
		return true;
	}

	FString SanitizeModLabel(const FString& Raw)
	{
		FString Clean;
		Clean.Reserve(FMath::Min(Raw.Len(), MaxModDisplayNameLength));
		for (const TCHAR Ch : Raw)
		{
			if (Clean.Len() >= MaxModDisplayNameLength)
			{
				break;
			}
			if (Ch >= 0x20 && Ch < 0x7F && Ch != TEXT('[') && Ch != TEXT(']'))
			{
				Clean.AppendChar(Ch);
			}
		}
		Clean.TrimStartAndEndInline();
		return Clean.IsEmpty() ? FString(TEXT("Mod")) : Clean;
	}
}

void UAcUiChat::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	Bind(Owner.GetUiModel(), Owner.GetDomain<UAcChatDomain>());
	const double Now = NowSeconds();
	GlobalTokens = static_cast<double>(LocalLineBurstGlobal);
	GlobalLastRefillSeconds = Now;
	bGlobalThrottleNoticed = false;
}

void UAcUiChat::Deinitialize()
{
	Clear(false);
	OnCommandsChanged.Clear();
	Unbind();
	Subsystem = nullptr;
}

void UAcUiChat::Bind(UAcUiModel* InModel, UAcChatDomain* InChatDomain)
{
	Unbind();
	UiModel = InModel;
	ChatDomain = InChatDomain;
	if (UiModel)
	{
		UiModel->OnSystemMessage.AddUniqueDynamic(this, &UAcUiChat::HandleSystemMessage);
	}
}

void UAcUiChat::Unbind()
{
	if (UiModel)
	{
		UiModel->OnSystemMessage.RemoveAll(this);
	}
	UiModel = nullptr;
	ChatDomain = nullptr;
}

void UAcUiChat::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	(void)Dt;
	if (!Ctx.bInWorld)
	{
		if (bLoaded || !Commands.IsEmpty() || !RecentSystemMessages.IsEmpty())
		{
			Clear(true);
		}
		return;
	}
	bLoaded = true;
	if (PruneStaleCommands())
	{
		OnCommandsChanged.Broadcast();
	}
	PruneStaleBuckets();
}

void UAcUiChat::OnBridgeLost()
{
	Clear(true);
}

void UAcUiChat::Clear(bool bBroadcast)
{
	const bool bHadCommands = !Commands.IsEmpty();
	bLoaded = false;
	Commands.Reset();
	RecentSystemMessages.Reset();
	OwnerBuckets.Reset();
	GlobalTokens = static_cast<double>(LocalLineBurstGlobal);
	GlobalLastRefillSeconds = NowSeconds();
	bGlobalThrottleNoticed = false;
	if (bBroadcast && bHadCommands)
	{
		OnCommandsChanged.Broadcast();
	}
}

void UAcUiChat::HandleSystemMessage(const FAcUiSystemMessage& Message)
{
	RecentSystemMessages.Add(Message);
	if (RecentSystemMessages.Num() > MaxRecentSystemMessages)
	{
		RecentSystemMessages.RemoveAt(0, RecentSystemMessages.Num() - MaxRecentSystemMessages,
			EAllowShrinking::No);
	}
}

double UAcUiChat::NowSeconds() const
{
	return ClockForTesting ? ClockForTesting() : FPlatformTime::Seconds();
}

bool UAcUiChat::NormalizeCommandWord(const FString& Raw, FString& OutNormalized)
{
	OutNormalized.Reset();
	FString Trimmed = Raw.TrimStartAndEnd();
	if (Trimmed.IsEmpty())
	{
		return false;
	}
	// Mod commands are slash-only; reject '@' explicitly so authors never assume '@' routes to mods.
	if (Trimmed[0] == TEXT('@'))
	{
		return false;
	}
	if (Trimmed[0] == TEXT('/'))
	{
		Trimmed.RightChopInline(1);
	}
	if (Trimmed.IsEmpty() || Trimmed.Len() > MaxCommandWordLength)
	{
		return false;
	}
	if (!IsAsciiLetter(Trimmed[0]))
	{
		return false;
	}
	for (int32 Index = 1; Index < Trimmed.Len(); ++Index)
	{
		if (!IsAsciiCommandBodyChar(Trimmed[Index]))
		{
			return false;
		}
	}
	OutNormalized = Trimmed.ToLower();
	return true;
}

bool UAcUiChat::IsReservedCommandWord(FStringView Word)
{
	if (Word.IsEmpty())
	{
		return false;
	}
	if (AcIsNativeBuiltInCommandVerb(Word))
	{
		return true;
	}
	const auto Matches = [Word](const TCHAR* Name)
	{
		return Word.Equals(Name, ESearchCase::IgnoreCase);
	};
	return Algo::AnyOf(UeLocalCommandVerbs, Matches) || Algo::AnyOf(AceServerCommandVerbs, Matches);
}

bool UAcUiChat::SanitizeLocalLineText(const FString& Raw, FString& OutText)
{
	return SanitizeSingleLine(Raw, MaxLocalLineLength, OutText);
}

FString UAcUiChat::ResolveModDisplayName(const UObject* Owner)
{
	if (!IsValid(Owner))
	{
		return TEXT("Mod");
	}
	if (const UClass* Class = Owner->GetClass())
	{
		if (const UPackage* Package = Class->GetPackage())
		{
			const FString PackageName = Package->GetName();
			if (PackageName.StartsWith(TEXT("/")))
			{
				int32 SecondSlash = INDEX_NONE;
				if (PackageName.FindChar(TEXT('/'), SecondSlash))
				{
					SecondSlash = PackageName.Find(TEXT("/"), ESearchCase::CaseSensitive, ESearchDir::FromStart, 1);
				}
				const FString MountPoint = SecondSlash != INDEX_NONE
					? PackageName.Mid(1, SecondSlash - 1)
					: PackageName.RightChop(1);
				if (!MountPoint.IsEmpty()
					&& !MountPoint.Equals(TEXT("Game"), ESearchCase::IgnoreCase)
					&& !MountPoint.Equals(TEXT("Engine"), ESearchCase::IgnoreCase)
					&& !MountPoint.Equals(TEXT("Script"), ESearchCase::IgnoreCase)
					&& !MountPoint.Equals(TEXT("Temp"), ESearchCase::IgnoreCase)
					&& !MountPoint.Equals(TEXT("Memory"), ESearchCase::IgnoreCase))
				{
					if (const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(MountPoint))
					{
						return SanitizeModLabel(Plugin->GetName());
					}
					return SanitizeModLabel(MountPoint);
				}
			}
		}
		if (const UAcHudPanel* Panel = Cast<UAcHudPanel>(Owner))
		{
			const FName PanelId = Panel->GetHudPanelId();
			if (PanelId != NAME_None)
			{
				return SanitizeModLabel(PanelId.ToString());
			}
		}
		FString ClassName = Class->GetName();
		ClassName.RemoveFromEnd(TEXT("_C"));
		return SanitizeModLabel(ClassName);
	}
	return TEXT("Mod");
}

bool UAcUiChat::PruneStaleCommands()
{
	bool bRemoved = false;
	for (auto It = Commands.CreateIterator(); It; ++It)
	{
		const UObject* Owner = It.Value().Owner.Get();
		if (!IsValid(Owner) || !It.Value().Handler.IsBound())
		{
			It.RemoveCurrent();
			bRemoved = true;
		}
	}
	return bRemoved;
}

void UAcUiChat::PruneStaleBuckets()
{
	for (auto It = OwnerBuckets.CreateIterator(); It; ++It)
	{
		if (!It.Value().Owner.IsValid())
		{
			It.RemoveCurrent();
		}
	}
}

bool UAcUiChat::RegisterCommand(UObject* Owner, const FString& Word, const FString& HelpText,
	const FAcUiChatCommandDelegate& Handler, EAcUiChatCommandStatus& OutStatus)
{
	if (!bLoaded)
	{
		OutStatus = EAcUiChatCommandStatus::NotInWorld;
		UE_LOG(LogAcUi, Warning, TEXT("UI mod chat command '%s' refused: character is not in the world"), *Word);
		return false;
	}
	if (!IsValid(Owner))
	{
		OutStatus = EAcUiChatCommandStatus::InvalidOwner;
		UE_LOG(LogAcUi, Warning, TEXT("UI mod chat command '%s' refused: invalid owner"), *Word);
		return false;
	}
	const FString ModName = ResolveModDisplayName(Owner);
	if (!Handler.IsBound())
	{
		OutStatus = EAcUiChatCommandStatus::InvalidHandler;
		UE_LOG(LogAcUi, Warning, TEXT("UI mod '%s' chat command '%s' refused: handler is not bound"),
			*ModName, *Word);
		return false;
	}
	FString Normalized;
	if (!NormalizeCommandWord(Word, Normalized))
	{
		OutStatus = EAcUiChatCommandStatus::InvalidWord;
		UE_LOG(LogAcUi, Warning,
			TEXT("UI mod '%s' chat command '%s' refused: invalid word (use 1-%d ASCII letters/digits/'_'/'-', starting with a letter, without '@')"),
			*ModName, *Word, MaxCommandWordLength);
		return false;
	}
	if (IsReservedCommandWord(Normalized))
	{
		OutStatus = EAcUiChatCommandStatus::ReservedCommand;
		UE_LOG(LogAcUi, Warning,
			TEXT("UI mod '%s' chat command '/%s' refused: reserved built-in game or server command"),
			*ModName, *Normalized);
		return false;
	}

	const bool bPruned = PruneStaleCommands();
	FString CleanHelp;
	SanitizeSingleLine(HelpText, MaxCommandHelpLength, CleanHelp);

	if (FRegisteredCommand* Existing = Commands.Find(Normalized))
	{
		if (Existing->Owner.Get() != Owner)
		{
			OutStatus = EAcUiChatCommandStatus::AlreadyRegistered;
			UE_LOG(LogAcUi, Warning,
				TEXT("UI mod '%s' chat command '/%s' refused: already registered by '%s'"),
				*ModName, *Normalized, *Existing->ModName);
			if (bPruned)
			{
				OnCommandsChanged.Broadcast();
			}
			return false;
		}
		const bool bMetadataChanged = Existing->HelpText != CleanHelp || Existing->ModName != ModName;
		Existing->HelpText = MoveTemp(CleanHelp);
		Existing->ModName = ModName;
		Existing->Handler = Handler;
		OutStatus = EAcUiChatCommandStatus::Registered;
		if (bPruned || bMetadataChanged)
		{
			OnCommandsChanged.Broadcast();
		}
		return true;
	}

	FRegisteredCommand Entry;
	Entry.Word = Normalized;
	Entry.HelpText = MoveTemp(CleanHelp);
	Entry.ModName = ModName;
	Entry.Owner = Owner;
	Entry.Handler = Handler;
	Commands.Add(Normalized, MoveTemp(Entry));
	OutStatus = EAcUiChatCommandStatus::Registered;
	OnCommandsChanged.Broadcast();
	return true;
}

bool UAcUiChat::UnregisterCommand(UObject* Owner, const FString& Word)
{
	const bool bPruned = PruneStaleCommands();
	FString Normalized;
	if (!IsValid(Owner) || !NormalizeCommandWord(Word, Normalized))
	{
		if (bPruned)
		{
			OnCommandsChanged.Broadcast();
		}
		return false;
	}
	const FRegisteredCommand* Existing = Commands.Find(Normalized);
	if (!Existing || Existing->Owner.Get() != Owner)
	{
		if (bPruned)
		{
			OnCommandsChanged.Broadcast();
		}
		return false;
	}
	Commands.Remove(Normalized);
	OnCommandsChanged.Broadcast();
	return true;
}

void UAcUiChat::UnregisterAllCommands(UObject* Owner)
{
	bool bChanged = PruneStaleCommands();
	if (Owner != nullptr)
	{
		for (auto It = Commands.CreateIterator(); It; ++It)
		{
			if (It.Value().Owner.Get() == Owner)
			{
				It.RemoveCurrent();
				bChanged = true;
			}
		}
		OwnerBuckets.Remove(FObjectKey(Owner));
	}
	if (bChanged)
	{
		OnCommandsChanged.Broadcast();
	}
}

bool UAcUiChat::GetRegisteredCommands(TArray<FAcUiChatCommandInfo>& OutCommands) const
{
	OutCommands.Reset();
	if (!bLoaded)
	{
		return false;
	}
	OutCommands.Reserve(Commands.Num());
	for (const TPair<FString, FRegisteredCommand>& Pair : Commands)
	{
		// Skip stale owners on read without mutating Commands so TickDomain/mutators still prune and broadcast
		// OnCommandsChanged cleanly instead of a const getter silently swallowing the notification.
		if (!IsValid(Pair.Value.Owner.Get()) || !Pair.Value.Handler.IsBound())
		{
			continue;
		}
		FAcUiChatCommandInfo Info;
		Info.Word = Pair.Value.Word;
		Info.HelpText = Pair.Value.HelpText;
		Info.ModName = Pair.Value.ModName;
		OutCommands.Add(MoveTemp(Info));
	}
	OutCommands.Sort([](const FAcUiChatCommandInfo& Left, const FAcUiChatCommandInfo& Right)
	{
		return Left.Word < Right.Word;
	});
	return true;
}

bool UAcUiChat::ConsumeLocalLineToken(const UObject* Owner, const FString& ModName)
{
	const double Now = NowSeconds();

	if (GlobalLastRefillSeconds <= 0.0 || Now < GlobalLastRefillSeconds)
	{
		GlobalLastRefillSeconds = Now;
	}
	else
	{
		GlobalTokens = FMath::Min(static_cast<double>(LocalLineBurstGlobal),
			GlobalTokens + (Now - GlobalLastRefillSeconds) * LocalLineRefillGlobalPerSecond);
		GlobalLastRefillSeconds = Now;
	}
	if (GlobalTokens >= ThrottleNoticeResetTokens)
	{
		bGlobalThrottleNoticed = false;
	}

	const FObjectKey OwnerKey(Owner);
	FRateBucket* Bucket = OwnerBuckets.Find(OwnerKey);
	if (!Bucket)
	{
		FRateBucket Fresh;
		Fresh.Owner = Owner;
		Fresh.Tokens = static_cast<double>(LocalLineBurstPerMod);
		Fresh.LastRefillSeconds = Now;
		Bucket = &OwnerBuckets.Add(OwnerKey, MoveTemp(Fresh));
	}
	else if (Now >= Bucket->LastRefillSeconds)
	{
		Bucket->Tokens = FMath::Min(static_cast<double>(LocalLineBurstPerMod),
			Bucket->Tokens + (Now - Bucket->LastRefillSeconds) * LocalLineRefillPerModPerSecond);
		Bucket->LastRefillSeconds = Now;
	}
	else
	{
		Bucket->LastRefillSeconds = Now;
	}
	if (Bucket->Tokens >= ThrottleNoticeResetTokens)
	{
		Bucket->bThrottleNoticed = false;
	}

	if (Bucket->Tokens < 1.0)
	{
		if (!Bucket->bThrottleNoticed)
		{
			Bucket->bThrottleNoticed = true;
			UE_LOG(LogAcUi, Warning,
				TEXT("UI mod '%s' exceeded local chat line rate limit; pausing further output briefly"), *ModName);
			PostModLineToChat(
				FString::Printf(TEXT("[Mod: %s] Wrote too many chat lines; further output is paused briefly."), *ModName),
				EAcUiChatLineTone::Warning);
		}
		return false;
	}
	if (GlobalTokens < 1.0)
	{
		if (!bGlobalThrottleNoticed)
		{
			bGlobalThrottleNoticed = true;
			UE_LOG(LogAcUi, Warning,
				TEXT("UI mods exceeded shared local chat line rate limit (triggered by '%s'); pausing further output briefly"),
				*ModName);
			PostModLineToChat(
				FString::Printf(TEXT("[Mod: %s] Mods wrote too many chat lines; further output is paused briefly."), *ModName),
				EAcUiChatLineTone::Warning);
		}
		return false;
	}

	Bucket->Tokens -= 1.0;
	GlobalTokens -= 1.0;
	return true;
}

void UAcUiChat::PostModLineToChat(const FString& FormattedLine, EAcUiChatLineTone Tone)
{
	if (ChatDomain)
	{
		ChatDomain->AddModLocalLine(FormattedLine, Tone);
	}
}

bool UAcUiChat::WriteLocalLine(UObject* Owner, const FString& Text, EAcUiChatLineTone Tone)
{
	if (!bLoaded || !IsValid(Owner))
	{
		return false;
	}
	FString CleanText;
	if (!SanitizeLocalLineText(Text, CleanText))
	{
		return false;
	}
	const FString ModName = ResolveModDisplayName(Owner);
	if (!ConsumeLocalLineToken(Owner, ModName))
	{
		return false;
	}
	PostModLineToChat(FString::Printf(TEXT("[Mod: %s] %s"), *ModName, *CleanText), Tone);
	return true;
}

bool UAcUiChat::GetRecentSystemMessages(TArray<FAcUiSystemMessage>& OutMessages) const
{
	OutMessages.Reset();
	if (!bLoaded)
	{
		return false;
	}
	OutMessages = RecentSystemMessages;
	return true;
}

bool UAcUiChat::TryHandleModHelp(const FString& Arguments)
{
	TArray<FString> Words;
	Arguments.ParseIntoArrayWS(Words);
	if (Words.Num() != 1)
	{
		return false;
	}
	FString Normalized;
	if (!NormalizeCommandWord(Words[0], Normalized) || IsBuiltInHelpTopic(Normalized))
	{
		return false;
	}
	const FRegisteredCommand* Entry = Commands.Find(Normalized);
	if (!Entry || !IsValid(Entry->Owner.Get()) || !Entry->Handler.IsBound())
	{
		return false;
	}
	const FString Line = Entry->HelpText.IsEmpty()
		? FString::Printf(TEXT("[Mod: %s] /%s"), *Entry->ModName, *Entry->Word)
		: FString::Printf(TEXT("[Mod: %s] /%s - %s"), *Entry->ModName, *Entry->Word, *Entry->HelpText);
	PostModLineToChat(Line, EAcUiChatLineTone::Normal);
	return true;
}

bool UAcUiChat::TryDispatchTypedCommand(const FString& Draft)
{
	if (!bLoaded)
	{
		return false;
	}
	const FString Trimmed = Draft.TrimStartAndEnd();
	// Only slash-prefixed lines reach mods; '@' always skips mods and goes to plugins and the server.
	if (Trimmed.Len() < 2 || Trimmed[0] != TEXT('/') || FChar::IsWhitespace(Trimmed[1]))
	{
		return false;
	}
	int32 VerbEnd = 1;
	while (VerbEnd < Trimmed.Len() && !FChar::IsWhitespace(Trimmed[VerbEnd]))
	{
		++VerbEnd;
	}
	const FString Verb = Trimmed.Mid(1, VerbEnd - 1);
	const FString Arguments = VerbEnd < Trimmed.Len() ? Trimmed.Mid(VerbEnd + 1).TrimStartAndEnd() : FString();

	if (PruneStaleCommands())
	{
		OnCommandsChanged.Broadcast();
	}

	if ((Verb.Equals(TEXT("help"), ESearchCase::IgnoreCase) || Verb == TEXT("?")) && !Arguments.IsEmpty())
	{
		return TryHandleModHelp(Arguments);
	}

	const FString Normalized = Verb.ToLower();
	const FRegisteredCommand* Entry = Commands.Find(Normalized);
	if (!Entry)
	{
		return false;
	}
	if (!IsValid(Entry->Owner.Get()) || !Entry->Handler.IsBound())
	{
		Commands.Remove(Normalized);
		OnCommandsChanged.Broadcast();
		return false;
	}

	// Copy before invoking so a handler may safely register or unregister commands from inside its callback.
	FAcUiChatCommandDelegate Handler = Entry->Handler;
	FAcUiChatCommandInvocation Invocation;
	Invocation.Word = Entry->Word;
	Invocation.Arguments = Arguments;
	Invocation.RawLine = Trimmed;
	Handler.ExecuteIfBound(Invocation);
	return true;
}
