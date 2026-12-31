#include "AcNativeSessionWorker.h"
#include "AcNativeCasting.h"
#include "AcNativeCombat.h"
#include "AcNativeCommerce.h"
#include "AcNativeInventory.h"
#include "AcNativeMotionCapture.h"
#include "AcNativeOperationHistory.h"
#include "AcNativeOperationText.h"
#include "AcNativeWireText.h"

#include "AcCore/AcDatDownloadMessages.h"
#include "AcCore/AcLoginMessages.h"
#include "AcCore/AcShadowState.h"
#include "AcCore/AcTurbineChat.h"
#include "Misc/ScopeLock.h"

void FAcNativeSessionWorker::FinishDatNegotiation()
{
	if (bSentDatEnd || !Send(DatabaseQueue, Words({AcCore::DddEndMessageType})))
	{
		return;
	}
	bSentDatEnd = true;
	Startup.MarkLogin(EAcNativeLoginMark::DatEndSent);
	if (PendingRoster && IsServerSettled(FPlatformTime::Seconds()))
	{
		PublishRoster(*PendingRoster);
		PendingRoster.reset();
	}
}

void FAcNativeSessionWorker::LogBadPose(uint32 Type, const AcCore::FInboundMessage& Message, const uint8* Data, size_t Size)
{
	struct FPositionHead
	{
		uint32 Type;
		uint32 ObjectId;
		uint32 Flags;
		uint32 CellId;
		float Origin[3];
	};
	if (Type == AcCore::UpdatePositionMessageType && Size >= sizeof(FPositionHead) &&
		std::holds_alternative<std::monostate>(Message.Payload))
	{
		FPositionHead Head;
		FMemory::Memcpy(&Head, Data, sizeof(Head));
		bool& bLogged = Head.ObjectId == SelectedId ? bLoggedBadPlayerPose : bLoggedBadObjectPose;
		if (!bLogged)
		{
			bLogged = true;
			UE_LOG(LogAcNativeSession, Warning,
				TEXT("Refused a position the server sent for object 0x%08X: cell 0x%08X origin %g %g %g"), Head.ObjectId,
				Head.CellId, Head.Origin[0], Head.Origin[1], Head.Origin[2]);
		}
		return;
	}
	const AcCore::FQuaternion* Rotation = nullptr;
	AcCore::FObjectPosition Placed;
	const auto TakePack = [&](const AcCore::FPositionPack& Pack)
	{
		Placed = {Pack.CellId, Pack.Origin, Pack.Rotation};
		Rotation = Pack.BadRotation ? &*Pack.BadRotation : nullptr;
	};
	if (const auto* Created = std::get_if<AcCore::FCreateObject>(&Message.Payload))
	{
		Placed = Created->Physics.Position;
		Rotation = Created->Physics.BadRotation ? &*Created->Physics.BadRotation : nullptr;
	}
	else if (const auto* Moved = std::get_if<AcCore::FUpdatePosition>(&Message.Payload))
	{
		TakePack(Moved->Position);
	}
	else if (const auto* Combined = std::get_if<AcCore::FUpdatePositionAndMovement>(&Message.Payload))
	{
		TakePack(Combined->Position);
	}
	if (!Rotation)
	{
		return;
	}
	bool& bLogged = Message.ObjectId && Message.ObjectId == SelectedId ? bLoggedBadPlayerPose : bLoggedBadObjectPose;
	if (!bLogged)
	{
		bLogged = true;
		UE_LOG(LogAcNativeSession, Warning,
			TEXT("Server sent object 0x%08X (message %04X) a rotation that is not a number: cell 0x%08X origin %g %g %g ")
			TEXT("rotation %g %g %g %g; it faces north instead"), Message.ObjectId, Type, Placed.CellId,
			Placed.Origin.X, Placed.Origin.Y, Placed.Origin.Z, Rotation->W, Rotation->X, Rotation->Y, Rotation->Z);
	}
}

void FAcNativeSessionWorker::HandleMessage(const uint8* Data, size_t Size, uint32 DecalRecordSequence,
	double Now, bool bAfterPhysics, uint32 StartupAdmission)
{
	uint32 Type = 0;
	if (!AcCore::ReadMessageType(Data, Size, Type))
	{
		return;
	}
	if (Type == AcCore::DddDataMessageType)
	{
		// Patched records go to this server's DAT overlay, never to the installed DATs or the world reducer.
		ReceiveDatPatch(Data, Size, Now);
		return;
	}
	if (FString Operation; AcNativeOperationText::DescribeGameEvent(Data, Size, Operation))
	{
		FAcOperationHistory::Add(Operation);
	}
	if (ObserveAccountNotice(Data, Size))
	{
		return;
	}
	if (Type == AcCore::CharacterLogoffMessageType && (bAwaitingLogoff || PlayerId) &&
		AcCore::DecodeCharacterLogoffResponse(Data, Size))
	{
		ConfirmCharacterLogoff();
		return;
	}
	if (Type == AcCore::CharacterErrorMessageType && PlayerId && Phase != EAcNativeSessionPhase::Closing)
	{
		AcCore::FCharacterError CharacterError;
		if (AcCore::DecodeCharacterError(Data, Size, CharacterError) &&
			AcCore::DoesCharacterErrorEndSession(CharacterError.Error))
		{
			UE_LOG(LogAcNativeSession, Log, TEXT("Server ended the active native character session (error %u)"),
				CharacterError.Error);
			FString Text = CharacterLoginFailureText(CharacterError.Error, true);
			{
				FScopeLock Lock(&UpdateMutex);
				Update.ErrorText = MoveTemp(Text);
			}
			Error = EAcNativeSessionError::ConnectionLost;
			Publish(EAcNativeSessionPhase::Closing);
			Disconnect();
			return;
		}
	}
	if (ObserveLogoffRefusal(Data, Size, Now) || Phase == EAcNativeSessionPhase::Closing)
	{
		return;
	}
	const bool bLoggingOff = Phase == EAcNativeSessionPhase::InWorld && bCharacterLogoffRequested.load();
	if (bLoggingOff && bLogoffConfirmed && Type != AcCore::CharacterListMessageType)
	{
		return; // Preserve the last world frame under the outgoing collapse.
	}
	if (Type == AcCore::TurbineChatMessageType)
	{
		if (Phase == EAcNativeSessionPhase::InWorld)
		{
			HandleRoomChat(Data, Size);
		}
		return;
	}
	if (Phase == EAcNativeSessionPhase::InWorld)
	{
		HandleGameplayText(Data, Size);
		ObserveChess(Data, Size);
		ObserveBarber(Data, Size);
	}
	else if (Phase == EAcNativeSessionPhase::Entering && Type == AcCore::TextboxStringMessageType)
	{
		HoldEntryText(Data, Size);
	}
	if (Phase == EAcNativeSessionPhase::Entering || Phase == EAcNativeSessionPhase::InWorld)
	{
		ObserveConfirmation(Data, Size, Now, DecalRecordSequence);
		if (AcCore::FCreateObject Created; (Type == AcCore::CreateObjectMessageType && AcCore::DecodeCreateObject(Data, Size, Created)) ||
			(Type == AcCore::UpdateObjectMessageType && AcCore::DecodeUpdateObject(Data, Size, Created)))
		{
			// Before the object can reach a frame, so the game thread reads no DAT record for it (#8623).
			WorldAppearance.Prepare(Created, DatDirectory, UpdateMutex);
			// And before the lock below, which the game thread takes every frame: a person's motion table alone takes
			// milliseconds to decode (#9564).
			RemoteMovement.PrepareObject(Created);
			if (const uint32 Script = PlayerMovement.FindSetupDefaultScript(Created.Physics.SetupId))
			{
				DoesScriptPlaySound(Script);
			}
		}
		// Before the lock: the game thread takes it every frame, and a dungeon's collision takes 40 ms to read (#9462).
		PlayerMovement.PrepareArrival(Data, Size);
		RemoteMovement.PrepareMotion(Data, Size);
		PrepareScripts(Data, Size);
		AcCore::FInboundMessage Message;
		bool bApplied = false;
		uint32 LeftContainer = 0;
		{
			FScopeLock Lock(&UpdateMutex);
			const bool bTrackingEntry = Startup.IsTrackingEntry();
			const uint32 OwnedSelection = SelectedObjectId && WorldState.IsItemOwned(SelectedObjectId) ? SelectedObjectId : 0u;
			const uint32 OwnedPreviousSelection = PreviousSelectedObjectId && WorldState.IsItemOwned(PreviousSelectedObjectId)
				? PreviousSelectedObjectId : 0u;
			AcCore::FInboundDispatchObservation Observation;
			const AcCore::EInboundDecode Decode = WorldState.Consume(Data, Size, Message, Now,
				[&](const AcCore::FInboundMessage& Applied)
			{
				bApplied = true;
				if (bTrackingEntry && &Applied != &Message)
				{
					Startup.Reduce(0, Applied, SelectedId, AcCore::EInboundDecode::Decoded, {}, WorldState, true);
				}
				ExternalContainer.Observe(WorldState, Applied);
				const uint32 PreviousVendorId = Vendor.Id;
				const uint32 PreviousVendorResponse = Vendor.Response;
				const uint32 PreviousVendorGeneration = Vendor.Generation;
				AcObserveNativeCommerce(WorldState, Vendor, Trade, Applied);
				if (Vendor.Id && Vendor.Id == PreviousVendorId && Vendor.Response != PreviousVendorResponse)
				{
					PruneDecalVendorBuyLocked();
				}
				// #9637: retail's Handle_VendorInfo (0x566AB0) closes the container outside the pack first.
				if ((Vendor.Id && (Vendor.Response != PreviousVendorResponse || Vendor.Generation != PreviousVendorGeneration)) ||
					ExternalContainer.IsEndedBy(WorldState, Applied))
				{
					LeftContainer = ExternalContainer.EndViewing();
				}
				FAcNativeGameplayText TradeNotice;
				if (Phase == EAcNativeSessionPhase::InWorld && !bCloseRequested.load() &&
					AcProjectNativeTradeCloseNotice(Applied, PlayerId, TradeNotice))
				{
					AppendUiEvent({MoveTemp(TradeNotice)});
				}
				Housing.Observe(WorldState, Applied, Now);
				ObserveAvailableHousesLocked(Applied);
				Book.Observe(WorldState, Applied, Now);
				PublishBookLocked();
				if (PreviousVendorId && !Vendor.Id)
				{
					RecordDecalVendorClose(PreviousVendorId);
				}
				ObserveSocial(Applied);
				ObserveAfkLocked(Applied);
				ObservePlayScriptLocked(Applied, Now);
				ObserveSoundLocked(Applied);
				ObserveEnvironmentLocked(Applied);
				ObserveCharacterLocked(Applied);
				ObserveContractsLocked(Applied, Now);
				ObserveTitlesLocked(Applied);
				if (Applied.bCreatedObjectInstance)
				{
					CombatVictims.NoteCreated(Applied.ObjectId);
				}
				FAcNativeCombatFeedback Feedback;
				if (Phase == EAcNativeSessionPhase::InWorld && !bCloseRequested.load() &&
					AcProjectNativeCombatFeedback(Applied, PlayerId, Feedback))
				{
					// Retail filters hits and evasions as Combat, whatever color they print in, and never a death.
					constexpr uint32 CombatChatType = 6;
					Feedback.OtherId = FindCombatVictimLocked(Applied, Now);
					Feedback.bChatHidden = !(Feedback.Flags & AC_UI_COMBAT_TEXT) && IsChatTypeFilteredLocked(CombatChatType);
					PublishServerChatLocked({MoveTemp(Feedback)}, Data, Size, Now);
				}
				ObserveNearbyDeathLocked(Applied, Now);
				ObservePlayerState(Applied);
				ObserveRoomMembershipLocked(Applied);
				if (AcChangesNativeInventory(Applied))
				{
					++InventoryRevision;
					ObserveSpellEndowment();
					ObserveSplitPlacementLocked(Applied, Now);
					ObserveInventorySelectionLocked(Applied, OwnedSelection, OwnedPreviousSelection, Now);
				}
				ObserveBurdenLocked();
				ObserveCombatAutoTargetLocked(Applied, Now);
				ObserveSelectionQueriesLocked(Applied, Now);
				AcNativeMotionCapture::CaptureLocalPosition(PlayerMovement, Applied, PlayerId, true);
				if (const uint32 MoveTarget = PlayerMovement.Observe(WorldState, Applied, Now))
				{
					Combat.ObserveMoveToObject(MoveTarget);
				}
				AcNativeMotionCapture::CaptureLocalPosition(PlayerMovement, Applied, PlayerId, false);
				ObserveTeleportStampLocked(PlayerMovement.GetTeleportStamp());
				CreatureDeath.Observe(WorldState, Applied, Applied.DeletedObject
					? RemoteMovement.FindDyingCreature(Applied.ObjectId, Applied.DeletedObject->Physics.Timestamps[8])
					: std::nullopt, Now);
				ObserveRemoteMovementLocked(Applied, Now, bAfterPhysics);
			}, &Observation);
			if (Observation.ExpiredSpellId && Phase == EAcNativeSessionPhase::InWorld && !bCloseRequested.load() &&
				!IsChatTypeFilteredLocked(AcNativeMagicChatType))
			{
				const auto Spell = SpellDat.Spells.find(Observation.ExpiredSpellId);
				if (Spell != SpellDat.Spells.end())
				{
					const FString Name = AcDecodeNativeCombatNarrowText(Spell->second.Name);
					FAcNativeGameplayText Line;
					Line.Text = FString::Printf(TEXT("%s%s has expired."), *Name,
						Observation.ExpiredSpellId == AcCore::VitaeSpellId ? TEXT(" penalty") : TEXT(""));
					Line.ChatType = AcNativeMagicChatType;
					AppendUiEvent({MoveTemp(Line)});
				}
			}
			if (bTrackingEntry)
			{
				Startup.Reduce(StartupAdmission, Message, SelectedId, Decode, Observation, WorldState);
			}
		}
		if (LeftContainer)
		{
			SendStopViewing(LeftContainer);
		}
		LogBadPose(Type, Message, Data, Size);
		if (bApplied)
		{
			ObserveServerPopup(Message);
			ObserveAbandonHouseQuery(Message);
			ObserveInventory(Message);
			ObserveInventoryRefusal(Message);
			ObserveSalvage(Message);
			const bool bWasAttacking = Combat.IsAttacking();
			Combat.Observe(Message, PlayerId);
			const auto* CombatEvent = std::get_if<AcCore::FMagicCombatEvent>(&Message.Payload);
			if (CombatEvent && CombatEvent->IsDeathOf(PlayerId))
			{
				RefuseUsesHeldForAttack();
			}
			else if (bWasAttacking && !Combat.IsAttacking())
			{
				// Before the next message: GDLE starts the next attack of a repeat right behind AttackDone (#9623).
				PumpDeferredItemUse(Now);
				PumpHeldRynthItems(Now);
			}
			AcLogNativeEnchantmentUpdate(Message);
			ObserveAppraisal(Message);
		}
	}
	switch (Type)
	{
	case AcCore::CharacterCreateResponseMessageType:
		ObserveCharacterCreation(Data, Size);
		break;
	case AcCore::DddInterrogationMessageType:
	{
		AcCore::FDddInterrogation Interrogation;
		if (AcCore::DecodeDddInterrogation(Data, Size, Interrogation))
		{
			ConfigureOriginalViewTextureDetail(Interrogation.ProductId);
			Startup.MarkLogin(EAcNativeLoginMark::DatInterrogation);
			AnswerDatInterrogation();
		}
		break;
	}
	case AcCore::DddBeginMessageType:
	{
		AcCore::FDddBegin Begin;
		if (AcCore::DecodeDddBegin(Data, Size, Begin))
		{
			BeginDatPatch(Begin, Now);
		}
		break;
	}
	case AcCore::DddEndMessageType:
		if (AcCore::DecodeDddEnd(Data, Size))
		{
			FinishDatNegotiation();
		}
		break;
	case AcCore::DddErrorMessageType:
	{
		AcCore::FDddError DatError;
		if (AcCore::DecodeDddError(Data, Size, DatError))
		{
			if (Phase == EAcNativeSessionPhase::Connecting)
			{
				BeginClose(EAcNativeSessionError::DatNegotiation);
			}
			else if (AcCore::FailWorldDatRequest(DatError.DataType, DatError.DataId))
			{
				UE_LOG(LogAcNativeSession, Warning, TEXT("Native DAT world request %08X (type %u) failed: %u"),
					DatError.DataId, DatError.DataType, DatError.Error);
			}
		}
		break;
	}
	case AcCore::WorldInfoMessageType:
	{
		// The world's name names retail's automatic UI layout file (re/wire/ui-layout-state.md); the shadow keeps it.
		AcCore::FInboundMessage Message;
		FScopeLock Lock(&UpdateMutex);
		WorldState.Consume(Data, Size, Message);
		Update.WorldName = AcDecodeNativeWireText(WorldState.GetWorldName());
		break;
	}
	case AcCore::CharacterListMessageType:
	{
		AcCore::FCharacterList List;
		const bool bReturning = Phase == EAcNativeSessionPhase::ReturningToCharacterList || bLoggingOff;
		if ((Phase == EAcNativeSessionPhase::Connecting || Phase == EAcNativeSessionPhase::CharacterList || bReturning) &&
			AcCore::DecodeCharacterList(Data, Size, List))
		{
			Startup.MarkLogin(EAcNativeLoginMark::RosterDecoded);
			if (bSentDatEnd && (bReturning ? Phase == EAcNativeSessionPhase::ReturningToCharacterList && bLogoffConfirmed
				: IsServerSettled(FPlatformTime::Seconds())))
			{
				PublishRoster(List);
			}
			else
			{
				PendingRoster = std::move(List);
			}
		}
		break;
	}
	case AcCore::CharacterErrorMessageType:
		ObserveCharacterLoginError(Data, Size, bLoggingOff);
		break;
	case AcCore::CharacterDeleteResponseMessageType:
		ObserveCharacterDeletion(Data, Size);
		break;
	case AcCore::EnterGameServerReadyMessageType:
		if (Phase == EAcNativeSessionPhase::Entering && !PlayerId && AcCore::DecodeEnterGameServerReady(Data, Size))
		{
			SendEnterWorld();
		}
		break;
	default:
		break;
	}
	if (std::optional<std::vector<uint8_t>> LoginComplete = TakeInitialLoginComplete(Now))
	{
		ConfirmEnterWorld(std::move(*LoginComplete));
	}
}
