#pragma once

#include "CoreMinimal.h"
#include "AcDomain.h"
#include "AcSettingsDomain.generated.h"

class UMattekarSettingsSubsystem;
class UAcLobbyDomain;
class UAcSettingsModel;
struct FAcPlayerOptionResultState;
struct FAcPlayerOptionState;
enum class EAcNativeOptionPreview : uint8;

/** Projects character Gameplay options and owns the serialized mutation adapter. */
UCLASS()
class ACBRIDGE_API UAcSettingsDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;
	/** Begin the serialized client-option portion after local settings commit. */
	bool BeginApplyPlan();
	/** Submit one window-local gameplay option through the same serialized owner. */
	bool RequestGameplayOption(FName Id, bool bDesiredPlayerValue);
	/** Submit several window-local gameplay options (player values) as one serialized plan; all or none are taken. */
	bool RequestGameplayOptions(TConstArrayView<TPair<FName, bool>> Edits);
	/** Update, apply or reset the current character's native option preview. */
	bool RequestNativeGameplayOptions(EAcNativeOptionPreview Preview, TConstArrayView<TPair<FName, bool>> Edits = {});
	/** Read a published option, including values the retail mailbox cannot edit. */
	bool ReadPlayerOption(uint32 OptionId, bool& bOutEnabled) const;
	bool IsApplyPlanActive() const { return bPlanActive; }
	uint32 GetCompletedOptionCountForDiagnostics() const
	{
		return CompletedOptionCount;
	}
	uint32 GetLastTerminalStateForDiagnostics() const
	{
		return LastTerminalState;
	}

private:
	/** #7636: once per machine, the world's first line points at Settings > Interface > Choose Theme. */
	void ShowThemeHintIfDue(const FAcFrameContextV2& Ctx);
	friend struct FAcSettingsDomainTestAccess;
	struct FPlanEntry
	{
		FName Id;
		bool bDesiredPlayerValue = false;
	};

	bool SubmitNativeOptions(UAcLobbyDomain& Lobby, TConstArrayView<FName> Changed, bool bSave);
	bool SubmitNativeOptionPlan(UAcLobbyDomain& Lobby, UAcSettingsModel& Model, TArray<FPlanEntry> Entries, bool bSave,
		EAcNativeOptionPreview Preview);
	void ApplySnapshot(const FAcPlayerOptionState& Snapshot);
	void PublishGameplaySnapshot(bool bSnapshotChanged);
	void ProcessResult(const FAcPlayerOptionResultState& Result);
	void SubmitNext();
	void FinishPlan(const FText& Status, bool bTransient = false);
	void StopPlan(const FText& Reason);
	bool CurrentNativeValue(uint32 OptionId) const;

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UMattekarSettingsSubsystem> SettingsSubsystem = nullptr;
	uint32 LastSnapshotSeq = 0u;
	uint32 LastResultSeq = 0u;
	uint32 PendingAckSeq = 0u;
	uint32 PendingAckRequestSeq = 0u;
	uint64 PendingAckRequestId = 0u;
	uint32 PendingAckTerminalState = 0u;
	uint32 SnapshotBridgeEpoch = 0u;
	uint32 SnapshotPlayerEpoch = 0u;
	uint32 SnapshotPlayerIid = 0u;
	uint64 SnapshotGeneration = 0u;
	uint64 SnapshotSupportedBits = 0u;
	uint64 SnapshotValueBits = 0u;
	uint64 SnapshotDefaultBits = 0u;
	uint64 PublishedValueBits = 0u;
	uint64 PublishedSupportedBits = 0u;
	uint64 PublishedDefaultBits = 0u;
	TArray<FPlanEntry> Plan;
	int32 PlanIndex = 0;
	bool bPlanActive = false;
	bool bPlanStopping = false;
	uint32 PlanBridgeEpoch = 0u;
	uint32 PlanPlayerEpoch = 0u;
	uint32 PlanPlayerIid = 0u;
	uint64 ActiveRequestId = 0u;
	uint32 ActiveRequestSeq = 0u;
	uint32 ActiveOptionId = 0u;
	bool bActiveDesiredNativeValue = false;
	double ActiveDeadlineSeconds = 0.0;
	double TerminalGraceDeadlineSeconds = 0.0;
	uint64 NextRequestId = 0u;
	uint32 CompletedOptionCount = 0u;
	uint32 LastTerminalState = 0u;
};
