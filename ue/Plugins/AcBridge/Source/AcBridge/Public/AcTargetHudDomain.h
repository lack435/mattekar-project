#pragma once

#include "CoreMinimal.h"
#include "AcDomain.h"
#include "Templates/SubclassOf.h"
#include "AcTargetHudDomain.generated.h"

class UAcBridgeSubsystem;
class UAcTargetHudWidget;

/**
 * Presentation domain for the target/selection HUD (ADR 0013 P1): creates a configured soft widget
 * class (falling back to UAcTargetHudWidget) and adds it to the viewport. The widget binds to the UI
 * model and drives its own content + visibility; this domain owns only lifecycle. Gated by the
 * ac.TargetHud CVar.
 *
 * Registered after UAcUiModel. Creation is gated on Ctx.bInWorld because the subsystem calls
 * OnBridgeLost immediately after every out-of-world dispatch; creating there would create and tear
 * down a widget every frame at character select.
 */
UCLASS(Config = Game, DefaultConfig)
class ACBRIDGE_API UAcTargetHudDomain : public UAcDomain
{
	GENERATED_BODY()

public:
	//~ UAcDomain
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;

	/** Harness/editor introspection: whether the HUD widget is currently in the viewport. */
	bool IsHudPresent() const { return HudWidget != nullptr; }
	/** The live HUD widget (null while torn down): the examine preview draws into it (#8701). */
	UAcTargetHudWidget* GetHudWidget() const { return HudWidget; }
	/** #10361: shows an item's details in the panel until the player goes back to the game (UAcTargetHudWidget::Inspect). */
	void Inspect(int64 Iid, const FString& Name);
	/** Harness/editor introspection: the class actually instantiated after soft-class resolution. */
	FString GetResolvedHudClassPath() const;

private:
	/** Automation tests resolve the class seam without a bridge (Mattekar.UI.TargetHud.DefaultIsNative). */
	friend struct FAcHudSkinTestAccess;

	/** The player is in the windows: a gamepad's mark is, or with the mouse any is open. */
	bool IsInWindows() const;
	/** Create the HUD widget + add it to the viewport (lazy; no-op if present or no viewport yet). */
	void EnsureHud();
	/** Remove the HUD widget from the viewport and drop it. */
	void TeardownHud();
	/** Resolve the configured soft class once, with a native fallback. */
	TSubclassOf<UAcTargetHudWidget> ResolveHudClass();

	/**
	 * A skin's class (ADR 0046 P4: none ships; the native widget is the default). A mod may set it in
	 * config; a class that does not load, or is not a UAcTargetHudWidget, logs a warning and falls back
	 * to the native widget.
	 */
	UPROPERTY(EditAnywhere, Config, Category = "Mattekar|UI")
	TSoftClassPtr<UAcTargetHudWidget> HudWidgetClass;

	/** Owner subsystem, cached at Initialize (ADR 0010): resolves the world + the UI model. */
	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem;

	/** The live HUD widget, or null when torn down. */
	UPROPERTY(Transient)
	TObjectPtr<UAcTargetHudWidget> HudWidget;

	/** Hard reference to the once-resolved class for this domain lifetime. */
	UPROPERTY(Transient)
	TSubclassOf<UAcTargetHudWidget> ResolvedHudClass;

	bool bHudClassResolved = false;
};
