#pragma once

#include "CoreMinimal.h"
#include "AcDomain.h"
#include "AcSocialModel.h"
#include "AcSocialDomain.generated.h"

struct FAcSocialSnapshotState;
struct FAcAllegianceSnapshotState;
struct FAcFriendsSnapshotState;
struct FAcSquelchSnapshotState;
struct FAcSocialOperationResultState;
struct FAcSocialOperationRequest;
struct FAcNativeSocialCommand;
struct FAcNativeSocialSnapshot;

/** ADR 0034 authoritative Social state and presentation owner. */
class UAcUiWindowManager;
class UAcLobbyDomain;
class UAcSocialRequestWidget;
class UAcRetailSocialDomain;
enum class EAcSocialRequestKind : uint8;

UCLASS()
class ACBRIDGE_API UAcSocialDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	/**
	 * ADR 0046 P2: register this domain's window hooks with the window manager (Initialize
	 * calls it; public so a test can register them without a bridge).
	 */
	void RegisterWindowHooks(UAcUiWindowManager& WindowManager);
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;

	UAcSocialModel* GetModel() const { return Model; }
	bool RequestOperation(uint32 Operation, uint32 TargetIid,
		uint32 Value, uint32 InviteContext, const FString& Name);
	bool SelectFellow(uint32 ObjectIid);
	/**
	 * #2401: Social's fellowship member actions on a member (the HUD element's right click): the Social window on its
	 * Fellowship tab with that member chosen (and selected in the world), where its actions are.
	 */
	void ShowFellowActions(uint32 ObjectIid);
	uint32 GetWorldSelectionIid() const;
	class UAcUiModel* GetUiModel() const;
	class UAcSettingsModel* GetSettingsModel() const;
	bool RequestGameplayOption(FName Id, bool bValue);
	bool BeginTellRecipient(const FString& Recipient);
	void ToggleSocialWindow();
	void ShowSocialTab(int32 Index);
	/** #3698: a tab's own key: opens Social at Index, or closes it when it already shows that tab. */
	void ToggleSocialTab(int32 Index);
	bool IsSocialWindowOpen() const;
	bool UsesNativeSocial() const;
	bool GetNativeShareExperience() const { return bNativeShareExperience; }
	bool AnswerNativeAllegiance(uint32 Generation, bool bAccept);

	/**
	 * #2414: answer the pending fellowship invitation. The Social window's plate and the HUD prompt both
	 * answer here, so both read one model and close together. A refusal is never silent: why it was
	 * refused goes on Social's status line while Social is open, else centre-screen (Notifications).
	 * False when nothing was sent.
	 */
	bool AnswerFellowshipInvite(bool bAccept);
	/**
	 * #3336: answer the pending allegiance swear request, as AnswerFellowshipInvite does the invitation: the
	 * Social window's plate and the HUD prompt both answer here, and a refusal is never silent.
	 */
	bool AnswerAllegianceInvite(bool bAccept);

private:
	friend struct FAcUiModelTestAccess;
	/**
	 * #2414, #3336: show a HUD request prompt while a fellowship invitation or an allegiance swear request is
	 * pending in world and the Social window (which shows its own) is closed, outside Edit HUD; one at a time,
	 * the invitation first. Hide them otherwise.
	 */
	void RefreshInvitePrompt(bool bInWorld);
	/** Hosts the pending request as retail's own dialog while Original View hosts retail's UI. */
	void SyncRetailInvites(bool bFellowship, bool bAllegiance);
	/** The server's words for an open question of this confirmation type, when the session keeps them. */
	FString FindRetailInvitePrompt(uint32 ConfirmationType) const;
	/** The confirmation types of an allegiance swear request and a fellowship invitation. */
	static constexpr uint32 RetailAllegianceConfirmation = 1u;
	static constexpr uint32 RetailFellowshipConfirmation = 4u;
	/** The prompt of Kind, made and presented on first use (null without a game viewport). */
	UAcSocialRequestWidget* EnsureRequestPrompt(EAcSocialRequestKind Kind);
	void TeardownInvitePrompt();
	/**
	 * Why an answer did not go, said once (AnswerFellowshipInvite's and AnswerAllegianceInvite's shared tail):
	 * GoneMessage when the request is no longer pending.
	 */
	void ReportAnswerRefusal(bool bStillPending, const TCHAR* GoneMessage);
	/** #2401: the HUD's fellowship element, present in world (it shows itself only in a fellowship or Edit HUD). */
	void EnsureFellowshipHud();
	void TeardownFellowshipHud();
	/** Say why an invitation's answer did not go: Social's status line while it is open, else centre-screen. */
	void ReportInviteProblem(const FString& Message);
	void ApplySnapshot(const FAcSocialSnapshotState& Snapshot);
	void ApplyAllegianceSnapshot(const FAcAllegianceSnapshotState& Snapshot);
	void ApplyFriendsSnapshot(const FAcFriendsSnapshotState& Snapshot);
	void ApplySquelchSnapshot(const FAcSquelchSnapshotState& Snapshot);
	void ProcessOperationResult(const FAcSocialOperationResultState& Result);
	void EnsureSocialWidget();
	UAcRetailSocialDomain* FindHostedSocial() const;
	bool HasOpenRemasteredSocial() const;
	void TeardownSocialWidget();
	void HandleToggleKey();
	UAcLobbyDomain* GetNativeLobby() const;
	void TickNative(UAcLobbyDomain& Lobby, const FAcFrameContextV2& Context);
	/** Show the native session's status line once, when a request sets it, and start its deadline (#9647). */
	void ApplyNativeOperationStatus(const FAcNativeSocialSnapshot& Snapshot, double Now);
	/** End a request nobody answered, and clear a finished request's line; both backends, each tick. */
	void ExpireOperationState(double Now);
	void UpdateNativeAllegianceVisibility(UAcLobbyDomain& Lobby, const FAcFrameContextV2& Context);
	bool RequestNativeOperation(uint32 Operation, uint32 TargetIid, uint32 Value, uint32 InviteContext, const FString& Name);
	bool SubmitNativeOperation(const FAcNativeSocialCommand& Command);

	UPROPERTY(Transient) TObjectPtr<UAcBridgeSubsystem> Subsystem;
	UPROPERTY(Transient) TObjectPtr<UAcSocialModel> Model;
	UPROPERTY(Transient) TObjectPtr<class UAcSocialWidget> SocialWidget;
	UPROPERTY(Transient) TObjectPtr<class UAcSocialRequestWidget> InvitePrompt = nullptr;
	UPROPERTY(Transient) TObjectPtr<class UAcSocialRequestWidget> AllegiancePrompt = nullptr;
	UPROPERTY(Transient) TObjectPtr<class UAcFellowshipHudWidget> FellowshipHud = nullptr;
	UPROPERTY(Transient) TObjectPtr<class UAcNotificationsDomain> Notifications = nullptr;
	/** Tests: takes a request in place of the bridge's writer (true: submitted). */
	TFunction<bool(const FAcSocialOperationRequest&)> SubmitForTesting;
	/** Tests: takes a world selection in place of the bridge's writer. */
	TFunction<void(uint32)> SelectForTesting;
	uint32 LastSnapshotSeq = 0u;
	uint32 LastAllegianceSeq = 0u;
	uint32 LastFriendsSeq = 0u;
	uint32 LastSquelchSeq = 0u;
	uint32 LastResultSeq = 0u;
	uint32 NativeSocialRevision = 0;
	uint32 NativePromptGeneration = 0;
	uint32 NativeStatusGeneration = 0;
	uint32 NativeAllegianceVisibilityEpoch = 0;
	bool bNativeAllegianceVisible = false;
	bool bNativeShareExperience = false;
	uint32 PendingRequestSeq = 0u;
	uint64 PendingRequestId = 0u;
	/** #2455: the recruit or swear target's name when it went, for the server's refusal. */
	FString PendingTargetName;
	uint64 NextRequestId = 1u;
	double PendingDeadlineSeconds = 0.0;
	double TerminalStatusDeadlineSeconds = 0.0;
};
