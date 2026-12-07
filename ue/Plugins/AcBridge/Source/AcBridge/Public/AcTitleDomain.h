#pragma once

#include "CoreMinimal.h"
#include "AcDomain.h"
#include "AcTitleModel.h"
#include "AcTitleDomain.generated.h"

class UAcBridgeSubsystem;
class UAcNotificationsDomain;

/** ADR 0036 owner for native earned-title state and display-title selection. */
UCLASS()
class ACBRIDGE_API UAcTitleDomain : public UAcDomain
{
	GENERATED_BODY()
	/** Automation tests drive a title change without a bridge (Private/AcUiModelTestAccess.h). */
	friend struct FAcUiModelTestAccess;
public:
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;
	UAcTitleModel* GetModel() const { return Model; }
	bool CanSelectTitle(int32 TitleId, FString& OutReason) const;
	bool SelectTitle(int32 TitleId);

private:
	bool LoadCatalog();
	void ApplySnapshot(const struct FAcTitleSnapshotState& Snapshot);
	FString ResolveName(uint32 TitleId) const;
	void AnswerPending(uint32 TerminalState, uint32 ErrorCode);
	void FinishPending(EAcTitleOperationStatus Status, const FString& Message,
		uint32 TerminalState);
	void SetOperationState(EAcTitleOperationStatus Status, const FString& Message);
	void TickNotices(bool bInWorldNow);
	void TickNativeSelection();

	UPROPERTY(Transient) TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcTitleModel> Model = nullptr;
	/** Where a refused or unconfirmed title change is said (registered before this domain). */
	UPROPERTY(Transient) TObjectPtr<UAcNotificationsDomain> Notifications = nullptr;
	/** What came of the last change, said at the end of the next tick that shows the world. */
	FString DeferredNotice;
	TMap<uint32, FString> Catalog;
	uint32 LastTitleSeq = 0;
	uint64 NextRequestId = 0;
	bool bCatalogValid = false;
	bool bPending = false;
	bool bOrphanCleanupPending = true;
	uint32 PendingRequestSeq = 0;
	uint64 PendingRequestId = 0;
	uint32 PendingNativeTitle = 0;
	uint32 PendingNativeEpoch = 0;
	uint64 PendingNativeGeneration = 0;
	double PendingNativeDeadline = 0.0;
};
