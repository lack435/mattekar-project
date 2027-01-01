#include "AcNativeSessionWorker.h"

#include "AcCore/AcCombatGameplay.h"
#include "AcCore/AcPlayerStateActions.h"
#include "AcNativeCommerce.h"
#include "AcNativeDecalChannel.h"
#include "AcNativeGameplay.h"
#include "Misc/ScopeLock.h"

#include <variant>

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

void FAcNativeSessionWorker::PumpGameplay(double Now)
{
	ExpireSquelch(Now);
	ExpireChatReceipts(Now);
	ExpireAbandonHouseQuery(Now);
	TickHousing(Now);
	TickApproachRanges(Now);
	TickBook(Now);
	PumpCharacterAdvance(Now);
	PumpTitleSelection();
	TickSelectionIndicator();
	TickUseHint(Now);
	TickLinkStatus(Now);
	ExpireSalvage(Now);
	ExpireCraftingPrompt(Now);
	ResumeInventoryWield(Now);
	ResumeConfirmedCraftUse(Now);
	ExpireSpellCast(Now);
	ExpireInventory(Now);
	ExpireTimedOutAttack(Now);
	PumpDeferredItemUse(Now);
	PumpHeldSpellCast(Now);
	PumpAppraisals(Now);
	FAcNativeGameplayCommand Command;
	uint32 Selection = 0;
	const TCHAR* CombatNotice = nullptr;
	bool bHasCommand = false;
	{
		FScopeLock Lock(&UpdateMutex);
		ExternalContainer.ExpireOpen(Now);
		AcExpireNativeTrade(WorldState, Trade, Now);
		if (bCloseRequested.load())
		{
			return;
		}
		const bool bInPortal = PlayerMovement.GetPendingTeleport().has_value();
		PumpSelectionLogLocked();
		PumpSelectionRangeLocked(Now, bInPortal);
		PumpCombatAutoTargetLocked(Now, bInPortal);
		bHasCommand = GameplayCommands.Dequeue(Command);
		Selection = SelectedObjectId;
		if (const FAcNativeCombatInput* Input = std::get_if<FAcNativeCombatInput>(&Command))
		{
			Combat.ObserveCombatMode(AcCore::GetPlayerCombatMode(WorldState),
				PlayerState ? AcCore::GetPlayerOptionBits(PlayerState->GetOptions()) : 0);
			CombatNotice = Combat.ApplyInput(*Input, WorldState, PlayerMovement.GetCombatMotion(WorldState), Selection, Now);
			PublishedRequestedCombatMode = Combat.GetRequestedMode();
			if (Decal)
			{
				// VTank attacks at the requested power it reads in retail's combat system, the player's slider unless
				// it wrote its own: the plugin host keeps its receiver's copy in step with this (MATTEKAR-2G).
				Decal->PublishRequestedAttackPower(Combat.GetDesiredPower());
			}
		}
	}
	if (!bHasCommand)
	{
		// After every command already given: one of them may call the waiting cast off.
		PumpNextSpellCast(Now);
		return;
	}
	if (const FAcNativeChatCommand* Chat = std::get_if<FAcNativeChatCommand>(&Command))
	{
		SendChat(*Chat, Now);
	}
	else if (const FAcNativeInventoryCommand* Inventory = std::get_if<FAcNativeInventoryCommand>(&Command))
	{
		SendInventory(*Inventory, Now);
	}
	else if (const FAcNativeAppraiseCommand* Appraise = std::get_if<FAcNativeAppraiseCommand>(&Command))
	{
		SendAppraise(Appraise->ObjectId);
	}
	else if (const FAcNativeInscriptionCommand* Inscription = std::get_if<FAcNativeInscriptionCommand>(&Command))
	{
		SendInscription(*Inscription);
	}
	else if (const EAcNativeMovementAction* Movement = std::get_if<EAcNativeMovementAction>(&Command))
	{
		ApplyMovementAction(*Movement, Now);
	}
	else if (const FAcNativeSelectionKeyCommand* SelectionKey = std::get_if<FAcNativeSelectionKeyCommand>(&Command))
	{
		ApplySelectionKey(SelectionKey->RetailAction, Now);
	}
	else if (const FAcNativeFocusCommand* Focus = std::get_if<FAcNativeFocusCommand>(&Command))
	{
		ApplyFocusAction(*Focus, Now);
	}
	else if (const FAcNativeAnimationEmoteCommand* Emote = std::get_if<FAcNativeAnimationEmoteCommand>(&Command))
	{
		ApplyAnimationEmote(Emote->Command, Now);
	}
	else if (const FAcNativeAbandonContractCommand* Abandon = std::get_if<FAcNativeAbandonContractCommand>(&Command))
	{
		SendAbandonContract(Abandon->ContractId);
	}
	else if (const FAcNativeCombatInput* CombatInput = std::get_if<FAcNativeCombatInput>(&Command))
	{
		PostGameplayNotice(CombatNotice);
		if (CombatInput->Kind == EAcNativeCombatInputKind::Cancel || CombatInput->Kind == EAcNativeCombatInputKind::Toggle)
		{
			NextCast.Drop(TEXT("the player called it off"));
		}
		if (CombatInput->OpeningSpellId && IsMagicStancePending())
		{
			DispatchSpellCast({CombatInput->OpeningSpellId}, CombatInput->TargetId, Now);
		}
	}
	else if (const FAcNativeCastCommand* Cast = std::get_if<FAcNativeCastCommand>(&Command))
	{
		DispatchSpellCast(*Cast, Cast->TargetId ? Cast->TargetId : Selection, Now);
	}
	else if (const FAcNativeVendorCommand* VendorCommand = std::get_if<FAcNativeVendorCommand>(&Command))
	{
		SendVendor(*VendorCommand, Now);
	}
	else if (const FAcNativeTradeCommand* TradeCommand = std::get_if<FAcNativeTradeCommand>(&Command))
	{
		SendTrade(*TradeCommand, Now);
	}
	else if (const FAcNativeHousingPayment* Payment = std::get_if<FAcNativeHousingPayment>(&Command))
	{
		SendHousingPayment(*Payment, Now);
	}
	else if (const FAcNativeHousingManagement* Management = std::get_if<FAcNativeHousingManagement>(&Command))
	{
		SendHousingManagement(*Management, Now);
	}
	else if (const FAcNativeBookCommand* BookCommand = std::get_if<FAcNativeBookCommand>(&Command))
	{
		ApplyBookRequest(*BookCommand);
	}
	else if (const AcMiniGameRequest* ChessCommand = std::get_if<AcMiniGameRequest>(&Command))
	{
		SendChess(*ChessCommand);
	}
	else if (const AcBarberRequest* BarberCommand = std::get_if<AcBarberRequest>(&Command))
	{
		ApplyBarberRequest(*BarberCommand);
	}
	else if (const FAcNativeSalvageCommand* SalvageCommand = std::get_if<FAcNativeSalvageCommand>(&Command))
	{
		SendSalvage(*SalvageCommand, Now);
	}
	else if (const FAcNativeConfirmationAnswer* Answer = std::get_if<FAcNativeConfirmationAnswer>(&Command))
	{
		SendConfirmation(*Answer, Now);
	}
	else if (const FAcNativeSocialCommand* SocialCommand = std::get_if<FAcNativeSocialCommand>(&Command))
	{
		SendSocial(*SocialCommand);
	}
	else if (const FAcNativePlayerStateCommand* Edit = std::get_if<FAcNativePlayerStateCommand>(&Command))
	{
		ApplyPlayerState(*Edit, Now);
	}
	else if (const FAcNativeServerDialogAnswer* DialogAnswer = std::get_if<FAcNativeServerDialogAnswer>(&Command))
	{
		SendServerDialogAnswer(*DialogAnswer);
	}
	else if (const EAcNativeClientQuestionAction* Question = std::get_if<EAcNativeClientQuestionAction>(&Command))
	{
		BeginClientQuestion(*Question, Now);
	}
}
