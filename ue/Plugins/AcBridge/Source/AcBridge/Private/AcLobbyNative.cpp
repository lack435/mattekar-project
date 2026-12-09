#include "AcLobbyDomain.h"
#include "AcLobbyLink.h"
#include "AcLobbyStore.h"
#include "AcNativeLauncherLogin.h"

#include "AcBridgeInstance.h"
#include "AcCore/AcClientRuleProfile.h"
#include "AcNativeBookSnapshot.h"
#include "AcNativeInscription.h"
#include "AcNativeCharacterData.h"
#include "AcNativeContracts.h"
#include "AcLocalSettingsScope.h"
#include "ac_bridge_protocol.h"
#include "AcNativeDatDirectory.h"
#include "AcNativeCraftingState.h"
#include "AcNativeDecalSidecar.h"
#include "AcNativeRenderDegrades.h"
#include "AcNativeSession.h"
#include "AcNativeSocialState.h"
#include "AcNativeUiEvent.h"
#include "AcWorldNameQuery.h"
#include "Containers/Ticker.h"
#include "CoreGlobals.h"
#include "ac_bridge_protocol.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcBridgeInput.h"
#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcHudLayoutTestViewport.h"
#include "AcPreWorldScreenTestFixture.h"
#include "AcTeleportGate.h"
#include "Kit/AcUiCheckBox.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#endif

#if WITH_EDITOR
static TAutoConsoleVariable<int32> CVarNativeBackend(
	TEXT("ac.NativeBackend"), 1,
	TEXT("Use the native client (1, the default) or the retail client and bridge (0) in the next PIE session. The process launch option takes priority."));
#endif

struct FAcNativeLobbySession
{
	// Before Session, so it is destroyed after it: the closed endpoint lets the plugin host exit on its own.
	FAcNativeDecalSidecar DecalHost;
	TUniquePtr<FAcNativeSession> Session;
	FAcNativeSessionUpdate Update;
	FAcNativeRenderDegrades RenderDegrades;
	uint32 SessionEpoch = 0;
	FString AccountScope;
	FString PreviousAccountScope;
	bool bQuitAfterClose = false;
	bool bEnterRequested = false;
	// -MattekarNativeDecal: the developer attaches a plugin host by hand, so the lobby starts none.
	bool bManualDecalHost = false;
	// The plugin host was started (or found running) for the current world entry; one start per entry.
	bool bDecalHostEntry = false;
	// The same for the current stay at the character list (#5956: filters act there, before any entry).
	bool bDecalHostList = false;

	bool HasWorldEpoch(uint32 Epoch) const
	{
		return Session && SessionEpoch == Epoch && Session->IsCurrentWorldEntry(Update.WorldEntrySequence);
	}

	void AdvanceSessionEpoch()
	{
		if (++SessionEpoch == 0)
		{
			++SessionEpoch;
		}
	}
	TUniquePtr<FAcLobbyLink> LauncherLink;
	FString LauncherPipe;
	FString LauncherCharacter;
	double LauncherDeadline = 0.0;
};

// One plugin host per login: it keeps the endpoint across character select. Each stay at the character list and
// each world entry tries once, so a host that exits is started again at the next one, never in a loop within one.
static void StartDecalHostOnce(FAcNativeLobbySession& Native, bool bWanted, bool& bOutTried)
{
	if (!bWanted || Native.bManualDecalHost || Native.DecalHost.IsStopping() || bOutTried)
	{
		return;
	}
	bOutTried = true;
	if (!Native.DecalHost.IsRunning())
	{
		Native.DecalHost.Start(Native.Session->GetDecalEndpoint());
	}
	Native.Session->SetDecalHostActive(Native.DecalHost.IsRunning());
}

TOptional<bool> UAcLobbyDomain::GetNativeBackendLaunchOverride()
{
	FString Backend;
	if (FParse::Value(FCommandLine::Get(), TEXT("MattekarBackend="), Backend))
	{
		return Backend.Equals(TEXT("native"), ESearchCase::IgnoreCase);
	}
	// The retail host's lobby link names the retail backend even without the switch.
	FString LobbyPipe;
	if (FParse::Value(FCommandLine::Get(), TEXT("MattekarLobby="), LobbyPipe))
	{
		return false;
	}
	return {};
}

bool UAcLobbyDomain::IsNativeBackendRequested()
{
	if (const TOptional<bool> Override = GetNativeBackendLaunchOverride(); Override.IsSet())
	{
		return Override.GetValue();
	}
#if WITH_EDITOR
	// #7178: the editor and its -game mirror run native unless asked for retail (ac.NativeBackend 0, the toolbar or
	// -MattekarBackend=retail), which stock comparisons and the bridge tools select.
	return CVarNativeBackend.GetValueOnGameThread() != 0;
#else
	// Native is the player default (ADR 0059 section 3, stage 5); -MattekarBackend=retail selects retail.
	return true;
#endif
}

bool UAcLobbyDomain::IsNativeDecalHostInstalled()
{
	return !FAcNativeDecalSidecar::FindExecutable().IsEmpty();
}

void UAcLobbyDomain::EnterNativeLobby()
{
	Native = MakeShared<FAcNativeLobbySession>();
	Native->PreviousAccountScope = FPlatformMisc::GetEnvironmentVariable(TEXT("MATTEKAR_ACCOUNT_SCOPE"));
	StoreDirectory = AcLobbyStore::DefaultDirectory();
	LoadStore();
	Phase = EAcLobbyPhase::Idle;
	FString LauncherPipe;
	if (FParse::Value(FCommandLine::Get(), TEXT("MattekarNativeLogin="), LauncherPipe, false))
	{
		if (!AcLobbyLinkCodec::IsLobbyPipeName(LauncherPipe))
		{
			SetStatus(NSLOCTEXT("MattekarLobby", "LauncherLinkName", "The launcher's login link is invalid."), EAcUiTone::Negative);
			return;
		}
		Native->LauncherPipe = MoveTemp(LauncherPipe);
		Native->LauncherLink = MakeUnique<FAcLobbyLink>();
		Native->LauncherDeadline = FPlatformTime::Seconds() + 30.0;
		Phase = EAcLobbyPhase::Connecting;
		SetStatus(NSLOCTEXT("MattekarLobby", "LauncherConnecting", "Receiving the launcher login..."), EAcUiTone::Muted);
	}
}

static TArray<TSharedPtr<FAcNativeLobbySession>> GRetiringNativeSessions;
static FTSTicker::FDelegateHandle GRetiringNativeTickerHandle;
static FDelegateHandle GRetiringNativePreExitHandle;

static bool TickRetiringNativeSessions(float)
{
	const double Now = FPlatformTime::Seconds();
	for (int32 Index = GRetiringNativeSessions.Num() - 1; Index >= 0; --Index)
	{
		FAcNativeLobbySession& Entry = *GRetiringNativeSessions[Index];
		if (Entry.Session)
		{
			if (!Entry.Session->IsFinished())
			{
				continue;
			}
			Entry.Session.Reset();
			Entry.DecalHost.Release(Now);
		}
		if (Entry.DecalHost.IsRunning())
		{
			Entry.DecalHost.Tick(Now);
		}
		if (!Entry.DecalHost.IsRunning())
		{
			GRetiringNativeSessions.RemoveAtSwap(Index);
		}
	}
	if (GRetiringNativeSessions.IsEmpty())
	{
		GRetiringNativeTickerHandle.Reset();
		return false;
	}
	return true;
}

static void RetireNativeLobbySession(TSharedPtr<FAcNativeLobbySession> Session)
{
	if (!Session || !Session->Session)
	{
		return;
	}
	Session->Session->RequestClose();
	GRetiringNativeSessions.Add(MoveTemp(Session));
	if (!GRetiringNativePreExitHandle.IsValid())
	{
		GRetiringNativePreExitHandle = FCoreDelegates::OnEnginePreExit.AddStatic(
			&UAcLobbyDomain::DrainRetiringNativeSessions);
	}
	if (!GRetiringNativeTickerHandle.IsValid())
	{
		GRetiringNativeTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateStatic(&TickRetiringNativeSessions), 0.1f);
	}
}

static void WaitForRetiringNativeAccount(const FString& AccountScope)
{
	if (GRetiringNativeSessions.IsEmpty())
	{
		return;
	}
	// Reap anything that already finished before deciding whether we must block for this account.
	TickRetiringNativeSessions(0.0f);
	for (int32 Index = GRetiringNativeSessions.Num() - 1; Index >= 0; --Index)
	{
		if (GRetiringNativeSessions[Index]->AccountScope == AccountScope)
		{
			TSharedPtr<FAcNativeLobbySession> Matching = MoveTemp(GRetiringNativeSessions[Index]);
			GRetiringNativeSessions.RemoveAtSwap(Index);
			Matching.Reset(); // Joins this account's graceful logoff before logging in again.
		}
	}
	if (GRetiringNativeSessions.IsEmpty() && GRetiringNativeTickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(GRetiringNativeTickerHandle);
		GRetiringNativeTickerHandle.Reset();
	}
}

void UAcLobbyDomain::DrainRetiringNativeSessions()
{
	if (GRetiringNativeTickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(GRetiringNativeTickerHandle);
		GRetiringNativeTickerHandle.Reset();
	}
	if (GRetiringNativePreExitHandle.IsValid())
	{
		FCoreDelegates::OnEnginePreExit.Remove(GRetiringNativePreExitHandle);
		GRetiringNativePreExitHandle.Reset();
	}
	TArray<TSharedPtr<FAcNativeLobbySession>> Pending = MoveTemp(GRetiringNativeSessions);
	GRetiringNativeSessions.Reset();
	for (TSharedPtr<FAcNativeLobbySession>& Entry : Pending)
	{
		if (Entry && Entry->Session)
		{
			Entry->Session->RequestClose();
		}
	}
	Pending.Reset();
}

void UAcLobbyDomain::LeaveNativeLobby()
{
	if (Native)
	{
		const FString PreviousAccountScope = Native->PreviousAccountScope;
		if (Native->Session && !IsEngineExitRequested())
		{
			// Let the worker finish its graceful ACE logoff handshake off the game thread so Stop PIE
			// does not stall for the server's logout timer (#7353). Same-account relogin and engine exit wait.
			RetireNativeLobbySession(MoveTemp(Native));
		}
		else
		{
			Native.Reset(); // Joins the worker synchronously when exiting or when no session ran.
		}
		AcLocalSettingsScope::SetAccountScope(PreviousAccountScope);
	}
}

const FAcNativeSessionUpdate* UAcLobbyDomain::GetNativeUpdate() const
{
	return Native && Native->Session && (Phase == EAcLobbyPhase::Ready || Phase == EAcLobbyPhase::NativeInWorld)
		? &Native->Update : nullptr;
}

const AcCore::FClientRuleProfile& UAcLobbyDomain::GetNativeClientRules() const
{
	return Native && Native->Session ? Native->Session->GetClientRules() : AcCore::RetailClientRules;
}

uint32 UAcLobbyDomain::GetNativeSessionEpoch() const
{
	return GetNativeUpdate() ? Native->SessionEpoch : 0;
}

bool UAcLobbyDomain::RequestNativeCharacterCreation(const AcCore::FCharacterCreation& Choice, uint32& OutRequestId)
{
	return Native && Native->Session && Phase == EAcLobbyPhase::Ready &&
		Native->Session->RequestCreateCharacter(Choice, OutRequestId);
}

bool UAcLobbyDomain::RequestNativeCharacterDeletion(uint32 CharacterId, const FString& ConfirmedName,
	uint64 ExpectedRevision, uint32& OutRequestId)
{
	return Native && Native->Session && Phase == EAcLobbyPhase::Ready &&
		Native->Session->RequestDeleteCharacter(CharacterId, ConfirmedName, ExpectedRevision, OutRequestId);
}

bool UAcLobbyDomain::RequestNativeCharacterRestore(uint32 CharacterId, uint64 ExpectedRevision, uint32& OutRequestId)
{
	return Native && Native->Session && Phase == EAcLobbyPhase::Ready &&
		Native->Session->RequestRestoreCharacter(CharacterId, ExpectedRevision, OutRequestId);
}

FString UAcLobbyDomain::GetNativeDecalEndpoint() const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld
		&& (Native->bManualDecalHost || (State.bLoadDecal && Native->DecalHost.IsRunning() && !Native->DecalHost.IsStopping()))
		? Native->Session->GetDecalEndpoint() : FString();
}

const FAcNativeDecalSidecar* UAcLobbyDomain::GetNativeDecalHost(bool& bOutManual) const
{
	bOutManual = Native && Native->bManualDecalHost;
	return Native ? &Native->DecalHost : nullptr;
}

uint32 UAcLobbyDomain::CopyNativeWorldFrame(AcBridgeFrame& Out, uint16& OutTeleportStamp,
	AcNameplateFrame* OutNameplates, FAcNativeOriginalViewFrame* OutOriginalView, AcTranslucencyFrame* OutTranslucency,
	AcAttachmentFrame* OutAttachments, AcAnimationPartFrame* OutParts, uint32* OutSoundSequence) const
{
	if (!Native || !Native->Session || Phase != EAcLobbyPhase::NativeInWorld ||
		!Native->Session->CopyWorldFrame(Native->Update.WorldEntrySequence, Out, OutTeleportStamp, OutNameplates,
			OutOriginalView, OutTranslucency, OutAttachments, OutParts, OutSoundSequence))
	{
		return 0;
	}
	Out.particles.render_policy = AcNativeRenderDegrades::ApplyOriginalViewMode(
		Native->RenderDegrades.GetPolicy(Subsystem), OutOriginalView);
	return Native->SessionEpoch;
}

void UAcLobbyDomain::ObserveNativeFramePublished(uint32 Epoch) const
{
	if (Native && Phase == EAcLobbyPhase::NativeInWorld && Native->HasWorldEpoch(Epoch))
	{
		Native->Session->ObservePublishedFrame(Epoch);
	}
}

uint32 UAcLobbyDomain::CopyNativeTeleport(FAcNativeTeleportState& Out) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->Session->CopyTeleport(Native->Update.WorldEntrySequence, Out) ? Native->SessionEpoch : 0;
}

bool UAcLobbyDomain::RequestNativeTeleportReady(uint32 Epoch, uint32 Sequence, uint32 DestinationCell)
{
	return Native && Phase == EAcLobbyPhase::NativeInWorld && Native->HasWorldEpoch(Epoch) &&
		Native->Session->RequestTeleportReady(Native->Update.WorldEntrySequence, Sequence, DestinationCell);
}

bool UAcLobbyDomain::RequestNativeLogoffCovered(uint32 Epoch)
{
	return Native && Phase == EAcLobbyPhase::NativeInWorld && Native->HasWorldEpoch(Epoch) &&
		Native->Session->RequestLogoffCovered(Native->Update.WorldEntrySequence);
}

bool UAcLobbyDomain::CopyNativeVitals(AcVitals& Out) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld && Native->Session->CopyVitals(Out);
}

bool UAcLobbyDomain::CopyNativeCharacter(uint32& InOutRevision, FAcNativeCharacterData& Out) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->Session->CopyCharacter(InOutRevision, Out);
}

bool UAcLobbyDomain::CopyNativeInventory(uint32& InOutRevision, AcInventorySnapshot& Out) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->Session->CopyInventory(InOutRevision, Out);
}

bool UAcLobbyDomain::ReadNativeCombatBar(uint32& InOutRevision, uint32& OutMode, AcCombatBar& Out,
	FAcNativeSpellFavorites& OutFavorites) const
{
	if (Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld)
	{
		return Native->Session->CopyCombatBar(InOutRevision, OutMode, Out, OutFavorites);
	}
	if (!InOutRevision)
	{
		return false;
	}
	InOutRevision = 0;
	OutMode = 0;
	Out = {};
	return true;
}

EAcNativeGameplayResult UAcLobbyDomain::RequestNativeCombat(const FAcNativeCombatInput& Input)
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld
		? Native->Session->RequestCombat(Input) : EAcNativeGameplayResult::Unavailable;
}

bool UAcLobbyDomain::ReadNativeCombatSnapshot(uint32 PlayerId, FAcNativeCombatSnapshot& Out) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->Session->CopyCombatSnapshot(PlayerId, Out);
}

uint32 UAcLobbyDomain::ReadNativePhysicalAttackBindingMode() const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld
		? Native->Session->ReadPhysicalAttackBindingMode() : 0u;
}

uint32 UAcLobbyDomain::ReadNativeRequestedCombatMode() const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld
		? Native->Session->ReadRequestedCombatMode() : 0u;
}

EAcNativeGameplayResult UAcLobbyDomain::RequestNativeMovementAction(EAcNativeMovementAction Action)
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld
		? Native->Session->RequestMovementAction(Action) : EAcNativeGameplayResult::Unavailable;
}

EAcNativeGameplayResult UAcLobbyDomain::RequestNativeSelectionKey(uint32 RetailAction)
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld
		? Native->Session->RequestSelectionKey(RetailAction) : EAcNativeGameplayResult::Unavailable;
}

EAcNativeGameplayResult UAcLobbyDomain::RequestNativeAnimationEmote(uint32 Command)
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld
		? Native->Session->RequestAnimationEmote(Command) : EAcNativeGameplayResult::Unavailable;
}

EAcNativeGameplayResult UAcLobbyDomain::RequestNativeSpellCast(uint32 SpellId)
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld
		? Native->Session->RequestSpellCast(SpellId) : EAcNativeGameplayResult::Unavailable;
}

bool UAcLobbyDomain::CopyNativeBook(uint32& InOutRevision, FAcNativeBookSnapshot& Out) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->Session->CopyBook(InOutRevision, Out);
}

bool UAcLobbyDomain::CopyNativeAppraisals(uint32& InOutRevision, TArray<FAcNativeAppraisalRef>& Out) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->Session->CopyAppraisals(InOutRevision, Out);
}

bool UAcLobbyDomain::RequestNativeInscription(uint32 Epoch, FAcNativeInscriptionCommand Command, uint32& OutSequence)
{
	return Native && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->HasWorldEpoch(Epoch) && Native->Session->RequestInscription(MoveTemp(Command), OutSequence);
}

bool UAcLobbyDomain::CopyNativeInscriptionResult(FAcNativeInscriptionResult& Out) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->Session->CopyInscriptionResult(Out);
}

bool UAcLobbyDomain::RequestNativeBook(uint32 Epoch, FAcNativeBookCommand Command, uint32& OutRequest)
{
	return Native && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->HasWorldEpoch(Epoch) && Native->Session->RequestBook(MoveTemp(Command), OutRequest);
}

const FAcNativeSession* UAcLobbyDomain::FindNativeInWorldSession() const
{
	return Native && Phase == EAcLobbyPhase::NativeInWorld ? Native->Session.Get() : nullptr;
}

FAcNativeSession* UAcLobbyDomain::FindNativeInWorldSession()
{
	return Native && Phase == EAcLobbyPhase::NativeInWorld ? Native->Session.Get() : nullptr;
}

const FAcNativeSession* UAcLobbyDomain::FindNativeInWorldSession(uint32 Epoch) const
{
	return Native && Phase == EAcLobbyPhase::NativeInWorld && Native->HasWorldEpoch(Epoch) ?
		Native->Session.Get() : nullptr;
}

FAcNativeSession* UAcLobbyDomain::FindNativeInWorldSession(uint32 Epoch)
{
	return Native && Phase == EAcLobbyPhase::NativeInWorld && Native->HasWorldEpoch(Epoch) ?
		Native->Session.Get() : nullptr;
}

bool UAcLobbyDomain::CopyNativeVendor(uint32& InOutRevision, AcVendorSnapshot& Out) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->Session->CopyVendor(InOutRevision, Out);
}

bool UAcLobbyDomain::CopyNativeVendorStage(uint32 Epoch, FAcNativeVendorStageView& InOut) const
{
	return Native && Phase == EAcLobbyPhase::NativeInWorld && Native->HasWorldEpoch(Epoch) &&
		Native->Session->CopyVendorStage(InOut);
}

uint64 UAcLobbyDomain::EditNativeVendorStage(uint32 Epoch, const FAcNativeVendorStageEdit& Edit)
{
	return Native && Phase == EAcLobbyPhase::NativeInWorld && Native->HasWorldEpoch(Epoch)
		? Native->Session->EditVendorStage(Edit) : 0;
}

bool UAcLobbyDomain::CopyNativeExternalContainer(uint32& InOutRevision, AcExternalContainerSnapshot& Out) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->Session->CopyExternalContainer(InOutRevision, Out);
}

bool UAcLobbyDomain::CopyNativeTrade(uint32& InOutRevision, AcTradeSession& Out, uint32& OutCompletionCount) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->Session->CopyTrade(InOutRevision, Out, OutCompletionCount);
}

bool UAcLobbyDomain::IsNativeOtherPlayer(uint32 ObjectId) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->Session->IsOtherPlayer(ObjectId);
}

uint32 UAcLobbyDomain::QueryNativeUseTarget(uint32 SourceId, uint32 TargetId) const
{
	const std::optional<bool> bCompatible = Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld
		? Native->Session->IsUseTargetCompatible(SourceId, TargetId) : std::nullopt;
	if (!bCompatible)
	{
		return AC_TARGET_QUERY_UNAVAILABLE;
	}
	return *bCompatible ? AC_TARGET_QUERY_COMPATIBLE : AC_TARGET_QUERY_INCOMPATIBLE;
}

EAcNativeGameplayResult UAcLobbyDomain::AnswerNativeConfirmation(const FAcNativeConfirmationAnswer& Answer, uint32 Epoch)
{
	return Native && Phase == EAcLobbyPhase::NativeInWorld && Native->HasWorldEpoch(Epoch)
		? Native->Session->AnswerConfirmation(Answer) : EAcNativeGameplayResult::Unavailable;
}

EAcNativeGameplayResult UAcLobbyDomain::RequestNativeVendor(const FAcNativeVendorCommand& Command, uint32 Epoch)
{
	return Native && Phase == EAcLobbyPhase::NativeInWorld && Native->HasWorldEpoch(Epoch)
		? Native->Session->RequestVendor(Command) : EAcNativeGameplayResult::Unavailable;
}

EAcNativeGameplayResult UAcLobbyDomain::RequestNativeTrade(const FAcNativeTradeCommand& Command, uint32 Epoch)
{
	return Native && Phase == EAcLobbyPhase::NativeInWorld && Native->HasWorldEpoch(Epoch)
		? Native->Session->RequestTrade(Command) : EAcNativeGameplayResult::Unavailable;
}

EAcNativeGameplayResult UAcLobbyDomain::RequestNativeInventory(const AcCore::FInventoryIntent& Intent, uint64 RequestId)
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld
		? Native->Session->RequestInventory(Intent, RequestId) : EAcNativeGameplayResult::Unavailable;
}

bool UAcLobbyDomain::TakeNativeInventoryResult(FAcNativeInventoryResult& Out)
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld && Native->Session->TakeInventoryResult(Out);
}

EAcNativeGameplayResult UAcLobbyDomain::RequestNativeAppraise(uint32 ObjectId, bool bBackground)
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld
		? Native->Session->RequestAppraise(ObjectId, bBackground) : EAcNativeGameplayResult::Unavailable;
}

void UAcLobbyDomain::SetNativeSelection(uint32 ObjectId)
{
	if (Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld)
	{
		Native->Session->SetSelection(ObjectId);
	}
}

void UAcLobbyDomain::ObserveNativeSelectionView(uint32 Epoch, EAcNativeSelectionViewEvent Event,
	TFunctionRef<bool(uint32)> WasDrawn) const
{
	if (Native && Phase == EAcLobbyPhase::NativeInWorld && Native->HasWorldEpoch(Epoch))
	{
		Native->Session->ObserveSelectionView(Native->Update.WorldEntrySequence, Event, WasDrawn);
	}
}

void UAcLobbyDomain::SetNativeViewer(uint16 TeleportStamp, uint32 ViewGeneration,
	const FAcNativeViewerControls* Controls, uint64 RequestFrame) const
{
	if (Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld)
	{
		Native->Session->SetViewer(Native->Update.WorldEntrySequence, TeleportStamp, ViewGeneration, Controls, RequestFrame);
	}
}

bool UAcLobbyDomain::QueryNativeWorldName(uint32 Iid, FAcWorldNameAckState& Out) const
{
	FAcNativeWorldName Answer{};
	if (!(Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->Session->QueryWorldName(Iid, Answer)))
	{
		return false;
	}
	Out = FAcWorldNameAckState();
	Out.Iid = Iid;
	Out.Result = Answer.Name.IsEmpty() ? AC_WORLD_NAME_UNKNOWN : AC_WORLD_NAME_NAMED;
	Out.Name = MoveTemp(Answer.Name);
	Out.ItemType = Answer.ItemType;
	Out.Wcid = Answer.Wcid;
	Out.StackSize = Answer.StackSize;
	Out.MaxStackSize = Answer.MaxStackSize;
	Out.IconDid = Answer.IconId;
	Out.UnderlayIconDid = Answer.UnderlayIconId;
	Out.OverlayIconDid = Answer.OverlayIconId;
	Out.WeenieBitfield = Answer.DescriptionFlags;
	return true;
}

bool UAcLobbyDomain::CopyNativeSelectionIndicator(uint32& InOutRevision, AcSelectionIndicator& Out) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->Session->CopySelectionIndicator(InOutRevision, Out);
}

bool UAcLobbyDomain::CopyNativeLinkStatus(uint32& InOutRevision, AcLinkStatusSnapshot& Out) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->Session->CopyLinkStatus(InOutRevision, Out);
}

bool UAcLobbyDomain::ReadNativeSelection(uint32& InOutRevision, uint32& OutObjectId, FString& OutName,
	AcSelectionUse& OutUse, bool& bOutHealthValid, float& OutHealthFraction, AcSelectionMana& OutMana,
	uint32& OutCastFlags) const
{
	if (Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld)
	{
		return Native->Session->ReadSelection(InOutRevision, OutObjectId, OutName, OutUse,
			bOutHealthValid, OutHealthFraction, OutMana, OutCastFlags);
	}
	if (InOutRevision)
	{
		InOutRevision = 0;
		OutObjectId = 0;
		OutName.Reset();
		OutUse = {};
		bOutHealthValid = false;
		OutHealthFraction = 0.0f;
		OutMana = {};
		OutCastFlags = 0;
		return true;
	}
	return false;
}

EAcNativeGameplayResult UAcLobbyDomain::RequestNativeChatCommand(const FString& Command)
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld
		? Native->Session->RequestChatCommand(Command) : EAcNativeGameplayResult::Unavailable;
}

double UAcLobbyDomain::GetLastNativePlayerCommandSeconds() const
{
	return Native && Native->Session ? Native->Session->GetLastPlayerCommandSeconds() : 0.0;
}

double UAcLobbyDomain::GetLastNativeAdminTargetSeconds() const
{
	return Native && Native->Session ? Native->Session->GetLastAdminTargetSeconds() : 0.0;
}

TOptional<bool> UAcLobbyDomain::GetNativeRoomChatEligibility(EAcNativeChatRoom Room) const
{
	if (Phase != EAcLobbyPhase::NativeInWorld)
	{
		return {};
	}
	return Native && Native->Session && Native->Session->CanSendRoomChat(Room);
}

bool UAcLobbyDomain::RequestNativeChatLinkClick(uint32 Id, const FString& Text)
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld
		&& Native->Session->RequestChatLinkClick(Id, Text);
}

FAcNativeGameplayStatus UAcLobbyDomain::GetNativeGameplayStatus() const
{
	return Native && Native->Session ? Native->Session->GetGameplayStatus() : FAcNativeGameplayStatus{};
}

void UAcLobbyDomain::SetNativeMovementInput(const FAcNativeMovementInput& Input)
{
	if (Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld)
	{
		Native->Session->SetMovementInput(Input);
	}
}

bool UAcLobbyDomain::CopyNativeScriptEvents(AcScriptEvents& Out) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld && Native->Session->CopyScriptEvents(Out);
}

bool UAcLobbyDomain::ReadNativeParticleEvents(uint64 ThroughSequence, uint64& InOutSequence, TArray<FAcNativeParticleEvent>& Out,
	uint32& OutDropped) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->Session->ReadParticleEvents(ThroughSequence, InOutSequence, Out, OutDropped);
}

bool UAcLobbyDomain::CopyNativeScriptTypeEvents(AcScriptTypeEvents& Out) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->Session->CopyScriptTypeEvents(Out);
}

bool UAcLobbyDomain::CopyNativeSoundEvents(AcSoundEvents& Out) const
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld && Native->Session->CopySoundEvents(Out);
}

void UAcLobbyDomain::SetNativeOriginalViewSoundListener(uint32 Epoch, const AcCore::FObjectPosition& Listener)
{
	if (Native && Phase == EAcLobbyPhase::NativeInWorld && Native->HasWorldEpoch(Epoch))
	{
		Native->Session->SetOriginalViewSoundListener(Listener);
	}
}

TSharedPtr<FAcNativePresentationAudit, ESPMode::ThreadSafe> UAcLobbyDomain::GetNativePresentationAudit() const
{
	return Native && Native->Session ? Native->Session->GetPresentationAudit() : nullptr;
}

void UAcLobbyDomain::ReadNativeUiEvents(uint32& InOutLastSeq, TArray<FAcNativeUiEvent>& Out,
	uint32& OutDropped) const
{
	if (Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld)
	{
		Native->Session->ReadUiEvents(InOutLastSeq, Out, OutDropped);
	}
	else
	{
		InOutLastSeq = ~0u;
		OutDropped = 0;
	}
}

bool UAcLobbyDomain::RequestNativeEnter(uint32 CharacterId)
{
	if (!Native || !Native->Session || Native->bEnterRequested ||
		Native->Update.Phase != EAcNativeSessionPhase::CharacterList)
	{
		return false;
	}
	Native->bEnterRequested = Native->Session->RequestEnter(CharacterId);
	return Native->bEnterRequested;
}

static FString DeriveNativeAccountScope(const FString& Host, uint16 Port, const FString& Account)
{
	// Same v1 scope as the hosted lobby, so switching the backend keeps per-account settings.
	const FString Identity = FString::Printf(TEXT("%s:%u\n%s"), *Host, static_cast<uint32>(Port), *Account);
	uint64 Hash = 14695981039346656037ull;
	for (TCHAR Unit : Identity)
	{
		Hash ^= static_cast<uint16>(Unit >= TEXT('A') && Unit <= TEXT('Z') ? Unit + (TEXT('a') - TEXT('A')) : Unit);
		Hash *= 1099511628211ull;
	}
	return FString::Printf(TEXT("v1-%016llx"), static_cast<unsigned long long>(Hash));
}

bool UAcLobbyDomain::StartNative(const FString& Host, uint16 Port, const FString& Account, FString& Password,
	bool bOpenDecalEndpoint)
{
	const FString DatDirectory = AcResolveNativeDatDirectory();
	const TArray<FString> MissingDats = AcFindMissingNativeDats(DatDirectory);
	if (!MissingDats.IsEmpty())
	{
		AcLobbyCredentials::Scrub(Password);
		FString DisplayDirectory = DatDirectory;
		FPaths::MakePlatformFilename(DisplayDirectory);
		SetStatus(FText::Format(NSLOCTEXT("MattekarLobby", "NativeMissingDats",
			"Missing game data in {0}\n{1}\nRerun Mattekar Setup and choose the Asheron's Call folder. "
			"If you use Wine or Proton, run Setup in the same prefix as Mattekar."),
			FText::FromString(DisplayDirectory), FText::FromString(FString::Join(MissingDats, TEXT(", ")))), EAcUiTone::Negative);
		Broadcast();
		return false;
	}
	const FString AccountScope = DeriveNativeAccountScope(Host, Port, Account);
	WaitForRetiringNativeAccount(AccountScope);
	Native->Session = FAcNativeSession::Start(Host, Port, Account, Password, DatDirectory, bOpenDecalEndpoint);
	if (!Native->Session)
	{
		SetStatus(NSLOCTEXT("MattekarLobby", "NativeStartup", "Mattekar couldn't start the native session."), EAcUiTone::Negative);
		Broadcast();
		return false;
	}
	Native->AccountScope = AccountScope;
	LoginAccountName = Account;
	Native->Update = {};
	Native->AdvanceSessionEpoch();
	Native->bEnterRequested = false;
	// -MattekarNativeDecal opens the endpoint for a plugin host the developer attaches by hand
	// (re/wire/native-decal-actions.md); the endpoint takes one host, so the lobby starts none.
	Native->bManualDecalHost = FParse::Param(FCommandLine::Get(), TEXT("MattekarNativeDecal"));
	Native->DecalHost.BeginLogin();
	Native->bDecalHostEntry = false;
	Native->bDecalHostList = false;
	Phase = EAcLobbyPhase::LoggingIn;
	SetStatus(NSLOCTEXT("MattekarLobby", "NativeConnecting", "Connecting to the server..."), EAcUiTone::Normal);
	Broadcast();
	return true;
}

static FText NativeErrorText(EAcNativeSessionError Error)
{
	switch (Error)
	{
	case EAcNativeSessionError::Socket:
		return NSLOCTEXT("MattekarLobby", "NativeSocket", "Mattekar couldn't open a connection to that server. Check its address.");
	case EAcNativeSessionError::Authentication:
		return NSLOCTEXT("MattekarLobby", "NativeAuth", "The server didn't accept the login. Check your account name and password.");
	case EAcNativeSessionError::LoginTimeout:
		return NSLOCTEXT("MattekarLobby", "NativeLoginTimeout", "The server didn't finish logging in. Try again.");
	case EAcNativeSessionError::DatNegotiation:
		return NSLOCTEXT("MattekarLobby", "NativeDatNegotiation", "The server refused the installed game data.");
	case EAcNativeSessionError::Character:
		return NSLOCTEXT("MattekarLobby", "NativeCharacter", "The server refused the character login.");
	case EAcNativeSessionError::EnterTimeout:
		return NSLOCTEXT("MattekarLobby", "NativeEnterTimeout", "The server didn't finish entering the world.");
	case EAcNativeSessionError::LogoffTimeout:
		return NSLOCTEXT("MattekarLobby", "NativeLogoffTimeout", "The server didn't confirm character logoff. Wait before trying to log in again.");
	default:
		return NSLOCTEXT("MattekarLobby", "NativeConnectionLost", "The connection to the server ended.");
	}
}

void UAcLobbyDomain::ApplyNativeDecalChoice()
{
	if (!Native || Native->bManualDecalHost)
	{
		return;
	}
	if (!State.bLoadDecal || !IsDecalInstalled())
	{
		Native->DecalHost.Stop(FPlatformTime::Seconds());
		Native->bDecalHostList = false;
		Native->bDecalHostEntry = false;
		if (Native->Session)
		{
			Native->Session->SetDecalHostActive(false);
		}
		return;
	}
	if (!Native->Session || Native->DecalHost.HasWineAddressConflict())
	{
		return;
	}
	if (Phase == EAcLobbyPhase::Ready && Native->Update.Phase == EAcNativeSessionPhase::CharacterList)
	{
		StartDecalHostOnce(*Native, true, Native->bDecalHostList);
	}
	else if (Phase == EAcLobbyPhase::NativeInWorld && Native->Update.Phase == EAcNativeSessionPhase::InWorld)
	{
		StartDecalHostOnce(*Native, true, Native->bDecalHostEntry);
	}
}

void UAcLobbyDomain::TickNative()
{
	Native->DecalHost.Tick(FPlatformTime::Seconds(), State.bLoadDecal ? Subsystem.Get() : nullptr);
	// Also runs without a network update, so a quick off/on waits for cleanup then starts afresh.
	ApplyNativeDecalChoice();
	// Plugins see typed lines and prompts first only while a host runs for the endpoint (#5934).
	if (Native->Session)
	{
		Native->Session->SetDecalHostActive(Native->bManualDecalHost
			|| (State.bLoadDecal && Native->DecalHost.IsRunning() && !Native->DecalHost.IsStopping()));
	}
	if (Native->LauncherLink)
	{
		const bool bTimedOut = FPlatformTime::Seconds() >= Native->LauncherDeadline;
		FAcLobbyLoginRequest Request;
		bool bReceived = false;
		const bool bOpened = Native->LauncherLink->TryOpen(Native->LauncherPipe);
		const bool bFailed = bTimedOut || (bOpened && !Native->LauncherLink->PollLauncherLogin(Request, bReceived));
		if (!bFailed && !bReceived)
		{
			return;
		}
		Native->LauncherLink.Reset();
		Native->LauncherPipe.Reset();
		Phase = EAcLobbyPhase::Idle;
		if (bFailed)
		{
			AcLobbyCredentials::Scrub(Request.Password);
			SetStatus(NSLOCTEXT("MattekarLobby", "LauncherLinkFailed", "The launcher login could not be received. Restart Mattekar to try again."), EAcUiTone::Negative);
			Broadcast();
			return;
		}
		Native->LauncherCharacter = MoveTemp(Request.Character);
		if (!StartNative(Request.Host, static_cast<uint16>(Request.Port), Request.Account, Request.Password,
			IsDecalInstalled()))
		{
			Native->LauncherCharacter.Reset();
		}
		AcLobbyCredentials::Scrub(Request.Password);
	}
	SyncNativeSession();
}

bool UAcLobbyDomain::SyncNativeSession()
{
	if (!Native || !Native->Session)
	{
		return false;
	}
	const uint64 PreviousWorldEntry = Native->Update.WorldEntrySequence;
	if (!Native->Session->Poll(Native->Update))
	{
		return false;
	}
	if (Phase == EAcLobbyPhase::ClientEnding && Native->Update.Phase < EAcNativeSessionPhase::Closing)
	{
		return true;
	}
	switch (Native->Update.Phase)
	{
	case EAcNativeSessionPhase::CharacterList:
		Native->bEnterRequested = false;
		Native->bDecalHostEntry = false;
		AcLocalSettingsScope::SetAccountScope(Native->AccountScope);
		Phase = EAcLobbyPhase::Ready;
		// From the character list, as retail Decal loads plugins before login: a filter there may pick the
		// character a launcher named (#5956). The saved choice is read now, so a tick here applies at once.
		ApplyNativeDecalChoice();
		if (!Native->LauncherCharacter.IsEmpty())
		{
			const uint32 CharacterId = AcFindLauncherCharacter(Native->Update.Characters, Native->LauncherCharacter);
			Native->LauncherCharacter.Reset(); // exactly one entry attempt, including the missing-name case
			if (!CharacterId || !RequestNativeEnter(CharacterId))
			{
				SetStatus(NSLOCTEXT("MattekarLobby", "LauncherCharacterMissing", "The requested character is unavailable. Choose a character to continue."), EAcUiTone::Negative);
			}
		}
		break;
	case EAcNativeSessionPhase::InWorld:
		if (Native->Update.WorldEntrySequence != PreviousWorldEntry)
		{
			// Each character entry invalidates the previous world's frames and UI requests.
			Native->AdvanceSessionEpoch();
			Native->bDecalHostEntry = false;
		}
		Phase = EAcLobbyPhase::NativeInWorld;
		SetStatus(FText::GetEmpty(), EAcUiTone::Normal);
		Native->bDecalHostList = false;
		ApplyNativeDecalChoice();
		break;
	case EAcNativeSessionPhase::ReturningToCharacterList:
		Phase = EAcLobbyPhase::Ready;
		break;
	case EAcNativeSessionPhase::Closing:
		Native->DecalHost.Release(FPlatformTime::Seconds());
		Phase = EAcLobbyPhase::ClientEnding;
		SetStatus(Native->Update.ErrorText.IsEmpty()
			? NSLOCTEXT("MattekarLobby", "NativeDisconnecting", "Closing the connection to the server...")
			: FText::FromString(Native->Update.ErrorText),
			Native->Update.ErrorText.IsEmpty() ? EAcUiTone::Muted : EAcUiTone::Negative);
		break;
	case EAcNativeSessionPhase::Closed:
	case EAcNativeSessionPhase::Failed:
	{
		const bool bFailed = Native->Update.Phase == EAcNativeSessionPhase::Failed;
		Native->LauncherCharacter.Reset();
		Native->DecalHost.Release(FPlatformTime::Seconds());
		SetStatus(!Native->Update.ErrorText.IsEmpty() ? FText::FromString(Native->Update.ErrorText)
			: bFailed ? NativeErrorText(Native->Update.Error)
			: (Native->Update.bLogoffConfirmed ? NSLOCTEXT("MattekarLobby", "NativeLoggedOut", "Logged out.")
				: FText::GetEmpty()), bFailed ? EAcUiTone::Negative : EAcUiTone::Muted);
		Native->Session.Reset();
		AcLocalSettingsScope::SetAccountScope(Native->PreviousAccountScope);
		Phase = EAcLobbyPhase::Idle;
		if (Native->bQuitAfterClose)
		{
			Native->bQuitAfterClose = false;
			RequestQuit();
		}
		break;
	}
	default:
		break;
	}
	UpdateScreenAndGameplayInput();
	Broadcast();
	return true;
}

bool UAcLobbyDomain::CloseNative()
{
	if (!Native->Session || Phase == EAcLobbyPhase::ClientEnding)
	{
		return false;
	}
	Native->Session->RequestClose();
	Phase = EAcLobbyPhase::ClientEnding;
	SetStatus(NSLOCTEXT("MattekarLobby", "NativeDisconnecting", "Closing the connection to the server..."), EAcUiTone::Muted);
	Broadcast();
	return true;
}

#if WITH_DEV_AUTOMATION_TESTS && PLATFORM_WINDOWS
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "UObject/UObjectGlobals.h"
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"

struct FAcNativeDecalChoiceTestAccess
{
	static HANDLE Prepare(UAcLobbyDomain& Lobby)
	{
		Lobby.Native = MakeShared<FAcNativeLobbySession>();
		Lobby.bDecalInstalled = true;
		Lobby.bDecalHostInstalled = true;
		Lobby.Native->bDecalHostList = true;
		Lobby.Native->bDecalHostEntry = true;
		HANDLE Event = CreateEventW(nullptr, true, false, nullptr);
		Lobby.Native->DecalHost.StopEvent = Event;
		return Event;
	}
	static bool IsFreshStartAllowed(const UAcLobbyDomain& Lobby)
	{
		return !Lobby.Native->bDecalHostList && !Lobby.Native->bDecalHostEntry;
	}
	static void Release(UAcLobbyDomain& Lobby) { Lobby.Native.Reset(); }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalChoiceTest, "Mattekar.Lobby.Native.DecalChoice",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalChoiceTest::RunTest(const FString& Parameters)
{
	const FString Folder = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Automation"),
		TEXT("DecalChoice-") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
	Lobby->InitializeForTests(Folder);
	const HANDLE Stop = FAcNativeDecalChoiceTestAccess::Prepare(*Lobby);
	if (!TestTrue(TEXT("private lifecycle event"), static_cast<bool>(Stop)))
	{
		FAcNativeDecalChoiceTestAccess::Release(*Lobby);
		IFileManager::Get().DeleteDirectory(*Folder, false, true);
		return false;
	}
	TestFalse(TEXT("choice defaults off"), Lobby->IsLoadDecalChosen());
	TestTrue(TEXT("tick saves the enabled choice"), Lobby->SetLoadDecal(true) && Lobby->IsLoadDecalChosen());
	TestEqual(TEXT("tick does not stop an enabled host"), WaitForSingleObject(Stop, 0), static_cast<DWORD>(WAIT_TIMEOUT));
	TestTrue(TEXT("untick saves the disabled choice"), Lobby->SetLoadDecal(false) && !Lobby->IsLoadDecalChosen());
	TestEqual(TEXT("untick signals normal cleanup"), WaitForSingleObject(Stop, 0), static_cast<DWORD>(WAIT_OBJECT_0));
	TestTrue(TEXT("untick clears both start guards"), FAcNativeDecalChoiceTestAccess::IsFreshStartAllowed(*Lobby));
	// A new automatic host owns a fresh unsignaled event after the previous one has exited.
	ResetEvent(Stop);
	TestTrue(TEXT("retick saves the enabled choice"), Lobby->SetLoadDecal(true) && Lobby->IsLoadDecalChosen());
	TestEqual(TEXT("retick leaves a fresh host unstopped"), WaitForSingleObject(Stop, 0), static_cast<DWORD>(WAIT_TIMEOUT));
	TestTrue(TEXT("retick permits a fresh list or entry start"), FAcNativeDecalChoiceTestAccess::IsFreshStartAllowed(*Lobby));
	FAcNativeDecalChoiceTestAccess::Release(*Lobby);
	IFileManager::Get().DeleteDirectory(*Folder, false, true);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLoginLobbyOptionsScenarioTest, "Mattekar.Lobby.Scenario.OptionsBeforeEntry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLoginLobbyOptionsScenarioTest::RunTest(const FString&)
{
	const FString Folder = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Automation"),
		TEXT("LobbyScenario-") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
	FHudLayoutTestViewport Viewport;
	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
	Lobby->InitializeForTests(Folder);
	const HANDLE Stop = FAcNativeDecalChoiceTestAccess::Prepare(*Lobby);
	Lobby->Native->SessionEpoch = 1;
	Lobby->Native->Update.Phase = EAcNativeSessionPhase::CharacterList;
	Lobby->Native->Update.AllowedCharacters = 20;
	Lobby->Native->Update.Characters.Add({0x50000456, TEXT("Bea"), 0, false});
	Lobby->bDecalInstalled = true;
	Lobby->bDecalHostInstalled = true;
	UAcPreWorldDomain* PreWorld = FAcUiModelTestAccess::MakePreWorldDomain();
	PreWorld->Lobby = Lobby;
	PreWorld->NativeRevision = 1;
	PreWorld->ApplyNativeRoster(Lobby->Native->Update, 0x50000456);
	AcPreWorldScreenTests::ExpectNoPlayerFocus(*this);
	UAcPreWorldScreen* Screen = AcPreWorldScreenTests::MakeScreen(*this, Viewport);
	ON_SCOPE_EXIT
	{
		if (Screen)
		{
			Screen->RemoveFromParent();
		}
		Lobby->Native.Reset();
		IFileManager::Get().DeleteDirectory(*Folder, false, true);
	};
	if (!Screen)
	{
		return false;
	}
	Screen->SetPreWorldDomain(PreWorld);
	UAcUiCheckBox* Check = AcPreWorldScreenTests::Find<UAcUiCheckBox>(*Screen, TEXT("PreWorldLoadDecal"));
	if (!TestNotNull(TEXT("the roster has its actual Load Decal control"), Check))
	{
		return false;
	}
	TestTrue(TEXT("native with Decal installed offers the checkbox"), Check->IsVisible());
	TestFalse(TEXT("a fresh lobby starts unticked"), Check->IsChecked());
	if (!TestTrue(TEXT("isolated host cleanup signal exists"), static_cast<bool>(Stop)))
	{
		return false;
	}
	for (const bool bWanted : {true, false, true, false, true})
	{
		// Exercise the control's normal change delegate through PreWorld -> Lobby, not SetLoadDecal directly.
		Check->SetIsChecked(bWanted);
		Check->OnCheckStateChanged.Broadcast(bWanted);
		TestEqual(TEXT("the choice seen at entry is the current checkbox value"), Lobby->IsLoadDecalChosen(), bWanted);
		TestEqual(TEXT("the roster reads the same saved choice"), PreWorld->IsLoadDecalChosen(), bWanted);
		TestEqual(TEXT("unticking signals the running host to stop before entry"), WaitForSingleObject(Stop, 0),
			static_cast<DWORD>(bWanted ? WAIT_TIMEOUT : WAIT_OBJECT_0));
		TestEqual(TEXT("the already-created avatar stays selected"), PreWorld->GetModel()->GetSelectedGid(), int64{0x50000456});
		ResetEvent(Stop);
	}
	UAcLobbyDomain* Reloaded = NewObject<UAcLobbyDomain>();
	Reloaded->InitializeForTests(Folder);
	TestTrue(TEXT("a later entry reloads the final non-default ticked choice"), Reloaded->IsLoadDecalChosen());
	return true;
}
#endif

bool UAcLobbyDomain::RequestNativeCharacterLogoff()
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->Session->RequestCharacterLogoff();
}

bool UAcLobbyDomain::RequestNativeQuit()
{
	if (!Native || !Native->Session)
	{
		return false;
	}
	Native->bQuitAfterClose = true;
	CloseNative();
	return true;
}

#if !UE_BUILD_SHIPPING
static bool IsDeveloperProfileLabel(const FString& Label)
{
	if (Label.IsEmpty() || Label.Len() > 64)
	{
		return false;
	}
	for (TCHAR Unit : Label)
	{
		if (!((Unit >= TEXT('a') && Unit <= TEXT('z')) ||
			(Unit >= TEXT('0') && Unit <= TEXT('9')) || Unit == TEXT('-') || Unit == TEXT('_')))
		{
			return false;
		}
	}
	return true;
}

static void ReadDeveloperProfileIndex(FString& OutProfile, FString& OutAccount, FString& OutCharacter,
	FString& OutServer, bool& bOutCheckoutSelected)
{
	const FString IndexPath = AcLocalSettingsScope::AccountsIndexPath();
	const int64 Size = IFileManager::Get().FileSize(*IndexPath);
	FString Text;
	TSharedPtr<FJsonObject> Index;
	if (Size <= 0 || Size > 1024 * 1024 || !FFileHelper::LoadFileToString(Text, *IndexPath) ||
		!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Index) || !Index)
	{
		return;
	}
	const TSharedPtr<FJsonObject>* Profiles = nullptr;
	if (!Index->TryGetObjectField(TEXT("profiles"), Profiles))
	{
		return;
	}
	const uint32 Instance = AcBridgeInstance::Get();
	const TSharedPtr<FJsonObject>* ActiveByInstance = nullptr;
	const TSharedPtr<FJsonObject>* Entry = nullptr;
	if (Instance && Index->TryGetObjectField(TEXT("active_by_instance"), ActiveByInstance) &&
		(*ActiveByInstance)->TryGetStringField(FString::FromInt(Instance), OutProfile) &&
		(*Profiles)->TryGetObjectField(OutProfile, Entry))
	{
		bOutCheckoutSelected = true;
	}
	else if (!Index->TryGetStringField(TEXT("active"), OutProfile) ||
		!(*Profiles)->TryGetObjectField(OutProfile, Entry))
	{
		return;
	}
	(*Entry)->TryGetStringField(TEXT("account"), OutAccount);
	(*Entry)->TryGetStringField(TEXT("char"), OutCharacter);
	(*Entry)->TryGetStringField(TEXT("server"), OutServer);
}

bool UAcLobbyDomain::PlayDeveloperProfile()
{
	if (!IsNativeBackend() || Phase != EAcLobbyPhase::Idle)
	{
		return false;
	}
	FString Profile;
	FString Account;
	FString Character;
	FString Server;
	bool bCheckoutSelected = false;
	ReadDeveloperProfileIndex(Profile, Account, Character, Server, bCheckoutSelected);
	FString Password;
	if (!bCheckoutSelected)
	{
		const FString EnvironmentAccount = FPlatformMisc::GetEnvironmentVariable(TEXT("AC_ACCOUNT"));
		const FString EnvironmentCharacter = FPlatformMisc::GetEnvironmentVariable(TEXT("AC_CHAR"));
		if (!EnvironmentAccount.IsEmpty() && !EnvironmentCharacter.IsEmpty())
		{
			Password = FPlatformMisc::GetEnvironmentVariable(TEXT("AC_PASSWORD"));
			if (!Password.IsEmpty())
			{
				Account = EnvironmentAccount;
				Character = EnvironmentCharacter;
			}
		}
	}
	if (Password.IsEmpty() && IsDeveloperProfileLabel(Profile) && !Character.IsEmpty())
	{
		FString VaultAccount;
		AcLobbyCredentials::ReadDeveloperProfile(Profile, VaultAccount, Password);
		if (Account.IsEmpty())
		{
			Account = MoveTemp(VaultAccount);
		}
	}
	if (Server.IsEmpty())
	{
		Server = FPlatformMisc::GetEnvironmentVariable(TEXT("AC_SERVER"));
	}
	if (Server.IsEmpty())
	{
		Server = TEXT("127.0.0.1:9000");
	}
	FString Host = Server;
	FString PortText;
	int32 Port = 9000;
	const bool bPortValid = !Server.Split(TEXT(":"), &Host, &PortText) || LexTryParseString(Port, *PortText);
	if (Account.IsEmpty() || Password.IsEmpty() || !bPortValid ||
		!AcLobbyStore::IsValidHost(Host) || !AcLobbyStore::IsValidPort(Port))
	{
		AcLobbyCredentials::Scrub(Password);
		SetStatus(NSLOCTEXT("MattekarLobby", "NativeDevProfile", "Choose a developer profile with credentials and a valid server address."), EAcUiTone::Negative);
		Broadcast();
		return false;
	}
	// Load Decal as a player's Play has it.
	return StartNative(Host, static_cast<uint16>(Port), Account, Password, IsDecalInstalled());
}
#endif

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeLobbyGameplayCaptureTest, "Mattekar.Lobby.Domain.NativeGameplayCapture",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeLobbyGameplayCaptureTest::RunTest(const FString&)
{
	FHudLayoutTestViewport Fixture(UGameViewportClient::StaticClass(), EWorldType::Game);
	UGameViewportClient& Viewport = *Fixture.World->GetGameViewport();
	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>(Fixture.World);
	Lobby->Subsystem = Fixture.World->GetSubsystem<UAcBridgeSubsystem>();
	if (!TestNotNull(TEXT("the test world owns an input subsystem"), Lobby->Subsystem.Get()))
	{
		return false;
	}
	UAcBridgeInput* Input = Lobby->Subsystem->GetInputSource();
	if (!TestNotNull(TEXT("the modal can block the world input"), Input))
	{
		return false;
	}
	FAcInputBindingSet Bindings;
	Bindings.ResetToDefaults();
	Input->ApplyCommittedBindings(Bindings);
	Lobby->Native = MakeShared<FAcNativeLobbySession>();
	Lobby->Phase = EAcLobbyPhase::Idle;
	Lobby->bDirectoryRequested = true;
	Viewport.SetMouseCaptureMode(EMouseCaptureMode::CaptureDuringRightMouseDown);

	Lobby->TickDomain(FAcFrameContextV2{}, 0.0f);
	TestTrue(TEXT("the native lobby presents its screen"), Lobby->IsScreenPresent());
	TestTrue(TEXT("the lobby uses an uncaptured pointer"), Viewport.GetMouseCaptureMode() == EMouseCaptureMode::NoCapture);

	Lobby->Phase = EAcLobbyPhase::Ready;
	Lobby->TickDomain(FAcFrameContextV2{}, 0.0f);
	TestFalse(TEXT("the roster replaces the lobby screen"), Lobby->IsScreenPresent());
	TestTrue(TEXT("the roster keeps the uncaptured pointer"), Viewport.GetMouseCaptureMode() == EMouseCaptureMode::NoCapture);

	Lobby->Phase = EAcLobbyPhase::NativeInWorld;
	Lobby->TickDomain(FAcFrameContextV2{}, 0.0f);
	TestTrue(TEXT("entering the world restores right-button capture without a binding rebuild"),
		Viewport.GetMouseCaptureMode() == EMouseCaptureMode::CaptureDuringRightMouseDown);

	Lobby->Phase = EAcLobbyPhase::Idle;
	Lobby->TickDomain(FAcFrameContextV2{}, 0.0f);
	Input->SetModalInputBlocked(true);
	Viewport.SetIgnoreInput(true);
	Lobby->Phase = EAcLobbyPhase::Ready;
	Lobby->TickDomain(FAcFrameContextV2{}, 0.0f);
	TestFalse(TEXT("the lobby still hands off to the roster under the modal"), Lobby->IsScreenPresent());
	TestTrue(TEXT("the modal keeps capture disabled at the roster"),
		Viewport.IgnoreInput() && Viewport.GetMouseCaptureMode() == EMouseCaptureMode::NoCapture);

	Lobby->Phase = EAcLobbyPhase::NativeInWorld;
	Lobby->TickDomain(FAcFrameContextV2{}, 0.0f);
	TestTrue(TEXT("the world handoff leaves the open modal in control"),
		Viewport.IgnoreInput() && Viewport.GetMouseCaptureMode() == EMouseCaptureMode::NoCapture);

	Input->SetReviewInputBlocked(true);
	Input->SetModalInputBlocked(false);
	Lobby->TickDomain(FAcFrameContextV2{}, 0.0f);
	TestTrue(TEXT("closing Settings leaves an active editor tool in control"),
		Viewport.IgnoreInput() && Viewport.GetMouseCaptureMode() == EMouseCaptureMode::NoCapture);

	Input->SetReviewInputBlocked(false);
	Lobby->TickDomain(FAcFrameContextV2{}, 0.0f);
	TestTrue(TEXT("after the last input owner releases it, gameplay captures on right-button down"),
		!Viewport.IgnoreInput() && Viewport.GetMouseCaptureMode() == EMouseCaptureMode::CaptureDuringRightMouseDown);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeLogoutWorldSourceSyncTest, "Mattekar.Lobby.Native.LogoutWorldSourceSync",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeLogoutWorldSourceSyncTest::RunTest(const FString&)
{
	struct FScopedNativeBackend
	{
		FScopedNativeBackend()
		{
			if (Variable)
			{
				SavedValue = Variable->GetString();
				SavedFlags = Variable->GetFlags();
				Variable->Set(1, ECVF_SetByConsole);
			}
		}

		~FScopedNativeBackend()
		{
			if (!Variable)
			{
				return;
			}
			// Drop the console layer unless the console owned it before, matching FAcRetailBackendTestScope.
			if ((SavedFlags & ECVF_SetByMask) == ECVF_SetByConsole)
			{
				Variable->Set(*SavedValue, ECVF_SetByConsole);
			}
			else
			{
				Variable->Unset(ECVF_SetByConsole);
			}
		}

		FScopedNativeBackend(const FScopedNativeBackend&) = delete;
		FScopedNativeBackend& operator=(const FScopedNativeBackend&) = delete;

	private:
		IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.NativeBackend"));
		FString SavedValue;
		EConsoleVariableFlags SavedFlags = ECVF_Default;
	};
	const FScopedNativeBackend NativeBackendScope;
	UWorld::InitializationValues Initialization;
	Initialization.InitializeScenes(false).AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false)
		.SetTransactional(false).CreateFXSystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr,
		true, ERHIFeatureLevel::Num, &Initialization);
	if (!TestNotNull(TEXT("native test world creates"), World))
	{
		return false;
	}
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	UAcBridgeSubsystem* Subsystem = World->GetSubsystem<UAcBridgeSubsystem>();
	UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	UAcTeleportGate* Gate = Subsystem ? Subsystem->GetDomain<UAcTeleportGate>() : nullptr;
	FAcBridgeReader* Reader = Subsystem ? Subsystem->GetReader() : nullptr;
	ON_SCOPE_EXIT
	{
		if (Lobby)
		{
			Lobby->TeardownScreen();
			Lobby->Native.Reset();
		}
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};
	if (!TestNotNull(TEXT("test world owns lobby"), Lobby) || !TestNotNull(TEXT("test world owns teleport gate"), Gate)
		|| !TestNotNull(TEXT("test world owns reader"), Reader)
		|| !TestTrue(TEXT("test world runs native reader"), Reader->IsNative()))
	{
		return false;
	}
	Lobby->bDirectoryRequested = true;
	// An empty account fails BuildAuth on the worker immediately without sending packets, producing a real
	// out-of-world revision that TryReadFrame must sync into Lobby when RefreshNativeFrame clears NativeEpoch.
	FString EmptyPassword;
	Lobby->Native->Session = FAcNativeSession::Start(TEXT("127.0.0.1"), 9, TEXT(""), EmptyPassword, FString(), false);
	if (!TestTrue(TEXT("worker session starts for sync test"), Lobby->Native->Session.IsValid()))
	{
		return false;
	}
	const double WaitDeadline = FPlatformTime::Seconds() + 2.0;
	while (!Lobby->Native->Session->IsFinished() && FPlatformTime::Seconds() < WaitDeadline)
	{
		FPlatformProcess::Sleep(0.005f);
	}
	TestTrue(TEXT("worker finished before TryReadFrame"), Lobby->Native->Session->IsFinished());
	Lobby->Phase = EAcLobbyPhase::NativeInWorld;
	Lobby->Native->SessionEpoch = 2;
	Lobby->Native->Update.Phase = EAcNativeSessionPhase::InWorld;
	Lobby->Native->Update.Revision = 0;
	Reader->NativeEpoch = 2;
	TestTrue(TEXT("reader starts connected before the native world source clears"), Reader->IsConnected());
	AcBridgeFrame* Frame = reinterpret_cast<AcBridgeFrame*>(Subsystem->FrameBuffer.GetData());
	double ReadMs = 0.0;
	TestTrue(TEXT("TryReadFrame reads the cleared native frame"), Subsystem->TryReadFrame(Frame, false, ReadMs));
	TestEqual(TEXT("cleared native frame is out of world"), Frame->header.flags & AC_FRAME_IN_WORLD, 0u);
	TestFalse(TEXT("reader disconnects when the native world source clears"), Reader->IsConnected());
	TestEqual(TEXT("TryReadFrame syncs lobby out of NativeInWorld before out-of-world dispatch"),
		Lobby->GetPhase(), EAcLobbyPhase::Idle);

	// Once Lobby has synced to ReturningToCharacterList after the native world source cleared,
	// UAcTeleportGate::OnBridgeLost preserves the world-exit hold instead of taking bridge-lost teardown.
	FString EmptyPasswordAgain;
	Lobby->Native->Session = FAcNativeSession::Start(TEXT("127.0.0.1"), 9, TEXT(""), EmptyPasswordAgain, FString(), false);
	Lobby->Phase = EAcLobbyPhase::Ready;
	Lobby->Native->Update.Phase = EAcNativeSessionPhase::ReturningToCharacterList;
	const double CutTime = FPlatformTime::Seconds();
	Gate->ResetState();
	Gate->bHolding = true;
	Gate->bWorldExitHold = true;
	Gate->bObservedWorldSession = true;
	Gate->bWorldExitPortalPhase = true;
	Gate->WorldExitPortalStartSeconds = CutTime;
	Gate->bPortalActive = true;
	Gate->OnBridgeLost();
	TestTrue(TEXT("OnBridgeLost keeps the world-exit hold while returning to the roster"),
		Gate->IsHolding() && Gate->bWorldExitHold && Gate->bWorldExitConfirmed);
	TestTrue(TEXT("OnBridgeLost keeps pre-world presentation gated until reveal finishes"),
		Gate->IsPreWorldPresentationPending());
	TestTrue(TEXT("AdvanceWorldExitVisual completes on the normal visual path"),
		Gate->AdvanceWorldExitVisual(nullptr, CutTime + 2.0));
	TestFalse(TEXT("hold ends after logout visual completes"), Gate->IsHolding());
	TestTrue(TEXT("final portal frame survives until next tick"), Gate->bPortalActive);
	Gate->OnBridgeLost();
	TestTrue(TEXT("subsequent OnBridgeLost retains the completed portal frame"), Gate->bPortalActive);
	Gate->DespawnPortal();
	Gate->ResetState();
	return true;
}
#endif
