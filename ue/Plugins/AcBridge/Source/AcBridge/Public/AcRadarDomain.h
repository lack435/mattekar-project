#pragma once

#include "CoreMinimal.h"
#include "AcDomain.h"
#include "AcRadarDomain.generated.h"

class UAcBridgeSubsystem;
class UAcRadarWidget;

/** Lifecycle domain for the soft-class-resolved modern radar panel (ADR 0013 R2). */
UCLASS(Config = Game, DefaultConfig)
class ACBRIDGE_API UAcRadarDomain : public UAcDomain
{
	GENERATED_BODY()

public:
	//~ UAcDomain
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;

	bool IsRadarPresent() const { return RadarWidget != nullptr; }
	bool IsRadarVisible() const;
	/** Original View's retail radar shows (its move handle is where the native radar leaves a corner free). */
	bool IsRetailRadarShown() const;
	FString GetResolvedRadarClassPath() const;

private:
	void EnsureRadar();
	void TeardownRadar();
	TSubclassOf<UAcRadarWidget> ResolveRadarClass();

	UPROPERTY(EditAnywhere, Config, Category = "Mattekar|UI")
	// Native is the shipped radar layout so its coordinate label is guaranteed to sit below the
	// paint surface. Projects may still configure a derived class through the soft-class seam.
	TSoftClassPtr<UAcRadarWidget> RadarWidgetClass;

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem;

	UPROPERTY(Transient)
	TObjectPtr<UAcRadarWidget> RadarWidget;

	UPROPERTY(Transient)
	TSubclassOf<UAcRadarWidget> ResolvedRadarClass;

	bool bRadarClassResolved = false;
};
