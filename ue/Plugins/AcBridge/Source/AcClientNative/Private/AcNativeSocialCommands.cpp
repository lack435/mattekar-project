#include "AcNativeGameplay.h"
#include "AcNativeWireText.h"

#include "Containers/StringConv.h"
#include "Containers/UnrealString.h"

using AcCore::ESocialActionType;

static FString TakeSocialWord(FString& Line)
{
	FString Word;
	FString Tail;
	if (Line.Split(TEXT(" "), &Word, &Tail))
	{
		Line = Tail.TrimStartAndEnd();
		return Word.ToLower();
	}
	Word = MoveTemp(Line);
	Line.Reset();
	return Word.ToLower();
}

static bool ParseAllegianceLock(FString& Arguments, AcCore::FSocialAction& Out)
{
	const FString Verb = TakeSocialWord(Arguments);
	if (Verb == TEXT("bypass"))
	{
		if (Arguments.IsEmpty())
		{
			Out = {ESocialActionType::AllegianceLock, 5, {}};
		}
		else if (Arguments.Equals(TEXT("clear"), ESearchCase::IgnoreCase))
		{
			Out = {ESocialActionType::AllegianceLock, 6, {}};
		}
		else
		{
			Out = {ESocialActionType::SetApprovedAllegianceVassal, 0, AcEncodeNativeWireText(Arguments)};
		}
		return true;
	}
	struct FLockSelector
	{
		const TCHAR* Word;
		uint32 Value;
	};
	static constexpr FLockSelector Selectors[] = {
		{TEXT(""), 4}, {TEXT("check"), 4}, {TEXT("off"), 1}, {TEXT("on"), 2}, {TEXT("toggle"), 3}
	};
	for (const FLockSelector& Selector : Selectors)
	{
		if (Verb == Selector.Word)
		{
			Out = {ESocialActionType::AllegianceLock, Selector.Value, {}};
			return true;
		}
	}
	return false;
}

static bool ParseAllegianceChatModeration(FString Arguments, FAcNativeSocialCommand& Out)
{
	const FString Verb = TakeSocialWord(Arguments);
	if (Verb != TEXT("gag") && Verb != TEXT("ungag") && Verb != TEXT("kick"))
	{
		return false;
	}
	// Stock joins command tokens with one space and keeps quotes as literal name bytes.
	TArray<FString> Words;
	Arguments.ParseIntoArrayWS(Words);
	Arguments = FString::Join(Words, TEXT(" "));
	FString Reason;
	if (Verb == TEXT("kick"))
	{
		FString Name;
		if (Arguments.Split(TEXT(","), &Name, &Reason))
		{
			Arguments = MoveTemp(Name);
			Reason.TrimStartAndEndInline();
		}
		else
		{
			Reason = TEXT("No reason given.");
		}
		Out.Action.Type = ESocialActionType::KickAllegianceChat;
	}
	else
	{
		Out.Action.Type = ESocialActionType::SetAllegianceChatGag;
		Out.Action.Value = Verb == TEXT("gag") ? 1u : 0u;
	}
	Out.Action.Text = AcEncodeNativeWireText(Arguments);
	Out.Action.Reason = AcEncodeNativeWireText(Reason);
	return true;
}

static bool ParseSocialCommand(const FString& Command, FAcNativeSocialCommand& Out)
{
	Out = {};
	FString Arguments = Command.TrimStartAndEnd();
	FString CommandName = TakeSocialWord(Arguments);
	if (CommandName.StartsWith(TEXT("@")))
	{
		CommandName[0] = TEXT('/');
	}
	if (AcParseNativeSquelchCommand(CommandName, Arguments, Out.Squelch))
	{
		Out.Kind = EAcNativeSocialCommandKind::Squelch;
		return true;
	}
	ESocialActionType Type{};
	uint32 Value = 0;
	// Retail registers /friends_add and /friends_remove to DoFriendsAdd and DoFriendsRemove, as /friends add and
	// /friends remove reach them (#8173). A form without a name is the chat parser's local notice.
	const bool bFriendsAdd = CommandName == TEXT("/friends_add");
	const bool bFriendsRemove = CommandName == TEXT("/friends_remove");
	if (CommandName == TEXT("/friends") || bFriendsAdd || bFriendsRemove)
	{
		const FString Verb = bFriendsAdd ? FString(TEXT("add")) : bFriendsRemove ? FString(TEXT("remove"))
			: TakeSocialWord(Arguments);
		if (Arguments.IsEmpty())
		{
			return false;
		}
		if (Verb == TEXT("add"))
		{
			Type = ESocialActionType::AddFriend;
		}
		else if (Verb == TEXT("remove"))
		{
			Type = Arguments.Equals(TEXT("-all"), ESearchCase::IgnoreCase)
				? ESocialActionType::ClearFriends : ESocialActionType::RemoveFriend;
			if (Type == ESocialActionType::ClearFriends)
			{
				Arguments.Reset();
			}
		}
		else
		{
			return false;
		}
	}
	else
	{
		FString Topic;
		if (CommandName == TEXT("/allegiance") || CommandName == TEXT("/all"))
		{
			Topic = TakeSocialWord(Arguments);
		}
		else if (CommandName == TEXT("/motd"))
		{
			Topic = TEXT("motd");
		}
		else if ((CommandName == TEXT("/alh") || CommandName == TEXT("/ah")) && Arguments.IsEmpty())
		{
			Topic = TEXT("hometown");
		}
		if (Topic == TEXT("chat") || Topic == TEXT("ch"))
		{
			return ParseAllegianceChatModeration(MoveTemp(Arguments), Out);
		}
		if (Topic == TEXT("hometown") || Topic == TEXT("ho"))
		{
			Type = ESocialActionType::RecallAllegianceHometown;
			Arguments.Reset();
		}
		else if (Topic == TEXT("house"))
		{
			// #5909: retail sends nothing for an unknown word pair.
			const FTCHARToUTF8 HouseWords(*Arguments);
			const std::optional<uint32_t> Selector = AcCore::ParseAllegianceHouseSelector(
				std::string_view(HouseWords.Get(), HouseWords.Length()));
			if (!Selector)
			{
				return false;
			}
			Type = ESocialActionType::AllegianceHouseAction;
			Value = *Selector;
			Arguments.Reset();
		}
		else if (Topic == TEXT("ban"))
		{
			const FString Verb = TakeSocialWord(Arguments);
			if (Verb == TEXT("list"))
			{
				Type = ESocialActionType::ListAllegianceBans;
				Arguments.Reset();
			}
			else if (Verb == TEXT("add") || Verb == TEXT("remove"))
			{
				Type = Verb == TEXT("add") ? ESocialActionType::AddAllegianceBan : ESocialActionType::RemoveAllegianceBan;
			}
			else
			{
				return false;
			}
		}
		else if (Topic == TEXT("info"))
		{
			Type = ESocialActionType::QueryAllegianceMember;
		}
		else if (Topic == TEXT("boot"))
		{
			Type = ESocialActionType::BreakAllegianceByName;
			if (Arguments.StartsWith(TEXT("-account "), ESearchCase::IgnoreCase))
			{
				Arguments.RightChopInline(9);
				Arguments.TrimStartAndEndInline();
				Value = 1;
			}
		}
		else if (Topic == TEXT("name") || Topic == TEXT("motd"))
		{
			const bool bName = Topic == TEXT("name");
			const FString Verb = TakeSocialWord(Arguments);
			if (Verb.IsEmpty())
			{
				Type = bName ? ESocialActionType::QueryAllegianceName : ESocialActionType::QueryAllegianceMotd;
			}
			else if (Verb == TEXT("clear") && Arguments.IsEmpty())
			{
				Type = bName ? ESocialActionType::ClearAllegianceName : ESocialActionType::ClearAllegianceMotd;
			}
			else if (Verb == TEXT("set"))
			{
				Type = bName ? ESocialActionType::SetAllegianceName : ESocialActionType::SetAllegianceMotd;
			}
			else
			{
				return false;
			}
		}
		else if (Topic == TEXT("lock"))
		{
			return ParseAllegianceLock(Arguments, Out.Action);
		}
		else if (Topic == TEXT("officer") || Topic == TEXT("title"))
		{
			const bool bOfficer = Topic == TEXT("officer");
			const FString Verb = TakeSocialWord(Arguments);
			if ((Verb.IsEmpty() || Verb == TEXT("list")) && Arguments.IsEmpty())
			{
				Type = bOfficer ? ESocialActionType::ListAllegianceOfficers : ESocialActionType::ListAllegianceOfficerTitles;
			}
			else if (Verb == TEXT("clear") && Arguments.IsEmpty())
			{
				Type = bOfficer ? ESocialActionType::ClearAllegianceOfficers : ESocialActionType::ClearAllegianceOfficerTitles;
			}
			else if (bOfficer && Verb == TEXT("remove"))
			{
				Type = ESocialActionType::RemoveAllegianceOfficer;
			}
			else if (Verb == TEXT("set") || (bOfficer && Verb == TEXT("add")))
			{
				Type = bOfficer ? ESocialActionType::SetAllegianceOfficer : ESocialActionType::SetAllegianceOfficerTitle;
				const FString Level = TakeSocialWord(Arguments);
				LexTryParseString(Value, *Level);
			}
			else
			{
				return false;
			}
		}
		else
		{
			return false;
		}
	}
	Out.Action = {Type, Value, AcEncodeNativeWireText(Arguments.TrimQuotes())};
	return true;
}

static bool IsAllegianceCommand(const FString& Command)
{
	FString Arguments = Command.TrimStartAndEnd();
	FString CommandName = TakeSocialWord(Arguments);
	if (CommandName.StartsWith(TEXT("@")))
	{
		CommandName[0] = TEXT('/');
	}
	if (CommandName != TEXT("/allegiance") && CommandName != TEXT("/all"))
	{
		return false;
	}
	// /allegiance broadcast (br) is retail's DoAllegianceBroadcast, which the chat parser sends as /ab does.
	const FString Topic = TakeSocialWord(Arguments);
	return Topic != TEXT("broadcast") && Topic != TEXT("br");
}

bool AcParseNativeSocialCommand(const FString& Command, FAcNativeSocialCommand& Out)
{
	if (ParseSocialCommand(Command, Out))
	{
		return true;
	}
	// #5938: stock answers every /allegiance form it does not recognise with its help line.
	if (IsAllegianceCommand(Command))
	{
		Out = {};
		Out.Kind = EAcNativeSocialCommandKind::AllegianceHelp;
		return true;
	}
	return false;
}
