#include "AcNativeSessionWorker.h"

#include "Containers/ArrayView.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeLock.h"

#include <algorithm>
#include <iterator>

namespace
{
	struct FSquelchCategory
	{
		const TCHAR* Name;
		uint32 Type;
		bool bListed = false;
	};
}

static constexpr uint32 AllSquelchTypes = 1;
static constexpr uint32 SpellcastingSquelchType = 17;
// bListed marks the types retail can hide (LogTextTypeEnumMapper::IsLegalChannel, 0x6B0E10). The others always show.
static constexpr FSquelchCategory SquelchCategories[] = {
	{TEXT("Default"), 0}, {TEXT("All"), AllSquelchTypes}, {TEXT("Speech"), 2, true},
	{TEXT("Tell"), 3, true}, {TEXT("Speech_Direct_Send"), 4}, {TEXT("System"), 5},
	{TEXT("Combat"), 6, true}, {TEXT("Magic"), 7, true}, {TEXT("Channel"), 8},
	{TEXT("Channel_Send"), 9}, {TEXT("Social"), 10}, {TEXT("Social_Send"), 11},
	{TEXT("Emote"), 12, true}, {TEXT("Advancement"), 13}, {TEXT("Abuse"), 14}, {TEXT("Help"), 15},
	{TEXT("Appraisal"), 16, true}, {TEXT("Assessment"), 16},
	{TEXT("Spellcasting"), SpellcastingSquelchType, true}, {TEXT("Allegiance"), 18, true},
	{TEXT("Fellowship"), 19, true}, {TEXT("World_Broadcast"), 20}, {TEXT("Combat_Enemy"), 21, true},
	{TEXT("Combat_Self"), 22, true}, {TEXT("Recall"), 23, true}, {TEXT("Craft"), 24, true},
	{TEXT("Salvaging"), 25, true}, {TEXT("Admin_Tell"), 31},
};

bool AcParseNativeSquelchCommand(const FString& Verb, const FString& Arguments, FAcNativeSquelchCommand& Out)
{
	using Kind = EAcNativeSquelchKind;
	const bool bChat = Verb == TEXT("/chat");
	if (bChat || Verb == TEXT("/notell"))
	{
		// #8173: retail's DoChatToggle (0x5708A0) and DoNoTell (0x5709A0) set the global Speech (2) or Tell (3)
		// squelch. "/chat on" receives speech again; "/notell on" stops tells, and any word but "off" counts as on.
		TArray<FString> Words;
		Arguments.ParseIntoArrayWS(Words);
		Out = {};
		Out.Kind = Kind::Global;
		Out.ChatType = bChat ? 2 : 3;
		if (Words.Num() != 1)
		{
			Out.UsageError = bChat ? TEXT("Please specify if you want chat text on or off.")
				: TEXT("Please specify if you want tells on or off.");
		}
		else if (bChat && Words[0].Equals(TEXT("on"), ESearchCase::IgnoreCase))
		{
			Out.bAdd = false;
		}
		else if (bChat && !Words[0].Equals(TEXT("off"), ESearchCase::IgnoreCase))
		{
			Out.UsageError = TEXT("Please specify on or off.");
		}
		else
		{
			Out.bAdd = bChat || !Words[0].Equals(TEXT("off"), ESearchCase::IgnoreCase);
		}
		return true;
	}
	const bool bGlobal = Verb == TEXT("/filter") || Verb == TEXT("/unfilter");
	const bool bListTypes = Verb == TEXT("/messagetypes") || Verb == TEXT("/message_types") ||
		Verb == TEXT("/msgtypes") || Verb == TEXT("/msg_types");
	if (!bGlobal && !bListTypes && Verb != TEXT("/squelch") && Verb != TEXT("/unsquelch"))
	{
		return false;
	}
	Out = {};
	Out.bAdd = Verb != TEXT("/unsquelch") && Verb != TEXT("/unfilter");
	if (bListTypes || Arguments.IsEmpty())
	{
		Out.Kind = bListTypes ? Kind::ListTypes : bGlobal ? Kind::ListGlobal : Kind::ListCharacters;
		return true;
	}
	Out.Kind = bGlobal ? Kind::Global : Kind::Character;
	TArray<FString> Words;
	Arguments.ParseIntoArrayWS(Words);
	int32 Index = 0;
	// A filter takes no target: -account, -reply or a name after the types is retail's incorrect usage.
	bool bGlobalTarget = false;
	for (; Index < Words.Num() && Words[Index].StartsWith(TEXT("-")); ++Index)
	{
		const FString Option = Words[Index].RightChop(1);
		const bool bAccount = Option.Equals(TEXT("account"), ESearchCase::IgnoreCase);
		if (bAccount || Option.Equals(TEXT("reply"), ESearchCase::IgnoreCase))
		{
			if (bGlobal)
			{
				bGlobalTarget = true;
			}
			else if (bAccount)
			{
				Out.Kind = Kind::Account;
			}
			else
			{
				Out.bLastTeller = true;
			}
		}
		else
		{
			const FSquelchCategory* Category = std::find_if(std::begin(SquelchCategories), std::end(SquelchCategories),
				[&](const FSquelchCategory& Entry) { return Option.Equals(Entry.Name, ESearchCase::IgnoreCase); });
			if (Category == std::end(SquelchCategories))
			{
				// Retail's own words, the option as typed (its dash too).
				Out.UsageError = FString::Printf(TEXT("\"%s\" is not a valid squelch category."), *Words[Index]);
				return true;
			}
			Out.ChatType = Category->Type;
		}
	}
	if (bGlobal && Index == 0)
	{
		Out.UsageError = TEXT("You must specify a valid message type prefixed by a dash.");
	}
	else if (bGlobal && (bGlobalTarget || Index != Words.Num()))
	{
		// Retail's spelling.
		Out.UsageError = TEXT("Incorrect usage, use @help for proper arguements.");
	}
	else if (!bGlobal && Index < Words.Num() && !Out.bLastTeller)
	{
		Out.Name = FString::Join(MakeArrayView(Words).Slice(Index, Words.Num() - Index), TEXT(" ")).TrimQuotes();
	}
	return true;
}

static bool ContainsSquelchMask(const AcCore::FSquelchInfo& Info, uint32 Type)
{
	const std::vector<uint32_t>& Words = Info.ChatTypeMaskWords;
	if (Type == AllSquelchTypes)
	{
		return Words.size() >= 4 && std::all_of(Words.begin(), Words.begin() + 4,
			[](uint32 Word) { return Word == MAX_uint32; });
	}
	return Type / 32 < Words.size() && (Words[Type / 32] & (1u << (Type % 32))) != 0;
}

static bool IsSquelchRowVisible(const AcCore::FSquelchInfo& Info)
{
	return !Info.Name.empty() && std::any_of(Info.ChatTypeMaskWords.begin(), Info.ChatTypeMaskWords.end(),
		[](uint32 Word) { return Word != 0; });
}

static bool MatchesSquelchName(const FString& Name, const std::string& Recorded)
{
	FString Candidate(Name);
	FString Saved(UTF8_TO_TCHAR(Recorded.c_str()));
	Candidate.RemoveFromStart(TEXT("+"));
	Saved.RemoveFromStart(TEXT("+"));
	return Candidate.Equals(Saved, ESearchCase::IgnoreCase);
}

static FString FormatSquelchTypes(const AcCore::FSquelchInfo& Info)
{
	if (ContainsSquelchMask(Info, AllSquelchTypes))
	{
		return TEXT("All message types");
	}
	TArray<FString> Names;
	for (const FSquelchCategory& Entry : SquelchCategories)
	{
		if (Entry.bListed && ContainsSquelchMask(Info, Entry.Type))
		{
			Names.Add(Entry.Name);
		}
	}
	return Names.IsEmpty() ? FString(TEXT("none")) : FString::Join(Names, TEXT(", "));
}

static FString FormatSquelchQuery(EAcNativeSquelchKind Kind, const AcCore::FSquelchDatabase& Database)
{
	if (Kind == EAcNativeSquelchKind::ListGlobal)
	{
		return TEXT("The following types of messages are currently being filtered globally:\n") +
			FormatSquelchTypes(Database.Global) + TEXT("\n(For a list of filter options, type @help filter)");
	}
	FString Report = TEXT("(account) denotes a character whose account has also been squelched.\n")
		TEXT("Format: Name : List of squelched message types.\n--------\n");
	bool bHasEntry = false;
	for (const auto& [CharacterId, Entry] : Database.Characters)
	{
		if (IsSquelchRowVisible(Entry))
		{
			Report += FString::Printf(TEXT("\n  Name: %s%s %s"), UTF8_TO_TCHAR(Entry.Name.c_str()),
				Entry.WireZoneFlag ? TEXT(" (account) ") : TEXT(""), *FormatSquelchTypes(Entry));
			bHasEntry = true;
		}
	}
	if (!bHasEntry)
	{
		Report += TEXT("none");
	}
	return Report;
}

EAcNativeGameplayResult FAcNativeSessionWorker::RequestSquelch(const FAcNativeSquelchCommand& Command)
{
	using Kind = EAcNativeSquelchKind;
	FScopeLock Lock(&UpdateMutex);
	if (Update.Phase != EAcNativeSessionPhase::InWorld || bCloseRequested.load())
	{
		return EAcNativeGameplayResult::Unavailable;
	}
	FAcNativeSquelchCommand Request = Command;
	FString Line = Request.UsageError;
	bool bTransient = !Line.IsEmpty();
	if (Line.IsEmpty() && Request.Kind == Kind::ListTypes)
	{
		TArray<FString> Names;
		for (const FSquelchCategory& Entry : SquelchCategories)
		{
			if (Entry.bListed)
			{
				Names.Add(Entry.Name);
			}
		}
		Line = TEXT("Squelch channels are as follows:\n  ") + FString::Join(Names, TEXT(", "));
	}
	if (Line.IsEmpty())
	{
		if (!SocialSquelch)
		{
			return EAcNativeGameplayResult::Unavailable;
		}
		if (Request.Kind == Kind::ListCharacters || Request.Kind == Kind::ListGlobal)
		{
			Line = FormatSquelchQuery(Request.Kind, *SocialSquelch);
		}
		else if (Request.Kind != Kind::Global)
		{
			Request.Name = Request.bLastTeller ? LastIncomingTellerName : Request.Name.TrimStartAndEnd();
			if (Request.Name.IsEmpty() || FTCHARToUTF8(*Request.Name).Length() >= AC_SOCIAL_NAME_MAX)
			{
				Line = Request.bLastTeller
					? TEXT("A player must @tell you before you can squelch them with this command.")
					: TEXT("You have not specified a valid squelch target.");
				bTransient = true;
			}
		}
	}
	if (!Line.IsEmpty())
	{
		FAcNativeGameplayText Notice;
		Notice.Text = MoveTemp(Line);
		Notice.ChatType = bTransient ? 0x1A : 0;
		Notice.bScreen = bTransient;
		AppendUiEvent({MoveTemp(Notice)});
		return EAcNativeGameplayResult::Queued;
	}
	if (bSquelchQueued || PendingSquelch)
	{
		return EAcNativeGameplayResult::Unavailable;
	}
	FAcNativeSocialCommand SocialCommand;
	SocialCommand.Kind = EAcNativeSocialCommandKind::Squelch;
	SocialCommand.Squelch = MoveTemp(Request);
	const EAcNativeGameplayResult Result = GameplayCommands.Enqueue(MoveTemp(SocialCommand));
	if (Result == EAcNativeGameplayResult::Queued)
	{
		bSquelchQueued = true;
		SetSocialStatusLocked(TEXT("Waiting for the squelch list."), false);
	}
	return Result;
}

static bool CanSquelchType(uint32 Type)
{
	return Type == AllSquelchTypes || std::any_of(std::begin(SquelchCategories), std::end(SquelchCategories),
		[Type](const FSquelchCategory& Entry) { return Entry.Type == Type && Entry.bListed; });
}

// UpdateMutex. Retail's IsSquelched (0x58A000) for a line with no speaker: only the global filter can hide it. The
// lines retail asks this for are listed in re/wire/communication-events.md, "Global filter".
bool FAcNativeSessionWorker::IsChatTypeFilteredLocked(uint32 Type) const
{
	return SocialSquelch && CanSquelchType(Type) && ContainsSquelchMask(SocialSquelch->Global, Type);
}

bool FAcNativeSessionWorker::IsChatSquelchedLocked(const FAcNativeGameplayText& Text, bool bCheckSpeaker) const
{
	const uint32 Type = Text.ChatType == 0x21 ? 18 : Text.ChatType;
	if (!SocialSquelch || !CanSquelchType(Type))
	{
		return false;
	}
	if (IsChatTypeFilteredLocked(Type))
	{
		return true;
	}
	if (!bCheckSpeaker || Type == SpellcastingSquelchType)
	{
		return false;
	}
	const auto Character = SocialSquelch->Characters.find(Text.SpeakerId);
	return (Character != SocialSquelch->Characters.end() && ContainsSquelchMask(Character->second, Type)) ||
		(!Text.SpeakerName.IsEmpty() && std::any_of(SocialSquelch->Accounts.begin(), SocialSquelch->Accounts.end(),
			[&](const AcCore::FAccountSquelch& Entry) { return MatchesSquelchName(Text.SpeakerName, Entry.Name); }));
}

void FAcNativeSessionWorker::SendSquelch(const FAcNativeSquelchCommand& Command)
{
	using Kind = EAcNativeSquelchKind;
	FAcNativeSquelchCommand Request = Command;
	uint32 TargetId = 0;
	{
		FScopeLock Lock(&UpdateMutex);
		bSquelchQueued = false;
		if (!SocialSquelch || PendingSquelch || bCloseRequested.load())
		{
			return;
		}
		if (Request.Kind == Kind::RemoveVisibleEntry)
		{
			const auto Entry = std::find_if(SocialSquelch->Characters.begin(), SocialSquelch->Characters.end(),
				[&](const auto& Row) { return IsSquelchRowVisible(Row.second) && MatchesSquelchName(Request.Name, Row.second.Name); });
			if (Entry == SocialSquelch->Characters.end())
			{
				SetSocialStatusLocked(TEXT(""), false);
				return;
			}
			Request.Kind = Entry->second.WireZoneFlag ? Kind::Account : Kind::Character;
			TargetId = Request.Kind == Kind::Character ? Entry->first : 0;
		}
		PendingSquelch = FPendingSquelch{Request, FPlatformTime::Seconds() + 5.0};
	}
	const uint32 Sequence = LastActionSequence.load() + 1u;
	const FTCHARToUTF8 Name(*Request.Name);
	const std::string_view Target(Name.Get(), static_cast<size_t>(Name.Length()));
	std::vector<uint8_t> Bytes = Request.Kind == Kind::Global
		? AcCore::EncodeModifyGlobalSquelch(Sequence, Request.bAdd, Request.ChatType)
		: Request.Kind == Kind::Account
			? AcCore::EncodeModifyAccountSquelch(Sequence, Request.bAdd, Target)
			: AcCore::EncodeModifyCharacterSquelch(Sequence, Request.bAdd, TargetId, Target, Request.ChatType);
	if (!SendGameAction(Sequence, std::move(Bytes)))
	{
		FScopeLock Lock(&UpdateMutex);
		PendingSquelch.Reset();
		SetSocialStatusLocked(TEXT("The squelch change could not be sent."), true);
	}
}

static bool IsSquelchChangeApplied(const AcCore::FSquelchDatabase& Database, const FAcNativeSquelchCommand& Change)
{
	if (Change.Kind == EAcNativeSquelchKind::Global)
	{
		return ContainsSquelchMask(Database.Global, Change.ChatType) == Change.bAdd;
	}
	const bool bPresent = std::any_of(Database.Characters.begin(), Database.Characters.end(),
		[&](const auto& Row)
		{
			return IsSquelchRowVisible(Row.second) && MatchesSquelchName(Change.Name, Row.second.Name) &&
				(Change.Kind == EAcNativeSquelchKind::Account ? Row.second.WireZoneFlag != 0 :
					ContainsSquelchMask(Row.second, Change.ChatType));
		});
	return bPresent == Change.bAdd;
}

void FAcNativeSessionWorker::ObserveSquelchLocked(const AcCore::FCommunicationEvent& Event)
{
	const AcCore::FSquelchDatabase* Database = std::get_if<AcCore::FSquelchDatabase>(&Event.Payload);
	const uint32 Character = PlayerId ? PlayerId : SelectedId;
	if (!Database || !Character || (Event.Envelope && Event.Envelope->ObjectId != Character))
	{
		return;
	}
	SocialSquelch = *Database;
	if (PendingSquelch && IsSquelchChangeApplied(*Database, PendingSquelch->Command))
	{
		PendingSquelch.Reset();
		SetSocialStatusLocked(TEXT("Squelch list updated."), false);
	}
	++SocialRevision;
}

void FAcNativeSessionWorker::ExpireSquelch(double Now)
{
	FScopeLock Lock(&UpdateMutex);
	if (PendingSquelch && Now >= PendingSquelch->Deadline)
	{
		PendingSquelch.Reset();
		SetSocialStatusLocked(TEXT("The server did not confirm the squelch change."), true);
	}
}
