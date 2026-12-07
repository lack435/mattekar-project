#include "AcNativeSessionWorker.h"
#include "AcNativeCasting.h"
#include "AcNativeCombat.h"
#include "AcNativeCommerce.h"
#include "AcNativeInventory.h"
#include "AcNativeMotionCapture.h"

#include "AcCore/AcDatDownloadMessages.h"
#include "AcCore/AcLoginMessages.h"
#include "AcCore/AcShadowState.h"
#include "AcCore/AcTurbineChat.h"
#include "Misc/ScopeLock.h"

static constexpr uint16 DatabaseQueue = 5;

void FAcNativeSessionWorker::FinishDatNegotiation()
{
	if (bSentDatEnd || !Send(DatabaseQueue, Words({AcCore::DddEndMessageType})))
	{
		return;
	}
	bSentDatEnd = true;
	Startup.MarkLogin(EAcNativeLoginMark::DatEndSent);
	if (PendingRoster)
	{
		PublishRoster(*PendingRoster);
		PendingRoster.reset();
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
		return; // Patch payloads never change the installed DATs or enter the world reducer.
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
			CharacterError.Error == AcCore::CharacterErrorSessionEnded)
		{
			UE_LOG(LogAcNativeSession, Log, TEXT("Server ended the active native character session"));
			Error = EAcNativeSessionError::ConnectionLost;
			Publish(EAcNativeSessionPhase::Closing);
			Disconnect();
			return;
		}
	}
	if (Phase == EAcNativeSessionPhase::Closing)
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
		AcCore::FInboundMessage Message;
		bool bApplied = false;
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
				AcObserveNativeCommerce(WorldState, Vendor, Trade, Applied);
				if (Vendor.Id && Vendor.Id == PreviousVendorId && Vendor.Response != PreviousVendorResponse)
				{
					PruneDecalVendorBuyLocked();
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
				ObserveCharacterLocked(Applied);
				ObserveContractsLocked(Applied, Now);
				ObserveTitlesLocked(Applied);
				FAcNativeCombatFeedback Feedback;
				if (Phase == EAcNativeSessionPhase::InWorld && !bCloseRequested.load() &&
					AcProjectNativeCombatFeedback(Applied, PlayerId, Feedback))
				{
					PublishServerChatLocked({MoveTemp(Feedback)}, Data, Size, Now);
				}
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
				ObserveSelectionQueriesLocked(Applied);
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
			if (Observation.ExpiredSpellId && Phase == EAcNativeSessionPhase::InWorld && !bCloseRequested.load())
			{
				const auto Spell = SpellDat.Spells.find(Observation.ExpiredSpellId);
				if (Spell != SpellDat.Spells.end())
				{
					const FString Name = AcDecodeNativeCombatNarrowText(Spell->second.Name);
					FAcNativeGameplayText Line;
					Line.Text = FString::Printf(TEXT("%s has expired."), *Name);
					Line.ChatType = AcNativeMagicChatType;
					AppendUiEvent({MoveTemp(Line)});
				}
			}
			if (bTrackingEntry)
			{
				Startup.Reduce(StartupAdmission, Message, SelectedId, Decode, Observation, WorldState);
			}
		}
		if (bApplied)
		{
			ObserveServerPopup(Message);
			ObserveAbandonHouseQuery(Message);
			ObserveInventory(Message);
			ObserveSalvage(Message);
			Combat.Observe(Message, PlayerId);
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
			Send(DatabaseQueue, Words({AcCore::DddInterrogationResponseMessageType, 2u, 0u, 0u, 0u}));
		}
		break;
	}
	case AcCore::DddBeginMessageType:
	{
		AcCore::FDddBegin Begin;
		if (AcCore::DecodeDddBegin(Data, Size, Begin))
		{
			// Continue using the installed DATs even when the server offers patched records.
			FinishDatNegotiation();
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
			BeginClose(EAcNativeSessionError::DatNegotiation);
		}
		break;
	}
	case AcCore::WorldInfoMessageType:
	{
		// The world's name names retail's automatic UI layout file (re/wire/ui-layout-state.md); the shadow keeps it.
		AcCore::FInboundMessage Message;
		FScopeLock Lock(&UpdateMutex);
		WorldState.Consume(Data, Size, Message);
		Update.WorldName = UTF8_TO_TCHAR(WorldState.GetWorldName().c_str());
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
			if (bSentDatEnd && (!bReturning || (Phase == EAcNativeSessionPhase::ReturningToCharacterList && bLogoffConfirmed)))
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
	if (std::optional<std::vector<uint8_t>> LoginComplete = TakeInitialLoginComplete())
	{
		ConfirmEnterWorld(std::move(*LoginComplete));
	}
}
