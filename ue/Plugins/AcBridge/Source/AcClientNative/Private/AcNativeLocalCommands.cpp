#include "AcNativeLocalCommands.h"

#include "AcNativeGameplay.h"
#include "AcNativeWireText.h"

#include "AcCore/AcDatChatPoses.h"
#include "AcCore/AcLandCoordinates.h"
#include "AcCore/AcLoginMessages.h"
#include "Algo/AnyOf.h"
#include "Algo/StableSort.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

// Retail's own lines (re/wire/native-gameplay-input.md "Local chat commands"): /version's notice and line, /emotes'
// heading, /help's note, headings and unknown-topic failure. The guide's entries are Mattekar's own words for the
// commands the native client supports.

struct FAcNativeHelpEntry
{
	const TCHAR* Topic;
	const TCHAR* Usage; // As /help prints it, "@verb ...".
	const TCHAR* Description;
	const TCHAR* Example; // A typed line the native client takes (AcNativeHelpExamples).
};

struct FAcNativeHelpTopic
{
	const TCHAR* Name;
	const TCHAR* Description;
};

static constexpr FAcNativeHelpTopic HelpTopics[] = {
	{TEXT("allegiances"), TEXT("Talking with and managing your allegiance.")},
	{TEXT("channels"), TEXT("Chat rooms and the legacy channels.")},
	{TEXT("chatting"), TEXT("Talking nearby, to your fellowship and in private.")},
	{TEXT("death"), TEXT("Corpses, looting permission and getting back to safety.")},
	{TEXT("emote"), TEXT("Text emotes and the poses you can strike.")},
	{TEXT("fillcomps"), TEXT("Buying spell components in bulk.")},
	{TEXT("house"), TEXT("Finding a house and managing its storage.")},
	{TEXT("squelch"), TEXT("Hiding what other players say.")},
	{TEXT("status"), TEXT("Character information and this client.")},
};

static constexpr FAcNativeHelpEntry HelpEntries[] = {
	{TEXT("allegiances"), TEXT("@allegiance"), TEXT("Allegiance management; on its own it lists what it can do."), TEXT("/allegiance")},
	{TEXT("allegiances"), TEXT("@a <text>"), TEXT("Talks in your allegiance's chat room."), TEXT("/a Hello")},
	{TEXT("allegiances"), TEXT("@c <text>"), TEXT("Talks to your co-vassals."), TEXT("/c Hello")},
	{TEXT("allegiances"), TEXT("@m <text>"), TEXT("Talks to your monarch."), TEXT("/m Hello")},
	{TEXT("allegiances"), TEXT("@p <text>"), TEXT("Talks to your patron."), TEXT("/p Hello")},
	{TEXT("allegiances"), TEXT("@v <text>"), TEXT("Talks to your vassals."), TEXT("/v Hello")},
	{TEXT("channels"), TEXT("@general <text>"), TEXT("Talks in the General chat room."), TEXT("/general Hello")},
	{TEXT("channels"), TEXT("@trade <text>"), TEXT("Talks in the Trade chat room."), TEXT("/trade Hello")},
	{TEXT("channels"), TEXT("@lfg <text>"), TEXT("Talks in the Looking for Group chat room."), TEXT("/lfg Hello")},
	{TEXT("channels"), TEXT("@roleplay <text>"), TEXT("Talks in the Roleplay chat room."), TEXT("/roleplay Hello")},
	{TEXT("channels"), TEXT("@society <text>"), TEXT("Talks in your society's chat room."), TEXT("/society Hello")},
	{TEXT("channels"), TEXT("@olthoi <text>"), TEXT("Talks in the Olthoi chat room."), TEXT("/olthoi Hello")},
	{TEXT("channels"), TEXT("@join <room>"), TEXT("Starts listening to a chat room."), TEXT("/join general")},
	{TEXT("channels"), TEXT("@leave <room>"), TEXT("Stops listening to a chat room."), TEXT("/leave general")},
	{TEXT("channels"), TEXT("@index"), TEXT("Lists the legacy channels you can use."), TEXT("/index")},
	{TEXT("channels"), TEXT("@clist <channel>"), TEXT("Lists who is on a legacy channel."), TEXT("/clist help")},
	{TEXT("channels"), TEXT("@on <channel>"), TEXT("Joins a legacy channel."), TEXT("/on help")},
	{TEXT("channels"), TEXT("@off <channel>"), TEXT("Leaves a legacy channel."), TEXT("/off help")},
	{TEXT("chatting"), TEXT("@say <text>"), TEXT("Talks to everyone nearby."), TEXT("/say Hello")},
	{TEXT("chatting"), TEXT("@tell <name>, <text>"), TEXT("Talks privately to one character."), TEXT("/tell Someone, Hello")},
	{TEXT("chatting"), TEXT("@reply <text>"), TEXT("Answers the last character who told you something."), TEXT("/reply Hello")},
	{TEXT("chatting"), TEXT("@retell <text>"), TEXT("Tells the last character you told something."), TEXT("/retell Hello")},
	{TEXT("chatting"), TEXT("@f <text>"), TEXT("Talks to your fellowship."), TEXT("/f Hello")},
	{TEXT("death"), TEXT("@consent <on|off|clear|who>"), TEXT("Whether others may let you loot their corpses, and who has."), TEXT("/consent who")},
	{TEXT("death"), TEXT("@permit add <name>"), TEXT("Lets a character loot your corpse; @permit remove takes it back."), TEXT("/permit add Someone")},
	{TEXT("death"), TEXT("@die"), TEXT("Kills your character, who returns to the lifestone; asks first."), TEXT("/die")},
	{TEXT("death"), TEXT("@corpse"), TEXT("Shows the location of your most recent outdoor death."), TEXT("/corpse")},
	{TEXT("death"), TEXT("@lifestone"), TEXT("Recalls you to your lifestone."), TEXT("/lifestone")},
	{TEXT("death"), TEXT("@marketplace"), TEXT("Recalls you to the Marketplace."), TEXT("/marketplace")},
	{TEXT("death"), TEXT("@pkarena"), TEXT("Takes a player killer to the PK arena."), TEXT("/pkarena")},
	{TEXT("death"), TEXT("@pklarena"), TEXT("Takes a PK Lite player to the PK Lite arena."), TEXT("/pklarena")},
	{TEXT("emote"), TEXT("@emote <text>"), TEXT("Describes what your character does."), TEXT("/emote waves")},
	{TEXT("emote"), TEXT("@emotes"), TEXT("Lists the poses you can strike by putting one between asterisks."), TEXT("/emotes")},
	{TEXT("fillcomps"), TEXT("@fillcomps"), TEXT("Buys the spell components you need from the vendor you are using."), TEXT("/fillcomps")},
	{TEXT("house"), TEXT("@hslist <cottage|villa|mansion|apartment>"), TEXT("Lists houses of that kind for sale."), TEXT("/hslist cottage")},
	{TEXT("house"), TEXT("@house storage"), TEXT("Who may use your house's storage."), TEXT("/house storage")},
	{TEXT("squelch"), TEXT("@squelch <name>"), TEXT("Hides what a character says to you."), TEXT("/squelch Someone")},
	{TEXT("squelch"), TEXT("@unsquelch <name>"), TEXT("Shows what a character says again."), TEXT("/unsquelch Someone")},
	{TEXT("status"), TEXT("@age"), TEXT("How long your character has played."), TEXT("/age")},
	{TEXT("status"), TEXT("@birth"), TEXT("When your character was created."), TEXT("/birth")},
	{TEXT("status"), TEXT("@afk"), TEXT("Marks you away from the keyboard; @afk off ends it."), TEXT("/afk")},
	{TEXT("status"), TEXT("@endurance"), TEXT("Explains how Endurance affects recovery, stamina and resistances."), TEXT("/endurance")},
	{TEXT("status"), TEXT("@loc"), TEXT("Shows where you are, for a bug report."), TEXT("/loc")},
	{TEXT("status"), TEXT("@version"), TEXT("Shows which Mattekar client you are running."), TEXT("/version")},
	{TEXT("status"), TEXT("@decal restart"), TEXT("Starts your Decal plugins again."), TEXT("/decal restart")},
	{TEXT("status"), TEXT("@framerate"), TEXT("Shows or hides the presented frame rate; @fps does the same."), TEXT("/framerate")},
};

static FAcNativeGameplayText LocalLine(FString Text, uint32 ChatType = 0)
{
	FAcNativeGameplayText Line;
	Line.Text = MoveTemp(Text);
	Line.ChatType = ChatType;
	Line.bScreen = ChatType == 0x1A;
	return Line;
}

FAcNativeLocalCommand AcNativeLocalNotice(FString Text, uint32 ChatType)
{
	FAcNativeLocalCommand Command;
	Command.Kind = EAcNativeLocalCommand::Notice;
	Command.Topic = MoveTemp(Text);
	Command.ChatType = ChatType;
	return Command;
}

TOptional<FAcNativeLocalCommand> AcParseNativeLocalCommand(FStringView Verb, const FString& Arguments)
{
	const FString Trimmed = Arguments.TrimStartAndEnd();
	if (Verb.Equals(TEXT("speaker"), ESearchCase::IgnoreCase))
	{
		// Retail's DoSpeaker (0x57E7C0) prints this at type 0 whatever follows it.
		return AcNativeLocalNotice(TEXT("This command is no longer in use, please see @allegiance officer."), 0);
	}
	FAcNativeLocalCommand Command;
	Command.bHasArguments = !Trimmed.IsEmpty();
	// @fps is Mattekar's alias; retail has only @framerate.
	if (Verb.Equals(TEXT("framerate"), ESearchCase::IgnoreCase) || Verb.Equals(TEXT("fps"), ESearchCase::IgnoreCase))
	{
		Command.Kind = EAcNativeLocalCommand::FrameRate;
		return Command;
	}
	if (Verb.Equals(TEXT("decal"), ESearchCase::IgnoreCase))
	{
		if (!Trimmed.Equals(TEXT("restart"), ESearchCase::IgnoreCase))
		{
			return AcNativeLocalNotice(TEXT("Usage: @decal restart"), 0);
		}
		Command.Kind = EAcNativeLocalCommand::DecalRestart;
		return Command;
	}
	if (Verb.Equals(TEXT("version"), ESearchCase::IgnoreCase))
	{
		Command.Kind = EAcNativeLocalCommand::Version;
		return Command;
	}
	if (Verb.Equals(TEXT("emotes"), ESearchCase::IgnoreCase))
	{
		Command.Kind = EAcNativeLocalCommand::Emotes; // Retail ignores anything after it.
		return Command;
	}
	if (Verb.Equals(TEXT("corpse"), ESearchCase::IgnoreCase) || Verb.Equals(TEXT("cor"), ESearchCase::IgnoreCase))
	{
		Command.Kind = EAcNativeLocalCommand::Corpse;
		return Command;
	}
	if (Verb.Equals(TEXT("endurance"), ESearchCase::IgnoreCase))
	{
		Command.Kind = EAcNativeLocalCommand::Endurance;
		return Command;
	}
	if (Verb.Equals(TEXT("help"), ESearchCase::IgnoreCase) || Verb.Equals(TEXT("?")))
	{
		Command.Kind = EAcNativeLocalCommand::Help;
		int32 Space = INDEX_NONE;
		Command.Topic = Trimmed.FindChar(TEXT(' '), Space) ? Trimmed.Left(Space) : Trimmed;
		Command.Topic.RemoveFromStart(TEXT("@"));
		Command.Topic.RemoveFromStart(TEXT("/"));
		Command.Topic.ToLowerInline();
		if (Command.Topic == TEXT("fps"))
		{
			Command.Topic = TEXT("framerate");
		}
		return Command;
	}
	return {};
}

static FString HelpEntryLine(const FAcNativeHelpEntry& Entry)
{
	return FString::Printf(TEXT("%s - %s"), Entry.Usage, Entry.Description);
}

/** The verb an entry documents: "@tell <name>, <text>" is "tell". */
static FStringView HelpEntryVerb(const FAcNativeHelpEntry& Entry)
{
	FStringView Usage(Entry.Usage + 1);
	int32 Space = INDEX_NONE;
	return Usage.FindChar(TEXT(' '), Space) ? Usage.Left(Space) : Usage;
}

static bool IsHelpEntryOffered(const FAcNativeHelpEntry& Entry, const AcCore::FClientRuleProfile& Rules)
{
	return Rules.MissingFeatures == 0 || Rules.Supports(AcFindNativeCommandFeature(Entry.Example));
}

static TArray<FAcNativeGameplayText> AnswerHelp(const FString& Topic, const AcCore::FClientRuleProfile& Rules)
{
	TArray<FAcNativeGameplayText> Lines;
	FString Body;
	if (Topic.IsEmpty())
	{
		Body = TEXT("Available help:");
		for (const FAcNativeHelpTopic& Entry : HelpTopics)
		{
			if (Algo::AnyOf(HelpEntries, [&Entry, &Rules](const FAcNativeHelpEntry& Command)
				{ return FStringView(Command.Topic) == Entry.Name && IsHelpEntryOffered(Command, Rules); }))
			{
				Body += FString::Printf(TEXT("\n@help %s - %s"), Entry.Name, Entry.Description);
			}
		}
		Body += TEXT("\n@help commands - Lists all commands.");
	}
	else
	{
		const bool bAll = Topic == TEXT("commands");
		const bool bGroup = Algo::AnyOf(HelpTopics, [&Topic](const FAcNativeHelpTopic& Entry) { return Topic == Entry.Name; });
		for (const FAcNativeHelpEntry& Entry : HelpEntries)
		{
			if ((bAll || (bGroup ? Topic == Entry.Topic : HelpEntryVerb(Entry).Equals(Topic, ESearchCase::IgnoreCase))) &&
				IsHelpEntryOffered(Entry, Rules))
			{
				Body += TEXT("\n") + HelpEntryLine(Entry);
			}
		}
		if (Body.IsEmpty())
		{
			Lines.Add(LocalLine(TEXT("Unknown command"), 0x1A));
			return Lines;
		}
		Body = TEXT("For more information, type @help <command>.") + Body;
	}
	Lines.Add(LocalLine(TEXT("\nNote: You may substitute a forward slash (/) for the at symbol (@).")));
	Lines.Add(LocalLine(MoveTemp(Body)));
	return Lines;
}

/**
 * gmFriendsUI::RecvNotice_ChatCommand_DisplayFriends (0x48DA40) over the panel's list, which keeps online friends
 * first and each group in wcscmp order (FindSortedInsertPosition, 0x48D650). A line per friend, all at type 0.
 */
static TArray<FAcNativeGameplayText> AnswerFriends(const std::vector<AcCore::FFriendData>& Friends, bool bOnlineOnly)
{
	TArray<FAcNativeGameplayText> Lines;
	if (Friends.empty())
	{
		Lines.Add(LocalLine(TEXT("Your friends list is empty!")));
		return Lines;
	}
	struct FRow
	{
		FString Name;
		bool bOnline = false;
	};
	TArray<FRow> Rows;
	for (const AcCore::FFriendData& Friend : Friends)
	{
		Rows.Add({AcDecodeNativeWireText(Friend.Name), Friend.Online != 0});
	}
	Algo::StableSort(Rows, [](const FRow& Left, const FRow& Right)
	{
		return Left.bOnline != Right.bOnline ? Left.bOnline : Left.Name.Compare(Right.Name, ESearchCase::CaseSensitive) < 0;
	});
	Lines.Add(LocalLine(TEXT("Your friends:")));
	int32 Shown = 0;
	for (const FRow& Row : Rows)
	{
		if (Row.bOnline || !bOnlineOnly)
		{
			Lines.Add(LocalLine(FString::Printf(TEXT("  %s%s"), *Row.Name, Row.bOnline ? TEXT(" (Online)") : TEXT(""))));
			++Shown;
		}
	}
	if (Shown == 0)
	{
		Lines.Add(LocalLine(TEXT("  You have no friends that are online.")));
	}
	return Lines;
}

TArray<FAcNativeGameplayText> AcAnswerNativeLocalCommand(const FAcNativeLocalCommand& Command, const FAcNativeLocalContext& Context)
{
	TArray<FAcNativeGameplayText> Lines;
	switch (Command.Kind)
	{
	case EAcNativeLocalCommand::FrameRate:
		if (Command.bHasArguments)
		{
			Lines.Add(LocalLine(TEXT("Unexpected arguments to @framerate"), 0x1A));
		}
		break; // The worker publishes a presentation request for a valid toggle.
	case EAcNativeLocalCommand::DecalRestart:
		break; // The lobby restarts the host and says so.
	case EAcNativeLocalCommand::Version:
		if (Command.bHasArguments)
		{
			Lines.Add(LocalLine(TEXT("Unexpected arguments to @version"), 0x1A));
			break;
		}
		if (Context.bUsingTurbineChat)
		{
			Lines.Add(LocalLine(TEXT("Using Turbine Chat.")));
		}
		Lines.Add(LocalLine(FString::Printf(TEXT("Client version Mattekar %s"),
			Context.ClientVersion.IsEmpty() ? TEXT("development build") : *Context.ClientVersion)));
		break;
	case EAcNativeLocalCommand::Emotes:
	{
		const std::vector<std::string> Aliases = Context.Poses ? Context.Poses->UsableAliases() : std::vector<std::string>{};
		if (Aliases.empty())
		{
			Lines.Add(LocalLine(TEXT("No emotes are available: the game's pose list could not be read.")));
			break;
		}
		FString List;
		for (const std::string& Alias : Aliases)
		{
			List += (List.IsEmpty() ? TEXT("") : TEXT("; ")) + AcDecodeNativeWireText(Alias);
		}
		Lines.Add(LocalLine(TEXT("Standard Emotes:\nNote: These commands should be bound on either side by asterisks. ")
			TEXT("(Example: *wave*)\n") + List));
		break;
	}
	case EAcNativeLocalCommand::Help:
		return AnswerHelp(Command.Topic, Context.Rules ? *Context.Rules : AcCore::RetailClientRules);
	case EAcNativeLocalCommand::Notice:
		Lines.Add(LocalLine(Command.Topic, Command.ChatType));
		break;
	case EAcNativeLocalCommand::Friends:
		Lines = AnswerFriends(Context.Friends ? *Context.Friends : std::vector<AcCore::FFriendData>{}, Command.bOnlineOnly);
		break;
	case EAcNativeLocalCommand::Corpse:
	{
		double EastWest = 0.0;
		double NorthSouth = 0.0;
		if (!AcCore::FindLandCellCoordinates(Context.LastOutdoorDeathCell, EastWest, NorthSouth))
		{
			Lines.Add(LocalLine(TEXT("We're sorry, but we have no record of your last outside corpse location.")));
			break;
		}
		const TCHAR* NorthSouthSuffix = NorthSouth > 0.0 ? TEXT("N") : NorthSouth < 0.0 ? TEXT("S") : TEXT("");
		const TCHAR* EastWestSuffix = EastWest > 0.0 ? TEXT("E") : EastWest < 0.0 ? TEXT("W") : TEXT("");
		Lines.Add(LocalLine(FString::Printf(TEXT("The last time you died outside, your corpse was located at (%.1f%s, %.1f%s)."),
			FMath::Abs(NorthSouth), NorthSouthSuffix, FMath::Abs(EastWest), EastWestSuffix)));
		break;
	}
	case EAcNativeLocalCommand::Endurance:
		Lines.Add(LocalLine(TEXT("Higher Endurance increases your maximum health and stamina.\n")
			TEXT("Base Endurance and Strength help you recover health faster, with Endurance contributing more.\n")
			TEXT("Base Endurance can lower the stamina cost of attacks. With the matching Melee Defense or Missile ")
			TEXT("Defense skill trained or specialized, it can also save stamina when you evade an attack.\n")
			TEXT("Base Endurance and Strength help resist Harm, drains to health, stamina or mana, and physical ")
			TEXT("and elemental damage. Stronger Life protections can replace natural resistance to the same damage type.\n")
			TEXT("Your server determines the exact bonuses and how they interact with spells.")));
		break;
	}
	return Lines;
}

static bool IsPlainVersionPart(const FString& Value, int32 MaxLength, bool bDigits)
{
	if (Value.IsEmpty() || Value.Len() > MaxLength)
	{
		return false;
	}
	for (const TCHAR Character : Value)
	{
		const bool bAllowed = bDigits ? (FChar::IsDigit(Character) || Character == TEXT('.'))
			: (Character >= TEXT('a') && Character <= TEXT('z'));
		if (!bAllowed)
		{
			return false;
		}
	}
	return true;
}

FString AcNativeClientVersion()
{
	// The same arguments and checks as the game's crash-report tag (ue/Source/Mattekar/Mattekar.cpp).
	FString Release;
	FString Channel;
	if (!FParse::Value(FCommandLine::Get(), TEXT("MattekarRelease="), Release) || !IsPlainVersionPart(Release, 32, true))
	{
		return FString();
	}
	const bool bChannel = FParse::Value(FCommandLine::Get(), TEXT("MattekarChannel="), Channel) &&
		IsPlainVersionPart(Channel, 16, false);
	return bChannel ? FString::Printf(TEXT("%s (%s)"), *Release, *Channel) : Release;
}

TArray<FString> AcNativeHelpExamples()
{
	TArray<FString> Examples;
	for (const FAcNativeHelpEntry& Entry : HelpEntries)
	{
		Examples.Add(Entry.Example);
	}
	return Examples;
}
