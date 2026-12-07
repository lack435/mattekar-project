#pragma once

#include "CoreMinimal.h"
#include "AcDomain.h"
#include "AcVitalsDomain.generated.h"

class UAcBridgeSubsystem;
class UAcVitalsWidget;
class FAcOriginalViewUiLayout;

/** Presentation-only lifecycle owner for the UMG vitals panel. */
UCLASS(Config = Game, DefaultConfig)
class ACBRIDGE_API UAcVitalsDomain : public UAcDomain
{
	GENERATED_BODY()

public:
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;

	bool IsHudVisible() const;
	bool IsHudPresent() const { return HudWidget != nullptr; }
	FString GetResolvedHudClassPath() const;

private:
	/** Automation tests resolve the class seam without a bridge (Mattekar.UI.TargetHud.DefaultIsNative). */
	friend struct FAcHudSkinTestAccess;

	void EnsureHud();
	void TeardownHud();
	TSubclassOf<UAcVitalsWidget> ResolveHudClass();

	/**
	 * A skin's class (ADR 0046 P4: none ships; the native widget is the default). A class that does not
	 * load, or is not a UAcVitalsWidget, logs a warning and falls back to the native widget.
	 */
	UPROPERTY(EditAnywhere, Config, Category = "Mattekar|UI")
	TSoftClassPtr<UAcVitalsWidget> HudWidgetClass;

	UPROPERTY(Transient) TObjectPtr<UAcBridgeSubsystem> Subsystem;
	UPROPERTY(Transient) TObjectPtr<UAcVitalsWidget> HudWidget;
	UPROPERTY(Transient) TSubclassOf<UAcVitalsWidget> ResolvedHudClass;
	TSharedPtr<FAcOriginalViewUiLayout> OriginalViewLayout;
	bool bHudClassResolved = false;
};
