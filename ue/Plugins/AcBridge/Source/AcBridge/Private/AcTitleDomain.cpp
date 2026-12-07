#include "AcTitleDomain.h"
#include "AcBridgeSubsystem.h"
#include "AcBridgeReader.h"
#include "AcBridgeInputWriter.h"
#include "AcBridgeHarnessSection.h"
#include "AcCharacterTitleCatalog.h"
#include "AcFrameContext.h"
#include "AcLobbyDomain.h"
#include "AcLobbyNativeProgression.h"
#include "AcNotificationsDomain.h"

#include "Dom/JsonObject.h"
#include "HAL/PlatformTime.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

static constexpr double NativeTitleTimeoutSeconds = 10.0;

void UAcTitleDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	Notifications = Owner.GetDomain<UAcNotificationsDomain>();
	Model = NewObject<UAcTitleModel>(this);
	Model->OwnerDomain = this;
	bCatalogValid = LoadCatalog();
	bOrphanCleanupPending = true;
	Model->SetUnavailable(bCatalogValid);
}

void UAcTitleDomain::Deinitialize()
{
	if (Model)
	{
		Model->OwnerDomain.Reset();
		Model->SetUnavailable(bCatalogValid);
	}
	Model = nullptr;
	Subsystem = nullptr;
	Notifications = nullptr;
	DeferredNotice.Reset();
	Catalog.Reset();
	LastTitleSeq = 0;
	bPending = false;
	PendingNativeTitle = 0;
	bOrphanCleanupPending = true;
}

void UAcTitleDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	(void)Dt;
	// Last in the tick, after this tick's answer, and by this tick's world: a line it replaces is never said, and
	// one answered on the first frame out of world waits for the world rather than being cleared unseen.
	ON_SCOPE_EXIT { TickNotices(Ctx.bInWorld); };
	if (Subsystem == nullptr || Model == nullptr || Subsystem->GetReader() == nullptr)
	{
		return;
	}
	FAcBridgeInputWriter* Writer = Subsystem->GetInputWriter();
	FAcTitleSnapshotState Snapshot;
	bool bRejected = false;
	if (Subsystem->GetReader()->ReadTitles(LastTitleSeq, Snapshot, &bRejected))
	{
		if (Snapshot.bValid && Snapshot.bComplete && Ctx.bInWorld &&
			Ctx.PlayerGuid != 0u && Snapshot.PlayerIid == Ctx.PlayerGuid)
		{
			ApplySnapshot(Snapshot);
		}
		else
		{
			Model->SetUnavailable(bCatalogValid);
		}
	}
	else if (bRejected || (Model->bValid &&
		(!Ctx.bInWorld || Ctx.PlayerGuid == 0u || Model->PlayerIid != Ctx.PlayerGuid)))
	{
		Model->SetUnavailable(bCatalogValid);
	}
	if (Subsystem->GetReader()->IsNative())
	{
		TickNativeSelection();
		return;
	}
	if (bPending && Writer != nullptr)
	{
		FAcTitleResultState Result;
		if (Writer->ReadTitleResult(PendingRequestSeq, PendingRequestId, Result))
		{
			AnswerPending(Result.TerminalState, Result.ErrorCode);
		}
	}
	else if (!bPending && bOrphanCleanupPending && Writer != nullptr &&
		Model->bValid && Model->bComplete)
	{
		// A terminal survives a UE reload until acknowledged. Once the authoritative
		// snapshot is back, no vanished UI instance remains to consume that result.
		bool bSettled = false;
		Writer->AcknowledgeOrphanedTitleResult(bSettled);
		if (bSettled) { bOrphanCleanupPending = false; }
	}
}

void UAcTitleDomain::OnBridgeLost()
{
	LastTitleSeq = 0;
	bOrphanCleanupPending = true;
	PendingNativeTitle = 0;
	if (bPending && Model)
	{
		bPending = false;
		SetOperationState(EAcTitleOperationStatus::Indeterminate,
			TEXT("The game disconnected before it confirmed the title change."));
	}
	if (Model) { Model->SetUnavailable(bCatalogValid); }
}

bool UAcTitleDomain::CanSelectTitle(int32 TitleId, FString& OutReason) const
{
	if (Model == nullptr || !Model->bValid || !Model->bComplete)
	{
		OutReason = TEXT("Waiting for the game.");
		return false;
	}
	if (bPending)
	{
		OutReason = TEXT("Wait for the last title change to finish.");
		return false;
	}
	if (TitleId <= 0 || TitleId == Model->CurrentTitleId)
	{
		OutReason = TEXT("This is already your title.");
		return false;
	}
	if (!Model->Titles.ContainsByPredicate(
		[TitleId](const FAcTitleValue& Value) { return Value.Id == TitleId; }))
	{
		OutReason = TEXT("You haven't earned that title.");
		return false;
	}
	OutReason.Reset();
	return true;
}

bool UAcTitleDomain::SelectTitle(int32 TitleId)
{
	FString Reason;
	if (!CanSelectTitle(TitleId, Reason) || !Subsystem)
	{
		SetOperationState(EAcTitleOperationStatus::Failed,
			Reason.IsEmpty() ? TEXT("The game isn't connected.") : Reason);
		return false;
	}
	FAcBridgeInputWriter* Writer = Subsystem->GetInputWriter();
	const FAcBridgeReader* Reader = Subsystem->GetReader();
	const bool bNative = Reader && Reader->IsNative();
	if ((!bNative && !Writer) || (bNative && !AcBridgeHarnessSection::GetOverride().IsEmpty()))
	{
		SetOperationState(EAcTitleOperationStatus::Failed, TEXT("The game isn't connected."));
		return false;
	}
	FAcTitleRequest Request;
	Request.RequestId = ++NextRequestId;
	if (Request.RequestId == 0u) { Request.RequestId = ++NextRequestId; }
	Request.BridgeEpoch = Model->BridgeEpoch;
	Request.PlayerEpoch = Model->PlayerEpoch;
	Request.PlayerIid = Model->PlayerIid;
	Request.ExpectedGeneration = static_cast<uint64>(Model->Generation);
	Request.TitleId = static_cast<uint32>(TitleId);
	uint32 RequestSeq = 0;
	bool bSubmitted = false;
	if (bNative)
	{
		UAcLobbyDomain* Lobby = Subsystem->GetDomain<UAcLobbyDomain>();
		bSubmitted = Lobby && Request.ExpectedGeneration <= MAX_uint32 && Request.BridgeEpoch == Request.PlayerEpoch &&
			AcLobbyNativeProgression::RequestTitle(*Lobby, Request.PlayerEpoch, Request.PlayerIid,
				static_cast<uint32>(Request.ExpectedGeneration), Request.TitleId);
	}
	else
	{
		bSubmitted = Writer->SubmitTitle(Request, RequestSeq);
	}
	if (!bSubmitted)
	{
		SetOperationState(EAcTitleOperationStatus::Failed,
			TEXT("The game is busy. Try again."));
		return false;
	}
	bPending = true;
	PendingRequestSeq = RequestSeq;
	PendingRequestId = Request.RequestId;
	if (bNative)
	{
		PendingNativeTitle = Request.TitleId;
		PendingNativeEpoch = Request.PlayerEpoch;
		PendingNativeGeneration = Request.ExpectedGeneration;
		PendingNativeDeadline = FPlatformTime::Seconds() + NativeTitleTimeoutSeconds;
	}
	// #2550: a change in flight says nothing. "Changing your title..." grew the Character sheet's footer until the
	// game answered, moving everything above it; "Set as title" is off meanwhile, its tooltip saying why.
	SetOperationState(EAcTitleOperationStatus::Pending, FString());
	return true;
}

void UAcTitleDomain::TickNativeSelection()
{
	if (!bPending || !PendingNativeTitle)
	{
		return;
	}
	if (Model->bValid && Model->PlayerEpoch == PendingNativeEpoch &&
		static_cast<uint64>(Model->Generation) > PendingNativeGeneration &&
		Model->CurrentTitleId == static_cast<int32>(PendingNativeTitle))
	{
		PendingNativeTitle = 0;
		FinishPending(EAcTitleOperationStatus::Succeeded, FString(), AC_TITLE_TERMINAL_NONE);
	}
	else if (FPlatformTime::Seconds() >= PendingNativeDeadline)
	{
		PendingNativeTitle = 0;
		FinishPending(EAcTitleOperationStatus::Indeterminate, TEXT("The game didn't confirm the title change."),
			AC_TITLE_TERMINAL_NONE);
	}
}

void UAcTitleDomain::ApplySnapshot(const FAcTitleSnapshotState& Snapshot)
{
	TArray<FAcTitleValue> Values;
	Values.Reserve(Snapshot.TitleIds.Num());
	for (uint32 Id : Snapshot.TitleIds)
	{
		FAcTitleValue Value;
		Value.Id = static_cast<int32>(Id);
		Value.Name = ResolveName(Id);
		Value.bCurrent = Id == Snapshot.DisplayTitleId;
		Values.Add(MoveTemp(Value));
	}
	Values.Sort([](const FAcTitleValue& A, const FAcTitleValue& B)
	{
		return A.Name.Compare(B.Name, ESearchCase::IgnoreCase) < 0;
	});
	Model->ReplaceSnapshot(Snapshot.BridgeEpoch, Snapshot.PlayerEpoch,
		Snapshot.PlayerIid, Snapshot.Generation, Snapshot.DisplayTitleId,
		MoveTemp(Values), bCatalogValid);
}

FString UAcTitleDomain::ResolveName(uint32 TitleId) const
{
	if (const FString* Found = Catalog.Find(TitleId)) { return *Found; }
	return FString::Printf(TEXT("Unknown title #%u"), TitleId);
}

void UAcTitleDomain::FinishPending(
	EAcTitleOperationStatus Status, const FString& Message, uint32 TerminalState)
{
	if (!bPending) { return; }
	if (Subsystem && Subsystem->GetInputWriter() && TerminalState != AC_TITLE_TERMINAL_NONE)
	{
		if (!Subsystem->GetInputWriter()->AcknowledgeTitleResult(
			PendingRequestSeq, PendingRequestId, TerminalState))
		{
			return;
		}
	}
	bPending = false;
	SetOperationState(Status, Message);
}

void UAcTitleDomain::AnswerPending(uint32 TerminalState, uint32 ErrorCode)
{
	EAcTitleOperationStatus Status = EAcTitleOperationStatus::Failed;
	FString Message = TEXT("The game refused the title change.");
	if (TerminalState == AC_TITLE_TERMINAL_SUCCEEDED)
	{
		Status = EAcTitleOperationStatus::Succeeded;
		Message.Reset(); // Success says nothing: the current title shows it.
	}
	else if (TerminalState == AC_TITLE_TERMINAL_INDETERMINATE)
	{
		Status = EAcTitleOperationStatus::Indeterminate;
		Message = TEXT("The game didn't confirm the title change.");
	}
	else if (ErrorCode == AC_TITLE_ERROR_NOT_EARNED)
	{
		Message = TEXT("You no longer have that title.");
	}
	FinishPending(Status, Message, TerminalState);
}

void UAcTitleDomain::SetOperationState(EAcTitleOperationStatus Status, const FString& Message)
{
	if (!Model)
	{
		return;
	}
	Model->SetOperation(Status, Message);
	// #2550, as #2533 for raises: what came of a title change (a refusal, an unconfirmed change) is said
	// centre-screen, never as a Character sheet footer line, so an answer never moves the sheet. The model keeps
	// the message for ac_character status and mods. Out of world the centre-screen lines are cleared every frame,
	// so the newest is said at the end of a tick that shows the world (TickNotices); a later state replaces it.
	DeferredNotice.Reset();
	if (!Message.IsEmpty() && Status != EAcTitleOperationStatus::Pending)
	{
		DeferredNotice = Message;
	}
}

void UAcTitleDomain::TickNotices(bool bInWorldNow)
{
	if (bInWorldNow && !DeferredNotice.IsEmpty() && Notifications)
	{
		Notifications->Post(FText::FromString(DeferredNotice), EAcNotificationSeverity::Warning);
		DeferredNotice.Reset();
	}
}

static bool LoadCharacterTitleCatalog(TMap<uint32, FString>& OutCatalog)
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("AcBridge"));
	if (!Plugin) { return false; }
	const FString Path = FPaths::Combine(Plugin->GetBaseDir(), TEXT("Resources"),
		TEXT("Character"), TEXT("title_catalog_v1.json"));
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *Path)) { return false; }
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid() ||
		!Root->HasTypedField<EJson::String>(TEXT("schema")) ||
		Root->GetStringField(TEXT("schema")) != TEXT("mattekar.character.titles.v1"))
	{
		return false;
	}
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	if (!Root->TryGetArrayField(TEXT("titles"), Rows) || Rows == nullptr) { return false; }
	for (const TSharedPtr<FJsonValue>& RowValue : *Rows)
	{
		const TSharedPtr<FJsonObject> Row = RowValue.IsValid() ? RowValue->AsObject() : nullptr;
		double IdValue = 0.0;
		FString Name;
		if (!Row.IsValid() || !Row->TryGetNumberField(TEXT("id"), IdValue) ||
			IdValue <= 0.0 || IdValue > static_cast<double>(MAX_uint32) ||
			IdValue != FMath::FloorToDouble(IdValue) ||
			!Row->TryGetStringField(TEXT("name"), Name) || Name.IsEmpty())
		{
			OutCatalog.Reset();
			return false;
		}
		const uint32 Id = static_cast<uint32>(IdValue);
		if (OutCatalog.Contains(Id)) { OutCatalog.Reset(); return false; }
		OutCatalog.Add(Id, MoveTemp(Name));
	}
	return OutCatalog.Num() != 0;
}

static const TMap<uint32, FString>& GetCharacterTitleCatalog()
{
	static const TMap<uint32, FString> Entries = []
	{
		TMap<uint32, FString> Result;
		LoadCharacterTitleCatalog(Result);
		return Result;
	}();
	return Entries;
}

bool UAcTitleDomain::LoadCatalog()
{
	Catalog = GetCharacterTitleCatalog();
	return !Catalog.IsEmpty();
}

FString AcFindCharacterTitleName(uint32 TitleId)
{
	const FString* Name = GetCharacterTitleCatalog().Find(TitleId);
	return Name ? *Name : FString();
}
