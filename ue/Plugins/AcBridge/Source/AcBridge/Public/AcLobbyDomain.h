#pragma once

#include "AcDomain.h"
#include "AcLobbyDirectory.h"
#include "AcLobbyStatus.h"
#include "AcLobbyStore.h"
#include "HAL/PlatformProcess.h"
#include "Kit/AcUiKitTypes.h"
#include "Math/MathFwd.h"
#include "Templates/Function.h"
#include "AcLobbyDomain.generated.h"

class FAcLobbyLink;
class FAcLobbyServerStatus;
enum class EAcLobbyServerStatus : uint8;
enum class EAcNotificationSeverity : uint8;
class UWorld;
class UAcBridgeSubsystem;
class UAcLobbyScreen;
struct FAcFolderStatus;
struct FAcFolderWait;
struct FAcLobbyFolders;
struct FAcLobbyMessage;
struct FAcNativeLobbySession;
class FAcNativeDecalSidecar;
class FAcNativeSession;
struct FAcNativeOriginalViewFrame;
struct FAcNativeViewerControls;
struct FAcNativeSessionUpdate;
enum class EAcNativeSessionError : uint8;
namespace AcCore { struct FClientRuleProfile; struct FWorldDropDecision; }
struct FAcNativeTeleportState;
struct FAcNativeGameplayStatus;
struct FAcNativeUiEvent;
struct FAcNativeAppraisal;
enum class EAcNativeChatRoom : uint8;
struct FAcNativeInventoryResult;
enum class EAcNativeOpenContainerCheck : uint8;
struct FAcNativeCombatInput;
enum class EAcNativeMovementAction : uint8;
enum class EAcNativeFocusAction : uint8;
struct FAcNativeUseHint;
struct FAcNativeCharacterData;
struct FAcNativeBookSnapshot;
struct FAcNativeBookCommand;
struct FAcNativeInscriptionCommand;
struct FAcNativeInscriptionResult;
struct FAcNativeAppraisal;
struct FAcNativeSpellFavorites;
struct FAcNativeCombatSnapshot;
struct FAcNativeCastSnapshot;
struct FAcNativePlayerState;
struct AcVendorSnapshot;
struct AcTradeSession;
struct AcVitals;
struct AcScriptEvents;
struct FAcNativeParticleEvent;
class FAcNativePresentationAudit;
enum class EAcNativeSelectionViewEvent : uint8;
struct AcScriptTypeEvents;
struct AcSoundEvents;
struct AcSelectionUse;
struct AcSelectionMana;
struct FAcNativeConfirmationAnswer;
struct FAcNativeVendorCommand;
struct FAcNativeVendorStageView;
struct FAcNativeVendorStageEdit;
struct FAcNativeTradeCommand;
struct AcCombatBar;
struct AcInventoryNode;
struct AcInventorySnapshot;
struct AcExternalContainerSnapshot;
namespace AcCore { struct FInventoryIntent; struct FCharacterCreation; struct FObjectPosition; struct FTransitionPosition; }
enum class EAcNativeGameplayResult : uint8;
enum class EAcNativeAppraisalDispatch : uint8;

/** Where the lobby's login stands (ADR 0054). */
enum class EAcLobbyPhase : uint8
{
	/** Not lobby mode (a launcher start): the domain does nothing. */
	Inactive,
	/** Opening the host's pipe. */
	Connecting,
	/** The pipe is open; the host's HELLO has not come yet. */
	Waiting,
	/** Ready for a login. */
	Idle,
	/** A login was sent; the host reports its progress. */
	LoggingIn,
	/** The host's READY: the bridge publishes, character select takes over. */
	Ready,
	/** The client is closing (the player asked, or it exited); the host's CLIENT_CLOSED is awaited. */
	ClientEnding,
	/** The host is gone, or speaks another link version: nothing can log in. */
	HostLost,
	/** The dev preview (ac.Lobby.Preview): no host, Play is off. */
	Preview,
	/** The native session has completed the world login. */
	NativeInWorld,
};

/**
 * ADR 0054: the built-in server lobby. Active only when the host started UE with -MattekarLobby=<pipe>
 * (or in the dev preview); otherwise it costs one branch a frame. It owns the pipe link, the saved
 * servers and accounts (lobby.json, the Credential Manager), the community directory, and the lobby
 * screen, shown while no client is up. A READY sets the account scope (AcLocalSettingsScope::SetAccountScope)
 * before the bridge may connect (AllowsBridgeConnect), and character select (UAcPreWorldDomain) takes over.
 *
 * It ticks in the subsystem's bridge-independent prefix (UAcBridgeSubsystem::TickProviderPrefix), since the
 * lobby is up exactly while there is no frame to dispatch. Registered before UAcPreWorldDomain, which asks it.
 */
UCLASS()
class ACBRIDGE_API UAcLobbyDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	DECLARE_MULTICAST_DELEGATE(FAcLobbyChanged);

	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;

	/** The launch owns the built-in lobby. */
	bool IsLobbyMode() const { return IsNativeBackend() || !PipeName.IsEmpty(); }
	bool IsNativeBackend() const { return Native.IsValid(); }
	/** The process launch arguments can fix the backend for every world in this process. */
	static TOptional<bool> GetNativeBackendLaunchOverride();
	static bool IsNativeBackendRequested();
	/** Wait for and reap any native sessions left finishing graceful logoff in the background (module/engine exit). */
	static void DrainRetiringNativeSessions();
	const FAcNativeSessionUpdate* GetNativeUpdate() const;
	const FString* FindNativeSessionDatDirectory() const;
	const AcCore::FClientRuleProfile& GetNativeClientRules() const;
	/** Poll any newer native session phase immediately (e.g. when the world source clears mid-tick). */
	bool SyncNativeSession();
	/** The native session while a native character is in world, else null: the per-concern native
	 * headers (AcLobbyNativeHousing.h, AcLobbyNativeCrafting.h) go through this. The Epoch form also needs the session still
	 * in the world entry that Epoch named. */
	const FAcNativeSession* FindNativeInWorldSession() const;
	FAcNativeSession* FindNativeInWorldSession();
	const FAcNativeSession* FindNativeInWorldSession(uint32 Epoch) const;
	FAcNativeSession* FindNativeInWorldSession(uint32 Epoch);
	uint32 GetNativeSessionEpoch() const;
	void SetNativeViewer(uint16 TeleportStamp, uint32 ViewGeneration, const FAcNativeViewerControls* Controls,
		uint64 RequestFrame) const;
	bool RequestNativeCharacterCreation(const AcCore::FCharacterCreation& Choice, uint32& OutRequestId);
	bool RequestNativeCharacterDeletion(uint32 CharacterId, const FString& ConfirmedName, uint64 ExpectedRevision, uint32& OutRequestId);
	bool RequestNativeCharacterRestore(uint32 CharacterId, uint64 ExpectedRevision, uint32& OutRequestId);
	/** The native session's local Decal endpoint while a character is in world, else empty. */
	FString GetNativeDecalEndpoint() const;
	uint32 CopyNativeWorldFrame(struct AcBridgeFrame& Out, uint16& OutTeleportStamp,
		struct AcNameplateFrame* OutNameplates = nullptr, FAcNativeOriginalViewFrame* OutOriginalView = nullptr,
		struct AcTranslucencyFrame* OutTranslucency = nullptr,
		struct AcAttachmentFrame* OutAttachments = nullptr, struct AcAnimationPartFrame* OutParts = nullptr,
		uint32* OutSoundSequence = nullptr) const;
	void ObserveNativeFramePublished(uint32 Epoch) const;
	uint32 CopyNativeTeleport(FAcNativeTeleportState& Out) const;
	bool RequestNativeTeleportReady(uint32 Epoch, uint32 Sequence, uint32 DestinationCell);
	bool RequestNativeLogoffCovered(uint32 Epoch);
	bool CopyNativeVitals(AcVitals& Out) const;
	bool CopyNativeCharacter(uint32& InOutRevision, FAcNativeCharacterData& Out) const;
	bool CopyNativeInventory(uint32& InOutRevision, AcInventorySnapshot& Out) const;
	bool ReadNativeCombatBar(uint32& InOutRevision, uint32& OutMode, AcCombatBar& Out, FAcNativeSpellFavorites& OutFavorites) const;
	bool ReadNativeCombatSnapshot(uint32 PlayerId, FAcNativeCombatSnapshot& Out) const;
	/** #10576: the character's casts under way and how the latest ended; false when not native in world. */
	bool CopyNativeCasts(FAcNativeCastSnapshot& Out) const;
	EAcNativeGameplayResult RequestNativeCombat(const FAcNativeCombatInput& Input);
	uint32 ReadNativePhysicalAttackBindingMode() const;
	/** #7432: the stance a native change is on its way to (retail's combat-mode value); 0 when none, or not native in world. */
	uint32 ReadNativeRequestedCombatMode() const;
	EAcNativeGameplayResult RequestNativeMovementAction(EAcNativeMovementAction Action);
	EAcNativeGameplayResult RequestNativeSelectionKey(uint32 RetailAction);
	/** #9506: a gamepad's use and target buttons; with AimSourceId, the target ones step among what that item takes, and the use
	 *  one leaves the corpses in BehindWall alone. The target ones take those InSight first, when it is given. */
	EAcNativeGameplayResult RequestNativeFocusAction(EAcNativeFocusAction Action, uint32 AimSourceId = 0, bool bHelpsOthers = false,
		bool bToGive = false, TArray<uint32> BehindWall = {}, TOptional<TArray<uint32>> InSight = {},
		bool bTakesCaster = false, uint32 ShownUseId = 0);
	/** #10023: what the use button would use: FAcNativeSession::AskUseHint and CopyUseHint. */
	void AskNativeUseHint(TArray<uint32> BehindWall, uint32 ShownId);
	bool CopyNativeUseHint(uint32& InOutRevision, FAcNativeUseHint& Out) const;
	EAcNativeGameplayResult RequestNativeAnimationEmote(uint32 Command);
	EAcNativeGameplayResult RequestNativeSpellCast(uint32 SpellId, uint32 TargetId = 0);
	void SetNativeGamepadMagic(bool bKeepsNextCast, bool bAutoTargets);
	/** #10024: FAcNativeSession::FindHelpfulSpellAim. */
	bool FindNativeHelpfulSpellAim(uint32 SpellId, uint32& OutTarget, TArray<uint32>& OutChoices) const;
	bool CopyNativeBook(uint32& InOutRevision, FAcNativeBookSnapshot& Out) const;
	bool RequestNativeBook(uint32 Epoch, FAcNativeBookCommand Command, uint32& OutRequest);
	bool CopyNativeAppraisals(uint32& InOutRevision, TArray<TSharedRef<const FAcNativeAppraisal>>& Out) const;
	bool RequestNativeInscription(uint32 Epoch, FAcNativeInscriptionCommand Command, uint32& OutSequence);
	bool CopyNativeInscriptionResult(FAcNativeInscriptionResult& Out) const;
	bool CopyNativeVendor(uint32& InOutRevision, AcVendorSnapshot& Out) const;
	bool CopyNativeVendorStage(uint32 Epoch, FAcNativeVendorStageView& InOut) const;
	uint64 EditNativeVendorStage(uint32 Epoch, const FAcNativeVendorStageEdit& Edit);
	bool CopyNativeExternalContainer(uint32& InOutRevision, AcExternalContainerSnapshot& Out) const;
	bool CopyNativeTrade(uint32& InOutRevision, AcTradeSession& Out, TArray<AcInventoryNode>& OutSelfItems,
		TArray<AcInventoryNode>& OutPartnerItems, uint32& OutCompletionCount) const;
	/** #7113: AC_TARGET_QUERY_COMPATIBLE or _INCOMPATIBLE for the native source over TargetId, else _UNAVAILABLE. */
	uint32 QueryNativeUseTarget(uint32 SourceId, uint32 TargetId) const;
	/** #9506: whether a gamepad offers TargetId for the native source: the player, something in the world, or (when bAllowCarried) a carried item. */
	bool IsNativeAimTarget(uint32 SourceId, uint32 TargetId, bool bAllowCarried = false) const;
	/** #9506: whether a gamepad offers TargetId, who stands in the world, as someone to give an item to. */
	bool IsNativeGiveTarget(uint32 TargetId) const;
	/** #10470: whether TargetId can be offered an item at all: a creature or person, never an item or a door. */
	bool CanNativeBeOfferedItems(uint32 TargetId) const;
	/** Whether the object stands or lies in the world, with nobody carrying or wearing it. */
	bool IsNativePlaced(uint32 ObjectId) const;
	/** The player's object while in world, else 0. */
	uint32 GetNativePlayerObjectId() const;
	EAcNativeGameplayResult AnswerNativeConfirmation(const FAcNativeConfirmationAnswer& Answer, uint32 Epoch);
	bool IsNativeOtherPlayer(uint32 ObjectId) const;
	/** Where a dragged item released over TargetId (0: the ground) goes; false without a native session in world. */
	bool PlanNativeWorldDrop(uint32 ItemId, uint32 TargetId, uint32 Quantity, AcCore::FWorldDropDecision& Out) const;
	EAcNativeGameplayResult RequestNativeVendor(const FAcNativeVendorCommand& Command, uint32 Epoch);
	EAcNativeGameplayResult RequestNativeTrade(const FAcNativeTradeCommand& Command, uint32 Epoch);
	EAcNativeGameplayResult RequestNativeInventory(const AcCore::FInventoryIntent& Intent, uint64 RequestId);
	bool TakeNativeInventoryResult(FAcNativeInventoryResult& Out);
	EAcNativeOpenContainerCheck CheckNativeOpenContainer(uint32 ObjectId, FString& OutReason) const;
	EAcNativeGameplayResult RequestNativeAppraise(uint32 ObjectId, bool bBackground = false,
		bool bHoldAdminTarget = false, bool bHover = false);
	EAcNativeGameplayResult RequestNativeModAppraise(uint32 ObjectId);
	bool IsNativeObjectKnown(uint32 ObjectId) const;
	TSharedPtr<const FAcNativeAppraisal, ESPMode::ThreadSafe> FindNativeAppraisal(uint32 ObjectId) const;
	bool HasNativeAppraisalSpacing() const;
	EAcNativeAppraisalDispatch GetNativeAppraisalDispatch(uint32 ObjectId, double AfterSeconds,
		double& OutSentAtSeconds) const;
	void SetNativeSelection(uint32 ObjectId);
	void ObserveNativeSelectionView(uint32 Epoch, EAcNativeSelectionViewEvent Event,
		TFunctionRef<bool(uint32)> WasDrawn) const;
	/** The native session's answer to a world-name query for Iid (#5706), as the bridge's ack carries it. */
	bool QueryNativeWorldName(uint32 Iid, struct FAcWorldNameAckState& Out) const;
	/** #8701: the native session's model and dress for Iid (an item in a pack too); false off the native backend or unknown. */
	bool CopyNativeObjectAppearance(uint32 Iid, struct FAcNativeObjectAppearance& Out) const;
	/** #9476: the look of the character in world, and a recorded look composed through the open login's DATs. */
	bool CopyNativeCharacterLook(struct FAcNativeCharacterLook& Out) const;
	bool ComposeNativeCharacterLook(const struct FAcNativeCharacterLook& Look, struct FAcNativeCharacterAppearance& Out) const;
	/** The native session's Vivid Targeting Indicator inputs (#5672), when they changed. */
	bool CopyNativeSelectionIndicator(uint32& InOutRevision, struct AcSelectionIndicator& Out) const;
	/** The native session's link sample (#5677), when it changed. */
	bool CopyNativeLinkStatus(uint32& InOutRevision, struct AcLinkStatusSnapshot& Out) const;
	bool ReadNativeSelection(uint32& InOutRevision, uint32& OutObjectId, FString& OutName, AcSelectionUse& OutUse,
		bool& bOutHealthValid, float& OutHealthFraction, AcSelectionMana& OutMana, uint32& OutCastFlags) const;
	EAcNativeGameplayResult RequestNativeChatCommand(const FString& Command, uint32 RecipientId = 0);
	double GetLastNativePlayerCommandSeconds() const;
	double GetLastNativeAdminTargetSeconds() const;
	TOptional<bool> GetNativeRoomChatEligibility(EAcNativeChatRoom Room) const;
	bool RequestNativeChatLinkClick(uint32 Id, const FString& Text);
	bool RequestNativeChatCoordinateClick(double NorthSouth, double EastWest);
	FAcNativeGameplayStatus GetNativeGameplayStatus() const;
	void SetNativeMovementInput(const struct FAcNativeMovementInput& Input);
	void ReadNativeUiEvents(uint32& InOutLastSeq, TArray<FAcNativeUiEvent>& Out, uint32& OutDropped) const;
	/** #5818: the native session's script rings, as the bridge publishes them; false out of world. */
	bool CopyNativeScriptEvents(AcScriptEvents& Out) const;
	bool ReadNativeParticleEvents(uint64 ThroughSequence, uint64& InOutSequence, TArray<FAcNativeParticleEvent>& Out, uint32& OutDropped) const;
	TSharedPtr<FAcNativePresentationAudit, ESPMode::ThreadSafe> GetNativePresentationAudit() const;
	bool CopyNativeScriptTypeEvents(AcScriptTypeEvents& Out) const;
	/** #5819: the native session's sound ring, as the bridge publishes it; false out of world. */
	bool CopyNativeSoundEvents(AcSoundEvents& Out) const;
	void SetNativeOriginalViewSoundListener(uint32 Epoch, const AcCore::FObjectPosition& Listener);
	bool RequestNativeEnter(uint32 CharacterId);
	bool RequestNativeCharacterLogoff();
	bool RequestNativeQuit();
#if !UE_BUILD_SHIPPING
	struct FAcDeveloperLoginArgs
	{
		FString Profile;
		bool bEnterCharacter = false;
		TOptional<EAcLobbyEmulator> ExplicitEmulator;
	};

	struct FAcDeveloperLoginEmulator
	{
		EAcLobbyEmulator Emulator = EAcLobbyEmulator::Ace;
		const TCHAR* Source = TEXT("server not saved in the lobby");
		bool bUnsavedDefaultAce = false;
	};

	/** Parse `ac.Native.Login [profile] [enter] [ace|gdle]` arguments; false on extra/invalid arguments. */
	static bool ParseDeveloperLoginArgs(const TArray<FString>& Args, FAcDeveloperLoginArgs& OutArgs);
	/** Resolve the emulator and log source for a developer console login (#10007). */
	static FAcDeveloperLoginEmulator ResolveDeveloperLoginEmulator(TOptional<EAcLobbyEmulator> ExplicitEmulator,
		const FAcLobbyServer* SavedServer, bool bKnownClassicGdl);
	/** Optional log suffix when an unsaved default-ACE developer login times out (#10007). */
	static const TCHAR* DescribeUnsavedLoginTimeoutHint(bool bFailed, bool bUnsavedDefaultAceLogin,
		EAcNativeSessionError Error);
	/** Developer login using the existing ADR 0019 resolution (or an explicit profile label); with
	 *  bEnterCharacter, the profile's character is entered from the first roster. */
	bool PlayDeveloperProfile(const FString& RequestedProfile = FString(), bool bEnterCharacter = false,
		TOptional<EAcLobbyEmulator> ExplicitEmulator = TOptional<EAcLobbyEmulator>());
	/** Development: show a sample structured status on the live server select screen (ac.Lobby.SampleStatus). */
	void SetStatusForDevPreview(const FAcLobbyStatusMessage& Message, EAcUiTone Tone) { SetStatus(Message, Tone); Broadcast(); }
#endif
	/** Lobby mode or the dev preview: the lobby's screen and state exist. */
	bool IsActive() const { return Phase != EAcLobbyPhase::Inactive; }
	bool IsPreview() const { return bPreview; }
	EAcLobbyPhase GetPhase() const { return Phase; }
	/** False only in lobby mode before a login's READY: the bridge must not map a section first. */
	bool AllowsBridgeConnect() const;
	/** The status line: the host's words (STATUS, FAILED, CLIENT_CLOSED) or the lobby's own. */
	const FText& GetStatusText() const { return StatusText; }
	/** Structured status for the new server select (#9910): headline, calm line, optional action and raw server text. */
	const FAcLobbyStatusMessage& GetStatusMessage() const { return StatusMessage; }
	EAcUiTone GetStatusTone() const { return StatusTone; }
	/** Saved server id for the active status action (last attempted login, else FallbackServerId). */
	FString FindStatusServerId(const FString& FallbackServerId) const;
	/** A login is under way (the status line animates and Play is off). */
	bool IsBusy() const;

	const FAcLobbyState& GetState() const { return State; }
	/** The account name of the last login this lobby started (it keys the spell formulas); empty for none. */
	const FString& GetLoginAccountName() const { return LoginAccountName; }
	/** The saved name of the server last logged in to; empty for one that is not saved. */
	FString GetSessionServerName() const;
	/** The server last logged in to is saved here, as an ACE one. */
	bool IsSessionServerAce() const;
	bool HasSavedPassword(const FString& AccountId) const { return AccountsWithPassword.Contains(AccountId); }
	/** Add (an empty Id) or update a saved server; returns its id, or empty with OutError. */
	FString SaveServer(const FAcLobbyServer& Server, FText& OutError);
	/** False when there is no such server or the change could not be saved (nothing changed). */
	bool RemoveServer(const FString& ServerId);
	/** Add an account and store its password; returns its id, or empty with OutError. */
	FString AddAccount(const FString& Alias, const FString& UserName, FString& Password, FText& OutError);
	/** Change an account's alias and user name, and its password when Password is not empty. */
	bool UpdateAccount(const FString& AccountId, const FString& Alias, const FString& UserName, FString& Password,
		FText& OutError);
	/** Forget an account and delete its password; false (nothing changed) when it could not be saved. */
	bool RemoveAccount(const FString& AccountId);
	void SetLastSelection(const FString& ServerId, const FString& AccountId);

	const TArray<FAcLobbyDirectoryEntry>& GetDirectory() const { return Directory; }
	const FText& GetDirectoryStatus() const { return DirectoryStatus; }
	bool IsDirectoryLoading() const { return bDirectoryLoading; }
	/** Fetch the community list again (the cache stays until a good copy arrives). */
	void RefreshDirectory();
	/** Copy a directory entry into the saved servers (or find the saved one with its endpoint); its id. */
	FString AddDirectoryServer(int32 DirectoryIndex);

	/**
	 * Decal is installed here (AcLobbyStore::FindDecalInject), as found when the lobby's state was loaded, and on
	 * the native backend this install also carries the Decal plugin host (FAcNativeDecalSidecar, #5875).
	 */
	bool IsDecalInstalled() const { return bDecalInstalled && (!IsNativeBackend() || bDecalHostInstalled); }
	/** Decal is installed but this install has no plugin host for the native backend. */
	bool IsDecalHostMissing() const { return bDecalInstalled && IsNativeBackend() && !bDecalHostInstalled; }
	static bool IsNativeDecalHostInstalled();
	/** The player's Load Decal choice (lobby.json); a login asks for Decal only while Decal is also installed. */
	bool IsLoadDecalChosen() const { return State.bLoadDecal; }
	/** Save the Load Decal choice; false (nothing changed, the status line says why) when it could not be saved. */
	bool SetLoadDecal(bool bLoad);
	/** #9030: /decal restart. */
	void RestartDecalHost();
	/** The player's Load RynthCore choice (lobby.json); a login acts on it only while RynthHost is installed. */
	bool IsLoadRynthCoreChosen() const { return State.bLoadRynthCore; }
	/**
	 * Save whether native logins start and connect to an installed RynthHost. A native session already running (at
	 * character select, as after a launcher's direct login) follows the change at once.
	 */
	bool SetLoadRynthCore(bool bLoad);
	/** Whether the current user's RynthHost registration points to an existing file. */
	static bool IsLoadRynthCoreOffered();
	/**
	 * Decal's state as a feedback report tags it: "off" (Load Decal not chosen), "not_installed", "host_missing" (the
	 * native backend with no plugin host in this install), "manual" (a developer's own host), "running",
	 * "not_running" (it ran this login and stopped) or "not_started" (none started this login) for the native plugin
	 * host, or "on" (the retail client loads Decal itself).
	 */
	FString GetDecalReportState() const;
	/** The Decal plugins and services the native plugin host reported failing to start this login, by name. */
	TArray<FString> GetDecalFailedComponents() const;
	/** #7498: how the native plugin host last ended (FAcNativeDecalSidecar::GetExitReport); empty when none ran. */
	FString GetDecalExitReport() const;
	/** #7498: the native plugin host's summarized lines this login, for a report's log (FAcNativeDecalSidecar::GetReportLines). */
	TArray<FString> GetDecalReportLines() const;

	/** Whether Play would go now for this server and account, and why not. */
	bool CanPlay(const FString& ServerId, const FString& AccountId, FText& OutReason) const;
	/** Send the login: the account's password is read, encoded and scrubbed here. */
	bool RequestPlay(const FString& ServerId, const FString& AccountId);
	/**
	 * #8020: the status names a DAT folder Setup has not prepared (its files changed, say), and the installed Setup
	 * can prepare it now. The game never generates content itself (docs/map/source-selection.md).
	 */
	bool CanPrepareDatFolder() const;
	/** Hand that folder to the installed Setup (--prepare-dat-folder); Play is off until Setup closes. */
	bool PrepareDatFolder();
	/** #10296: what Setup still has to do before this saved server can be played; Ready for most. */
	FAcFolderStatus FindServerFolder(const FAcLobbyServer& Server) const;
	/** The login that waits for its server's folder; null when none does. */
	const FAcFolderWait* GetFolderWait() const;
	/** Ends that login. Setup goes on with the folder. */
	bool CancelFolderWait();
	/** Asks Setup again for a folder it could not prepare. */
	bool RetryFolderWait();
	/** #8201: an installed release whose Setup is not already checking, so Check for updates can run. */
	bool CanCheckForUpdates() const;
	/**
	 * Check for updates: the installed Setup checks the channel as the player asked (--check-for-updates), offering
	 * a version they chose to skip. Once it has installed an update, restarts into it instead.
	 */
	bool CheckForUpdates();
	/** A check installed an update: the next CheckForUpdates restarts Mattekar into it. */
	bool IsUpdateInstalled() const { return bUpdateInstalled; }
	/** The newer version the player chose to skip at the launch-time update prompt, or empty. */
	const FString& GetSkippedUpdateVersion() const { return SkippedUpdateVersion; }
	/**
	 * Character select's "Server list", or Cancel during a login: the host closes the client gracefully
	 * (CLOSE_CLIENT), then answers CLIENT_CLOSED (or FAILED for a cancelled login) once it has exited.
	 */
	bool RequestCloseClient();
	/** Quit Mattekar (the dev preview just closes). */
	void RequestQuit();

	/** The dev preview without a host (ac.Lobby.Preview): bSample shows sample servers saved under Saved/. */
	void SetPreview(bool bOn, bool bSample, bool bStatusFixture = false);
	/** Preview only: show a status as the host would (bError: a FAILED). */
	void SetPreviewStatus(const FText& Text, bool bError, bool bBusy);

	/** Preview only (#10296): servers in each folder state, with a login that waits for one, or whose folder failed. */
	void PoseFolders(bool bWait, bool bFailed);
	/** Back to the real ones; false when nothing was posed. */
	bool ClearFolderPose();

	/**
	 * Development: enter lobby mode on a running host's pipe, as -MattekarLobby=<pipe> does at startup
	 * (ac.Lobby.Attach; an editor launch takes no arguments). False when already in lobby mode or the name is not
	 * a lobby pipe.
	 */
	bool AttachToHost(const FString& InPipeName);
	/** Tooling: set a screen text field (ac.Lobby.Type); false with no screen or no such field. */
	bool SetScreenFieldText(const FString& FieldName, const FString& Text);
	/** Tooling: show a page of the screen (0 Play, 1 Browse servers, 2 My servers, 3 Accounts); false with no screen. */
	bool ShowScreenPage(int32 PageIndex);

	FAcLobbyChanged& OnChanged() { return Changed; }
	FAcLobbyChanged& OnServerStatusChanged() { return ServerStatusChanged; }
	EAcLobbyServerStatus GetServerStatus(const FString& Host, int32 Port) const;
	void SetServerStatusPriority(const FString& ServerId);
	bool IsScreenPresent() const { return Screen != nullptr; }

	/** Tests: a lobby over this folder, as if the host had started it (no pipe is opened). */
	void InitializeForTests(const FString& InStoreDirectory);
	/** Tests: hand the domain a host message as the pipe would. */
	void HandleMessageForTests(const FAcLobbyMessage& Message);
	/** Tests: say this DAT folder has no prepared content, as a failed stamp check does. */
	void OfferPrepareDatFolderForTests(const FString& DatDirectory) { OfferPrepareDatFolder(DatDirectory); }
	/** Tests: the skipped version update.json's text names, when it is newer than InstalledVersion. */
	static FString FindSkippedUpdateVersionForTests(const FString& UpdateJson, const FString& InstalledVersion)
	{
		return FindSkippedUpdateVersion(UpdateJson, InstalledVersion);
	}
	/** Tests: end a Setup handoff for that folder as Setup's exit would. */
	void FinishPrepareDatFolderForTests(const FString& DatDirectory, bool bPrepared)
	{
		FinishPrepareDatFolder(DatDirectory, bPrepared);
	}

private:
	friend class FAcLobbyServerDataLoginTest;
	friend class FAcLobbyFolderWaitTest;
	friend class FAcWaitingFoldersSignTest;
	friend class FAcLobbyFolderDialogTest;
	friend class FAcLobbyServerStatusLifecycleTest;
	friend struct FAcLobbySceneTestAccess;
	friend struct FAcNativeDecalChoiceTestAccess;
	friend class FAcNativeLobbyGameplayCaptureTest;
	friend class FAcNativeLogoutWorldSourceSyncTest;
	friend class FAcLoginLobbyOptionsScenarioTest;

	/** Lobby mode on this pipe (a valid lobby pipe name): the store, the link, and Connecting. */
	void EnterLobbyMode(const FString& InPipeName);
	void EnterNativeLobby();
	void LeaveNativeLobby();
	void TickNative();
	void UpdateScreenAndGameplayInput();
	void TickServerStatus();
	void RefreshFailedLoginServerStatus();
	FAcLobbyStatusMessage DescribeNativeFailure() const;
	/** A status check or an earlier login found this server to be a classic GDL one. */
	bool IsKnownClassicGdl(const FString& Host, int32 Port) const;
	void PrepareServerStatusPreview();
	void UpdateNativeRenderDiagnostics();
	static FString DescribeNativeRenderState(uint32 RenderState);
	/** ADR 0060 switches the native worker reads: pushed each frame, so a settings or Original View change is live. */
	void ApplyNativeModernBehaviours(const UWorld* World);
	void ApplyNativeDecalChoice();
	/** #9030: tells the player of a plugin host that ended on its own, and starts it again a few times. */
	void TickDecalHostRestart(double Now);
	void PostDecalHostNotice(const FText& Text, EAcNotificationSeverity Severity) const;
	/** Starts RynthHost when chosen and sets ac.Native.RynthLink; returns whether the link should connect. */
	bool ApplyNativeRynthCoreChoice() const;
	/** Applies a changed choice to the running native session, if any. */
	void ApplyRunningRynthCoreChoice() const;
	/** The native login's Decal plugin host (null off the native backend); bOutManual when a developer attaches their own. */
	const FAcNativeDecalSidecar* GetNativeDecalHost(bool& bOutManual) const;
	/** bOpenDecalEndpoint: Decal is installed; the saved Load Decal choice decides the host at world entry. */
	bool StartNative(const FString& Host, uint16 Port, const FString& Account, FString& Password,
		bool bOpenDecalEndpoint, const FString& DatFolderId, EAcLobbyEmulator Emulator);
	/** The login StartNative prepared goes on, once its folder is ready. */
	bool ContinueNativeLogin();
	/** Start the session StartNative prepared (Native->PendingLogin). */
	bool BeginNativeSession();
	/** #10013: fetch what a listed server publishes before its session starts; false for any other server. */
	bool BeginServerDataFetch();
	void TickServerData();
	void PostServerDataNotice();
	/** The login ends before it had a session. */
	void EndServerDataLogin(const FAcLobbyStatusMessage& Message, EAcUiTone Tone);
	FString ResolveLoginDatFolder(const FString& Host, uint16 Port) const;
	static FAcLobbyStatusMessage DescribeLoginDatProblem(const FString& Directory);
	bool RequestPlayInternal(const FString& ServerId, const FString& AccountId, bool bRefreshDatStamps);
	bool RefreshDatStamps(const FString& DatDirectory, const FString& ServerId, const FString& AccountId);
	/** The installed release's Setup beside this version, or empty outside an installed release. */
	static FString FindInstalledSetup();
	/** The status says the folder has no prepared content and offers Prepare now. */
	void OfferPrepareDatFolder(const FString& DatDirectory);
	void TickPrepareDatFolder();
	void FinishPrepareDatFolder(const FString& DatDirectory, bool bPrepared);
	/** #10296: null until the first tick. */
	FAcLobbyFolders& UseFolders();
	/** The login goes no further until this folder is ready; false when it is. */
	bool BeginFolderWait(const FString& DatDirectory, const FString& ServerName);
	void TickFolders(bool bCalm = false);
	void TickFolderWait(double Now);
	/** False when nothing a player sees changed. */
	bool LookAtFolders();
	static FString FindSkippedUpdateVersion(const FString& UpdateJson, const FString& InstalledVersion);
	/** Re-read update.json's skipped version (the launch-time prompt or a check may have changed it). */
	void RefreshSkippedUpdate();
	void TickUpdateCheck();
	/** Start the front door (which plays the current version) and quit this game. */
	void RestartIntoUpdate();
	/** bForQuit: the application is exiting, so the session logs off and goes without waiting for the server (#8338). */
	bool CloseNative(bool bForQuit = false);
	void LoadStore();
	bool SaveStore();
	/** Save after a change; on a failed write put State back to Before and say so in OutError. */
	bool CommitStore(const FAcLobbyState& Before, FText& OutError);
	void PumpLink();
	void HandleMessage(const FAcLobbyMessage& Message);
	void TrackBridge();
	void SetStatus(const FText& Text, EAcUiTone Tone);
	void SetStatus(const FAcLobbyStatusMessage& Message, EAcUiTone Tone);
	void LoseHost(const FText& Text);
	bool ShouldShowScreen() const;
	void EnsureScreen();
	void TeardownScreen();
	void LoadDirectoryCache(const FText& Reason);
	void HandleDirectoryResponse(bool bSucceeded, int32 ResponseCode, const FString& Body);
	void Broadcast() { bServerStatusTargetsDirty = true; Changed.Broadcast(); }

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcLobbyScreen> Screen = nullptr;

	TSharedPtr<FAcLobbyLink> Link;
	TSharedPtr<FAcNativeLobbySession> Native;
	TSharedPtr<FAcLobbyServerStatus> ServerStatus;
	/** "host:port" of each server a login of this run found to be a classic GDL one. */
	TSet<FString> ClassicGdlServers;
	/** The ones whose login this run stopped over a later version's data files: the player's next Play goes on. */
	TSet<FString> ToldClassicDatServers;
	FString PipeName;
	FString StoreDirectory;
	FAcLobbyState State;
	/** lobby.json exists but could not be read: State does not hold it, so SaveStore refuses (#9059). */
	bool bStoreUnreadable = false;
	FString LoginAccountName;
	FString LoginServerHost;
	int32 LoginServerPort = 0;
	FString ServerStatusPriorityId;
	TSet<FString> AccountsWithPassword;
	TArray<FAcLobbyDirectoryEntry> Directory;
	FText DirectoryStatus;
	FAcLobbyStatusMessage StatusMessage;
	FText StatusText;
	EAcUiTone StatusTone = EAcUiTone::Muted;
	EAcLobbyPhase Phase = EAcLobbyPhase::Inactive;
	uint32 LastNativeRenderState = MAX_uint32;
	/** The last state written to the log; world_rendering-only flips are logged once they settle. */
	uint32 LoggedNativeRenderState = MAX_uint32;
	double NativeRenderStateSinceSeconds = 0.0;
	int32 NativeRenderFlipsSinceLog = 0;
	double ConnectDeadlineSeconds = 0.0;
	bool bGameplayInputRestored = false;
	bool bCheckingDatStamps = false;
	/** #8020: the folder the status offers to prepare; any other status clears it. */
	FString PrepareDatDirectory;
	/** The Setup preparing PreparingDatDirectory, while it runs (Play is off). */
	FProcHandle PrepareProcess;
	FString PreparingDatDirectory;
	TSharedPtr<FAcLobbyFolders> Folders;
	/** #8201: the installed Setup (empty outside an installed release), found once at start. */
	FString InstalledSetup;
	/** The Setup checking for updates, while it runs. */
	FProcHandle UpdateProcess;
	FString SkippedUpdateVersion;
	bool bUpdateInstalled = false;
	/** The reader was connected since this login's READY (its loss is the client going away). */
	bool bConnectedSinceReady = false;
	/** The reader's connection as last seen (a change refreshes the screen). */
	bool bReaderConnected = false;
	/** The player cancelled the login in progress: its FAILED is not shown as an error. */
	bool bCancelRequested = false;
	bool bDirectoryLoading = false;
	bool bDirectoryRequested = false;
	bool bPreview = false;
	bool bPreviewBusy = false;
	bool bServerStatusPreview = false;
	bool bDecalInstalled = false;
	bool bDecalHostInstalled = false;
	bool bServerStatusTargetsDirty = true;
	FAcLobbyChanged Changed;
	FAcLobbyChanged ServerStatusChanged;
};
