#include "AcNativeSession.h"
#include "AcNativeSessionWorker.h"
#include "AcNativeGameplay.h"
#include "AcNativeSpeakerMarker.h"
#include "AcNativeWeenieErrorText.h"
#include "AcNativeWireText.h"

#include "AcCore/AcCommunicationEvents.h"
#include "AcCore/AcDatContainer.h"
#include "AcCore/AcItemNames.h"
#include "AcCore/AcPlayerStateActions.h"
#include "AcCore/AcPrivateQualities.h"
#include "AcCore/AcServerSound.h"
#include "AcCore/AcTurbineChat.h"
#include "Containers/StringConv.h"
#include "Misc/ScopeLock.h"

// After a typed `@house` action, the guest list is read again once the server has applied it.
static constexpr double HouseCommandAccessReadSeconds = 1.0;

static constexpr uint16 TurbineChatQueue = 4;
static constexpr int32 MaxChatReceipts = 16;
static constexpr double ChatReceiptSeconds = 15.0;

FString FAcNativeSessionWorker::GetCommandWord(const FString& Line)
{
	const FString Trimmed = Line.TrimStartAndEnd();
	if (!Trimmed.StartsWith(TEXT("/")) && !Trimmed.StartsWith(TEXT("@")))
	{
		return TEXT("(plain chat)");
	}
	int32 End = 0;
	while (End < Trimmed.Len() && !FChar::IsWhitespace(Trimmed[End]) && Trimmed[End] != TEXT(','))
	{
		++End;
	}
	return Trimmed.Left(End);
}

uint32 FAcNativeSessionWorker::ResolveRoomChatLocked(EAcNativeChatRoom Room) const
{
	const uint64 Options = PlayerState ? AcCore::GetPlayerOptionBits(PlayerState->GetOptions()) : 0;
	const bool bOlthoi = Room == EAcNativeChatRoom::Olthoi && AcNativeSpeakerMarker::IsOlthoi(WorldState.GetQualities());
	return AcResolveNativeRoom(ChatRooms, Room, Options, bOlthoi);
}

bool FAcNativeSession::CanSendRoomChat(EAcNativeChatRoom Room) const
{
	return Worker && Worker->CanSendRoomChat(Room);
}

bool FAcNativeSessionWorker::CanSendRoomChat(EAcNativeChatRoom Room) const
{
	FScopeLock Lock(&UpdateMutex);
	return Update.Phase == EAcNativeSessionPhase::InWorld && !bCloseRequested.load() && ResolveRoomChatLocked(Room);
}

EAcNativeGameplayResult FAcNativeSessionWorker::SubmitChatCommand(const FString& Command, uint32 RecipientId,
	bool bFromPlugin)
{
	if (!AcIsNativeTypedText(Command.TrimStartAndEnd()))
	{
		return EAcNativeGameplayResult::InvalidText;
	}
	TOptional<FAcNativePluginCommandScope> PluginCommands;
	if (bFromPlugin)
	{
		PluginCommands.Emplace(UpdateMutex, GameplayCommands);
	}
	if (GetClientRules().MissingFeatures != 0)
	{
		if (const AcCore::EServerFeature Feature = AcFindNativeCommandFeature(Command); !GetClientRules().Supports(Feature))
		{
			FAcNativeChatCommand Notice;
			Notice.Local = AcNativeLocalNotice(AcNativeMissingFeatureNotice(Feature), 0);
			return SubmitParsedChat(MoveTemp(Notice));
		}
	}
	if (const TOptional<EAcNativeClientQuestionAction> Question = AcParseNativeClientQuestion(Command))
	{
		FScopeLock Lock(&UpdateMutex);
		return bCloseRequested.load() ? EAcNativeGameplayResult::Unavailable : GameplayCommands.Enqueue(*Question);
	}
	FAcNativeSocialCommand SocialCommand;
	if (AcParseNativeSocialCommand(Command, SocialCommand))
	{
		return RequestSocial(SocialCommand);
	}
	if (const TOptional<FAcNativeRoomOption> Option = AcParseNativeRoomOption(Command))
	{
		return SubmitRoomOption(*Option);
	}
	FAcNativeChatCommand Parsed;
	const EAcNativeGameplayResult Result = AcParseNativeChatCommand(Command, Parsed);
	if (Result != EAcNativeGameplayResult::Queued)
	{
		return Result;
	}
	Parsed.bFromPlugin = bFromPlugin;
	if (RecipientId)
	{
		if (Parsed.Recipient.IsEmpty() || Parsed.Text.IsEmpty())
		{
			return EAcNativeGameplayResult::InvalidText;
		}
		// The focus menu captured the selected IID when the player pressed Enter. Decal may hold
		// the line while the selection changes, so keep that IID through the offer and send by ID.
		Parsed.Recipient.Reset();
		Parsed.RecipientId = RecipientId;
	}
	return SubmitParsedChat(MoveTemp(Parsed));
}

EAcNativeGameplayResult FAcNativeSessionWorker::SubmitRoomOption(const FAcNativeRoomOption& Option)
{
	FScopeLock Lock(&UpdateMutex);
	if (bCloseRequested.load() || Update.Phase != EAcNativeSessionPhase::InWorld || !PlayerState)
	{
		return EAcNativeGameplayResult::Unavailable;
	}
	const int32 OptionId = AcNativeRoomListenOption(Option.Room);
	if (OptionId == INDEX_NONE || !AcNativeRoomId(ChatRooms, Option.Room))
	{
		return EAcNativeGameplayResult::ChatRoomUnavailable;
	}
	FAcNativeOptionEdits Edits;
	Edits.Options.Add({static_cast<uint32>(OptionId), Option.bListen ? 1 : 0});
	return GameplayCommands.Enqueue(FAcNativePlayerStateCommand{MoveTemp(Edits)});
}

EAcNativeGameplayResult FAcNativeSessionWorker::SubmitParsedChat(FAcNativeChatCommand Command)
{
	FScopeLock Lock(&UpdateMutex);
	if (bCloseRequested.load())
	{
		return EAcNativeGameplayResult::Unavailable;
	}
	if (Command.Emote == EAcNativeEmote::Text && Command.Text.IsEmpty())
	{
		return Update.Phase == EAcNativeSessionPhase::InWorld ? EAcNativeGameplayResult::Queued :
			EAcNativeGameplayResult::Unavailable;
	}
	const bool bEmptyGroupMessage = Command.GroupChannel != EAcNativeGroupChatChannel::None && Command.Text.IsEmpty();
	const bool bDirectoryNotice = Command.ChannelDirectory == EAcNativeChannelDirectory::WrongArity ||
		Command.ChannelDirectory == EAcNativeChannelDirectory::UnknownName;
	const bool bHouseNotice = Command.House.IsSet() && Command.House->Notice != AcCore::EHouseCommandNotice::None;
	if (Command.TellShortcut == EAcNativeTellShortcut::None && !bEmptyGroupMessage && !bDirectoryNotice && !bHouseNotice)
	{
		ResolveSelectedTellLocked(Command);
		// Retail remembers the explicit name on submit, even if the server refuses delivery.
		FString NamedRecipient = Command.Recipient;
		const EAcNativeGameplayResult Result = GameplayCommands.Enqueue(MoveTemp(Command));
		if (Result == EAcNativeGameplayResult::Queued && !NamedRecipient.IsEmpty())
		{
			LastNamedTellRecipient = MoveTemp(NamedRecipient);
		}
		return Result;
	}
	if (Update.Phase != EAcNativeSessionPhase::InWorld)
	{
		return EAcNativeGameplayResult::Unavailable;
	}

	const bool bReply = Command.TellShortcut == EAcNativeTellShortcut::Reply;
	const TCHAR* NoticeText = nullptr;
	FString UnknownChannel;
	if (bDirectoryNotice)
	{
		// An unknown name is retail's own 0x0422 failure notice (AcNativeWeenieErrorText).
		uint32 UnknownChannelType = 0;
		NoticeText = Command.ChannelDirectory == EAcNativeChannelDirectory::WrongArity
			? TEXT("Please specify the channel name.")
			: AcFormatNativeWeenieError(0x0422u, FString(), UnknownChannel, UnknownChannelType) ? *UnknownChannel : nullptr;
	}
	else if (bHouseNotice)
	{
		// Retail's own words (re/wire/housing-actions.md, "Stock house commands").
		switch (Command.House->Notice)
		{
		case AcCore::EHouseCommandNotice::NameRequired:
			NoticeText = TEXT("Please specify an actual name.");
			break;
		case AcCore::EHouseCommandNotice::GuestNameRequired:
			NoticeText = TEXT("Please specify the guest's name.");
			break;
		case AcCore::EHouseCommandNotice::Usage:
			NoticeText = TEXT("Please see @help House for more information on how to use this command");
			break;
		case AcCore::EHouseCommandNotice::None:
			break;
		}
	}
	else if (bEmptyGroupMessage)
	{
		NoticeText = TEXT("You must specify the text you wish to broadcast!");
	}
	else if (Command.Text.IsEmpty())
	{
		if (bReply)
		{
			NoticeText = TEXT("You must specify the text you wish to say!");
		}
	}
	else if (bReply && !LastIncomingTeller)
	{
		NoticeText = TEXT("Someone must @tell you first!");
	}
	else if (!bReply && LastNamedTellRecipient.IsEmpty())
	{
		NoticeText = TEXT("You must first provide a name using @tell");
	}
	else
	{
		Command.TellShortcut = EAcNativeTellShortcut::None;
		if (bReply && !LastIncomingTellerName.IsEmpty())
		{
			// Retail replies by IID (TalkDirect), but ACE resolves that IID only in the sender's own and adjacent
			// landblocks, so a reply to a teller elsewhere fails "That person is not available now." (#8222).
			// The teller's name reaches them wherever they are, as /tell does.
			Command.Recipient = LastIncomingTellerName;
		}
		else if (bReply)
		{
			Command.RecipientId = LastIncomingTeller;
		}
		else
		{
			Command.Recipient = LastNamedTellRecipient;
		}
		return GameplayCommands.Enqueue(MoveTemp(Command));
	}
	if (NoticeText)
	{
		FAcNativeGameplayText Notice;
		Notice.Text = NoticeText;
		Notice.ChatType = 0x1A;
		Notice.bScreen = true;
		AppendUiEvent({MoveTemp(Notice)});
	}
	return EAcNativeGameplayResult::Queued;
}

void FAcNativeSessionWorker::ResolveSelectedTellLocked(FAcNativeChatCommand& InOutCommand) const
{
	if (InOutCommand.Recipient.IsEmpty() || !SelectedObjectId)
	{
		return;
	}
	FString SelectedName;
	if (const AcCore::FPublicWeenieDesc* Description = FindSelectionDescriptionLocked(SelectedObjectId))
	{
		const std::string Name = AcCore::FormatItemDisplayName(*Description);
		SelectedName = AcDecodeNativeWireText(Name);
	}
	AcResolveNativeSelectedTell(InOutCommand, SelectedObjectId, PlayerId, SelectedName);
}

void FAcNativeSessionWorker::ObserveTellLocked(const FAcNativeGameplayText& Text)
{
	if (!Text.bDirect || !PlayerId || Text.TargetId != PlayerId || Text.SpeakerId == PlayerId ||
		Text.SpeakerId < 0x50000001u || Text.SpeakerId > 0x6FFFFFFFu)
	{
		return;
	}

	// The receive leaf can display garbled text without recording a teller.
	if (AcNativeSpeakerMarker::IsGarbled(Text.SpeakerMarker, WorldState.GetQualities()))
	{
		return;
	}
	LastIncomingTeller = Text.SpeakerId;
	LastIncomingTellerName = Text.SpeakerName;
}

void FAcNativeSessionWorker::ObserveRoomMembershipLocked(const AcCore::FInboundMessage& Message)
{
	const uint32 Character = PlayerId ? PlayerId : SelectedId;
	if (AcObserveNativeRoomMembership(Message, Character, ChatRooms, PlayerState ? &*PlayerState : nullptr))
	{
		++PlayerStateRevision;
		++OptionRevision;
	}
}

// The player's AFK quality (a boolean the server sets through PrivateUpdateBool), as the shadow state holds it.
static bool IsPlayerAfk(const AcCore::FShadowState& World)
{
	constexpr uint32 AfkQuality = 110;
	const std::optional<AcCore::FPlayerDescriptionQualities>& Qualities = World.GetQualities();
	if (!Qualities)
	{
		return false;
	}
	const auto& Booleans = Qualities->Properties.WireBooleans.Entries;
	const auto Found = Booleans.find(AfkQuality);
	return Found != Booleans.end() && Found->second != 0;
}

// The transport thread, while entering. Retail's CM_Communication::DispatchUI_TextboxString prints a TextboxString
// (the server's MOTD, sent before the entry finishes) in chat whenever it arrives; the native chat reads only in the
// world, so the session holds it, in order, until Publish(InWorld) appends it (#5871). A failed attempt drops it.
void FAcNativeSessionWorker::HoldEntryText(const uint8* Data, size_t Size)
{
	FAcNativeGameplayText Text;
	if (AcDecodeNativeGameplayText(Data, Size, Text) && !Text.Text.IsEmpty())
	{
		FScopeLock Lock(&UpdateMutex);
		bool bRewritten = false;
		if (EntryText.Num() < MaxEntryText && FilterPlayerKillerDeathLocked(Text, bRewritten) &&
			!(Text.bServerText && IsChatTypeFilteredLocked(Text.ChatType)))
		{
			PublishServerChatLocked({MoveTemp(Text)}, bRewritten ? nullptr : Data, bRewritten ? 0 : Size,
				FPlatformTime::Seconds());
		}
	}
}

// UpdateMutex, as the entry finishes (#5871): this entry's events start here, with the server text held while
// entering, in its order.
void FAcNativeSessionWorker::StartEntryUiEventsLocked()
{
	UiEntrySequence = UiEventSequence;
	bEntryReplayPending = true;
	for (FAcNativeGameplayText& Text : EntryText)
	{
		AppendUiEvent({MoveTemp(Text)});
	}
	EntryText.Reset();
}

// UpdateMutex. The first read after an entry starts at the entry, whatever cursor a reader kept from an earlier one,
// so the server text held while entering (the MOTD, #5871) and anything since reach the chat once and nothing from
// before it does; a later fresh read starts at the newest event, as before.
void FAcNativeSessionWorker::TakeEntryReplayLocked(uint32& InOutLastSeq) const
{
	if (bEntryReplayPending)
	{
		InOutLastSeq = UiEntrySequence;
		bEntryReplayPending = false;
	}
}

// UpdateMutex. Retail's gmCCommunicationSystem::HandleRangedTalkEvent (#5868): with a player in the world and a
// speaker, the line is heard unless its speaker is squelched (checked by id alone, with an empty name) and only when
// both the player and the speaker are known and within the line's range of each other, by Position::distance without
// either's radius. A speaker not yet created is not heard; a range that is not a number fails.
bool FAcNativeSessionWorker::IsRangedSpeechHeardLocked(const FAcNativeGameplayText& Text) const
{
	if (!PlayerId || !Text.SpeakerId)
	{
		return false;
	}
	FAcNativeGameplayText ById = Text;
	ById.SpeakerName.Reset();
	if (IsChatSquelchedLocked(ById, true))
	{
		return false;
	}
	AcCore::FObjectPosition Listener;
	AcCore::FObjectPosition Speaker;
	return FindObjectPositionLocked(PlayerId, Listener) && FindObjectPositionLocked(Text.SpeakerId, Speaker) &&
		AcCore::PositionDistance(Listener, Speaker) <= Text.SpeechRange;
}

// UpdateMutex. Retail's ClientCommunicationSystem::OnQualityChanged says so when the AFK quality changes (#5779): a
// PrivateUpdateBool the shadow state applied. A stale one it ignored, or a player description, changes nothing here.
void FAcNativeSessionWorker::ObserveAfkLocked(const AcCore::FInboundMessage& Message)
{
	const bool bAfk = IsPlayerAfk(WorldState);
	const bool bChanged = bAfk != bObservedAfk;
	bObservedAfk = bAfk;
	const auto* Quality = std::get_if<AcCore::FPrivateQualityUpdate>(&Message.Payload);
	if (!bChanged || !Quality || Quality->Type != AcCore::EPrivateQualityType::Boolean || bCloseRequested.load())
	{
		return;
	}
	FAcNativeGameplayText Line;
	Line.Text = bAfk ? TEXT("You are now set to away-from-keyboard.") : TEXT("You are no longer set to away-from-keyboard.");
	AppendUiEvent({MoveTemp(Line)});
}

// Retail's @afk (ClientCommunicationSystem::DoAFK, #5779): the mode is sent only when the player's AFK quality
// differs; a message is always sent and echoed to the chat window.
void FAcNativeSessionWorker::SendAfk(const AcCore::FAfkCommand& Command)
{
	const auto PostLine = [this](FString Text)
	{
		FScopeLock Lock(&UpdateMutex);
		if (!bCloseRequested.load())
		{
			FAcNativeGameplayText Line;
			Line.Text = MoveTemp(Text);
			AppendUiEvent({MoveTemp(Line)});
		}
	};
	if (Command.Kind == AcCore::EAfkCommand::Help)
	{
		PostLine(TEXT("Usage: /afk or /afk on, /afk off, /afk msg <message> (192 characters at most; no message ")
			TEXT("restores the default)."));
		return;
	}
	const uint32 Sequence = LastActionSequence.load() + 1u;
	if (Command.Kind == AcCore::EAfkCommand::Message)
	{
		SendGameAction(Sequence, AcCore::EncodeSetAfkMessage(Sequence, Command.Message));
		const FString Message = AcDecodeNativeWireText(Command.Message).TrimEnd();
		PostLine(Message.IsEmpty() ? FString(TEXT("New AFK message set: I am currently away from the keyboard."))
			: TEXT("New AFK message set: ") + Message);
		return;
	}
	const bool bOn = Command.Kind == AcCore::EAfkCommand::On;
	if (bOn != IsPlayerAfk(WorldState))
	{
		SendGameAction(Sequence, AcCore::EncodeSetAfkMode(Sequence, bOn ? 1u : 0u));
	}
}

static std::string FormatChatPoseBroadcast(std::string Text,
	const std::optional<AcCore::FPlayerDescriptionQualities>& Qualities)
{
	constexpr uint32 GenderProperty = 0x71;
	bool bMale = true;
	if (Qualities)
	{
		const auto& Integers = Qualities->Properties.Integers.Entries;
		if (const auto Gender = Integers.find(GenderProperty); Gender != Integers.end())
		{
			bMale = Gender->second == 1;
		}
	}
	const std::string_view Pronoun = bMale ? "his" : "her";
	for (size_t Index = Text.find("%p"); Index != std::string::npos; Index = Text.find("%p", Index + Pronoun.size()))
	{
		Text.replace(Index, 2, Pronoun);
	}
	return Text;
}

bool FAcNativeSessionWorker::SendChatPose(FString& InOutText, double Now)
{
	EnsureChatPoses();
	const TArray<FAcNativeChatPose> Poses = AcTakeNativeChatPoses(ChatPoses, InOutText);
	for (const FAcNativeChatPose& Pose : Poses)
	{
		PlayChatPose(Pose, Now);
	}
	return !Poses.IsEmpty();
}

void FAcNativeSessionWorker::PlayChatPose(const FAcNativeChatPose& ChatPose, double Now)
{
	const AcCore::FDatChatPose* Pose = ChatPose.Pose;
	if (const uint32 Motion = AcCore::MotionCommand::FindAnimationEmote(ChatPose.MotionName))
	{
		ApplyAnimationEmote(Motion, Now);
		FlushMovementActions();
	}
	if (!Pose->BroadcastText.empty())
	{
		const uint32 Sequence = LastActionSequence.load() + 1u;
		SendGameAction(Sequence, AcCore::EncodeSoulEmote(Sequence,
			FormatChatPoseBroadcast(Pose->BroadcastText, WorldState.GetQualities())));
	}
	if (!Pose->LocalText.empty())
	{
		FAcNativeGameplayText Echo;
		Echo.Text = TEXT("You");
		if (Pose->LocalText.front() != '\'')
		{
			Echo.Text += TEXT(' ');
		}
		Echo.Text += AcDecodeNativeWireText(Pose->LocalText);
		Echo.ChatType = 0x0C;
		FScopeLock Lock(&UpdateMutex);
		if (!bCloseRequested.load())
		{
			AppendUiEvent({MoveTemp(Echo)});
		}
	}
}

static const TCHAR* ChatUsageText(EAcNativeChatUsage Usage)
{
	switch (Usage)
	{
	case EAcNativeChatUsage::EmptySpeech:
		return TEXT("You must specify the text you wish to say!");
	case EAcNativeChatUsage::TellRecipient:
		return TEXT("Use comma after the name for targeted chat.");
	case EAcNativeChatUsage::InvalidRoom:
	case EAcNativeChatUsage::EmptyRoomSpeech:
		return TEXT("That is not a valid command.");
	case EAcNativeChatUsage::HouseList:
		return TEXT("Please see @help hslist for more information on how to use this command");
	case EAcNativeChatUsage::None:
		return nullptr;
	}
	return nullptr;
}

void FAcNativeSessionWorker::SendChat(const FAcNativeChatCommand& Command, double Now)
{
	if (bCloseRequested.load())
	{
		return;
	}
	if (const TCHAR* Usage = ChatUsageText(Command.Usage))
	{
		PostGameplayNotice(Usage);
		if (Command.Usage == EAcNativeChatUsage::EmptyRoomSpeech)
		{
			// Retail room speech reports this in both its handler and command dispatch.
			PostGameplayNotice(Usage);
		}
		return;
	}
	if (Command.LocationReadout != EAcNativeLocationReadout::None)
	{
		if (Command.LocationReadout == EAcNativeLocationReadout::UnexpectedArguments)
		{
			PostGameplayNotice(TEXT("Unexpected arguments to @loc"));
			return;
		}
		const AcCore::FPlayerMovementSnapshot Snapshot = PlayerMovement.GetSnapshot();
		if (Snapshot.ObjectId && Snapshot.ObjectId == PlayerId)
		{
			const AcCore::FObjectPosition& Position = Snapshot.Position;
			if (!Position.CellId)
			{
				PostGameplayNotice(TEXT("Not in valid cell!"));
				return;
			}
			PostGameplayNotice(*FString::Printf(TEXT("Your location is: 0x%08X [%.6f %.6f %.6f] %.6f %.6f %.6f %.6f"),
				Position.CellId, Position.Origin.X, Position.Origin.Y, Position.Origin.Z,
				Position.Rotation.W, Position.Rotation.X, Position.Rotation.Y, Position.Rotation.Z), false);
		}
		return;
	}
	if (Command.bToggleDaylight)
	{
		bool bEnabled = false;
		{
			FScopeLock Lock(&UpdateMutex);
			if (!PlayerState)
			{
				return;
			}
			bEnabled = !IsPlayerOptionEnabled(AcCore::PersistentAtDayOptionId);
		}
		FAcNativeOptionEdits Edits;
		Edits.Options.Add({AcCore::PersistentAtDayOptionId, bEnabled ? 1 : 0});
		ApplyPlayerState({MoveTemp(Edits)}, Now);
		PostGameplayNotice(bEnabled ? TEXT("Let there be light!") : TEXT("Normality has been restored."));
		return;
	}
	if (Command.PlayerKiller)
	{
		using AcCore::EPlayerKillerAction;
		const FAcNativePlayerKillerCommand& PlayerKiller = *Command.PlayerKiller;
		if (PlayerKiller.bHasArguments)
		{
			const TCHAR* HelpVerb = PlayerKiller.Action == EPlayerKillerAction::EnterLite ? TEXT("pklite")
				: PlayerKiller.Action == EPlayerKillerAction::TravelToLiteArena ? TEXT("pklarena") : TEXT("pkarena");
			PostGameplayNotice(*FString::Printf(TEXT("Please see @help %s for more information on how to use this command."),
				HelpVerb));
			return;
		}
		if (const uint32 Refusal = AcCore::FindPlayerKillerActionRefusal(WorldState, PlayerKiller.Action))
		{
			FString Notice;
			uint32 NoticeChatType = 0;
			if (AcFormatNativeWeenieError(Refusal, FString(), Notice, NoticeChatType))
			{
				PostGameplayNotice(*Notice, NoticeChatType == 0x1A);
			}
			return;
		}
	}
	if (Command.Afk.IsSet())
	{
		SendAfk(*Command.Afk);
		return;
	}
	if (Command.Local.IsSet())
	{
		AnswerLocalCommand(*Command.Local);
		return;
	}
	if (Command.LoadFile.IsSet() || Command.ChatLog.IsSet())
	{
		// #5983, #5984: the chat domain does the file's work; a script's lines come back as typed chat, Decal first.
		FScopeLock Lock(&UpdateMutex);
		AppendUiEvent({Command.LoadFile.IsSet()
			? FAcNativeChatFileRequest{EAcNativeChatFileRequest::LoadFile, *Command.LoadFile}
			: FAcNativeChatFileRequest{EAcNativeChatFileRequest::Log, *Command.ChatLog}});
		return;
	}
	if (Command.CorpsePermission)
	{
		const FAcNativeCorpsePermissionCommand& Permission = *Command.CorpsePermission;
		if (const TCHAR* const* Usage = std::get_if<const TCHAR*>(&Permission.Action))
		{
			PostGameplayNotice(*Usage);
			return;
		}
		if (const AcCore::FPlayerOptionChange* Change = std::get_if<AcCore::FPlayerOptionChange>(&Permission.Action))
		{
			FAcNativeOptionEdits Edits;
			Edits.Options.Add(*Change);
			ApplyPlayerState({MoveTemp(Edits)}, Now);
			FScopeLock Lock(&UpdateMutex);
			if (!bCloseRequested.load())
			{
				FAcNativeGameplayText Line;
				Line.Text = Change->WireEnabled != 0
					? TEXT("You can now accept corpse looting permissions from other players.")
					: TEXT("You are no longer accepting corpse looting permissions from other players.");
				AppendUiEvent({MoveTemp(Line)});
			}
			return;
		}
	}
	if (Command.Restock.IsSet())
	{
		if (Command.Restock->bClear)
		{
			ApplyPlayerState({AcCore::FSetDesiredComponent{0, -1}}, Now);
			PostGameplayNotice(TEXT("Component list cleared."));
			return;
		}
		FScopeLock Lock(&UpdateMutex);
		if (PlayerState && Vendor.Id)
		{
			AcCore::FComponentRestockRequest Request;
			Request.Command = Command.Restock.GetValue();
			Request.PlayerId = PlayerId;
			Request.VendorId = Vendor.Id;
			Request.VendorGeneration = Vendor.Generation;
			Request.Targets = AcCore::GetComponentRestockTargets(PlayerState->GetOptions(), SpellDat);
			AppendUiEvent({MakeShared<const AcCore::FComponentRestockRequest, ESPMode::ThreadSafe>(MoveTemp(Request))});
		}
		else
		{
			FAcNativeGameplayText Notice;
			Notice.Text = TEXT("You need an open vendor.");
			Notice.ChatType = 0x1A;
			Notice.bScreen = true;
			AppendUiEvent({MoveTemp(Notice)});
		}
		return;
	}
	if (Command.Room == EAcNativeChatRoom::None)
	{
		if (Command.bAllowChatPose && (Command.Text.Contains(TEXT("*")) || Command.Text.Contains(TEXT("<"))))
		{
			FString Remaining = Command.Text;
			if (SendChatPose(Remaining, Now))
			{
				if (!Remaining.IsEmpty())
				{
					const uint32 Sequence = LastActionSequence.load() + 1u;
					SendGameAction(Sequence, AcCore::EncodeTalk(Sequence, AcEncodeNativeWireText(Remaining)));
				}
				return;
			}
		}
		const uint32 Sequence = LastActionSequence.load() + 1u;
		SendGameAction(Sequence, AcEncodeNativeChatCommand(Sequence, Command));
		if (Command.House.IsSet() && Command.House->Type != AcCore::EHousingActionType::RequestFullGuestList &&
			Command.House->Type != AcCore::EHousingActionType::RecallHouse &&
			Command.House->Type != AcCore::EHousingActionType::RecallMansion)
		{
			// The property view follows the server: read the guest list again once it has had time to apply.
			FScopeLock Lock(&UpdateMutex);
			Housing.ScheduleAccessRead(Now + HouseCommandAccessReadSeconds);
		}
		else if (Command.House.IsSet() && Command.House->Type == AcCore::EHousingActionType::RequestFullGuestList)
		{
			FScopeLock Lock(&UpdateMutex);
			Housing.NoteTypedAccessRead(Now);
		}
		return;
	}

	uint32 RoomId = 0;
	FString Refusal;
	uint32 RefusalChatType = 0;
	{
		FScopeLock Lock(&UpdateMutex);
		RoomId = ResolveRoomChatLocked(Command.Room);
		if (!RoomId)
		{
			Refusal = AcNativeRoomRefusal(ChatRooms, Command.Room, RefusalChatType);
		}
	}
	if (!RoomId)
	{
		PostGameplayNotice(*Refusal, RefusalChatType == 0x1A);
		return;
	}
	if (PendingChatReceipts.Num() >= MaxChatReceipts)
	{
		PostGameplayNotice(TEXT("Chat is busy. Try again in a moment."));
		return;
	}

	if (++NextRoomRequest == 0)
	{
		++NextRoomRequest;
	}
	const uint32 MetadataWords[] = {PlayerId, 0, static_cast<uint32>(Command.Room)};
	const uint8* Metadata = reinterpret_cast<const uint8*>(MetadataWords);
	const FTCHARToUTF16 Text(*Command.Text);
	std::vector<uint8_t> Bytes = AcCore::EncodeTurbineChatRoomSend(NextRoomRequest, RoomId,
		{reinterpret_cast<const char16_t*>(Text.Get()), static_cast<size_t>(Text.Length())},
		{Metadata, Metadata + sizeof(MetadataWords)});
	if (Bytes.empty() || bCloseRequested.load())
	{
		return;
	}
	PendingChatReceipts.Add(NextRoomRequest, Now + ChatReceiptSeconds);
	Send(TurbineChatQueue, MoveTemp(Bytes));
}

void FAcNativeSessionWorker::HandleRoomChat(const uint8* Data, size_t Size)
{
	AcCore::FTurbineChatSendReceipt Receipt;
	if (AcCore::DecodeTurbineChatSendReceipt(Data, Size, Receipt))
	{
		if (PendingChatReceipts.Remove(Receipt.RequestId) && Receipt.Result < 0)
		{
			PostGameplayNotice(TEXT("The server refused the chat message."));
		}
		return;
	}

	FScopeLock Lock(&UpdateMutex);
	FAcNativeGameplayText Line;
	if (!bCloseRequested.load() && AcDecodeNativeRoomChat(ChatRooms, Data, Size, Line) &&
		!IsChatSquelchedLocked(Line, true))
	{
		PublishServerChatLocked({MoveTemp(Line)}, Data, Size, FPlatformTime::Seconds());
	}
}

void FAcNativeSessionWorker::ExpireChatReceipts(double Now)
{
	bool bExpired = false;
	for (auto Iterator = PendingChatReceipts.CreateIterator(); Iterator; ++Iterator)
	{
		if (Now >= Iterator.Value())
		{
			Iterator.RemoveCurrent();
			bExpired = true;
		}
	}
	if (bExpired)
	{
		PostGameplayNotice(TEXT("The server did not acknowledge a chat message."));
	}
}
