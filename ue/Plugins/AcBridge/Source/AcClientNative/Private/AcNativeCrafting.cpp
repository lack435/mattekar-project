#include "AcNativeSessionWorker.h"

#include "AcCore/AcItemNames.h"
#include "AcCore/AcRynthLink.h"
#include "AcNativeSession.h"
#include "Misc/ScopeLock.h"

#include <algorithm>
#include <limits>

static constexpr uint32 Retained = 0x01000000u;
static constexpr uint32 SalvageBagItemType = 0x40000000u;

static const AcCore::FPublicWeenieDesc* FindDescription(const AcCore::FShadowState& World, uint32 Id)
{
	const auto Found = World.GetObjects().find(Id);
	return Found == World.GetObjects().end() ? nullptr : &Found->second.Description.Weenie;
}

static std::map<uint32, AcCore::FSalvageItemView> ProjectSalvageItems(const AcCore::FShadowState& World)
{
	std::map<uint32, AcCore::FSalvageItemView> Result;
	std::map<uint32, std::vector<std::pair<uint32, uint32>>> ContainedItems;
	Result[World.GetPlayerId()].bOwned = true;
	for (const auto& [Id, Placement] : World.GetItems())
	{
		if (!World.IsItemOwned(Id))
		{
			continue;
		}
		if (const AcCore::FPublicWeenieDesc* Description = FindDescription(World, Id))
		{
			Result.emplace(Id, AcCore::FSalvageItemView{
				Description->MaterialType, Description->Structure, true, (Description->DescriptionFlags & Retained) != 0, {}});
		}
		if (Placement.ParentId && !Placement.bWielded)
		{
			ContainedItems[Placement.ParentId].emplace_back(
				Placement.InventoryOrdinal.value_or(std::numeric_limits<uint32>::max()), Id);
		}
	}
	for (auto& [ParentId, Items] : ContainedItems)
	{
		if (auto Parent = Result.find(ParentId); Parent != Result.end())
		{
			std::sort(Items.begin(), Items.end());
			for (const auto& Item : Items)
			{
				Parent->second.Contents.push_back(Item.second);
			}
		}
	}
	return Result;
}

static bool HasSalvageContents(uint32 ItemId, const std::map<uint32, AcCore::FSalvageItemView>& Items)
{
	const auto Item = Items.find(ItemId);
	return Item != Items.end() && !Item->second.Contents.empty();
}

static const TCHAR* SalvageRefusalText(AcCore::ESalvageRefusal Refusal)
{
	using AcCore::ESalvageRefusal;
	switch (Refusal)
	{
	case ESalvageRefusal::PanelClosed: return TEXT("Use an Ust to start salvaging.");
	case ESalvageRefusal::MissingObject: return TEXT("That item is unavailable.");
	case ESalvageRefusal::NotOwned: return TEXT("You must own that item.");
	case ESalvageRefusal::AlreadyStaged: return TEXT("That item is already staged.");
	case ESalvageRefusal::StructureLimit: return TEXT("That bag is full.");
	case ESalvageRefusal::DifferentMaterial: return TEXT("This salvage is limited to one material.");
	case ESalvageRefusal::Retained: return TEXT("Retained items cannot be salvaged.");
	case ESalvageRefusal::InvalidMaterial: return TEXT("That item cannot be salvaged.");
	default: return TEXT("");
	}
}

void FAcNativeSessionWorker::OpenSalvage(uint32 ObjectId)
{
	FScopeLock Lock(&UpdateMutex);
	Salvage.Open(ObjectId);
	SalvageTool = ObjectId;
	++SalvageGeneration;
}

FAcNativeSalvagePanel FAcNativeSessionWorker::CopySalvagePanel() const
{
	FScopeLock Lock(&UpdateMutex);
	FAcNativeSalvagePanel Panel;
	Panel.Generation = SalvageGeneration;
	Panel.ToolId = SalvageTool;
	Panel.bSalvageMultiple = IsPlayerOptionEnabled(AC_PLAYER_OPTION_SALVAGE_MULTIPLE);
	for (uint32 Id : Salvage.GetStagedItems())
	{
		Panel.StagedItems.Add(Id);
	}
	return Panel;
}

bool FAcNativeSessionWorker::EditSalvage(uint32 Generation, uint32 ItemId, bool bStage, bool bPreview,
	FString& OutReason)
{
	FScopeLock Lock(&UpdateMutex);
	OutReason.Reset();
	if (Generation != SalvageGeneration || !SalvageTool || bCloseRequested.load())
	{
		OutReason = SalvageRefusalText(AcCore::ESalvageRefusal::PanelClosed);
		return false;
	}
	if (SalvageRequest.IsSet())
	{
		OutReason = TEXT("Wait for the salvage to finish.");
		return false;
	}
	if (!bStage)
	{
		return bPreview ? Salvage.IsStaged(ItemId) : Salvage.Remove(ItemId);
	}
	return StageSalvageItemLocked(ItemId, bPreview, true, OutReason);
}

void FAcNativeSessionWorker::StageDecalSalvageItem(uint32 ItemId)
{
	FScopeLock Lock(&UpdateMutex);
	if (ItemId && SalvageTool && !SalvageRequest.IsSet() && !bCloseRequested.load())
	{
		FString Reason;
		StageSalvageItemLocked(ItemId, false, false, Reason);
	}
}

bool FAcNativeSessionWorker::StageSalvageItemLocked(uint32 ItemId, bool bPreview,
	bool bExpandContents, FString& OutReason)
{
	const std::map<uint32, AcCore::FSalvageItemView> Items = ProjectSalvageItems(WorldState);
	if (!bExpandContents && HasSalvageContents(ItemId, Items))
	{
		return false;
	}
	AcCore::FSalvagePanel Candidate = Salvage;
	const AcCore::ESalvageRefusal Refusal = Candidate.Stage(ItemId, Items,
		IsPlayerOptionEnabled(AC_PLAYER_OPTION_SALVAGE_MULTIPLE));
	if (Refusal != AcCore::ESalvageRefusal::None)
	{
		OutReason = SalvageRefusalText(Refusal);
		return false;
	}
	if (Candidate.GetStagedItems().size() > AC_CRAFTING_MAX_ITEMS)
	{
		OutReason = TEXT("The salvage strip is full.");
		return false;
	}
	if (!bPreview)
	{
		Salvage = std::move(Candidate);
	}
	return true;
}

void FAcNativeSessionWorker::CloseSalvage(uint32 Generation)
{
	FScopeLock Lock(&UpdateMutex);
	if (Generation == SalvageGeneration && !SalvageRequest.IsSet())
	{
		Salvage.Close();
		SalvageTool = 0;
	}
}

EAcNativeGameplayResult FAcNativeSessionWorker::RequestSalvage(const FAcNativeSalvageCommand& Command)
{
	FScopeLock Lock(&UpdateMutex);
	return QueueSalvageLocked(Command);
}

void FAcNativeSessionWorker::SubmitDecalSalvage()
{
	FScopeLock Lock(&UpdateMutex);
	QueueSalvageLocked({0, SalvageGeneration});
}

EAcNativeGameplayResult FAcNativeSessionWorker::QueueSalvageLocked(const FAcNativeSalvageCommand& Command)
{
	if (bCloseRequested.load() || Update.Phase != EAcNativeSessionPhase::InWorld ||
		Command.PanelGeneration != SalvageGeneration || !SalvageTool || Salvage.GetStagedItems().empty())
	{
		return EAcNativeGameplayResult::Unavailable;
	}
	if (SalvageRequest.IsSet() || IsInventoryBusyLocked())
	{
		return EAcNativeGameplayResult::Busy;
	}
	const EAcNativeGameplayResult Result = GameplayCommands.Enqueue(Command);
	if (Result == EAcNativeGameplayResult::Queued)
	{
		SalvageRequest = Command.RequestId;
	}
	return Result;
}

void FAcNativeSessionWorker::SendSalvage(const FAcNativeSalvageCommand& Command, double Now)
{
	std::optional<AcCore::FCreateTinkeringTool> Request;
	{
		FScopeLock Lock(&UpdateMutex);
		if (Command.PanelGeneration == SalvageGeneration && WorldState.IsItemOwned(SalvageTool))
		{
			Request = Salvage.TakeRequest();
		}
	}
	SendSalvageRequest(Request, Command.RequestId, Now);
}

AcCore::RynthLink::EActionStatus FAcNativeSessionWorker::RunRynthSalvage(
	const AcCore::RynthLink::FAction& Action, double Now)
{
	using AcCore::RynthLink::EActionStatus;
	std::optional<AcCore::FCreateTinkeringTool> Request;
	{
		FScopeLock Lock(&UpdateMutex);
		if (SalvageRequest.IsSet() || IsInventoryBusyLocked())
		{
			return EActionStatus::Busy;
		}
		const AcCore::FPublicWeenieDesc* Tool = FindDescription(WorldState, Action.Object);
		if (!Tool || !(Tool->ItemType & AcCore::SalvageToolItemType) || !WorldState.IsItemOwned(Action.Object) ||
			!Salvage.GetStagedItems().empty() || Action.Items.empty())
		{
			return EActionStatus::Refused;
		}

		const bool bMatchingPanel = SalvageTool == Action.Object;
		if (bMatchingPanel && Action.Items.size() > AC_CRAFTING_MAX_ITEMS)
		{
			return EActionStatus::Refused;
		}
		const bool bAllowMultiple = !bMatchingPanel || IsPlayerOptionEnabled(AC_PLAYER_OPTION_SALVAGE_MULTIPLE);
		const std::map<uint32, AcCore::FSalvageItemView> Items = ProjectSalvageItems(WorldState);
		AcCore::FSalvagePanel Candidate;
		Candidate.Open(Action.Object);
		for (const uint32 ItemId : Action.Items)
		{
			if (HasSalvageContents(ItemId, Items) ||
				Candidate.Stage(ItemId, Items, bAllowMultiple) != AcCore::ESalvageRefusal::None)
			{
				return EActionStatus::Refused;
			}
		}
		// The panel submits in reverse slot order. A direct request preserves Rynth's wire order.
		Request = bMatchingPanel ? Candidate.TakeRequest() : AcCore::FCreateTinkeringTool{Action.Object, Action.Items};
		SalvageRequest = 0;
	}
	return SendSalvageRequest(Request, 0, Now) ? EActionStatus::Accepted : EActionStatus::Refused;
}

bool FAcNativeSessionWorker::SendSalvageRequest(const std::optional<AcCore::FCreateTinkeringTool>& Request,
	uint64 RequestId, double Now)
{
	if (Request)
	{
		FScopeLock Lock(&UpdateMutex);
		TrackSalvageCombinationLocked(*Request);
	}
	const uint32 Sequence = LastActionSequence.load() + 1u;
	if (Request && SendGameAction(Sequence,
		AcCore::EncodeInventoryAction(Sequence, AcCore::EInventoryActionType::CreateTinkeringTool, *Request)))
	{
		bAwaitingSalvageResult = true;
		SalvageDeadline = Now + InventoryResponseSeconds;
		return true;
	}
	FScopeLock Lock(&UpdateMutex);
	SetSalvageResultLocked(RequestId, AC_CRAFTING_TERMINAL_REJECTED, AC_CRAFTING_ERROR_NATIVE_NOT_READY);
	SalvageRequest.Reset();
	SalvageCombination.Reset();
	return false;
}

void FAcNativeSessionWorker::SetSalvageResultLocked(uint64 RequestId, uint32 TerminalState, uint32 ErrorCode)
{
	if (!RequestId)
	{
		return;
	}
	SalvageResult = {};
	SalvageResult.request_id_lo = static_cast<uint32>(RequestId);
	SalvageResult.request_id_hi = static_cast<uint32>(RequestId >> 32);
	SalvageResult.terminal_state = TerminalState;
	SalvageResult.error_code = ErrorCode;
}

static const TCHAR* SalvageSkillName(uint32 SkillId)
{
	switch (SkillId)
	{
	case 18u: return TEXT("Item Tinkering");
	case 28u: return TEXT("Weapon Tinkering");
	case 29u: return TEXT("Armor Tinkering");
	case 30u: return TEXT("Magic Item Tinkering");
	default: return nullptr;
	}
}

void FAcNativeSessionWorker::ObserveSalvage(const AcCore::FInboundMessage& Message)
{
	const auto* Event = std::get_if<AcCore::FInventoryEvent>(&Message.Payload);
	if (Event && Event->Envelope.ObjectId == PlayerId && Event->Type == AcCore::EInventoryEventType::SalvageResult)
	{
		FScopeLock Lock(&UpdateMutex);
		const AcCore::FSalvageResult& Result = std::get<AcCore::FSalvageResult>(Event->Payload);
		if (const TCHAR* SkillName = SalvageSkillName(Result.SkillId))
		{
			for (const AcCore::FSalvagedMaterial& Material : Result.Materials)
			{
				const std::string_view Name = AcCore::GetMaterialName(Material.Material);
				if (Material.Units <= 0 || Name.empty() || !FMath::IsFinite(Material.Workmanship))
				{
					continue;
				}
				FAcNativeGameplayText Line;
				Line.Text = FString::Printf(TEXT("You obtain %d %s (ws %.2f) using your knowledge of %s."),
					Material.Units, UTF8_TO_TCHAR(Name.data()), Material.Workmanship, SkillName);
				Line.ChatType = 0;
				AppendUiEvent({MoveTemp(Line)});
			}
		}
		if (bAwaitingSalvageResult)
		{
			CompleteSalvageLocked(Result);
		}
	}
	else if (bAwaitingSalvageResult && SalvageCombination.IsSet() && (Message.Type.Opcode == AcCore::CreateObjectMessageType ||
		(Event && (Event->Type == AcCore::EInventoryEventType::Remove || Event->Type == AcCore::EInventoryEventType::PutInContainer))))
	{
		FScopeLock Lock(&UpdateMutex);
		ObserveSalvageCombinationLocked(Message, Event);
	}
}

void FAcNativeSessionWorker::TrackSalvageCombinationLocked(const AcCore::FCreateTinkeringTool& Request)
{
	if (Request.Items.size() < 2u)
	{
		return;
	}
	FPendingSalvageCombination Combination;
	for (uint32 Id : Request.Items)
	{
		const AcCore::FPublicWeenieDesc* Description = FindDescription(WorldState, Id);
		if (!Description || (Description->ItemType & SalvageBagItemType) == 0 || !Description->MaterialType ||
			!Description->Structure || Description->Structure >= 100 || !WorldState.IsItemOwned(Id))
		{
			return;
		}
		Combination.RemainingInputs.Add(Id);
		Combination.ExpectedUnits.FindOrAdd(Description->MaterialType) += Description->Structure;
	}
	for (const auto& [Id, Object] : WorldState.GetObjects())
	{
		const AcCore::FPublicWeenieDesc& Description = Object.Description.Weenie;
		if ((Description.ItemType & SalvageBagItemType) != 0 && Combination.ExpectedUnits.Contains(Description.MaterialType))
		{
			Combination.KnownBags.Add(Id);
		}
	}
	SalvageCombination = MoveTemp(Combination);
}

void FAcNativeSessionWorker::ObserveSalvageCombinationLocked(const AcCore::FInboundMessage& Message,
	const AcCore::FInventoryEvent* Event)
{
	// Stock ACE combines partial bags through inventory changes alone. Require the exact
	// removals and matching new owned bags before releasing this otherwise unanswered request.
	FPendingSalvageCombination& Combination = SalvageCombination.GetValue();
	if (Event && Event->Type == AcCore::EInventoryEventType::Remove &&
		(!Event->Envelope.ObjectId || Event->Envelope.ObjectId == PlayerId))
	{
		const uint32 Id = std::get<uint32>(Event->Payload);
		if (WorldState.IsItemOwned(Id) || !Combination.RemainingInputs.Remove(Id))
		{
			return;
		}
	}
	else if (Message.Type.Opcode == AcCore::CreateObjectMessageType)
	{
		const AcCore::FCreateObject& Created = std::get<AcCore::FCreateObject>(Message.Payload);
		const AcCore::FPublicWeenieDesc& Description = Created.Weenie;
		if ((Description.ItemType & SalvageBagItemType) == 0 ||
			!Combination.ExpectedUnits.Contains(Description.MaterialType) || Combination.KnownBags.Contains(Created.ObjectId))
		{
			return;
		}
		// Completion must count every bag, even when the UI result buffer has fewer rows.
		Combination.CreatedBags.Add(Created.ObjectId);
	}
	else if (!Event || Event->Envelope.ObjectId != PlayerId || Event->Type != AcCore::EInventoryEventType::PutInContainer ||
		!Combination.CreatedBags.Contains(std::get<AcCore::FPutInContainerEvent>(Event->Payload).Placement.ItemId))
	{
		return;
	}
	if (!Combination.RemainingInputs.IsEmpty())
	{
		return;
	}
	TMap<uint32, uint32> RemainingUnits = Combination.ExpectedUnits;
	AcCore::FSalvageResult Result;
	for (uint32 Id : Combination.CreatedBags)
	{
		const AcCore::FPublicWeenieDesc* Description = FindDescription(WorldState, Id);
		if (!Description || !WorldState.IsItemOwned(Id))
		{
			continue;
		}
		uint32* Units = RemainingUnits.Find(Description->MaterialType);
		if (!Units || (Description->ItemType & SalvageBagItemType) == 0 ||
			!Description->Structure || Description->Structure > *Units)
		{
			return;
		}
		*Units -= Description->Structure;
		Result.Materials.push_back({Description->MaterialType, Description->Workmanship, Description->Structure});
	}
	for (const TPair<uint32, uint32>& Material : RemainingUnits)
	{
		if (Material.Value != 0)
		{
			return;
		}
	}
	CompleteSalvageLocked(Result);
}

void FAcNativeSessionWorker::CompleteSalvageLocked(const AcCore::FSalvageResult& Result)
{
	const uint64 RequestId = SalvageRequest.Get(0);
	SalvageRequest.Reset();
	SalvageDeadline = 0.0;
	bAwaitingSalvageResult = false;
	SalvageCombination.Reset();
	if (!RequestId)
	{
		return;
	}
	SetSalvageResultLocked(RequestId, AC_CRAFTING_TERMINAL_SUCCEEDED, AC_CRAFTING_ERROR_NONE);
	SalvageResult.flags = AC_CRAFTING_RESULT_TERMINAL | AC_CRAFTING_RESULT_AUTHORITATIVE;
	SalvageResult.skill_used = Result.SkillId;
	SalvageResult.augmentation_bonus = FMath::Max(0, Result.AugmentationBonus);
	for (uint32 Id : Result.UnsalvageableItems)
	{
		if (SalvageResult.unsuitable_count == AC_CRAFTING_MAX_RESULT_ROWS)
		{
			break;
		}
		SalvageResult.unsuitable_iids[SalvageResult.unsuitable_count++] = Id;
	}
	for (const AcCore::FSalvagedMaterial& Material : Result.Materials)
	{
		if (SalvageResult.material_count == AC_CRAFTING_MAX_RESULT_ROWS)
		{
			break;
		}
		SalvageResult.materials[SalvageResult.material_count++] = {
			Material.Material, static_cast<uint32>(FMath::Max(0, Material.Units)), Material.Workmanship};
	}
}

void FAcNativeSessionWorker::ExpireSalvage(double Now)
{
	if (!SalvageDeadline || Now < SalvageDeadline)
	{
		return;
	}
	FScopeLock Lock(&UpdateMutex);
	// The server result has no request id. Keep this request reserved until its
	// result arrives or this character session ends.
	SetSalvageResultLocked(SalvageRequest.Get(0), AC_CRAFTING_TERMINAL_INDETERMINATE,
		AC_CRAFTING_ERROR_TIMEOUT);
	SalvageDeadline = 0.0;
}

bool FAcNativeSessionWorker::TakeSalvageResult(AcCraftingOperationResult& Out)
{
	FScopeLock Lock(&UpdateMutex);
	if (!SalvageResult.terminal_state)
	{
		return false;
	}
	Out = SalvageResult;
	SalvageResult = {};
	return true;
}

bool FAcNativeSessionWorker::PlanTargetedInventoryUse(const AcCore::FInventoryIntent& Intent, double Now)
{
	const AcCore::FPublicWeenieDesc* Source = FindDescription(WorldState, Intent.ItemId);
	const AcCore::FPublicWeenieDesc* Target = FindDescription(WorldState, Intent.TargetId);
	// A plugin's use (Decal's, or Rynth's sent inside RunRynthActions) gets its answer at once, never a local prompt.
	const bool bPluginUse = DecalInventoryTicket || RynthSend.bActive;
	AcCore::FCraftTargetDecision Decision;
	{
		FScopeLock Lock(&UpdateMutex);
		Decision = AcCore::PlanCraftTarget(PlayerId,
			{Intent.ItemId, Source, WorldState.IsItemOwned(Intent.ItemId)},
			{Intent.TargetId, Target, Intent.TargetId == PlayerId || WorldState.IsItemOwned(Intent.TargetId),
				Salvage.IsStaged(Intent.TargetId) || WorldState.GetTrade().SelfItems.count(Intent.TargetId) != 0 ||
				WorldState.GetTrade().PartnerItems.count(Intent.TargetId) != 0},
			!bPluginUse && IsPlayerOptionEnabled(AC_PLAYER_OPTION_USE_CRAFT_SUCCESS_DIALOG));
	}
	if (std::holds_alternative<AcCore::ECraftTargetRefusal>(Decision))
	{
		FinishInventory(AC_INVENTORY_OPERATION_FAILED, AC_INVENTORY_ERROR_NATIVE_REJECTED, 0,
			TEXT("You cannot use that item on this target."));
		return false;
	}
	if (CraftingPrompt.bActive)
	{
		FinishInventory(AC_INVENTORY_OPERATION_FAILED, AC_INVENTORY_ERROR_NATIVE_NOT_READY, 0,
			TEXT("Answer the pending crafting question first."));
		return false;
	}
	AcCore::FLocalCraftConfirmation* Prompt = std::get_if<AcCore::FLocalCraftConfirmation>(&Decision);
	if (Prompt && bPluginUse)
	{
		FinishInventory(AC_INVENTORY_OPERATION_FAILED, AC_INVENTORY_ERROR_NOT_IMPLEMENTED, 0);
		return false;
	}
	PostInventoryUseNotice(Intent.ItemId, Intent.TargetId);
	if (Prompt)
	{
		PendingInventory = {};
		LocalCraftConfirmation = std::move(*Prompt);
		FScopeLock Lock(&UpdateMutex);
		const uint32 Generation = CraftingPrompt.Generation + 1;
		CraftingPrompt = {};
		CraftingPrompt.Generation = Generation;
		CraftingPrompt.RequestId = PendingInventoryRequestId;
		CraftingPrompt.SourceId = Intent.ItemId;
		CraftingPrompt.TargetId = Intent.TargetId;
		CraftingPrompt.bActive = true;
		CraftingPrompt.Text = UTF8_TO_TCHAR(LocalCraftConfirmation->Prompt.c_str());
		CraftingPromptDeadline = Now + CraftQuestionSeconds;
		return false;
	}
	return true;
}

bool FAcNativeSessionWorker::CopyCraftingPrompt(uint32& InOutRevision, FAcNativeCraftingPrompt& Out) const
{
	FScopeLock Lock(&UpdateMutex);
	if (CraftingPrompt.Generation == InOutRevision)
	{
		return false;
	}
	Out = CraftingPrompt;
	if (Out.bServerChance)
	{
		Out.bActive &= !bCraftingAnswerSent && !IsDecalPromptDeferred(CraftChanceType, Out.ServerContext);
	}
	InOutRevision = Out.Generation;
	return true;
}

void FAcNativeSessionWorker::ExpireCraftingPrompt(double Now)
{
	// The server can complete a craft without ConfirmationDone. Once answered,
	// release this reservation on the next pump so another craft can start.
	if (CraftingPrompt.bActive && (bCraftingAnswerSent || Now >= CraftingPromptDeadline))
	{
		if (CraftingPrompt.bServerChance && !bCraftingAnswerSent)
		{
			SendServerConfirmation(CraftChanceType, CraftingPrompt.ServerContext, false);
		}
		if (LocalCraftConfirmation)
		{
			LocalCraftConfirmation.reset();
			FinishInventory(AC_INVENTORY_OPERATION_CANCELLED, AC_INVENTORY_ERROR_NONE, 0);
		}
		AdvanceCraftingPrompt(Now);
	}
}

void FAcNativeSessionWorker::AdvanceCraftingPrompt(double Now)
{
	PendingCraftChances.RemoveAll([this, Now](const FPendingCraftChance& Prompt)
	{
		if (Now < Prompt.Deadline)
		{
			return false;
		}
		SendServerConfirmation(CraftChanceType, Prompt.Context, false);
		return true;
	});
	FScopeLock Lock(&UpdateMutex);
	const uint32 Generation = CraftingPrompt.Generation + 1;
	CraftingPrompt = {};
	CraftingPrompt.Generation = Generation;
	bCraftingAnswerSent = false;
	if (!PendingCraftChances.IsEmpty())
	{
		FPendingCraftChance& Next = PendingCraftChances[0];
		CraftingPrompt.ServerContext = Next.Context;
		CraftingPrompt.Text = MoveTemp(Next.Text);
		CraftingPrompt.bActive = true;
		CraftingPrompt.bServerChance = true;
		CraftingPromptDeadline = Next.Deadline;
		PendingCraftChances.RemoveAt(0);
	}
}

void FAcNativeSessionWorker::ObserveConfirmation(const uint8* Data, size_t Size, double Now, uint32 DecalRecordSequence)
{
	AcCore::FConfirmationEvent Event;
	if (!PlayerId || !AcCore::DecodeConfirmationEvent(Data, Size, Event) || Event.Envelope.ObjectId != PlayerId)
	{
		return;
	}
	if (ObserveServerQuestion(Event, DecalRecordSequence, Now))
	{
		return;
	}
	ObserveDecalConfirmation(Event, DecalRecordSequence, Now);
	if (Event.Type != CraftChanceType)
	{
		ObserveSocialConfirmation(Event);
		return;
	}
	if (Event.Envelope.EventType == AcCore::ConfirmationDoneEventType)
	{
		PendingCraftChances.RemoveAll([&Event](const FPendingCraftChance& Prompt) { return Prompt.Context == Event.Context; });
		if (CraftingPrompt.bActive && CraftingPrompt.bServerChance && CraftingPrompt.ServerContext == Event.Context)
		{
			AdvanceCraftingPrompt(Now);
		}
		return;
	}
	const std::optional<std::string> Text = AcCore::BuildCraftSuccessPrompt(Event);
	if (!Text || (CraftingPrompt.bActive && CraftingPrompt.bServerChance && CraftingPrompt.ServerContext == Event.Context) ||
		PendingCraftChances.ContainsByPredicate([&Event](const FPendingCraftChance& Prompt) { return Prompt.Context == Event.Context; }))
	{
		return;
	}
	// The retail inventory path counts its 30 seconds from the use request, not
	// from the later question. Waiting another 30 seconds can miss the server's deadline.
	const double QuestionDeadline = CraftingRequestDeadline > 0.0 ? CraftingRequestDeadline : Now + CraftQuestionSeconds;
	CraftingRequestDeadline = 0.0;
	PendingCraftChances.Add({Event.Context, UTF8_TO_TCHAR(Text->c_str()), QuestionDeadline});
	if (!CraftingPrompt.bActive)
	{
		AdvanceCraftingPrompt(Now);
	}
}

EAcNativeGameplayResult FAcNativeSessionWorker::AnswerConfirmation(const FAcNativeConfirmationAnswer& Answer)
{
	FScopeLock Lock(&UpdateMutex);
	return GameplayCommands.Enqueue(Answer);
}

void FAcNativeSessionWorker::SendConfirmation(const FAcNativeConfirmationAnswer& Answer, double Now)
{
	if (!CraftingPrompt.bActive || CraftingPrompt.Generation != Answer.Generation)
	{
		return;
	}
	if (Answer.Type == CraftChanceType)
	{
		ReplyToCraftConfirmation(Answer.Type, Answer.Context, Answer.bAccepted);
	}
	if (Answer.Type == 0 && LocalCraftConfirmation)
	{
		ConfirmedCraftUse = AcCore::ConfirmLocalCraftUse(*LocalCraftConfirmation, Answer.bAccepted);
		LocalCraftConfirmation.reset();
		AdvanceCraftingPrompt(Now);
		if (!ConfirmedCraftUse)
		{
			FinishInventory(AC_INVENTORY_OPERATION_CANCELLED, AC_INVENTORY_ERROR_NONE, 0);
		}
	}
}

AcDecal::EResult FAcNativeSessionWorker::ReplyToCraftConfirmation(uint32 Type, uint32 Context, bool bAccepted)
{
	using AcDecal::EResult;
	if (Type != CraftChanceType)
	{
		return EResult::Unsupported;
	}
	if (!CraftingPrompt.bActive || !CraftingPrompt.bServerChance ||
		CraftingPrompt.ServerContext != Context || bCraftingAnswerSent)
	{
		return EResult::StaleConfirmation;
	}
	if (!SendServerConfirmation(Type, Context, bAccepted))
	{
		return EResult::Unavailable;
	}
	FScopeLock Lock(&UpdateMutex);
	bCraftingAnswerSent = true;
	++CraftingPrompt.Generation;
	return EResult::Succeeded;
}

void FAcNativeSessionWorker::ResumeConfirmedCraftUse(double Now)
{
	if (!ConfirmedCraftUse || CraftingPrompt.bActive)
	{
		return;
	}
	const AcCore::FInventoryIntent Intent{
		AcCore::EInventoryIntent::UseOnTarget, ConfirmedCraftUse->ToolId, ConfirmedCraftUse->TargetId};
	ConfirmedCraftUse.reset();
	{
		FScopeLock Lock(&UpdateMutex);
		PendingInventory = AcCore::PlanInventoryAction(WorldState, Intent, ExternalContainer.GetOpenId(), &Salvage);
	}
	if (PendingInventory.Refusal == AcCore::EInventoryRefusal::None && !Combat.IsAttacking())
	{
		SendInventoryDecision(Intent.ItemId, Now);
	}
	else
	{
		FinishInventory(AC_INVENTORY_OPERATION_FAILED, AC_INVENTORY_ERROR_NATIVE_REJECTED, 0,
			TEXT("The items are no longer available for that use."));
	}
}

FAcNativeSalvagePanel FAcNativeSession::CopySalvagePanel() const
{
	return Worker ? Worker->CopySalvagePanel() : FAcNativeSalvagePanel{};
}

bool FAcNativeSession::EditSalvage(uint32 Generation, uint32 ItemId, bool bStage, bool bPreview, FString& OutReason)
{
	return Worker && Worker->EditSalvage(Generation, ItemId, bStage, bPreview, OutReason);
}

void FAcNativeSession::CloseSalvage(uint32 Generation)
{
	if (Worker)
	{
		Worker->CloseSalvage(Generation);
	}
}

EAcNativeGameplayResult FAcNativeSession::RequestSalvage(const FAcNativeSalvageCommand& Command)
{
	return Worker ? Worker->RequestSalvage(Command) : EAcNativeGameplayResult::Unavailable;
}

bool FAcNativeSession::TakeSalvageResult(AcCraftingOperationResult& Out)
{
	return Worker && Worker->TakeSalvageResult(Out);
}

bool FAcNativeSession::CopyCraftingPrompt(uint32& InOutRevision, FAcNativeCraftingPrompt& Out) const
{
	return Worker && Worker->CopyCraftingPrompt(InOutRevision, Out);
}

std::optional<bool> FAcNativeSession::IsUseTargetCompatible(uint32 SourceId, uint32 TargetId) const
{
	return Worker ? Worker->IsUseTargetCompatible(SourceId, TargetId) : std::nullopt;
}

std::optional<bool> FAcNativeSessionWorker::IsUseTargetCompatible(uint32 SourceId, uint32 TargetId) const
{
	FScopeLock Lock(&UpdateMutex);
	if (Update.Phase != EAcNativeSessionPhase::InWorld)
	{
		return std::nullopt;
	}
	return AcCore::IsUseTargetCompatible(WorldState, SourceId, TargetId, &Salvage);
}

EAcNativeGameplayResult FAcNativeSession::AnswerConfirmation(const FAcNativeConfirmationAnswer& Answer)
{
	return Worker ? Worker->AnswerConfirmation(Answer) : EAcNativeGameplayResult::Unavailable;
}
