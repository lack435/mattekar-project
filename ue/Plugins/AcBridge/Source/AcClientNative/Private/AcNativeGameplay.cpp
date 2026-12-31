#include "AcNativeGameplay.h"
#include "AcNativeChatRooms.h"
#include "AcNativeSession.h"
#include "AcNativeWireText.h"

#include "AcCore/AcCommunicationEvents.h"
#include "AcCore/AcHousingActions.h"
#include "Algo/AnyOf.h"
#include "Containers/StringConv.h"
#include "Containers/StringView.h"
#include "HAL/PlatformTime.h"
#include "Internationalization/Text.h"
#include <string_view>

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

static EAcNativeChatRoom FindNativeRoomVerb(FStringView Verb)
{
	struct FRoomVerb
	{
		const TCHAR* Name;
		EAcNativeChatRoom Room;
	};
	static constexpr FRoomVerb Verbs[] = {
		{TEXT("a"), EAcNativeChatRoom::Allegiance},
		{TEXT("guild"), EAcNativeChatRoom::Allegiance},
		{TEXT("gu"), EAcNativeChatRoom::Allegiance},
		{TEXT("general"), EAcNativeChatRoom::General},
		{TEXT("cg"), EAcNativeChatRoom::General},
		{TEXT("trade"), EAcNativeChatRoom::Trade},
		{TEXT("ct"), EAcNativeChatRoom::Trade},
		{TEXT("lfg"), EAcNativeChatRoom::LookingForGroup},
		{TEXT("clfg"), EAcNativeChatRoom::LookingForGroup},
		{TEXT("roleplay"), EAcNativeChatRoom::Roleplay},
		{TEXT("crp"), EAcNativeChatRoom::Roleplay},
		{TEXT("society"), EAcNativeChatRoom::Society},
		{TEXT("soc"), EAcNativeChatRoom::Society},
		{TEXT("olthoi"), EAcNativeChatRoom::Olthoi},
		{TEXT("o"), EAcNativeChatRoom::Olthoi},
	};
	for (const FRoomVerb& Route : Verbs)
	{
		if (Verb.Equals(Route.Name, ESearchCase::IgnoreCase))
		{
			return Route.Room;
		}
	}
	return EAcNativeChatRoom::None;
}

TOptional<FAcNativeRoomOption> AcParseNativeRoomOption(const FString& Command)
{
	const FString Line = Command.TrimStartAndEnd();
	int32 Space = INDEX_NONE;
	if (Line.IsEmpty() || (Line[0] != TEXT('/') && Line[0] != TEXT('@')) || !Line.FindChar(TEXT(' '), Space))
	{
		return {};
	}
	const FStringView Verb(*Line + 1, Space - 1);
	const bool bListen = Verb.Equals(TEXT("join"), ESearchCase::IgnoreCase);
	if (!bListen && !Verb.Equals(TEXT("leave"), ESearchCase::IgnoreCase))
	{
		return {};
	}
	const FString Name = Line.Mid(Space + 1).TrimStartAndEnd();
	const EAcNativeChatRoom Room = AcFindNativeRoomByName(Name);
	if (Room == EAcNativeChatRoom::None)
	{
		return {};
	}
	return FAcNativeRoomOption{Room, bListen};
}

EAcNativeChatRoom AcFindNativeRoomByName(FStringView Name)
{
	return Name.Equals(TEXT("allegiance"), ESearchCase::IgnoreCase)
		? EAcNativeChatRoom::Allegiance : FindNativeRoomVerb(Name);
}

static EAcNativeGroupChatChannel FindGroupChannel(FStringView Verb)
{
	using Channel = EAcNativeGroupChatChannel;
	struct FGroupVerb
	{
		const TCHAR* Name;
		Channel Value;
	};
	static constexpr FGroupVerb Verbs[] = {
		{TEXT("fellowship"), Channel::Fellowship}, {TEXT("fellows"), Channel::Fellowship},
		{TEXT("fellow"), Channel::Fellowship}, {TEXT("f"), Channel::Fellowship},
		{TEXT("group"), Channel::Fellowship}, {TEXT("g"), Channel::Fellowship},
		{TEXT("party"), Channel::Fellowship},
		{TEXT("patron"), Channel::Patron}, {TEXT("p"), Channel::Patron},
		{TEXT("monarch"), Channel::Monarch}, {TEXT("m"), Channel::Monarch},
		{TEXT("co-vassals"), Channel::CoVassals}, {TEXT("covassals"), Channel::CoVassals},
		{TEXT("covassal"), Channel::CoVassals}, {TEXT("c"), Channel::CoVassals},
		{TEXT("vassals"), Channel::Vassals}, {TEXT("vassal"), Channel::Vassals}, {TEXT("v"), Channel::Vassals},
	};
	for (const FGroupVerb& Route : Verbs)
	{
		if (Verb.Equals(Route.Name, ESearchCase::IgnoreCase))
		{
			return Route.Value;
		}
	}
	return Channel::None;
}

static uint32 FindLegacyDirectoryChannel(FStringView Name)
{
	const EAcNativeGroupChatChannel Group = FindGroupChannel(Name);
	if (Group != EAcNativeGroupChatChannel::None)
	{
		return static_cast<uint32>(Group);
	}
	struct FChannelAlias
	{
		const TCHAR* Name;
		uint32 Id;
	};
	static constexpr FChannelAlias Aliases[] = {
		{TEXT("allegiance"), 0x02000000}, {TEXT("a"), 0x02000000}, {TEXT("ab"), 0x02000000},
		{TEXT("av"), 0x8}, {TEXT("av1"), 0x8}, {TEXT("advocate"), 0x8}, {TEXT("advocate1"), 0x8},
		{TEXT("av2"), 0x10}, {TEXT("advocate2"), 0x10},
		{TEXT("av3"), 0x20}, {TEXT("advocate3"), 0x20},
		{TEXT("abuse"), 0x1}, {TEXT("ad"), 0x2}, {TEXT("admin"), 0x2}, {TEXT("au"), 0x4}, {TEXT("audit"), 0x4},
		{TEXT("help"), 0x400}, {TEXT("sent"), 0x200}, {TEXT("sentinel"), 0x200},
		{TEXT("celestialhand"), 0x08000000}, {TEXT("celhan"), 0x08000000},
		{TEXT("eldrytchweb"), 0x10000000}, {TEXT("eldweb"), 0x10000000},
		{TEXT("radiantblood"), 0x20000000}, {TEXT("radblo"), 0x20000000},
		{TEXT("olthoi"), 0x40000000}, {TEXT("ol"), 0x40000000},
	};
	for (const FChannelAlias& Alias : Aliases)
	{
		if (Name.Equals(Alias.Name, ESearchCase::IgnoreCase))
		{
			return Alias.Id;
		}
	}
	return 0;
}

static bool HasRetailCommandHandler(FStringView Verb)
{
	// Retail InitializeCommands and StartupTurbineChatSystem register these handlers.
	// Help-only records such as "commands" have no handler and fall through to Talk.
	static constexpr const TCHAR* HandledVerbs[] = {
		TEXT("?"), TEXT("help"), TEXT("allegiance"), TEXT("all"), TEXT("ab"), TEXT("alh"), TEXT("ah"),
		TEXT("motd"), TEXT("speaker"),
		TEXT("join"), TEXT("leave"), TEXT("chat"), TEXT("notell"),
		TEXT("corpse"), TEXT("cor"), TEXT("die"),
		TEXT("emotes"), TEXT("loadfile"), TEXT("friends"), TEXT("friends_add"), TEXT("friends_remove"),
		TEXT("house"), TEXT("hou"), TEXT("hslist"), TEXT("hor"), TEXT("hr"), TEXT("hom"), TEXT("hoa"),
		TEXT("squelch"), TEXT("unsquelch"), TEXT("messagetypes"), TEXT("message_types"), TEXT("msgtypes"), TEXT("msg_types"),
		TEXT("age"), TEXT("birth"), TEXT("day"), TEXT("endurance"), TEXT("loc"),
		TEXT("render"), TEXT("version"), TEXT("saveui"), TEXT("loadui"), TEXT("saveautoui"),
		TEXT("loadautoui"), TEXT("lockui"), TEXT("clear"), TEXT("filter"), TEXT("unfilter"), TEXT("log"), TEXT("title"),
	};
	const auto Matches = [Verb](const TCHAR* Name) { return Verb.Equals(Name, ESearchCase::IgnoreCase); };
	return Algo::AnyOf(HandledVerbs, Matches);
}

/** Retail's DoChannelCommand (#5915): a legacy channel name with no handler of its own broadcasts its text there. */
static uint32 FindLegacyBroadcastChannel(FStringView Verb)
{
	constexpr uint32 HelpChannel = 0x400;
	const uint32 Channel = FindLegacyDirectoryChannel(Verb);
	return Channel == HelpChannel ? 0 : Channel;
}

/** Retail's JoinArgs: a command's words rejoined with single spaces. */
static FString JoinCommandWords(const FString& Arguments)
{
	TArray<FString> Words;
	Arguments.ParseIntoArray(Words, TEXT(" "), true);
	return FString::Join(Words, TEXT(" "));
}

static TOptional<AcCore::ETravelRecall> FindTravelRecallVerb(FStringView Verb)
{
	const auto Matches = [Verb](const TCHAR* Alias) { return Verb.Equals(Alias, ESearchCase::IgnoreCase); };
	if (Matches(TEXT("lifestone")) || Matches(TEXT("lif")) || Matches(TEXT("ls")))
	{
		return AcCore::ETravelRecall::Lifestone;
	}
	if (Matches(TEXT("marketplace")) || Matches(TEXT("mar")) || Matches(TEXT("mp")))
	{
		return AcCore::ETravelRecall::Marketplace;
	}
	return {};
}

static TOptional<AcCore::EPlayerKillerAction> FindPlayerKillerVerb(FStringView Verb)
{
	using AcCore::EPlayerKillerAction;
	if (Verb.Equals(TEXT("pklite"), ESearchCase::IgnoreCase) || Verb.Equals(TEXT("pkl"), ESearchCase::IgnoreCase))
	{
		return EPlayerKillerAction::EnterLite;
	}
	if (Verb.Equals(TEXT("pklarena"), ESearchCase::IgnoreCase) || Verb.Equals(TEXT("pla"), ESearchCase::IgnoreCase))
	{
		return EPlayerKillerAction::TravelToLiteArena;
	}
	if (Verb.Equals(TEXT("pkarena"), ESearchCase::IgnoreCase) || Verb.Equals(TEXT("pka"), ESearchCase::IgnoreCase))
	{
		return EPlayerKillerAction::TravelToArena;
	}
	return {};
}

static bool IsTextEmoteVerb(FStringView Verb)
{
	return Verb.Equals(TEXT("emote"), ESearchCase::IgnoreCase) || Verb.Equals(TEXT("em"), ESearchCase::IgnoreCase) ||
		Verb.Equals(TEXT("e"), ESearchCase::IgnoreCase) || Verb.Equals(TEXT("me"), ESearchCase::IgnoreCase);
}

static TOptional<AcCore::EAvailableHouseType> FindAvailableHouseType(FStringView Name)
{
	using AcCore::EAvailableHouseType;
	if (Name.Equals(TEXT("cottage"), ESearchCase::IgnoreCase))
	{
		return EAvailableHouseType::Cottage;
	}
	if (Name.Equals(TEXT("villa"), ESearchCase::IgnoreCase))
	{
		return EAvailableHouseType::Villa;
	}
	if (Name.Equals(TEXT("mansion"), ESearchCase::IgnoreCase))
	{
		return EAvailableHouseType::Mansion;
	}
	if (Name.Equals(TEXT("apartment"), ESearchCase::IgnoreCase))
	{
		return EAvailableHouseType::Apartment;
	}
	return {};
}

static bool ParseHouseChatCommand(FStringView Verb, FStringView Arguments, FAcNativeChatCommand& Out)
{
	const bool bHouseList = Verb.Equals(TEXT("hslist"), ESearchCase::IgnoreCase);
	const bool bRecallAlias = Verb.Equals(TEXT("hor"), ESearchCase::IgnoreCase) ||
		Verb.Equals(TEXT("hr"), ESearchCase::IgnoreCase);
	// Retail registers /hom and /hoa to DoMansionRecall (0x571280), as /hor and /hr reach DoHouseRecall.
	const bool bMansionAlias = Verb.Equals(TEXT("hom"), ESearchCase::IgnoreCase) ||
		Verb.Equals(TEXT("hoa"), ESearchCase::IgnoreCase);
	const bool bHouseVerb = Verb.Equals(TEXT("house"), ESearchCase::IgnoreCase) ||
		Verb.Equals(TEXT("hou"), ESearchCase::IgnoreCase);
	if (!bHouseList && !bRecallAlias && !bMansionAlias && !bHouseVerb)
	{
		return false;
	}
	TArray<FString> Words;
	FString(Arguments).ParseIntoArray(Words, TEXT(" "), true);
	const FStringView Subcommand = Words.IsEmpty() ? FStringView{} : FStringView(Words[0]);
	const auto IsSubcommand = [bHouseVerb, Subcommand](std::initializer_list<const TCHAR*> Names)
	{
		return bHouseVerb && Algo::AnyOf(Names, [Subcommand](const TCHAR* Name)
			{ return Subcommand.Equals(Name, ESearchCase::IgnoreCase); });
	};
	const bool bHouseRecall = bRecallAlias || IsSubcommand({TEXT("recall"), TEXT("re")});
	const bool bMansionRecall = bMansionAlias || IsSubcommand({TEXT("mansion_recall"), TEXT("alleg_recall"), TEXT("ma")});
	if (bHouseRecall || bMansionRecall)
	{
		// Both recall handlers send their header-only action, or refuse any word after the command with the
		// House help pointer and send nothing.
		Out.House.Emplace();
		if (Words.Num() > (bHouseVerb ? 1 : 0))
		{
			Out.House->Notice = AcCore::EHouseCommandNotice::Usage;
		}
		else
		{
			Out.House->Type = bHouseRecall ? AcCore::EHousingActionType::RecallHouse
				: AcCore::EHousingActionType::RecallMansion;
		}
		return true;
	}
	if (bHouseList || Subcommand.Equals(TEXT("available"), ESearchCase::IgnoreCase))
	{
		const int32 TypeIndex = bHouseList ? 0 : 1;
		if (Words.IsValidIndex(TypeIndex))
		{
			Out.AvailableHouseType = FindAvailableHouseType(Words[TypeIndex]);
		}
		if (!Out.AvailableHouseType.IsSet())
		{
			Out.Usage = EAcNativeChatUsage::HouseList;
		}
		return true;
	}
	const bool bStorage = Subcommand.Equals(TEXT("storage"), ESearchCase::IgnoreCase);
	if (bStorage || Subcommand.Equals(TEXT("guest"), ESearchCase::IgnoreCase))
	{
		Words.RemoveAt(0);
		const std::string Command = AcEncodeNativeWireText(FString::Join(Words, TEXT(" ")));
		Out.House = bStorage ? AcCore::ParseHouseStorageCommand(Command) : AcCore::ParseHouseGuestCommand(Command);
		return true;
	}
	const bool bOpen = Subcommand.Equals(TEXT("open"), ESearchCase::IgnoreCase);
	if (bOpen || Subcommand.Equals(TEXT("close"), ESearchCase::IgnoreCase))
	{
		Out.House.Emplace();
		Out.House->Type = AcCore::EHousingActionType::SetOpenHouseStatus;
		Out.House->Value = bOpen ? 1 : 0;
		return true;
	}
	if (Subcommand.Equals(TEXT("hooks"), ESearchCase::IgnoreCase))
	{
		Out.House.Emplace();
		if (Words.IsValidIndex(1) && (Words[1].Equals(TEXT("on"), ESearchCase::IgnoreCase) ||
			Words[1].Equals(TEXT("off"), ESearchCase::IgnoreCase)))
		{
			Out.House->Type = AcCore::EHousingActionType::SetHooksVisible;
			Out.House->Value = Words[1].Equals(TEXT("on"), ESearchCase::IgnoreCase) ? 1 : 0;
		}
		else
		{
			Out.House->Notice = AcCore::EHouseCommandNotice::Usage;
		}
		return true;
	}
	if (IsSubcommand({TEXT("boot_all"), TEXT("remove_all")}))
	{
		// DoHouse sends Boot Everyone for either word and ignores any after it (#8173).
		Out.House.Emplace();
		Out.House->Type = AcCore::EHousingActionType::BootAll;
		return true;
	}
	// DoHouse sends "remove" to DoHouseBoot too.
	if (IsSubcommand({TEXT("boot"), TEXT("remove")}))
	{
		Out.House.Emplace();
		Words.RemoveAt(0);
		const FString Name = FString::Join(Words, TEXT(" "));
		if (Name.IsEmpty())
		{
			Out.House->Notice = AcCore::EHouseCommandNotice::Usage;
		}
		else if (Name.Equals(TEXT("-all"), ESearchCase::IgnoreCase))
		{
			Out.House->Type = AcCore::EHousingActionType::BootAll;
		}
		else
		{
			Out.House->Type = AcCore::EHousingActionType::BootGuest;
			Out.House->Name = AcEncodeNativeWireText(Name);
		}
		return true;
	}
	// Abandonment opens its two questions through AcParseNativeClientQuestion, before this parser.
	// Only bare /house and unknown subcommands take the stock local usage path here.
	if (IsSubcommand({TEXT("abandon")}))
	{
		return false;
	}
	Out.House.Emplace();
	Out.House->Notice = AcCore::EHouseCommandNotice::Usage;
	return true;
}

static void ParseTextEmote(const FString& Arguments, FAcNativeChatCommand& Out)
{
	Out.Text = JoinCommandWords(Arguments);
	Out.Emote = EAcNativeEmote::Text;
}

static FAcNativeCorpsePermissionCommand ParseCorpsePermission(bool bPermit, const FString& Arguments)
{
	using AcCore::ECorpsePermissionAction;
	TArray<FString> Words;
	Arguments.ParseIntoArray(Words, TEXT(" "), true);
	const FStringView Subcommand = Words.IsEmpty() ? FStringView{} : FStringView(Words[0]);
	const bool bRemove = Subcommand.Equals(TEXT("remove"), ESearchCase::IgnoreCase);
	if (bPermit)
	{
		if (!bRemove && !Subcommand.Equals(TEXT("add"), ESearchCase::IgnoreCase))
		{
			return {TEXT("Please specify a valid permit command."), {}};
		}
	}
	else if (!bRemove)
	{
		if (Subcommand.Equals(TEXT("clear"), ESearchCase::IgnoreCase))
		{
			return {ECorpsePermissionAction::ClearConsent, {}};
		}
		if (Subcommand.Equals(TEXT("who"), ESearchCase::IgnoreCase))
		{
			return {ECorpsePermissionAction::DisplayConsent, {}};
		}
		const bool bOn = Subcommand.Equals(TEXT("on"), ESearchCase::IgnoreCase);
		if (bOn || Subcommand.Equals(TEXT("off"), ESearchCase::IgnoreCase))
		{
			return {AcCore::FPlayerOptionChange{AcCore::AcceptCorpseLootPermissionsOptionId, bOn ? 1 : 0}, {}};
		}
		return {TEXT("Please specify a valid consent command."), {}};
	}

	// Retail rejoins the name words with single spaces and strips leading '+'.
	Words.RemoveAt(0);
	const FString Name = FString::Join(Words, TEXT(" "));
	int32 NameStart = 0;
	while (NameStart < Name.Len() && Name[NameStart] == TEXT('+'))
	{
		++NameStart;
	}
	if (NameStart == Name.Len())
	{
		return {bPermit ? TEXT("Please specify a person for the permit command.")
			: TEXT("Please specify a person to remove from your consent list."), {}};
	}
	const ECorpsePermissionAction Action = !bPermit ? ECorpsePermissionAction::RemoveConsent
		: bRemove ? ECorpsePermissionAction::RevokePermit : ECorpsePermissionAction::GrantPermit;
	return {Action, Name.Mid(NameStart)};
}

/** DoCommand's lookup key: the word after the prefix without trailing commas, and where its arguments start. */
static FStringView FindCommandVerb(const FString& Line, int32& OutArgumentStart)
{
	if (!Line.FindChar(TEXT(' '), OutArgumentStart))
	{
		OutArgumentStart = Line.Len();
	}
	int32 VerbEnd = OutArgumentStart;
	while (VerbEnd > 1 && Line[VerbEnd - 1] == TEXT(','))
	{
		--VerbEnd;
	}
	return FStringView(*Line + 1, VerbEnd - 1);
}

TOptional<EAcNativeClientQuestionAction> AcParseNativeClientQuestion(const FString& Command)
{
	const FString Line = Command.TrimStartAndEnd();
	if (Line.Len() < 2 || (Line[0] != TEXT('/') && Line[0] != TEXT('@')))
	{
		return {};
	}
	int32 ArgumentStart = 0;
	const FStringView Verb = FindCommandVerb(Line, ArgumentStart);
	TArray<FString> Words;
	Line.Mid(ArgumentStart).ParseIntoArray(Words, TEXT(" "), true);
	// DoDie (0x580D60) asks only without arguments; DoHouse asks for "abandon" whatever follows it.
	if (Verb.Equals(TEXT("die"), ESearchCase::IgnoreCase) && Words.IsEmpty())
	{
		return EAcNativeClientQuestionAction::Suicide;
	}
	if ((Verb.Equals(TEXT("house"), ESearchCase::IgnoreCase) || Verb.Equals(TEXT("hou"), ESearchCase::IgnoreCase)) &&
		!Words.IsEmpty() && Words[0].Equals(TEXT("abandon"), ESearchCase::IgnoreCase))
	{
		return EAcNativeClientQuestionAction::AbandonHouse;
	}
	return {};
}

/**
 * Retail's fixed replies to a wrong use of a command whose right use another route sends (#8173), the friends
 * list, and pointers for the retail UI layout and render commands. Also /allegiance broadcast, which retail sends
 * as /ab. False when the line is none of these.
 */
static bool ParseRetailCommandReply(FStringView Verb, const FString& Arguments, FAcNativeChatCommand& Out)
{
	TArray<FString> Words;
	Arguments.ParseIntoArray(Words, TEXT(" "), true);
	const auto Is = [Verb](const TCHAR* Name) { return Verb.Equals(Name, ESearchCase::IgnoreCase); };
	const auto Notice = [&Out](const TCHAR* Text)
	{
		Out.Local = AcNativeLocalNotice(Text, 0x1A);
		return true;
	};
	if ((Is(TEXT("allegiance")) || Is(TEXT("all"))) && !Words.IsEmpty() &&
		(Words[0].Equals(TEXT("broadcast"), ESearchCase::IgnoreCase) || Words[0].Equals(TEXT("br"), ESearchCase::IgnoreCase)))
	{
		// DoAllegianceBroadcast: the remaining words on the legacy allegiance channel; none is an invalid command.
		Words.RemoveAt(0);
		Out.Text = FString::Join(Words, TEXT(" "));
		if (Out.Text.IsEmpty())
		{
			Out.Usage = EAcNativeChatUsage::InvalidRoom;
		}
		else
		{
			Out.GroupChannel = EAcNativeGroupChatChannel::AllegianceBroadcast;
		}
		return true;
	}
	if ((Is(TEXT("ah")) || Is(TEXT("alh"))) && !Words.IsEmpty())
	{
		return Notice(TEXT("This command takes no arguments!")); // DoAllegianceHometown (0x56FCE0).
	}
	if (Is(TEXT("die")) && !Words.IsEmpty())
	{
		return Notice(TEXT("Please see @help die for more information on how to use this command."));
	}
	// The social parser sends every /friends form with a name; DoFriends (0x57C9D0) answers the rest.
	const bool bFriendsAdd = Is(TEXT("friends_add"));
	const bool bFriendsRemove = Is(TEXT("friends_remove"));
	if (bFriendsAdd || bFriendsRemove || Is(TEXT("friends")))
	{
		const FString Subcommand = bFriendsAdd ? FString(TEXT("add")) : bFriendsRemove ? FString(TEXT("remove"))
			: Words.IsEmpty() ? FString() : Words[0];
		if (Subcommand.Equals(TEXT("add"), ESearchCase::IgnoreCase))
		{
			return Notice(TEXT("You must specify the name of the friend you wish to add."));
		}
		if (Subcommand.Equals(TEXT("remove"), ESearchCase::IgnoreCase))
		{
			return Notice(TEXT("You must specify the name of the friend you wish to remove."));
		}
		// The bare list and "online" print the panel's list. Retail sends "old" to the external UI control
		// (Proto_UI::SendFriendsCommand 0xF7CD), which native has none of, so it prints the whole list too.
		const bool bOnline = Subcommand.Equals(TEXT("online"), ESearchCase::IgnoreCase);
		if (Subcommand.IsEmpty() || bOnline || Subcommand.Equals(TEXT("old"), ESearchCase::IgnoreCase))
		{
			FAcNativeLocalCommand List;
			List.Kind = EAcNativeLocalCommand::Friends;
			List.bOnlineOnly = bOnline;
			Out.Local = MoveTemp(List);
			return true;
		}
		return Notice(TEXT("Invalid friends command specified."));
	}
	// Retail's UI layout files and its render options drive the retail client's own UI and renderer. Mattekar's
	// HUD keeps its layout per character and draws the world itself, so these point at the settings that do
	// the same. The chat window turns @lockui into Edit HUD before the line gets here.
	const auto Pointer = [&Out](const TCHAR* Text)
	{
		Out.Local = AcNativeLocalNotice(Text, 0);
		return true;
	};
	if (Is(TEXT("saveui")) || Is(TEXT("saveautoui")))
	{
		return Pointer(TEXT("Mattekar saves each character's HUD layout as you change it. To share it with your other ")
			TEXT("characters, use Save as Account Default in Settings > Interface > HUD Layout."));
	}
	if (Is(TEXT("loadui")) || Is(TEXT("loadautoui")))
	{
		return Pointer(TEXT("Mattekar keeps one HUD layout for each character. To change it, use Copy Layout From, ")
			TEXT("Revert to Account Default or Reset HUD Layout in Settings > Interface > HUD Layout."));
	}
	if (Is(TEXT("lockui")))
	{
		return Pointer(TEXT("The HUD stays locked except in Edit HUD. Open Edit HUD from Settings > Interface > HUD Layout."));
	}
	if (Is(TEXT("render")))
	{
		return Pointer(TEXT("Mattekar draws the world with its own renderer, so @render changes nothing. Set how far the ")
			TEXT("world draws with Land Distance in Settings > Graphics."));
	}
	return false;
}

EAcNativeGameplayResult AcParseNativeChatCommand(const FString& Command, FAcNativeChatCommand& Out)
{
	Out = {};
	FString Line = Command.TrimStartAndEnd();
	if (Line.IsEmpty() || Line.Len() >= AC_CHAT_COMMAND_MAX)
	{
		return EAcNativeGameplayResult::InvalidText;
	}
	if (!AcIsNativeTypedText(Line))
	{
		return EAcNativeGameplayResult::InvalidText;
	}
	if (Line[0] == TEXT(':') || Line[0] == TEXT(';'))
	{
		ParseTextEmote(Line.Mid(1), Out);
		return EAcNativeGameplayResult::Queued;
	}
	if (Line[0] != TEXT('/') && Line[0] != TEXT('@'))
	{
		Out.Text = MoveTemp(Line);
		Out.bAllowChatPose = true;
		return EAcNativeGameplayResult::Queued;
	}

	int32 ArgumentStart = 0;
	const FStringView Verb = FindCommandVerb(Line, ArgumentStart);
	if (Verb.Equals(TEXT("day"), ESearchCase::IgnoreCase))
	{
		Out.bToggleDaylight = true;
		return EAcNativeGameplayResult::Queued;
	}
	if (const TOptional<AcCore::EPlayerKillerAction> PlayerKiller = FindPlayerKillerVerb(Verb))
	{
		Out.PlayerKiller = FAcNativePlayerKillerCommand{*PlayerKiller, ArgumentStart < Line.Len()};
		return EAcNativeGameplayResult::Queued;
	}
	const bool bPermit = Verb.Equals(TEXT("permit"), ESearchCase::IgnoreCase);
	if (bPermit || Verb.Equals(TEXT("consent"), ESearchCase::IgnoreCase))
	{
		Out.CorpsePermission = ParseCorpsePermission(bPermit, Line.Mid(ArgumentStart));
		return EAcNativeGameplayResult::Queued;
	}
	if (Verb.Equals(TEXT("index"), ESearchCase::IgnoreCase))
	{
		Out.ChannelDirectory = EAcNativeChannelDirectory::Index;
		return EAcNativeGameplayResult::Queued;
	}
	// Retail's DoChannelList, DoChannelOn and DoChannelOff (#5899): one channel name, by the same alias lookup.
	const EAcNativeChannelDirectory ChannelVerb = Verb.Equals(TEXT("clist"), ESearchCase::IgnoreCase)
		? EAcNativeChannelDirectory::List
		: Verb.Equals(TEXT("on"), ESearchCase::IgnoreCase) ? EAcNativeChannelDirectory::Add
		: Verb.Equals(TEXT("off"), ESearchCase::IgnoreCase) ? EAcNativeChannelDirectory::Remove
		: EAcNativeChannelDirectory::None;
	if (ChannelVerb != EAcNativeChannelDirectory::None)
	{
		TArray<FString> Words;
		Line.Mid(ArgumentStart).ParseIntoArray(Words, TEXT(" "), true);
		if (Words.Num() != 1)
		{
			Out.ChannelDirectory = EAcNativeChannelDirectory::WrongArity;
			return EAcNativeGameplayResult::Queued;
		}
		Out.DirectoryChannelId = FindLegacyDirectoryChannel(Words[0]);
		Out.ChannelDirectory = Out.DirectoryChannelId != 0 ? ChannelVerb : EAcNativeChannelDirectory::UnknownName;
		return EAcNativeGameplayResult::Queued;
	}
	if (ParseHouseChatCommand(Verb, FStringView(*Line + ArgumentStart, Line.Len() - ArgumentStart), Out))
	{
		return EAcNativeGameplayResult::Queued;
	}
	if (Verb.Equals(TEXT("age"), ESearchCase::IgnoreCase) || Verb.Equals(TEXT("birth"), ESearchCase::IgnoreCase))
	{
		Out.TimeQuery = Verb.Equals(TEXT("age"), ESearchCase::IgnoreCase)
			? AcCore::ECharacterTimeQuery::Age : AcCore::ECharacterTimeQuery::Birth;
		return EAcNativeGameplayResult::Queued;
	}
	if (Verb.Equals(TEXT("loc"), ESearchCase::IgnoreCase))
	{
		Out.LocationReadout = ArgumentStart == Line.Len()
			? EAcNativeLocationReadout::Position : EAcNativeLocationReadout::UnexpectedArguments;
		return EAcNativeGameplayResult::Queued;
	}
	if (Verb.Equals(TEXT("fillcomps"), ESearchCase::IgnoreCase))
	{
		const FString Arguments = Line.Mid(ArgumentStart).TrimStartAndEnd();
		const FTCHARToUTF8 Encoded(*Arguments);
		const auto Restock = AcCore::ParseComponentRestockArguments({Encoded.Get(), static_cast<size_t>(Encoded.Length())});
		if (!Restock)
		{
			return EAcNativeGameplayResult::InvalidText;
		}
		Out.Restock = *Restock;
		return EAcNativeGameplayResult::Queued;
	}
	if (Verb.Equals(TEXT("afk"), ESearchCase::IgnoreCase))
	{
		// #5779: retail's @afk (on, off, msg) through the AFK GameActions.
		Out.Afk = AcCore::ParseAfkCommand(AcEncodeNativeWireText(Line.Mid(ArgumentStart)));
		return EAcNativeGameplayResult::Queued;
	}
	if (IsTextEmoteVerb(Verb))
	{
		ParseTextEmote(Line.Mid(ArgumentStart), Out);
		return EAcNativeGameplayResult::Queued;
	}
	Out.Recall = FindTravelRecallVerb(Verb);
	if (Out.Recall.IsSet())
	{
		if (!JoinCommandWords(Line.Mid(ArgumentStart)).IsEmpty())
		{
			// Retail (0x570A40, 0x570AB0) sends no recall with words after the command.
			Out.Local = AcNativeLocalNotice(FString::Printf(
				TEXT("Please see @help %s for more information on how to use this command."),
				*Out.Recall == AcCore::ETravelRecall::Lifestone ? TEXT("lifestone") : TEXT("marketplace")), 0x1A);
			Out.Recall.Reset();
		}
		return EAcNativeGameplayResult::Queued;
	}
	Out.GroupChannel = FindGroupChannel(Verb);
	if (Out.GroupChannel != EAcNativeGroupChatChannel::None)
	{
		// Retail's group verbs reach the same channel route, which rejoins the words.
		Out.Text = JoinCommandWords(Line.Mid(ArgumentStart));
		return EAcNativeGameplayResult::Queued;
	}
	if (((Verb.Equals(TEXT("join"), ESearchCase::IgnoreCase) || Verb.Equals(TEXT("leave"), ESearchCase::IgnoreCase)) &&
		!AcParseNativeRoomOption(Line)) ||
		(ArgumentStart == Line.Len() && Verb.Equals(TEXT("ab"), ESearchCase::IgnoreCase)))
	{
		Out.Usage = EAcNativeChatUsage::InvalidRoom;
		return EAcNativeGameplayResult::Queued;
	}
	Out.Room = FindNativeRoomVerb(Verb);
	if (Out.Room != EAcNativeChatRoom::None ||
		Verb.Equals(TEXT("say"), ESearchCase::IgnoreCase) || Verb.Equals(TEXT("s"), ESearchCase::IgnoreCase))
	{
		Out.Text = JoinCommandWords(Line.Mid(ArgumentStart));
		if (Out.Text.IsEmpty())
		{
			Out.Usage = Out.Room == EAcNativeChatRoom::None ? EAcNativeChatUsage::EmptySpeech : EAcNativeChatUsage::EmptyRoomSpeech;
			Out.Room = EAcNativeChatRoom::None;
			return EAcNativeGameplayResult::Queued;
		}
		Out.bAllowChatPose = Out.Room == EAcNativeChatRoom::None;
	}
	else if (Verb.Equals(TEXT("tell"), ESearchCase::IgnoreCase) || Verb.Equals(TEXT("t"), ESearchCase::IgnoreCase) ||
		Verb.Equals(TEXT("send"), ESearchCase::IgnoreCase) || Verb.Equals(TEXT("whisper"), ESearchCase::IgnoreCase) ||
		Verb.Equals(TEXT("w"), ESearchCase::IgnoreCase))
	{
		const bool bHasSeparator = Line.Mid(ArgumentStart).Split(TEXT(","), &Out.Recipient, &Out.Text);
		Out.Recipient.TrimStartAndEndInline();
		Out.Text.TrimStartAndEndInline();
		if (!bHasSeparator || Out.Recipient.IsEmpty())
		{
			Out.Usage = EAcNativeChatUsage::TellRecipient;
			return EAcNativeGameplayResult::Queued;
		}
	}
	else if (Verb.Equals(TEXT("reply"), ESearchCase::IgnoreCase) || Verb.Equals(TEXT("r"), ESearchCase::IgnoreCase) ||
		Verb.Equals(TEXT("rp"), ESearchCase::IgnoreCase))
	{
		Out.TellShortcut = EAcNativeTellShortcut::Reply;
		Out.Text = Line.Mid(ArgumentStart).TrimStartAndEnd();
		return EAcNativeGameplayResult::Queued;
	}
	else if (Verb.Equals(TEXT("retell"), ESearchCase::IgnoreCase) || Verb.Equals(TEXT("rt"), ESearchCase::IgnoreCase))
	{
		Out.TellShortcut = EAcNativeTellShortcut::Retell;
		Out.Text = Line.Mid(ArgumentStart).TrimStartAndEnd();
		return EAcNativeGameplayResult::Queued;
	}
	else if (Verb.Equals(TEXT("ab"), ESearchCase::IgnoreCase) && ArgumentStart < Line.Len())
	{
		// Retail's DoAllegianceBroadcast (#5990): the words, rejoined, on the legacy allegiance channel. Bare /ab
		// sends nothing.
		Out.GroupChannel = EAcNativeGroupChatChannel::AllegianceBroadcast;
		Out.Text = JoinCommandWords(Line.Mid(ArgumentStart));
		return EAcNativeGameplayResult::Queued;
	}
	else if (Verb.Equals(TEXT("loadfile"), ESearchCase::IgnoreCase))
	{
		// Retail's DoLoadFile (#5983): the words name the file; the chat domain reads it and runs each line.
		Out.LoadFile = JoinCommandWords(Line.Mid(ArgumentStart));
		return EAcNativeGameplayResult::Queued;
	}
	else if (Verb.Equals(TEXT("log"), ESearchCase::IgnoreCase))
	{
		// Retail's DoSetOutput (#5984): the chat domain opens, switches or closes the chat log.
		Out.ChatLog = ArgumentStart < Line.Len() ? Line.Mid(ArgumentStart + 1) : FString();
		return EAcNativeGameplayResult::Queued;
	}
	else if (TOptional<FAcNativeLocalCommand> Local = AcParseNativeLocalCommand(Verb, Line.Mid(ArgumentStart)))
	{
		Out.Local = MoveTemp(Local);
		return EAcNativeGameplayResult::Queued;
	}
	else if (ParseRetailCommandReply(Verb, Line.Mid(ArgumentStart), Out))
	{
		return EAcNativeGameplayResult::Queued;
	}
	else if (HasRetailCommandHandler(Verb))
	{
		return EAcNativeGameplayResult::Unsupported;
	}
	else if (const uint32 LegacyChannel = FindLegacyBroadcastChannel(Verb); LegacyChannel && ArgumentStart < Line.Len())
	{
		Out.GroupChannel = static_cast<EAcNativeGroupChatChannel>(LegacyChannel);
		Out.Text = JoinCommandWords(Line.Mid(ArgumentStart));
		return EAcNativeGameplayResult::Queued;
	}
	else
	{
		// OnChatCommand converts '/' to '@' before DoCommand's fallback to Talk.
		Line[0] = TEXT('@');
		Out.Text = MoveTemp(Line);
	}
	return Out.Text.IsEmpty() ? EAcNativeGameplayResult::InvalidText : EAcNativeGameplayResult::Queued;
}

/**
 * Retail's search for one marked pose (0x581E50): the first Open at or after Start and the next Close. A known pose is
 * taken out of the text. Returns where the next search starts: the text's end when there is no Open.
 */
static int32 TakeMarkedPose(const AcCore::FDatChatPoseTable& Table, FString& InOutText, int32 Start, TCHAR Open,
	TCHAR Close, TArray<FAcNativeChatPose>& OutPoses)
{
	const int32 OpenIndex = Start + FStringView(InOutText).RightChop(Start).Find(FStringView(&Open, 1));
	if (OpenIndex < Start)
	{
		return InOutText.Len();
	}
	const int32 NameStart = OpenIndex + 1;
	const int32 NameLength = FStringView(InOutText).RightChop(NameStart).Find(FStringView(&Close, 1));
	if (NameLength <= 0)
	{
		return NameStart;
	}
	FAcNativeChatPose Found;
	Found.Pose = Table.Find(AcEncodeNativeWireText(FStringView(*InOutText + NameStart, NameLength)), Found.MotionName);
	if (!Found.Pose)
	{
		return NameStart;
	}
	OutPoses.Add(Found);
	InOutText.RemoveAt(OpenIndex, NameLength + 2, EAllowShrinking::No);
	return OpenIndex;
}

TArray<FAcNativeChatPose> AcTakeNativeChatPoses(const AcCore::FDatChatPoseTable& Table, FString& InOutText)
{
	TArray<FAcNativeChatPose> Poses;
	// Retail (0x581F70) looks for one *pose* and one <pose> from the same place, then again after that <pose>.
	for (int32 Start = 0; Start < InOutText.Len();)
	{
		TakeMarkedPose(Table, InOutText, Start, TEXT('*'), TEXT('*'), Poses);
		Start = TakeMarkedPose(Table, InOutText, FMath::Min(Start, InOutText.Len()), TEXT('<'), TEXT('>'), Poses);
	}
	if (!Poses.IsEmpty())
	{
		InOutText.TrimStartAndEndInline();
	}
	return Poses;
}

void AcResolveNativeSelectedTell(FAcNativeChatCommand& InOutCommand, uint32 SelectedId, uint32 PlayerId,
	const FString& SelectedName)
{
	constexpr uint32 FirstPlayerId = 0x50000001u;
	constexpr uint32 LastPlayerId = 0x6FFFFFFFu;
	if (InOutCommand.Recipient.IsEmpty() || InOutCommand.RecipientId || !SelectedId || SelectedId == PlayerId ||
		(SelectedId >= FirstPlayerId && SelectedId <= LastPlayerId) || SelectedName.IsEmpty() ||
		!InOutCommand.Recipient.TrimStartAndEnd().Equals(SelectedName, ESearchCase::IgnoreCase))
	{
		return;
	}
	InOutCommand.RecipientId = SelectedId;
	InOutCommand.Recipient.Reset();
}

std::vector<uint8_t> AcEncodeNativeChatCommand(uint32 Sequence, const FAcNativeChatCommand& Command)
{
	if (Command.Usage != EAcNativeChatUsage::None)
	{
		return {};
	}
	if (Command.PlayerKiller)
	{
		return Command.PlayerKiller->bHasArguments ? std::vector<uint8_t>{}
			: AcCore::EncodePlayerKillerAction(Sequence, Command.PlayerKiller->Action);
	}
	if (Command.CorpsePermission)
	{
		const FAcNativeCorpsePermissionCommand& Permission = *Command.CorpsePermission;
		const AcCore::ECorpsePermissionAction* Action = std::get_if<AcCore::ECorpsePermissionAction>(&Permission.Action);
		if (!Action)
		{
			return {};
		}
		return AcCore::EncodeCorpsePermissionAction(Sequence, *Action, AcEncodeNativeWireText(Permission.PlayerName));
	}
	switch (Command.ChannelDirectory)
	{
	case EAcNativeChannelDirectory::Index:
		return AcCore::EncodeChannelIndex(Sequence);
	case EAcNativeChannelDirectory::List:
		return AcCore::EncodeChannelList(Sequence, Command.DirectoryChannelId);
	case EAcNativeChannelDirectory::Add:
		return AcCore::EncodeAddToChannel(Sequence, Command.DirectoryChannelId);
	case EAcNativeChannelDirectory::Remove:
		return AcCore::EncodeRemoveFromChannel(Sequence, Command.DirectoryChannelId);
	case EAcNativeChannelDirectory::WrongArity:
	case EAcNativeChannelDirectory::UnknownName:
		return {};
	case EAcNativeChannelDirectory::None:
		break;
	}
	if (Command.House.IsSet())
	{
		return Command.House->Notice == AcCore::EHouseCommandNotice::None ? AcCore::EncodeHousingManagement(
			Sequence, Command.House->Type, Command.House->Value, Command.House->Name) : std::vector<uint8_t>{};
	}
	if (Command.AvailableHouseType.IsSet())
	{
		const std::array<uint8, 16> Message = AcCore::EncodeListAvailableHouses(Sequence, *Command.AvailableHouseType);
		return {Message.begin(), Message.end()};
	}
	if (Command.TimeQuery.IsSet())
	{
		return AcCore::EncodeCharacterTimeQuery(Sequence, Command.TimeQuery.GetValue());
	}
	if (Command.Restock.IsSet() || Command.Afk.IsSet() || Command.LocationReadout != EAcNativeLocationReadout::None ||
		Command.Local.IsSet() || Command.bToggleDaylight || Command.LoadFile.IsSet() ||
		Command.ChatLog.IsSet())
	{
		return {};
	}
	if (Command.Recall.IsSet())
	{
		return AcCore::EncodeTravelRecall(Sequence, Command.Recall.GetValue());
	}
	if (Command.Room != EAcNativeChatRoom::None || Command.TellShortcut != EAcNativeTellShortcut::None)
	{
		return {};
	}
	const std::string Text = AcEncodeNativeWireText(Command.Text);
	if (Command.Emote == EAcNativeEmote::Text)
	{
		return Text.empty() ? std::vector<uint8_t>{} : AcCore::EncodeEmote(Sequence, Text);
	}
	if (Command.Emote == EAcNativeEmote::Soul)
	{
		return Text.empty() ? std::vector<uint8_t>{} : AcCore::EncodeSoulEmote(Sequence, Text);
	}
	if (Command.GroupChannel != EAcNativeGroupChatChannel::None)
	{
		return AcCore::EncodeChannelBroadcast(Sequence, static_cast<uint32>(Command.GroupChannel), Text);
	}
	if (Command.RecipientId)
	{
		return AcCore::EncodeTalkDirect(Sequence, Text, Command.RecipientId);
	}
	if (Command.Recipient.IsEmpty())
	{
		return AcCore::EncodeTalk(Sequence, Text);
	}
	return AcCore::EncodeTalkDirectByName(Sequence, Text, AcEncodeNativeWireText(Command.Recipient));
}

bool FAcNativeGameplayQueue::HasCombatToggle() const
{
	return Pending.ContainsByPredicate([](const FAcNativeGameplayCommand& Command)
	{
		const FAcNativeCombatInput* Input = std::get_if<FAcNativeCombatInput>(&Command);
		return Input && Input->Kind == EAcNativeCombatInputKind::Toggle;
	});
}

void FAcNativeGameplayQueue::Open()
{
	Pending.Reset();
	LastPlayerCommandSeconds = 0.0;
	LastAdminTargetSeconds = 0.0;
	bOpen = true;
}

void FAcNativeGameplayQueue::Close()
{
	bOpen = false;
	Pending.Reset();
	LastPlayerCommandSeconds = 0.0;
	LastAdminTargetSeconds = 0.0;
}

bool AcIsNativeAdminCommandText(FStringView Text)
{
	// #8754: ACE's non-Player, non-console commands whose handlers read the server's last-appraised object
	// (mcp/ace_commands.json, uses_appraisal_target == true, access_level > 0, !console_only).
	// tools/harness/test_ace_commands.py mirrors this list against the catalog.
	static constexpr const TCHAR* AdminTargetVerbs[] = {
		TEXT("additemspell"), TEXT("adminhouse"), TEXT("bumpvelocity"), TEXT("castspell"), TEXT("contract"),
		TEXT("crack"), TEXT("createinst"), TEXT("de_s"), TEXT("deathxp"), TEXT("debugdamage"),
		TEXT("debugemote"), TEXT("debugmove"), TEXT("debugspellbook"), TEXT("delete"), TEXT("destructionqueue"),
		TEXT("direct_emote_select"), TEXT("dist"), TEXT("fellow-info"), TEXT("forcelogoff"), TEXT("forcelogout"),
		TEXT("fumble"), TEXT("generatordump"), TEXT("getenchantments"), TEXT("getinfo"), TEXT("getproperty"),
		TEXT("givemana"), TEXT("grantitemxp"), TEXT("heal"), TEXT("knownobjs"), TEXT("knownplayers"),
		TEXT("lostest"), TEXT("modifyattr"), TEXT("modifyskill"), TEXT("modifyvital"), TEXT("monsterspell"),
		TEXT("movetome"), TEXT("nudge"), TEXT("propertydump"), TEXT("pscript"), TEXT("purchase-house"),
		TEXT("qst"), TEXT("regen"), TEXT("remove-vitae"), TEXT("removeenc"), TEXT("removeinst"),
		TEXT("removeitemspell"), TEXT("resist-info"), TEXT("retaliatetargets"), TEXT("rotate"), TEXT("rotate-x"),
		TEXT("rotate-y"), TEXT("rotate-z"), TEXT("setproperty"), TEXT("showsession"), TEXT("showstats"),
		TEXT("showtier"), TEXT("showvelocity"), TEXT("targetloc"), TEXT("trophies"), TEXT("turnto"),
		TEXT("usewith"), TEXT("vendordump"), TEXT("visibleobjs"), TEXT("visibleplayers"), TEXT("visibletargets"),
	};
	if (Text.Len() < 2 || Text[0] != TEXT('@'))
	{
		return false;
	}
	int32 VerbEnd = 1;
	while (VerbEnd < Text.Len() && Text[VerbEnd] != TEXT(' ') && Text[VerbEnd] != TEXT('\t'))
	{
		++VerbEnd;
	}
	const FStringView Verb = Text.Mid(1, VerbEnd - 1);
	return !Verb.IsEmpty() &&
		Algo::AnyOf(AdminTargetVerbs, [Verb](const TCHAR* Name) { return Verb.Equals(Name, ESearchCase::IgnoreCase); });
}

EAcNativeGameplayResult FAcNativeGameplayQueue::Enqueue(FAcNativeGameplayCommand Command)
{
	if (!bOpen)
	{
		return EAcNativeGameplayResult::Unavailable;
	}
	if (Pending.Num() >= Capacity)
	{
		return EAcNativeGameplayResult::Busy;
	}
	const FAcNativeAppraiseCommand* Appraise = std::get_if<FAcNativeAppraiseCommand>(&Command);
	const FAcNativeChatCommand* Chat = std::get_if<FAcNativeChatCommand>(&Command);
	const bool bFromPlugin = bPluginCommands || (Chat && Chat->bFromPlugin);
	if (!bFromPlugin && (!Appraise || !Appraise->bBackground))
	{
		NotePlayerCommand();
	}
	// An admin command goes to the server as Talk chat text that starts with '@' ('/' is converted to '@' on parse).
	// #8754: hold only after a player-typed target-using admin command or an explicit admin appraise (ac.Native.Appraise),
	// never after plugin-sent commands, non-targeting '@' verbs, or ordinary/selection-driven foreground examines.
	const bool bAdminCommand = Chat && !bFromPlugin && Chat->Room == EAcNativeChatRoom::None &&
		Chat->GroupChannel == EAcNativeGroupChatChannel::None && Chat->Emote == EAcNativeEmote::None &&
		Chat->Recipient.IsEmpty() && Chat->RecipientId == 0 && !Chat->Local &&
		AcIsNativeAdminCommandText(Chat->Text);
	if (bAdminCommand || (Appraise && Appraise->bHoldAdminTarget))
	{
		LastAdminTargetSeconds = FPlatformTime::Seconds();
	}
	Pending.Add(MoveTemp(Command));
	return EAcNativeGameplayResult::Queued;
}

void FAcNativeGameplayQueue::NoteAppraise(bool bBackground, bool bHoldAdminTarget)
{
	if (!bPluginCommands && !bBackground)
	{
		NotePlayerCommand();
	}
	if (bHoldAdminTarget)
	{
		LastAdminTargetSeconds = FPlatformTime::Seconds();
	}
}

void FAcNativeGameplayQueue::NotePlayerCommand()
{
	LastPlayerCommandSeconds = FPlatformTime::Seconds();
}

bool FAcNativeGameplayQueue::Dequeue(FAcNativeGameplayCommand& Out)
{
	if (Pending.IsEmpty())
	{
		return false;
	}
	Out = MoveTemp(Pending[0]);
	Pending.RemoveAt(0, EAllowShrinking::No);
	return true;
}

bool AcIsNativeBuiltInCommandVerb(FStringView Verb)
{
	if (Verb.IsEmpty())
	{
		return false;
	}
	if (HasRetailCommandHandler(Verb)
		|| FindNativeRoomVerb(Verb) != EAcNativeChatRoom::None
		|| FindGroupChannel(Verb) != EAcNativeGroupChatChannel::None
		|| FindLegacyBroadcastChannel(Verb) != 0
		|| FindTravelRecallVerb(Verb).IsSet()
		|| FindPlayerKillerVerb(Verb).IsSet()
		|| IsTextEmoteVerb(Verb)
		|| AcParseNativeLocalCommand(Verb, FString()).IsSet())
	{
		return true;
	}
	static constexpr const TCHAR* DirectChatVerbs[] = {
		TEXT("say"), TEXT("s"), TEXT("tell"), TEXT("t"), TEXT("send"), TEXT("whisper"), TEXT("w"),
		TEXT("reply"), TEXT("r"), TEXT("rp"), TEXT("retell"), TEXT("rt"),
		TEXT("permit"), TEXT("consent"), TEXT("index"), TEXT("clist"), TEXT("on"), TEXT("off"),
		TEXT("fillcomps"), TEXT("afk"),
	};
	return Algo::AnyOf(DirectChatVerbs, [Verb](const TCHAR* Name)
	{
		return Verb.Equals(Name, ESearchCase::IgnoreCase);
	});
}
