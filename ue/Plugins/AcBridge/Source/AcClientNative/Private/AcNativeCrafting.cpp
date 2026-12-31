#include "AcNativeSessionWorker.h"

#include "AcCore/AcItemNames.h"
#include "AcCore/AcRynthLink.h"
#include "AcNativeDecalChannel.h"
#include "AcNativeSession.h"
#include "AcNativeWireText.h"
#include "Logging/LogMacros.h"
#include "Misc/ScopeLock.h"

#include <algorithm>
#include <limits>

DEFINE_LOG_CATEGORY_STATIC(LogAcNativeSalvage, Log, All);

static constexpr uint32 Retained = 0x01000000u;
// How long a plugin's unanswered salvage keeps the player's salvage waiting (#8241). The server result carries no
// request id, so a late answer to the plugin's salvage would be taken for the player's: wait well past any real reply.
static constexpr double PluginSalvageReleaseSeconds = 60.0;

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
	if (IsSalvageHeldLocked(false))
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
	if (ItemId && SalvageTool && !IsSalvageHeldLocked(true) && !bCloseRequested.load())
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
	const FAcNativePluginCommandScope PluginCommands(UpdateMutex, GameplayCommands);
	QueueSalvageLocked({0, SalvageGeneration});
}

EAcNativeGameplayResult FAcNativeSessionWorker::QueueSalvageLocked(const FAcNativeSalvageCommand& Command)
{
	if (bCloseRequested.load() || Update.Phase != EAcNativeSessionPhase::InWorld ||
		Command.PanelGeneration != SalvageGeneration || !SalvageTool || Salvage.GetStagedItems().empty())
	{
		return EAcNativeGameplayResult::Unavailable;
	}
	if (IsSalvageHeldLocked(Command.RequestId == 0) || IsInventoryBusyLocked())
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

// A plugin's salvage that was sent does not hold the panel (#8241). Retail Decal sends every Salvage press at once,
// and VTank presses it again until the item is gone. Stock ACE may never answer: it sends no result when it skips
// every item, and a bag combine that overflows 100 units never matches the combination tracker. The player's own
// request (a nonzero id) waits for its answer. Rynth's salvage goes out at once too: held behind an unanswered one, each
// batch after a bag combine was Busy for a minute, which Rynth takes for a server that never replies (#9323).
// The result carries no request id, so the player's salvage also waits out any plugin salvage still unanswered.
// Classic GDL's salvage is told by its inventory changes alone, which name no request: there each waits for the last.
bool FAcNativeSessionWorker::IsSalvageHeldLocked(bool bPlugin) const
{
	if (bPlugin)
	{
		return SalvageRequest.IsSet() && (SalvageWatch.IsSet() ||
			!(bAwaitingSalvageResult && SalvageRequest.GetValue() == 0));
	}
	return SalvageRequest.IsSet() || PluginSalvageHoldDeadline != 0.0;
}

// While a plugin salvage is unanswered the player's cannot be sent, so any answer belongs to a plugin's.
void FAcNativeSessionWorker::NotePluginSalvageAnsweredLocked()
{
	if (UnansweredPluginSalvages && --UnansweredPluginSalvages == 0)
	{
		PluginSalvageHoldDeadline = 0.0;
	}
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
		if (IsSalvageHeldLocked(true))
		{
			return NoteRynthSalvageUnsent(EActionStatus::Busy, SalvageRequest.GetValue()
				? TEXT("the player's salvage waits for its answer") : TEXT("a plugin's salvage is not sent yet"));
		}
		if (IsInventoryBusyLocked())
		{
			return NoteRynthSalvageUnsent(EActionStatus::Busy,
				FString::Printf(TEXT("an item action is in progress (type 0x%04X)"), static_cast<uint32>(PendingInventory.Type)));
		}
		const AcCore::FPublicWeenieDesc* Tool = FindDescription(WorldState, Action.Object);
		if (!Tool || !(Tool->ItemType & AcCore::SalvageToolItemType) || !WorldState.IsItemOwned(Action.Object))
		{
			return NoteRynthSalvageUnsent(EActionStatus::Refused, TEXT("the tool is not an Ust the player owns"));
		}
		if (!Salvage.GetStagedItems().empty())
		{
			return NoteRynthSalvageUnsent(EActionStatus::Refused, TEXT("the player has items in the salvage panel"));
		}
		if (Action.Items.empty())
		{
			return NoteRynthSalvageUnsent(EActionStatus::Refused, TEXT("it names no items"));
		}

		const bool bMatchingPanel = SalvageTool == Action.Object;
		const bool bAllowMultiple = !bMatchingPanel || IsPlayerOptionEnabled(AC_PLAYER_OPTION_SALVAGE_MULTIPLE);
		const std::map<uint32, AcCore::FSalvageItemView> Items = ProjectSalvageItems(WorldState);
		AcCore::FSalvagePanel Candidate;
		Candidate.Open(Action.Object);
		for (const uint32 ItemId : Action.Items)
		{
			const bool bHasContents = HasSalvageContents(ItemId, Items);
			const AcCore::ESalvageRefusal Refusal = bHasContents ? AcCore::ESalvageRefusal::None
				: Candidate.Stage(ItemId, Items, bAllowMultiple);
			if (bHasContents || Refusal != AcCore::ESalvageRefusal::None)
			{
				const AcCore::FPublicWeenieDesc* Item = FindDescription(WorldState, ItemId);
				return NoteRynthSalvageUnsent(EActionStatus::Refused, FString::Printf(TEXT("%s (0x%08X): %s"),
					Item ? *AcDecodeNativeWireText(Item->Name.Text) : TEXT("an unknown item"), ItemId,
					bHasContents ? TEXT("It has items inside.") : SalvageRefusalText(Refusal)));
			}
		}
		// The panel submits in reverse slot order. A direct request preserves Rynth's wire order.
		Request = bMatchingPanel ? Candidate.TakeRequest() : AcCore::FCreateTinkeringTool{Action.Object, Action.Items};
		SalvageRequest = 0;
	}
	if (!SendSalvageRequest(Request, 0, Now))
	{
		return NoteRynthSalvageUnsent(EActionStatus::Refused, TEXT("the connection could not send it"));
	}
	LoggedRynthSalvageReasons.Reset();
	return EActionStatus::Accepted;
}

AcCore::RynthLink::EActionStatus FAcNativeSessionWorker::NoteRynthSalvageUnsent(
	AcCore::RynthLink::EActionStatus Status, const FString& Reason)
{
	if (Status == AcCore::RynthLink::EActionStatus::Busy)
	{
		// Held and tried again (PumpHeldRynthSalvage): logged only if it never goes.
		RynthSalvageBusyReason = Reason;
		return Status;
	}
	LogRynthSalvageUnsent(Status, Reason);
	return Status;
}

void FAcNativeSessionWorker::LogRynthSalvageUnsent(AcCore::RynthLink::EActionStatus Status, const FString& Reason)
{
	// A plugin retries every few seconds: each reason once, until a salvage goes out.
	bool bLogged = false;
	LoggedRynthSalvageReasons.Add(Reason, &bLogged);
	if (!bLogged)
	{
		UE_LOG(LogAcNativeSalvage, Log, TEXT("RynthLink: salvage %s: %s"),
			Status == AcCore::RynthLink::EActionStatus::Busy ? TEXT("busy") : TEXT("refused"), *Reason);
	}
}

bool FAcNativeSessionWorker::SendSalvageRequest(const std::optional<AcCore::FCreateTinkeringTool>& Request,
	uint64 RequestId, double Now)
{
	if (Request)
	{
		FScopeLock Lock(&UpdateMutex);
		SalvageWatch.Reset();
		SalvageCombination.Reset();
		if (GetClientRules().bSendsSalvageResult)
		{
			TrackSalvageCombinationLocked(*Request);
		}
		else
		{
			SalvageWatch.Emplace(*Request, WorldState);
		}
	}
	const uint32 Sequence = LastActionSequence.load() + 1u;
	if (Request && SendGameAction(Sequence,
		AcCore::EncodeInventoryAction(Sequence, AcCore::EInventoryActionType::CreateTinkeringTool, *Request)))
	{
		bAwaitingSalvageResult = true;
		SalvageDeadline = Now + InventoryResponseSeconds;
		if (!RequestId && !SalvageCombination.IsSet() && !SalvageWatch.IsSet())
		{
			// A bag combine is answered with its new bags alone (ExpireSalvage), so no result of it can come late.
			// An answer ends this hold only when no other plugin salvage can still be answered.
			FScopeLock Lock(&UpdateMutex);
			PluginSalvageHoldDeadline = Now + PluginSalvageReleaseSeconds;
			++UnansweredPluginSalvages;
		}
		return true;
	}
	FScopeLock Lock(&UpdateMutex);
	SetSalvageResultLocked(RequestId, AC_CRAFTING_TERMINAL_REJECTED, AC_CRAFTING_ERROR_NATIVE_NOT_READY);
	SalvageRequest.Reset();
	SalvageCombination.Reset();
	SalvageWatch.Reset();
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

static FString SalvageSkillName(uint32 SkillId, const AcCore::FQualityTables* Tables)
{
	if (Tables)
	{
		const auto Skill = Tables->Skills.find(SkillId);
		if (Skill != Tables->Skills.end() && !Skill->second.Name.empty())
		{
			return AcDecodeNativeWireText(Skill->second.Name);
		}
	}
	switch (SkillId)
	{
	case 18u: return TEXT("Item Tinkering");
	case 28u: return TEXT("Weapon Tinkering");
	case 29u: return TEXT("Armor Tinkering");
	case 30u: return TEXT("Magic Item Tinkering");
	case 40u: return TEXT("Salvaging");
	default: return TEXT("Unknown");
	}
}

// Retail's chat text for a salvage result (0x5663C0): what was obtained in one line, then what was not suitable, or
// that nothing came of it.
static TArray<FString> SalvageResultLines(const AcCore::FSalvageResult& Result, const AcCore::FQualityTables* Tables,
	const AcCore::FShadowState& World)
{
	TArray<FString> Lines;
	FString Obtained;
	for (size_t Index = 0; Index < Result.Materials.size(); ++Index)
	{
		const AcCore::FSalvagedMaterial& Material = Result.Materials[Index];
		const std::string Name = AcCore::GetMaterialName(Material.Material);
		Obtained += FString::Printf(TEXT("%s%d %s (ws %.2f)"),
			!Index ? TEXT("") : Index + 1 == Result.Materials.size() ? TEXT(" and ") : TEXT(", "),
			Material.Units, Name.empty() ? TEXT("Unknown") : *AcDecodeNativeWireText(Name), Material.Workmanship);
	}
	if (!Obtained.IsEmpty())
	{
		FString& Line = Lines.Add_GetRef(FString::Printf(TEXT("You obtain %s using your knowledge of %s."), *Obtained,
			*SalvageSkillName(Result.SkillId, Tables)));
		if (Result.AugmentationBonus)
		{
			Line += FString::Printf(TEXT(" Your augmentation has given you a return bonus of %d%%!"), Result.AugmentationBonus);
		}
	}
	FString Unsuitable;
	for (const uint32 Id : Result.UnsalvageableItems)
	{
		if (const AcCore::FPublicWeenieDesc* Description = FindDescription(World, Id))
		{
			Unsuitable += (Unsuitable.IsEmpty() ? TEXT(": ") : TEXT(", "));
			Unsuitable += AcDecodeNativeWireText(Description->Name.Text);
		}
	}
	if (!Unsuitable.IsEmpty())
	{
		Lines.Add(FString::Printf(TEXT("The following were not suitable for salvaging%s."), *Unsuitable));
	}
	if (Result.Materials.empty() && Result.UnsalvageableItems.empty())
	{
		Lines.Add(TEXT("Salvaging Failed!"));
	}
	return Lines;
}

void FAcNativeSessionWorker::ObserveSalvage(const AcCore::FInboundMessage& Message)
{
	const auto* Event = std::get_if<AcCore::FInventoryEvent>(&Message.Payload);
	if (Event && Event->Envelope.ObjectId == PlayerId && Event->Type == AcCore::EInventoryEventType::SalvageResult)
	{
		FScopeLock Lock(&UpdateMutex);
		const AcCore::FSalvageResult& Result = std::get<AcCore::FSalvageResult>(Event->Payload);
		// Retail filters these as Salvaging, though they print in the default color.
		constexpr uint32 SalvagingChatType = 25;
		TArray<FString> Lines;
		if (!IsChatTypeFilteredLocked(SalvagingChatType))
		{
			Lines = SalvageResultLines(Result, QualityTables ? &*QualityTables : nullptr, WorldState);
		}
		for (FString& Text : Lines)
		{
			FAcNativeGameplayText Line;
			Line.Text = MoveTemp(Text);
			Line.ChatType = 0;
			AppendUiEvent({MoveTemp(Line)});
		}
		// With an item batch unanswered too, the result is that earlier batch's: the pending combine still waits for its bags.
		// The server answers in order, so a batch sent after a combine is answered once the combine is done.
		const bool bEarlierBatch = SalvageCombination.IsSet() && UnansweredPluginSalvages != 0;
		NotePluginSalvageAnsweredLocked();
		if (bAwaitingSalvageResult && !bEarlierBatch)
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
	else if (SalvageWatch.IsSet())
	{
		SalvageWatch->Observe(Message);
	}
}

void FAcNativeSessionWorker::TrackSalvageCombinationLocked(const AcCore::FCreateTinkeringTool& Request)
{
	// A plugin's salvage may follow one still unanswered: its inventory changes are not this request's.
	SalvageCombination.Reset();
	if (Request.Items.size() < 2u)
	{
		return;
	}
	FAcNativePendingSalvageCombination Combination;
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
	FAcNativePendingSalvageCombination& Combination = SalvageCombination.GetValue();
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
	SalvageWatch.Reset();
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

void FAcNativeSessionWorker::SettleWatchedSalvage(double Now)
{
	AcCore::FSalvageResult Result;
	const FAcNativeSalvageWatch::EOutcome Outcome = SalvageWatch->Update(WorldState, Now, Result);
	if (Outcome == FAcNativeSalvageWatch::EOutcome::Waiting)
	{
		return;
	}
	FScopeLock Lock(&UpdateMutex);
	if (Outcome == FAcNativeSalvageWatch::EOutcome::Salvaged)
	{
		CompleteSalvageLocked(Result);
		return;
	}
	// The server's own line has said why it refused. Items taken with no bag for them is a full pack, most likely.
	const uint64 RequestId = SalvageRequest.Get(0);
	CompleteSalvageLocked({});
	if (Outcome == FAcNativeSalvageWatch::EOutcome::Refused)
	{
		SetSalvageResultLocked(RequestId, AC_CRAFTING_TERMINAL_REJECTED, AC_CRAFTING_ERROR_NATIVE_REJECTED);
	}
	else
	{
		SetSalvageResultLocked(RequestId, AC_CRAFTING_TERMINAL_INDETERMINATE, AC_CRAFTING_ERROR_LATE_RESULT_EXPIRED);
	}
}

void FAcNativeSessionWorker::ExpireSalvage(double Now)
{
	if (SalvageWatch.IsSet())
	{
		SettleWatchedSalvage(Now);
	}
	if (PluginSalvageHoldDeadline && Now >= PluginSalvageHoldDeadline)
	{
		FScopeLock Lock(&UpdateMutex);
		PluginSalvageHoldDeadline = 0.0;
		UnansweredPluginSalvages = 0;
	}
	if (!SalvageDeadline || Now < SalvageDeadline)
	{
		return;
	}
	FScopeLock Lock(&UpdateMutex);
	SalvageDeadline = 0.0;
	const uint64 RequestId = SalvageRequest.Get(0);
	UE_LOG(LogAcNativeSalvage, Log, TEXT("%s was sent, but no server message within %.0f s matched it."),
		RequestId ? TEXT("The player's salvage") : TEXT("A plugin's salvage"), InventoryResponseSeconds);
	// A plugin's salvage has no result to report, and the server may never answer it (#8241): release the panel
	// rather than refuse the next salvage for the rest of the session. The player's still waits out the hold.
	// A bag combine is never answered with a result, only with the new bags, and none come when the player cannot
	// carry them: nothing late can be taken for a later salvage, so the player's is released too, unconfirmed.
	// A watched salvage (Classic GDL) has no result to come late either.
	if (!RequestId || SalvageCombination.IsSet() || SalvageWatch.IsSet())
	{
		SetSalvageResultLocked(RequestId, AC_CRAFTING_TERMINAL_INDETERMINATE, AC_CRAFTING_ERROR_LATE_RESULT_EXPIRED);
		SalvageRequest.Reset();
		bAwaitingSalvageResult = false;
		SalvageCombination.Reset();
		SalvageWatch.Reset();
		return;
	}
	// The server result has no request id. Keep the player's request reserved until its
	// result arrives or this character session ends.
	SetSalvageResultLocked(RequestId, AC_CRAFTING_TERMINAL_INDETERMINATE, AC_CRAFTING_ERROR_TIMEOUT);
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

static bool IsPendingSalvageBagUse(const AcCore::FInventoryDecision& Pending, const AcCore::FShadowState& World)
{
	const AcCore::FUseWithTarget* Use = Pending.Type == AcCore::EInventoryActionType::UseWithTarget
		? std::get_if<AcCore::FUseWithTarget>(&Pending.Payload) : nullptr;
	const AcCore::FPublicWeenieDesc* Tool = Use ? FindDescription(World, Use->ToolId) : nullptr;
	return Tool && (Tool->ItemType & SalvageBagItemType) != 0 && World.IsItemOwned(Use->ToolId);
}

static constexpr uint32 CantMoveInCombat = 0x0042u;
static constexpr uint32 PeaceModeOnly = 0x043Au;

// Every item type a trade skill works with: cooking, alchemy, fletching, their intermediates and the tinkering ones.
static bool IsCraftingTool(const AcCore::FShadowState& World, uint32 ToolId)
{
	constexpr uint32 CraftingItemTypes = 0x00400000u | 0x00800000u | 0x01000000u | 0x04000000u | 0x08000000u |
		0x20000000u | SalvageBagItemType;
	const AcCore::FPublicWeenieDesc* Tool = FindDescription(World, ToolId);
	return Tool && (Tool->ItemType & CraftingItemTypes) != 0;
}

// GDLE refuses the motion of a craft in a combat stance with the same wordless code as classic GDL, but as an error
// of its own, and then ends the use as if it had worked.
void FAcNativeSessionWorker::ObserveCraftingStanceRefusal(const AcCore::FInboundMessage& Message)
{
	const auto* Event = std::get_if<AcCore::FCommunicationEvent>(&Message.Payload);
	const auto* Said = Event && Event->Type == AcCore::ECommunicationEventType::WeenieError
		? std::get_if<AcCore::FCommunicationError>(&Event->Payload) : nullptr;
	const auto* Use = PendingInventoryItem && PendingInventory.Type == AcCore::EInventoryActionType::UseWithTarget
		? std::get_if<AcCore::FUseWithTarget>(&PendingInventory.Payload) : nullptr;
	if (Said && Said->ErrorCode == CantMoveInCombat && Use && IsCraftingTool(WorldState, Use->ToolId))
	{
		PostWeenieErrorNotice(PeaceModeOnly, true);
	}
}

// Classic GDL plays a motion before it reads a recipe, and that motion fails in a combat stance with a code the
// client has no words for. Later servers send the peace mode refusal instead.
uint32 FAcNativeSessionWorker::ExplainCraftingError(uint32 ErrorCode) const
{
	return ErrorCode == CantMoveInCombat && !GetClientRules().bExplainsCraftingRefusals &&
		PendingInventory.Type == AcCore::EInventoryActionType::UseWithTarget ? PeaceModeOnly : ErrorCode;
}

// Classic GDL ends a use it has no recipe for as if it had worked. Every recipe it has uses up the bag, whether the
// tinkering succeeds or fails, and does so before it ends the use: a bag still here was not applied.
bool FAcNativeSessionWorker::IsSalvageBagUseDropped() const
{
	return !GetClientRules().bExplainsCraftingRefusals && IsPendingSalvageBagUse(PendingInventory, WorldState);
}

bool FAcNativeSessionWorker::PlanTargetedInventoryUse(const AcCore::FInventoryIntent& Intent, double Now)
{
	const AcCore::FPublicWeenieDesc* Source = FindDescription(WorldState, Intent.ItemId);
	const AcCore::FPublicWeenieDesc* Target = FindDescription(WorldState, Intent.TargetId);
	AcCore::FCraftTargetDecision Decision;
	{
		FScopeLock Lock(&UpdateMutex);
		Decision = AcCore::PlanCraftTarget(PlayerId,
			{Intent.ItemId, Source, WorldState.IsItemOwned(Intent.ItemId)},
			{Intent.TargetId, Target, Intent.TargetId == PlayerId || WorldState.IsItemOwned(Intent.TargetId),
				Salvage.IsStaged(Intent.TargetId) || WorldState.GetTrade().SelfItems.count(Intent.TargetId) != 0 ||
				WorldState.GetTrade().PartnerItems.count(Intent.TargetId) != 0},
			IsPlayerOptionEnabled(AC_PLAYER_OPTION_USE_CRAFT_SUCCESS_DIALOG));
	}
	if (std::holds_alternative<AcCore::ECraftTargetRefusal>(Decision))
	{
		const TCHAR* Reason = TEXT("You cannot use that item on this target.");
		const bool bShow = ShowInventoryFailure(Intent, AC_INVENTORY_ERROR_NATIVE_REJECTED, Reason, Now);
		FinishInventory(AC_INVENTORY_OPERATION_FAILED, AC_INVENTORY_ERROR_NATIVE_REJECTED, 0, bShow ? Reason : nullptr);
		return false;
	}
	if (CraftingPrompt.bActive)
	{
		const TCHAR* Reason = TEXT("Answer the pending crafting question first.");
		const bool bShow = ShowInventoryFailure(Intent, AC_INVENTORY_ERROR_NATIVE_NOT_READY, Reason, Now);
		FinishInventory(AC_INVENTORY_OPERATION_FAILED, AC_INVENTORY_ERROR_NATIVE_NOT_READY, 0, bShow ? Reason : nullptr);
		return false;
	}
	AcCore::FLocalCraftConfirmation* Prompt = std::get_if<AcCore::FLocalCraftConfirmation>(&Decision);
	if (DecalInventoryTicket || RynthSend.bActive)
	{
		// Retail asks before draining a mana stone or applying salvage only when the player picks the target with the
		// cursor (ItemHolder::TargetAcquired). A Decal plugin's ApplyItem or UseItem(item, 1) is ItemHolder::UseObject on
		// the selected target, which sends at once: VTank drains its loot into empty mana stones unattended, and a question
		// nobody answered stopped it (#8420). Rynth's use with target is the same, and Accepted means sent (#9533).
		Prompt = nullptr;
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
		CraftingPrompt.Text = AcDecodeNativeWireText(LocalCraftConfirmation->Prompt);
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
	PendingCraftChances.Add({Event.Context, AcDecodeNativeWireText(*Text), QuestionDeadline});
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

bool FAcNativeSession::IsAimTarget(uint32 SourceId, uint32 TargetId, bool bAllowCarried) const
{
	return Worker && Worker->IsAimTarget(SourceId, TargetId, bAllowCarried);
}

bool FAcNativeSessionWorker::IsAimTarget(uint32 SourceId, uint32 TargetId, bool bAllowCarried) const
{
	FScopeLock Lock(&UpdateMutex);
	return Update.Phase == EAcNativeSessionPhase::InWorld &&
		(TargetId == PlayerId || AcCore::IsPlaced(WorldState, TargetId) ||
			(bAllowCarried && WorldState.IsItemOwned(TargetId))) &&
		AcCore::IsAimTarget(WorldState, SourceId, TargetId, &Salvage);
}

bool FAcNativeSession::IsGiveTarget(uint32 TargetId) const
{
	return Worker && Worker->IsGiveTarget(TargetId);
}

bool FAcNativeSessionWorker::IsGiveTarget(uint32 TargetId) const
{
	FScopeLock Lock(&UpdateMutex);
	return Update.Phase == EAcNativeSessionPhase::InWorld && AcCore::IsPlaced(WorldState, TargetId) &&
		AcCore::IsGiveTarget(WorldState, TargetId);
}

bool FAcNativeSession::CanBeOfferedItems(uint32 TargetId) const
{
	return Worker && Worker->CanBeOfferedItems(TargetId);
}

bool FAcNativeSessionWorker::CanBeOfferedItems(uint32 TargetId) const
{
	FScopeLock Lock(&UpdateMutex);
	return Update.Phase == EAcNativeSessionPhase::InWorld && AcCore::CanBeOfferedItems(WorldState, TargetId);
}

uint32 FAcNativeSession::GetPlayerObjectId() const
{
	return Worker ? Worker->GetPlayerObjectId() : 0u;
}

uint32 FAcNativeSessionWorker::GetPlayerObjectId() const
{
	FScopeLock Lock(&UpdateMutex);
	return Update.Phase == EAcNativeSessionPhase::InWorld ? WorldState.GetPlayerId() : 0u;
}

bool FAcNativeSession::IsPlaced(uint32 ObjectId) const
{
	return Worker && Worker->IsPlaced(ObjectId);
}

bool FAcNativeSessionWorker::IsPlaced(uint32 ObjectId) const
{
	FScopeLock Lock(&UpdateMutex);
	return Update.Phase == EAcNativeSessionPhase::InWorld && AcCore::IsPlaced(WorldState, ObjectId);
}

EAcNativeGameplayResult FAcNativeSession::AnswerConfirmation(const FAcNativeConfirmationAnswer& Answer)
{
	return Worker ? Worker->AnswerConfirmation(Answer) : EAcNativeGameplayResult::Unavailable;
}
