#pragma once

#include "CoreMinimal.h"
#include "AcDomain.h"
#include "AcLinkStatusModel.h"
#include "AcLinkStatusDomain.generated.h"

class UAcBridgeSubsystem;
class UAcLinkStatusWidget;
struct FAcLinkStatusState;

/**
 * ADR 0039 owner for validated client-server link telemetry, and for the HUD's link status dot
 * (ADR 0046 P4-5) in world. The bridge publishes about once a second, each publish under a new seq;
 * with no fresh snapshot for StaleSeconds the model is demoted to unavailable (grey on the dot,
 * "Latency: Unavailable" in the System Menu), so a frozen client never leaves it green.
 */
UCLASS()
class ACBRIDGE_API UAcLinkStatusDomain final : public UAcDomain
{
	GENERATED_BODY()
public:
	/** No fresh snapshot for this long and the model reads unavailable (presentation policy, #2219). */
	static constexpr double StaleSeconds = 5.0;

	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;
	UAcLinkStatusModel* GetModel() const { return Model; }
	UAcLinkStatusWidget* GetWidget() const { return Widget; }

	/**
	 * Demote a valid model to unavailable once Now (FPlatformTime::Seconds' clock) is StaleSeconds or
	 * more past the last fresh snapshot. True when it demoted. The next fresh snapshot restores it.
	 */
	bool ExpireIfStale(double Now);

private:
	friend struct FAcLinkStatusTestAccess;

	/** A fresh snapshot (a new seq) read at Now: replaces the model, or clears it when not presentable. */
	void ApplySnapshot(const FAcLinkStatusState& State, bool bInWorld, double Now);
	void ClearModel();
	UFUNCTION()
	void HandleModelChanged();
	void EnsureWidget();
	void TeardownWidget();

	UPROPERTY(Transient) TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcLinkStatusModel> Model = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcLinkStatusWidget> Widget = nullptr;
	uint32 LastSeq = 0;
	/** When the model last took a fresh valid snapshot; negative while it has none. */
	double LastFreshSeconds = -1.0;
};
