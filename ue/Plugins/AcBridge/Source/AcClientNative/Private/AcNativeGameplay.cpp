#include "AcNativeGameplay.h"
#include "AcNativeChatRooms.h"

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
	if (!bHouseList && !bRecallAlias && !Verb.Equals(TEXT("house"), ESearchCase::IgnoreCase) &&
		!Verb.Equals(TEXT("hou"), ESearchCase::IgnoreCase))
	{
		return false;
	}
	TArray<FString> Words;
	FString(Arguments).ParseIntoArray(Words, TEXT(" "), true);
	const FStringView Subcommand = Words.IsEmpty() ? FStringView{} : FStringView(Words[0]);
	if (bRecallAlias || (!bHouseList && (Subcommand.Equals(TEXT("recall"), ESearchCase::IgnoreCase) ||
		Subcommand.Equals(TEXT("re"), ESearchCase::IgnoreCase))))
	{
		Out.House.Emplace();
		Out.House->Type = AcCore::EHousingActionType::RecallHouse;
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
		const FTCHARToUTF8 AccessArguments(*FString::Join(Words, TEXT(" ")));
		const std::string_view Command(AccessArguments.Get(), static_cast<size_t>(AccessArguments.Length()));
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
	if (Subcommand.Equals(TEXT("boot"), ESearchCase::IgnoreCase))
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
			const FTCHARToUTF8 EncodedName(*Name);
			Out.House->Name.assign(EncodedName.Get(), static_cast<size_t>(EncodedName.Length()));
		}
		return true;
	}
	// Recognised stock operations can have separate native routes or be unavailable as commands.
	// Only bare /house and unknown subcommands take the stock local usage path here.
	static constexpr const TCHAR* OtherHouseOperations[] = {
		TEXT("mansion_recall"), TEXT("alleg_recall"), TEXT("ma"), TEXT("remove"),
		TEXT("boot_all"), TEXT("remove_all"), TEXT("abandon")};
	if (Algo::AnyOf(OtherHouseOperations, [Subcommand](const TCHAR* Name)
		{ return Subcommand.Equals(Name, ESearchCase::IgnoreCase); }))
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

EAcNativeGameplayResult AcParseNativeChatCommand(const FString& Command, FAcNativeChatCommand& Out)
{
	Out = {};
	FString Line = Command.TrimStartAndEnd();
	if (Line.IsEmpty() || Line.Len() >= AC_CHAT_COMMAND_MAX)
	{
		return EAcNativeGameplayResult::InvalidText;
	}
	// Printable ASCII has the same byte representation in the retail narrow text field.
	for (const TCHAR Character : Line)
	{
		if (Character < 0x20 || Character > 0x7E)
		{
			return EAcNativeGameplayResult::InvalidText;
		}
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
	if (!Line.FindChar(TEXT(' '), ArgumentStart))
	{
		ArgumentStart = Line.Len();
	}
	int32 VerbEnd = ArgumentStart;
	while (VerbEnd > 1 && Line[VerbEnd - 1] == TEXT(','))
	{
		--VerbEnd;
	}
	const FStringView Verb(*Line + 1, VerbEnd - 1);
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
		const FTCHARToUTF8 Arguments(*Line.Mid(ArgumentStart));
		Out.Afk = AcCore::ParseAfkCommand({Arguments.Get(), static_cast<size_t>(Arguments.Length())});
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
		Out.Text = Line.Mid(ArgumentStart).TrimStartAndEnd();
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

const AcCore::FDatChatPose* AcTakeNativeChatPose(const AcCore::FDatChatPoseTable& Table, FString& InOutText,
	std::string_view& OutMotionName)
{
	OutMotionName = {};
	int32 Start = 0;
	if (!InOutText.FindChar(TEXT('*'), Start))
	{
		return nullptr;
	}
	const int32 End = InOutText.Find(TEXT("*"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Start + 1);
	if (End <= Start + 1)
	{
		return nullptr;
	}
	const FTCHARToUTF8 Alias(*InOutText + Start + 1, End - Start - 1);
	const AcCore::FDatChatPose* Pose = Table.Find({Alias.Get(), static_cast<size_t>(Alias.Length())}, OutMotionName);
	if (Pose)
	{
		InOutText.RemoveAt(Start, End - Start + 1, EAllowShrinking::No);
		InOutText.TrimStartAndEndInline();
	}
	return Pose;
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
		const FTCHARToUTF8 Name(*Permission.PlayerName);
		return AcCore::EncodeCorpsePermissionAction(Sequence, *Action, {Name.Get(), static_cast<size_t>(Name.Length())});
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
	const FTCHARToUTF8 Text(*Command.Text);
	if (Command.Emote == EAcNativeEmote::Text)
	{
		return Command.Text.IsEmpty() ? std::vector<uint8_t>{} : AcCore::EncodeEmote(Sequence,
			{Text.Get(), static_cast<size_t>(Text.Length())});
	}
	if (Command.GroupChannel != EAcNativeGroupChatChannel::None)
	{
		return AcCore::EncodeChannelBroadcast(Sequence, static_cast<uint32>(Command.GroupChannel),
			{Text.Get(), static_cast<size_t>(Text.Length())});
	}
	if (Command.RecipientId)
	{
		return AcCore::EncodeTalkDirect(Sequence, {Text.Get(), static_cast<size_t>(Text.Length())}, Command.RecipientId);
	}
	if (Command.Recipient.IsEmpty())
	{
		return AcCore::EncodeTalk(Sequence, {Text.Get(), static_cast<size_t>(Text.Length())});
	}
	const FTCHARToUTF8 Recipient(*Command.Recipient);
	return AcCore::EncodeTalkDirectByName(Sequence, {Text.Get(), static_cast<size_t>(Text.Length())},
		{Recipient.Get(), static_cast<size_t>(Recipient.Length())});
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
	bAdminCommandSent = false;
	bOpen = true;
}

void FAcNativeGameplayQueue::Close()
{
	bOpen = false;
	Pending.Reset();
	LastPlayerCommandSeconds = 0.0;
	LastAdminTargetSeconds = 0.0;
	bAdminCommandSent = false;
}

bool AcIsNativeAdminCommandText(FStringView Text)
{
	// #7488: ACE's Player-level commands (mcp/ace_commands.json, access_level 0). Any player may send them and none
	// acts on the last-appraised object. tools/harness/test_ace_commands.py mirrors this list against the catalog. Every other verb may be an admin command, so it holds the target; a typo holds it too, harmlessly.
	static constexpr const TCHAR* PlayerVerbs[] = {
		TEXT("acecommands"), TEXT("acehelp"), TEXT("aceversion"), TEXT("castmeter"), TEXT("config"),
		TEXT("debugcast"), TEXT("fixbusy"), TEXT("fixcast"), TEXT("house-select"), TEXT("myquests"),
		TEXT("objsend"), TEXT("passwd"), TEXT("pop"), TEXT("reportbug"),
	};
	if (Text.Len() < 2 || Text[0] != TEXT('@'))
	{
		return false;
	}
	int32 VerbEnd = 1;
	while (VerbEnd < Text.Len() && Text[VerbEnd] != TEXT(' '))
	{
		++VerbEnd;
	}
	const FStringView Verb = Text.Mid(1, VerbEnd - 1);
	return !Verb.IsEmpty() &&
		!Algo::AnyOf(PlayerVerbs, [Verb](const TCHAR* Name) { return Verb.Equals(Name, ESearchCase::IgnoreCase); });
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
	if (!Appraise || !Appraise->bBackground)
	{
		NotePlayerCommand();
	}
	// An admin command goes to the server as chat text that starts with '@' ('/' is converted to '@' on parse).
	const FAcNativeChatCommand* Chat = std::get_if<FAcNativeChatCommand>(&Command);
	const bool bAdminCommand = Chat && Chat->Room == EAcNativeChatRoom::None &&
		Chat->GroupChannel == EAcNativeGroupChatChannel::None && Chat->Recipient.IsEmpty() && !Chat->Local &&
		AcIsNativeAdminCommandText(Chat->Text);
	bAdminCommandSent |= bAdminCommand;
	if (bAdminCommand || (Appraise && !Appraise->bBackground && bAdminCommandSent))
	{
		LastAdminTargetSeconds = FPlatformTime::Seconds();
	}
	Pending.Add(MoveTemp(Command));
	return EAcNativeGameplayResult::Queued;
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
