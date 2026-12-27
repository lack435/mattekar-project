#include "AcNativeSessionWorker.h"

#include "AcNativeDecalChannel.h"
#include "AcCore/AcConfirmationMessages.h"
#include "AcCore/AcCombatGameplay.h"
#include "AcCore/AcPlayerStateActions.h"
#include "ac_bridge_protocol.h"
#include "AcCore/AcRoutineCallbacks.h"
#include "Misc/ScopeLock.h"

DEFINE_LOG_CATEGORY_STATIC(LogAcNativeDecal, Log, All);

FString FAcNativeSessionWorker::GetDecalEndpoint() const
{
	FScopeLock Lock(&UpdateMutex);
	return DecalEndpoint;
}

EAcNativeGameplayResult FAcNativeSessionWorker::RequestChatCommand(const FString& Command, uint32 RecipientId)
{
	{
		// Both chat views submit here. With a Decal sidecar the plugins see the line first, as
		// Decal's chat parser does; the line counts as accepted while the offer is open. An endpoint
		// no host runs for offers nothing, so the line goes straight on (#5934).
		FScopeLock Lock(&UpdateMutex);
		NoteTypedLineLocked(Command.TrimStartAndEnd(), FPlatformTime::Seconds());
		if (!DecalEndpoint.IsEmpty() && bDecalHostActive.load() && !bCloseRequested.load())
		{
			if (QueuedChatOffers.Num() >= MaxQueuedChatOffers)
			{
				return EAcNativeGameplayResult::Busy;
			}
			FChatOffer& Offer = QueuedChatOffers.AddDefaulted_GetRef();
			Offer.Line = Command.TrimStartAndEnd();
			Offer.RecipientId = RecipientId;
			GameplayCommands.NotePlayerCommand();
			return EAcNativeGameplayResult::Queued;
		}
		// No Decal plugins to see it first: a line whose first word Rynth registered goes to Rynth, never the server.
		if (QueueRynthCommandLocked(Command.TrimStartAndEnd()))
		{
			GameplayCommands.NotePlayerCommand();
			return EAcNativeGameplayResult::Queued;
		}
	}
	const EAcNativeGameplayResult Result = SubmitChatCommand(Command, RecipientId);
	if (Result == EAcNativeGameplayResult::Queued)
	{
		FScopeLock Lock(&UpdateMutex);
		// Local commands can complete without entering the gameplay queue.
		GameplayCommands.NotePlayerCommand();
	}
	return Result;
}

AcDecal::EResult FAcNativeSessionWorker::RunDecalCommand(const FString& Line, bool bFromPlugin)
{
	// A plugin ran a command line (Decal's InvokeChatParser, UtilityBelt's /myquests) and no plugin ate it:
	// the session handles it as a typed line, without offering it to the plugins again. Plugin-sent lines never
	// arm the admin-target hold (#8754); the local operator command endpoint passes bFromPlugin = false.
	if (bFromPlugin)
	{
		UE_LOG(LogAcNativeDecal, Log, TEXT("A Decal plugin sent the command %s."), *GetCommandWord(Line));
	}
	if (FAcNativeQuestListFilter::IsRequest(Line))
	{
		// UtilityBelt asks by itself at login, as RynthAi does; a line typed into a plugin's own chat window is the
		// player's. Decal does not say which, so the player's input just before does.
		const double Now = FPlatformTime::Seconds();
		FScopeLock Lock(&UpdateMutex);
		if (!bFromPlugin || QuestList.IsPlayerDecalRequest(Now))
		{
			NotePlayerQuestRequestLocked(Now);
		}
	}
	switch (SubmitChatCommand(Line.TrimStartAndEnd(), 0, bFromPlugin))
	{
	case EAcNativeGameplayResult::Queued:
		return AcDecal::EResult::Succeeded;
	case EAcNativeGameplayResult::Unsupported:
		return AcDecal::EResult::Unsupported;
	case EAcNativeGameplayResult::InvalidText:
		return AcDecal::EResult::InvalidArgument;
	case EAcNativeGameplayResult::Busy:
		return AcDecal::EResult::Busy;
	default:
		return AcDecal::EResult::Unavailable;
	}
}

bool FAcNativeSessionWorker::RequestChatLinkClick(uint32 Id, const FString& Text)
{
	// A link's click goes to the Decal plugins, as the retail client's link click reaches Decal; with
	// no sidecar nothing takes it. The transport thread writes it to the ring.
	FScopeLock Lock(&UpdateMutex);
	if (DecalEndpoint.IsEmpty() || !bDecalHostActive.load() || bCloseRequested.load() || Text.IsEmpty()
		|| QueuedChatLinkClicks.Num() >= MaxQueuedChatOffers)
	{
		return false;
	}
	QueuedChatLinkClicks.Add({Id, Text});
	return true;
}

void FAcNativeSessionWorker::SendChatLinkClicks()
{
	TArray<FChatLinkClick> Clicks;
	{
		FScopeLock Lock(&UpdateMutex);
		Clicks = MoveTemp(QueuedChatLinkClicks);
		QueuedChatLinkClicks.Reset();
	}
	for (const FChatLinkClick& Click : Clicks)
	{
		Decal->RecordChatClick(Click.Id, Click.Text);
	}
}

void FAcNativeSessionWorker::SendChatOffers(double Now)
{
	TArray<FChatOffer> Offers;
	{
		FScopeLock Lock(&UpdateMutex);
		// Publish selection in the same snapshot as the lines the player queued.
		Decal->PublishSelection(SelectedObjectId);
		Offers = MoveTemp(QueuedChatOffers);
		QueuedChatOffers.Reset();
	}
	for (FChatOffer& Offer : Offers)
	{
		NextChatOfferSequence = NextChatOfferSequence + 1 ? NextChatOfferSequence + 1 : 1;
		Decal->RecordChatCommand(NextChatOfferSequence, Offer.Line);
		Offer.Sequence = NextChatOfferSequence;
		Offer.Deadline = Now + GetChatPickupSeconds();
		PendingChatOffers.Add(MoveTemp(Offer));
	}
}

bool FAcNativeSessionWorker::AnswerChatOffer(uint32 Sequence, bool bEaten, double Now)
{
	FChatOffer* Offer = PendingChatOffers.FindByPredicate([Sequence](const FChatOffer& Candidate)
	{
		return Candidate.Sequence == Sequence && Candidate.State == EChatOfferState::Open;
	});
	if (!Offer)
	{
		return false;
	}
	Offer->State = bEaten ? EChatOfferState::Eaten : EChatOfferState::Release;
	NoteChatHostAnswered();
	if (Offer->bAcknowledged)
	{
		// The sidecar is free again: the lines it has yet to take get their pickup window from now.
		for (FChatOffer& Later : PendingChatOffers)
		{
			if (Later.State == EChatOfferState::Open && !Later.bAcknowledged)
			{
				Later.Deadline = FMath::Max(Later.Deadline, Now + GetChatPickupSeconds());
			}
		}
	}
	if (bEaten)
	{
		// The line itself stays out of the log: it can carry other players' names and tells, and crash
		// reports carry the log (#7423).
		UE_LOG(LogAcNativeDecal, Log, TEXT("A Decal plugin handled a chat line (%d characters)"), Offer->Line.Len());
	}
	return true;
}

bool FAcNativeSessionWorker::AcknowledgeChatOffer(uint32 Sequence, double Now)
{
	// The sidecar has the line and its plugins are running on it: one may act before it answers (a
	// VTank mexec cast waits for the server), so the offer waits for the answer, not the pickup window.
	FChatOffer* Offer = PendingChatOffers.FindByPredicate([Sequence](const FChatOffer& Candidate)
	{
		return Candidate.Sequence == Sequence && Candidate.State == EChatOfferState::Open;
	});
	if (!Offer)
	{
		return false;
	}
	Offer->Deadline = FMath::Max(Offer->Deadline, Now + ChatAnswerSeconds);
	Offer->bAcknowledged = true;
	NoteChatHostAnswered();
	return true;
}

void FAcNativeSessionWorker::ReleaseChatOffers(double Now)
{
	// No answer in time (no sidecar attached, or a slow one): the session handles the line. The
	// sidecar takes lines one at a time, so a line behind one its plugins are still running on is
	// not late: it gets a fresh pickup window once that one closes, rather than reaching the server
	// while the sidecar has yet to see it (#5647).
	bool bEarlierHeld = false;
	for (FChatOffer& Offer : PendingChatOffers)
	{
		if (Offer.State != EChatOfferState::Open)
		{
			continue;
		}
		if (bEarlierHeld && !Offer.bAcknowledged)
		{
			Offer.Deadline = FMath::Max(Offer.Deadline, Now + GetChatPickupSeconds());
			continue;
		}
		if (Now >= Offer.Deadline)
		{
			Offer.State = EChatOfferState::Release;
			ChatHostAnsweringGeneration = 0;
			continue;
		}
		bEarlierHeld |= Offer.bAcknowledged;
	}
	// Lines reach the session in the order the player typed them.
	int32 Resolved = 0;
	while (Resolved < PendingChatOffers.Num() && PendingChatOffers[Resolved].State != EChatOfferState::Open)
	{
		const FChatOffer& Offer = PendingChatOffers[Resolved++];
		if (Offer.State != EChatOfferState::Release)
		{
			continue;
		}
		{
			// No Decal plugin ate it: a line whose first word Rynth registered goes to Rynth, never the server.
			FScopeLock Lock(&UpdateMutex);
			if (IsRynthCommandLocked(Offer.Line))
			{
				// Rynth's queue goes out this pump, the server's on the next: an earlier line still
				// waiting for the server holds this one (and every line after it) to keep typed order.
				// Not during character logoff: the server queue is never pumped again and the held
				// line would be dropped with the offers.
				if (GameplayCommands.Num() > 0 && !bCharacterLogoffRequested.load())
				{
					--Resolved;
					break;
				}
				QueueRynthCommandLocked(Offer.Line);
				continue;
			}
		}
		switch (SubmitChatCommand(Offer.Line, Offer.RecipientId))
		{
		case EAcNativeGameplayResult::Queued:
			break;
		case EAcNativeGameplayResult::Unsupported:
			PostGameplayNotice(TEXT("That command is not available."));
			break;
		case EAcNativeGameplayResult::InvalidText:
			PostGameplayNotice(TEXT("Enter a valid message."));
			break;
		case EAcNativeGameplayResult::ChatRoomUnavailable:
			PostGameplayNotice(TEXT("That chat room is unavailable."));
			break;
		default:
			PostGameplayNotice(TEXT("That could not be sent right now."));
			break;
		}
	}
	PendingChatOffers.RemoveAt(0, Resolved);
}

AcDecal::EResult FAcNativeSessionWorker::ShowDecalText(uint32 Color, uint32 Window, uint32 Flags, const FString& Text)
{
	if (Text.IsEmpty() || (Flags & ~AcDecal::ChatTextStatus) != 0)
	{
		return AcDecal::EResult::InvalidArgument;
	}
	// Decal's color is the retail chat type. Status-line text shows as a transient notice.
	const bool bStatus = (Flags & AcDecal::ChatTextStatus) != 0;
	TArray<FString> Lines;
	Text.ParseIntoArray(Lines, TEXT("\n"), true);
	FScopeLock Lock(&UpdateMutex);
	if (bCloseRequested.load())
	{
		return AcDecal::EResult::StaleSession;
	}
	for (FString& Line : Lines)
	{
		Line.TrimEndInline();
		if (Line.IsEmpty())
		{
			continue;
		}
		FAcNativeGameplayText Entry;
		Entry.Text = MoveTemp(Line);
		Entry.ChatType = bStatus ? 0x1Au : Color;
		Entry.bScreen = bStatus;
		Entry.DecalChatTarget = Window;
		Entry.bDecalPlugin = true;
		AppendUiEvent({MoveTemp(Entry), true});
	}
	return AcDecal::EResult::Succeeded;
}

void FAcNativeSessionWorker::ServeDecalReplayLog()
{
	// A sidecar that attached after the ring wrapped asks for the replay log; answer it between messages.
	uint64 ReplayBytes = 0;
	uint32 ReplayRecords = 0;
	bool bReplayComplete = false;
	if (Decal->ServiceReplayLog(ReplayBytes, ReplayRecords, bReplayComplete))
	{
		UE_LOG(LogAcNativeDecal, Log, TEXT("Served the Decal replay log: %u records, %llu payload bytes%s"), ReplayRecords,
			ReplayBytes, bReplayComplete ? TEXT("") : TEXT(" (overflow: the late sidecar asks for a relog)"));
	}
}

static bool HasZeroAbortAutomaticAttackArguments(const AcDecal::FRequest& Request)
{
	return !Request.First && !Request.Second && !Request.Third && !Request.ConfirmationRecord
		&& !Request.Quantity && !Request.AutoStack;
}

void FAcNativeSessionWorker::PumpDecalPreWorld()
{
	// Character-list entry and the filter answer for held entry text are the only pre-world actions.
	// Other requests are answered at once, never left to the plugin's action timeout.
	if (!Decal || bCloseRequested.load())
	{
		return;
	}
	ServeDecalReplayLog();
	AcDecal::FRequest Request{};
	uint64 Ticket = 0;
	if (!Decal->Receive(Request, Ticket))
	{
		ReleaseServerChatOffers(FPlatformTime::Seconds());
		return;
	}
	const bool bEnter = Request.Action == AcDecal::EAction::EnterCharacter && !Request.PlayerId &&
		Phase == EAcNativeSessionPhase::CharacterList;
	const bool bServerChat = Request.Action == AcDecal::EAction::ServerChatResult &&
		Phase == EAcNativeSessionPhase::Entering && Request.PlayerId == SelectedId;
	const bool bReturningAbort = Request.Action == AcDecal::EAction::AbortAutomaticAttack &&
		Phase == EAcNativeSessionPhase::ReturningToCharacterList &&
		Update.LastPlayedCharacterId && Request.PlayerId == Update.LastPlayedCharacterId;
	Decal->Reply(Ticket, bEnter ? EnterDecalCharacter(Request)
		: bServerChat ? AnswerServerChatOffer(Request, FPlatformTime::Seconds())
		: bReturningAbort ? (HasZeroAbortAutomaticAttackArguments(Request)
			? AcDecal::EResult::Succeeded : AcDecal::EResult::InvalidArgument)
		: AcDecal::EResult::StaleSession);
	ReleaseServerChatOffers(FPlatformTime::Seconds());
}

AcDecal::EResult FAcNativeSessionWorker::EnterDecalCharacter(const AcDecal::FRequest& Request)
{
	using AcDecal::EResult;
	const uint32 CharacterId = Request.First;
	if (!CharacterId || Request.Second || Request.Third || Request.ConfirmationRecord)
	{
		return EResult::InvalidArgument;
	}
	// The roster's own rule (PumpWorld's entry): a listed character, not deleted, not greyed out.
	const bool bEligible = Update.Characters.ContainsByPredicate([CharacterId](const FAcNativeCharacter& Character)
	{
		return Character.Id == CharacterId && !Character.bDeleted && Character.GreyedSeconds == 0;
	});
	if (!bEligible)
	{
		return EResult::Refused;
	}
	if (!RequestEnter(CharacterId))
	{
		return EResult::Busy;
	}
	UE_LOG(LogAcNativeDecal, Log, TEXT("A Decal filter entered character 0x%08x from the character list"), CharacterId);
	return EResult::Succeeded;
}

// One line per plugin cast, so a feedback log shows a bot's cast sequence and its refusals (MATTEKAR-16).
// Busy only means the previous cast still holds the use slot. A cast that repeats the last one exactly
// (a plugin retrying a refusal) is counted instead, and the count is logged when the run ends or every
// 100 repeats, so a retry loop cannot crowd the rest out of a feedback report's log excerpt.
void FAcNativeSessionWorker::LogDecalCast(uint32 SpellId, uint32 Target, AcDecal::EResult Result)
{
	if (Result == AcDecal::EResult::Busy)
	{
		return;
	}
	constexpr uint32 RepeatsPerLine = 100;
	FDecalCastLogRun& Run = DecalCastLogRun;
	const uint32 ResultCode = static_cast<uint32>(Result);
	if (Run.bActive)
	{
		if (Run.SpellId == SpellId && Run.Target == Target && Run.Result == ResultCode)
		{
			++Run.Repeats;
			if (Run.Repeats % RepeatsPerLine == 0)
			{
				UE_LOG(LogAcNativeDecal, Log, TEXT("Decal plugin cast of spell %u repeated %u more times"),
					SpellId, RepeatsPerLine);
			}
			return;
		}
		if (const uint32 Unlogged = Run.Repeats % RepeatsPerLine)
		{
			UE_LOG(LogAcNativeDecal, Log, TEXT("Decal plugin cast of spell %u repeated %u more times"),
				Run.SpellId, Unlogged);
		}
	}
	if (Result == AcDecal::EResult::Refused || Result == AcDecal::EResult::Unavailable)
	{
		Run = {}; // SendSpellCast logged it, with the reason. The next cast that goes out starts a run of its own.
		return;
	}
	Run = {SpellId, Target, ResultCode, 0, true};
	if (Target)
	{
		UE_LOG(LogAcNativeDecal, Log, TEXT("Decal plugin cast of spell %u on 0x%08x: result %u"), SpellId, Target,
			ResultCode);
	}
	else
	{
		UE_LOG(LogAcNativeDecal, Log, TEXT("Decal plugin cast of spell %u, untargeted: result %u"), SpellId,
			ResultCode);
	}
}

void FAcNativeSessionWorker::PumpDecalAction(double Now)
{
	if (!Decal)
	{
		return;
	}
	ServeDecalReplayLog();
	SendChatOffers(Now);
	SendChatLinkClicks();
	// An answer already waiting counts before its offer can expire.
	HandleDecalRequest(Now);
	if (Decal)
	{
		ReleaseChatOffers(Now);
		ReleaseServerChatOffers(Now);
	}
}

void FAcNativeSessionWorker::HandleDecalRequest(double Now)
{
	{
		FScopeLock Lock(&UpdateMutex);
		Decal->PresentExpiredConfirmations(Now, [this](uint32 Type, uint32 Context)
		{
			PublishDecalPrompt(Type, Context);
		});
	}
	AcDecal::FRequest Request{};
	uint64 Ticket = 0;
	if (!Decal->Receive(Request, Ticket))
	{
		return;
	}
	LastDecalRequestTime = Now;
	// Any request shows the host's pump is running (#8419): UtilityBelt types /myquests at login before the
	// host has answered a chat offer, and its reply must get the stall window, not the no-host one.
	NoteChatHostAnswered();

	using AcDecal::EAction;
	using AcDecal::EResult;
	const bool bDuringLogoff = Request.Action == EAction::Logout || Request.Action == EAction::ChatCommandResult
		|| Request.Action == EAction::ChatText || Request.Action == EAction::ServerChatResult
		|| Request.Action == EAction::AbortAutomaticAttack;
	if (bCloseRequested.load() || Phase != EAcNativeSessionPhase::InWorld || !PlayerId || Request.PlayerId != PlayerId
		|| (bCharacterLogoffRequested.load() && !bDuringLogoff))
	{
		Decal->Reply(Ticket, EResult::StaleSession);
		return;
	}

	if (Request.Action == EAction::UseItem || Request.Action == EAction::ApplyItem)
	{
		UseDecalItem(Request, Ticket, Now);
		return;
	}
	if (Request.Action == EAction::MoveItem || Request.Action == EAction::MergeStack ||
		Request.Action == EAction::GiveItem || Request.Action == EAction::DropItem ||
		Request.Action == EAction::AutoWield)
	{
		HandleDecalInventory(Request, Ticket, Now);
		return;
	}

	EResult Result = EResult::Unsupported;
	uint32 Detail = 0;
	switch (Request.Action)
	{
	case EAction::SelectItem:
		Result = SelectDecalItem(Request.First);
		break;
	case EAction::CastSpell:
	{
		uint32 Target = Request.Second;
		if (!Target)
		{
			FScopeLock Lock(&UpdateMutex);
			Target = SelectedObjectId;
		}
		// Answer once the cast is sent, as retail Decal returns from CastSpell: the sidecar's plugin thread
		// waits on this reply, and holding it for ACE's UseDone froze the player's chat and plugin windows
		// for every cast of a buff sequence (MATTEKAR-15). The server's answer reaches plugins as game events.
		uint32 CastTarget = 0;
		Result = Request.First ? SendSpellCast(Request.First, Target, &CastTarget, EAcNativePlugin::Decal) : EResult::InvalidArgument;
		LogDecalCast(Request.First, CastTarget, Result);
		break;
	}
	case EAction::Confirm:
		Result = ReplyToDecalConfirmation(Request);
		break;
	case EAction::PresentConfirmation:
		Result = PresentDecalConfirmation(Request);
		break;
	case EAction::ChatCommandResult:
		if (Request.Second == AcDecal::ChatCommandHandling)
		{
			Result = AcknowledgeChatOffer(Request.First, Now) ? EResult::Succeeded : EResult::StaleConfirmation;
			break;
		}
		Result = Request.Second <= 1 && AnswerChatOffer(Request.First, Request.Second == 1, Now)
			? EResult::Succeeded : EResult::StaleConfirmation;
		break;
	case EAction::ChatText:
		Result = ShowDecalText(Request.First, Request.Second, Request.Third, Decal->GetRequestText());
		break;
	case EAction::ServerChatResult:
		Result = AnswerServerChatOffer(Request, Now);
		break;
	case EAction::Appraise:
	{
		if (!Request.First || Request.Second || Request.Third || Request.ConfirmationRecord)
		{
			Result = EResult::InvalidArgument;
			break;
		}
		Result = SubmitPluginAppraise(Request.First, Now) ? EResult::Succeeded : EResult::Unavailable;
		break;
	}
	case EAction::RunCommand:
		Result = RunDecalCommand(Decal->GetRequestText());
		break;
	case EAction::SetAutorun:
		Result = Request.First <= 1 && !Request.Second && !Request.Third && !Request.ConfirmationRecord
			? Decal->SetAutorun(Request.First == 1) : EResult::InvalidArgument;
		break;
	case EAction::SetMotion:
		Result = !Request.Second && !Request.Third && !Request.ConfirmationRecord && !Request.Quantity && !Request.AutoStack
			? Decal->SetPluginMotion(Request.First) : EResult::InvalidArgument;
		break;
	case EAction::Jump:
	{
		float Heading = 0.0f;
		float Extent = 0.0f;
		float ForwardRate = 0.0f;
		float SidestepRate = 0.0f;
		FMemory::Memcpy(&Heading, &Request.First, sizeof(Heading));
		FMemory::Memcpy(&Extent, &Request.Second, sizeof(Extent));
		FMemory::Memcpy(&ForwardRate, &Request.Third, sizeof(ForwardRate));
		FMemory::Memcpy(&SidestepRate, &Request.Quantity, sizeof(SidestepRate));
		if (Request.ConfirmationRecord || Request.AutoStack)
		{
			Result = EResult::InvalidArgument;
			break;
		}
		if (!PlayerMovement.JumpToHeading(Heading, Extent, ForwardRate, SidestepRate, Now))
		{
			Result = EResult::Refused;
			break;
		}
		// Publish the launch before replying. The helper's next ground-contact callback can then
		// use the first snapshot it reads, even if its frame pump missed the airborne frames.
		const AcCore::FPlayerMovementSnapshot Movement = PlayerMovement.GetSnapshot();
		Decal->PublishPlayerPose(Movement.ObjectId, Movement.Position, Movement.bGrounded, Movement.RunRate);
		Result = FlushMovementActions() ? EResult::Succeeded : EResult::Unavailable;
		break;
	}
	case EAction::SetCombatMode:
		Result = SetDecalCombatMode(Request, Now);
		break;
	case EAction::SalvagePanelAdd:
	case EAction::SalvagePanelSalvage:
		if (Request.Second || Request.Third || Request.ConfirmationRecord || Request.Quantity || Request.AutoStack
			|| (Request.Action == EAction::SalvagePanelSalvage && Request.First))
		{
			Result = EResult::InvalidArgument;
			break;
		}
		if (Request.Action == EAction::SalvagePanelAdd)
		{
			StageDecalSalvageItem(Request.First);
		}
		else
		{
			SubmitDecalSalvage();
		}
		Result = EResult::Succeeded;
		break;
	case EAction::EnterCharacter:
		Result = EResult::StaleSession; // Only at the character list (PumpDecalPreWorld).
		break;
	case EAction::Logout:
		if (Request.First || Request.Second || Request.Third || Request.ConfirmationRecord)
		{
			Result = EResult::InvalidArgument;
		}
		else
		{
			Result = RequestCharacterLogoff() ? EResult::Succeeded : EResult::Busy;
		}
		break;
	case EAction::AbortAutomaticAttack:
		if (!HasZeroAbortAutomaticAttackArguments(Request))
		{
			Result = EResult::InvalidArgument;
		}
		else if (bCharacterLogoffRequested.load())
		{
			// Logoff stops combat locally; accept a plugin's logout-time abort as a no-op (#7391).
			Result = EResult::Succeeded;
		}
		else
		{
			FScopeLock Lock(&UpdateMutex);
			Combat.ApplyInput({EAcNativeCombatInputKind::Cancel}, WorldState,
				PlayerMovement.GetCombatMotion(WorldState), SelectedObjectId, Now);
			Result = EResult::Succeeded;
		}
		break;
	case EAction::AttackRequestBegin:
	case EAction::AttackRequestEnd:
		Result = RequestDecalAttack(Request, Now);
		break;
	case EAction::FaceHeading:
	{
		float Heading = 0.0f;
		static_assert(sizeof(Heading) == sizeof(Request.First));
		FMemory::Memcpy(&Heading, &Request.First, sizeof(Heading));
		if (!FMath::IsFinite(Heading) || Request.Second > 1 || Request.Third || Request.ConfirmationRecord
			|| Request.Quantity || Request.AutoStack)
		{
			Result = EResult::InvalidArgument;
			break;
		}
		// The flag turns at the run rate (true) or the walk rate (false) (#6901).
		Result = PlayerMovement.TurnToHeading(Heading, Request.Second != 0, Now) ? EResult::Succeeded : EResult::Refused;
		break;
	}
	case EAction::VendorSellListAdd:
	case EAction::VendorSellListClear:
	case EAction::VendorSellAll:
		Result = HandleDecalVendorSell(Request, Now);
		break;
	case EAction::VendorBuyListAdd:
	case EAction::VendorBuyListClear:
	case EAction::VendorBuyAll:
		Result = HandleDecalVendorBuy(Request, Now);
		break;
	case EAction::TradeAdd:
		Result = SendDecalTradeAdd(Request);
		break;
	case EAction::AddAttributeExp:
	case EAction::AddSkillExp:
	case EAction::AddVitalExp:
		Result = SendDecalExperience(Request);
		break;
	case EAction::TradeAccept:
	case EAction::TradeDecline:
	case EAction::TradeReset:
	case EAction::TradeEnd:
		Result = SendDecalTradeOperation(Request);
		break;
	case EAction::FellowshipRecruit:
	case EAction::FellowshipSetOpen:
	case EAction::FellowshipQuit:
	case EAction::FellowshipDisband:
	case EAction::FellowshipCreate:
	case EAction::FellowshipDismiss:
	case EAction::FellowshipAssignLeader:
	case EAction::SwearAllegiance:
	case EAction::BreakAllegiance:
		Result = SendDecalFellowship(Request);
		break;
	case EAction::GetPlayerOption:
	case EAction::SetPlayerOption:
		Result = HandleDecalPlayerOption(Request, Now, Detail);
		break;
	case EAction::TalkDirect:
		Result = SendDecalTell(Request, Decal->GetRequestText());
		break;
	default:
		break;
	}

	if (Decal && !bCloseRequested.load())
	{
		Decal->Reply(Ticket, Result, Detail);
	}
}

AcDecal::EResult FAcNativeSessionWorker::SetDecalCombatMode(const AcDecal::FRequest& Request, double Now)
{
	using AcCore::ECombatMode;
	using AcDecal::EResult;
	const ECombatMode Target = static_cast<ECombatMode>(Request.First);
	const bool bKnownMode = Target == ECombatMode::NonCombat || Target == ECombatMode::Melee
		|| Target == ECombatMode::Missile || Target == ECombatMode::Magic;
	if (!bKnownMode || Request.Second || Request.Third || Request.ConfirmationRecord)
	{
		return EResult::InvalidArgument;
	}
	// The stance toggle's own request: the server confirms it, and the combat bar follows.
	switch (Combat.RequestMode(Target, WorldState, PlayerMovement.GetCombatMotion(WorldState), Now))
	{
	case EAcNativeStanceRequest::Accepted:
		return EResult::Succeeded;
	case EAcNativeStanceRequest::Pending:
		return EResult::Busy;
	default:
		return EResult::Refused;
	}
}

AcDecal::EResult FAcNativeSessionWorker::RequestDecalAttack(const AcDecal::FRequest& Request, double Now)
{
	using AcDecal::EResult;
	float Power = 0.0f;
	static_assert(sizeof(Power) == sizeof(Request.Second));
	FMemory::Memcpy(&Power, &Request.Second, sizeof(Power));
	const bool bBegin = Request.Action == AcDecal::EAction::AttackRequestBegin;
	// Begin carries the requested power; End supports only the -1 release, the ordinary combat-bar release
	// for the player's combat interface.
	const bool bPowerValid = bBegin ? FMath::IsFinite(Power) && Power >= 0.0f && Power <= 1.0f : Power == -1.0f;
	if (Request.First < AC_ATK_HEIGHT_HIGH || Request.First > AC_ATK_HEIGHT_LOW || !bPowerValid || Request.Third
		|| Request.ConfirmationRecord || Request.Quantity || Request.AutoStack)
	{
		return EResult::InvalidArgument;
	}
	FScopeLock Lock(&UpdateMutex);
	Combat.ObserveCombatMode(AcCore::GetPlayerCombatMode(WorldState),
		PlayerState ? AcCore::GetPlayerOptionBits(PlayerState->GetOptions()) : 0);
	const AcCore::FCombatMotionState Motion = PlayerMovement.GetCombatMotion(WorldState);
	const TCHAR* Refusal = nullptr;
	if (bBegin)
	{
		// The plugin's power is its own attack's: the player's power slider stays where the player put it (#8316).
		Combat.RequestPluginAttackPower(Power);
		Refusal = Combat.ApplyInput({EAcNativeCombatInputKind::Press, Request.First}, WorldState, Motion,
			SelectedObjectId, Now);
	}
	else
	{
		Refusal = Combat.ApplyInput({EAcNativeCombatInputKind::Release}, WorldState, Motion, SelectedObjectId, Now);
	}
	PublishedRequestedCombatMode = Combat.GetRequestedMode();
	return Refusal ? EResult::Refused : EResult::Succeeded;
}

void FAcNativeSessionWorker::FinishSpellCast()
{
	FScopeLock Lock(&UpdateMutex);
	SpellDeadline = 0.0;
	bInventoryQueued = false;
}

void FAcNativeSessionWorker::MarkUseDoneUncertain(double Now)
{
	bUseDoneUncertain = true;
	UseDoneUncertainDeadline = Now + LateUseDoneSeconds;
	UE_LOG(LogAcNativeDecal, Log, TEXT("No UseDone for the last cast or use; waiting %.0f s for a late one"),
		LateUseDoneSeconds);
}

void FAcNativeSessionWorker::ExpireSpellCast(double Now)
{
	if (SpellDeadline && Now >= SpellDeadline)
	{
		MarkUseDoneUncertain(Now);
		FinishSpellCast();
	}
	// ACE drops a cast it queued behind a busy player without a UseDone. Waiting for one forever refused every later
	// plugin cast and use as busy, so Virindi Tank stopped damaging its targets and deleted them as ghosts (#8312).
	if (bUseDoneUncertain && Now >= UseDoneUncertainDeadline)
	{
		bUseDoneUncertain = false;
		UE_LOG(LogAcNativeDecal, Log, TEXT("No late UseDone arrived; plugin casts and uses resume"));
	}
}

AcDecal::EResult FAcNativeSessionWorker::SelectDecalItem(uint32 ObjectId)
{
	FScopeLock Lock(&UpdateMutex);
	if (bCloseRequested.load() || Update.Phase != EAcNativeSessionPhase::InWorld)
	{
		return AcDecal::EResult::StaleSession;
	}
	if (ObjectId && WorldState.GetObjects().count(ObjectId) == 0)
	{
		return AcDecal::EResult::Refused;
	}
	ChangeSelectionLocked(ObjectId);
	if (Decal)
	{
		Decal->PublishSelection(SelectedObjectId);
	}
	return AcDecal::EResult::Succeeded;
}

void FAcNativeSessionWorker::UseDecalItem(const AcDecal::FRequest& Request, uint64 Ticket, double Now)
{
	using AcDecal::EResult;
	const bool bApply = Request.Action == AcDecal::EAction::ApplyItem;
	if (!Request.First || (bApply && !Request.Second))
	{
		Decal->Reply(Ticket, EResult::InvalidArgument);
		return;
	}
	if (!bApply && Request.Second)
	{
		// Specialized retail UseItem modes still depend on the retail item holder.
		Decal->Reply(Ticket, EResult::Unsupported);
		return;
	}
	AcCore::FInventoryIntent Intent{
		bApply ? AcCore::EInventoryIntent::UseOnTarget : AcCore::EInventoryIntent::Use,
		Request.First, bApply ? Request.Second : 0u,
	};
	if (!bApply)
	{
		Intent.Presentation = AcCore::EInventoryPresentation::DecalUseItem;
	}
	SendDecalInventory(Intent, Ticket, Now);
}

AcDecal::EResult FAcNativeSessionWorker::ReplyToDecalConfirmation(const AcDecal::FRequest& Request)
{
	using AcDecal::EResult;
	if (Request.Third > 1)
	{
		return EResult::InvalidArgument;
	}
	const uint32 RecordSequence = Decal->GetConfirmationRecord(Request.First, Request.Second);
	if (!RecordSequence || RecordSequence != Request.ConfirmationRecord)
	{
		return EResult::StaleConfirmation;
	}
	const bool bAccepted = Request.Third != 0;
	const EResult Social = ReplyToSocialConfirmation(Request.First, Request.Second, bAccepted);
	if (Social != EResult::Unsupported)
	{
		return Social;
	}
	const EResult Craft = ReplyToCraftConfirmation(Request.First, Request.Second, bAccepted);
	return Craft == EResult::Unsupported ? ReplyToServerQuestion(Request.First, Request.Second, bAccepted) : Craft;
}

AcDecal::EResult FAcNativeSessionWorker::PresentDecalConfirmation(const AcDecal::FRequest& Request)
{
	FScopeLock Lock(&UpdateMutex);
	const uint32 RecordSequence = Decal->GetConfirmationRecord(Request.First, Request.Second);
	if (!RecordSequence || RecordSequence != Request.ConfirmationRecord)
	{
		return AcDecal::EResult::StaleConfirmation;
	}
	if (Decal->PresentConfirmation(Request.First, Request.Second))
	{
		PublishDecalPrompt(Request.First, Request.Second);
	}
	return AcDecal::EResult::Succeeded;
}

bool FAcNativeSessionWorker::IsDecalPromptDeferred(uint32 Type, uint32 Context) const
{
	return Decal && Decal->IsPromptDeferred(Type, Context);
}

void FAcNativeSessionWorker::ObserveDecalConfirmation(const AcCore::FConfirmationEvent& Event,
	uint32 RecordSequence, double Now)
{
	if (Decal)
	{
		FScopeLock Lock(&UpdateMutex);
		// With no plugin host running nothing could answer the prompt, so it shows at once (#5934).
		const uint32 DeferredRecord = bDecalHostActive.load() ? RecordSequence : 0u;
		if (const TOptional<uint32> Previous = Decal->ObserveConfirmation(Event, DeferredRecord, Now); Previous.IsSet())
		{
			PublishDecalPrompt(Event.Type, Previous.GetValue());
		}
	}
}

void FAcNativeSessionWorker::PublishDecalPrompt(uint32 Type, uint32 Context)
{
	if ((Type == FellowshipConfirmationType && FellowshipInvite.bPending && FellowshipInvite.Context == Context) ||
		(Type == AllegianceConfirmationType && AllegianceInvite.bPending && AllegianceInvite.Context == Context))
	{
		++SocialRevision;
	}
	else if (Type == CraftChanceType && CraftingPrompt.bActive && CraftingPrompt.bServerChance &&
		CraftingPrompt.ServerContext == Context)
	{
		++CraftingPrompt.Generation;
	}
	else
	{
		PublishServerQuestion(Type, Context);
	}
}

void FAcNativeSessionWorker::RecordDecalVendorClose(uint32 VendorId)
{
	if (Decal)
	{
		Decal->RecordVendorClose(VendorId);
	}
}

bool FAcNativeSessionWorker::SendServerConfirmation(uint32 Type, uint32 Context, bool bAccepted)
{
	const uint32 RecordSequence = Decal ? Decal->GetConfirmationRecord(Type, Context) : 0;
	const uint32 Sequence = LastActionSequence.load() + 1u;
	const std::array<uint8_t, 24> Encoded = AcCore::EncodeConfirmationResponse(Sequence, Type, Context, bAccepted);
	if (!SendGameAction(Sequence, {Encoded.begin(), Encoded.end()}))
	{
		return false;
	}
	FScopeLock Lock(&UpdateMutex);
	if (RecordSequence && Decal && Decal->GetConfirmationRecord(Type, Context) == RecordSequence)
	{
		Decal->ConsumeConfirmation(Type);
	}
	return true;
}
