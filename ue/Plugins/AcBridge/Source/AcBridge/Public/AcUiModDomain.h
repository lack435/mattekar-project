#pragma once

#include "CoreMinimal.h"
#include "AcDomain.h"
#include "UObject/SoftObjectPath.h"
#include "AcUiModDomain.generated.h"

class UAcBridgeSubsystem;
class UAcHudPanel;
class UAcUiModLogic;

/**
 * User-content UI mod loader (ADR 0013 section C "mods = replacement/extension widgets loaded
 * from user content"): resolves soft widget class paths -- Blueprint widgets in a mod's own
 * pak -- and instantiates each one into the viewport as an extension panel. The paths are what
 * installed mods declare in their own config (ADR 0050 section 3), then the developer's explicit
 * ModWidgetClasses. Every loaded class must derive from UAcHudPanel, so mods bind to the exact
 * same versioned UAcUiModel API as the first-party panels; there is no other surface. A mod may also declare logic
 * classes (UAcUiModLogic, #10577), which this domain makes, runs and stops with no panel.
 *
 * Mods are OPTIONAL extensions: a missing or invalid entry is skipped with a warning (fail
 * closed) and never breaks the first-party HUD domains, and there is deliberately no native
 * fallback widget -- an absent mod simply does not render. Registered after the first-party
 * panel domains; creation is gated on Ctx.bInWorld for the same reason as the target HUD
 * (out-of-world dispatches are immediately followed by OnBridgeLost).
 */
UCLASS(Config = Game, DefaultConfig)
class ACBRIDGE_API UAcUiModDomain : public UAcDomain
{
	GENERATED_BODY()

public:
	//~ UAcDomain
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;

	/** Harness/editor introspection: how many mod class paths the last resolve merged. */
	int32 GetConfiguredModCount() const { return ConfiguredModCount; }
	/** Harness/editor introspection: how many configured classes resolved to valid mod classes. */
	int32 GetLoadedModCount() const { return ResolvedModClasses.Num(); }
	/** Harness/editor introspection: whether the loaded mod widgets are currently in the viewport. */
	bool AreModWidgetsPresent() const { return ModWidgets.Num() > 0; }
	/** Harness/editor introspection: the exact class paths actually instantiated, in config order. */
	TArray<FString> GetLoadedModClassPaths() const;
	/** Harness/editor introspection: every text run the live mod widgets currently display,
	 *  newline-joined. This is how the harness proves a mod CONSUMED the model API (the sample
	 *  Blueprint renders the GetUiModelVersion result), not merely that its class loaded. */
	FString GetModWidgetText() const;
	/** The running logic object of LogicClass, or null (UAcUiModel::GetModLogic). */
	UAcUiModLogic* FindLogic(TSubclassOf<UAcUiModLogic> LogicClass) const;

private:
	/** Create the loaded mod widgets + add them to the viewport (lazy; no-op if present). */
	void EnsureMods();
	/** Remove every mod widget from the viewport and drop them. */
	void TeardownMods();
	/**
	 * Resolve the declared and configured class paths once; invalid entries are skipped with a
	 * warning.
	 */
	void ResolveModClasses();
	/** Load the logic classes installed mods declare, once; an invalid one is skipped with a warning. */
	void ResolveLogicClasses();
	/** Start and stop the mods' logic for a tick in or out of the world. */
	void RunLogic(bool bInWorld);
	/** The character left: tell the logic, stop what lives in the world, and let the settings be written. */
	void LeaveWorld();
	void StopLogic();
	void StopOne(TObjectPtr<UAcUiModLogic>& Running);

	/** Automation tests hand it logic classes (Private/AcUiModelTestAccess.h). */
	friend struct FAcUiModelTestAccess;

	/**
	 * Developer-listed mod widget classes, loaded after the classes installed mods declare
	 * (ADR 0050). Each must resolve to a UAcHudPanel subclass or it is skipped; a path declared
	 * or listed twice loads once. The shipped default is deliberately empty: the sample proof
	 * widget remains available to mod authors, but it is not player-facing HUD content.
	 */
	UPROPERTY(EditAnywhere, Config, Category = "Mattekar|UI")
	TArray<FSoftClassPath> ModWidgetClasses;

	/** Owner subsystem, cached at Initialize (ADR 0010): resolves the world for widget creation. */
	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem;

	/** Live mod widgets, in config order; empty when torn down. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UAcHudPanel>> ModWidgets;

	/** Hard references to the once-resolved mod classes for this domain lifetime. */
	UPROPERTY(Transient)
	TArray<TSubclassOf<UAcHudPanel>> ResolvedModClasses;

	/** The declared logic classes that loaded, in declared order. */
	UPROPERTY(Transient)
	TArray<TSubclassOf<UAcUiModLogic>> LogicClasses;

	/** The running object of each LogicClasses entry; null while it is not running. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UAcUiModLogic>> Logic;

	bool bLogicClassesResolved = false;
	bool bModClassesResolved = false;
	/** How many class paths the last resolve merged (declared and listed), for introspection. */
	int32 ConfiguredModCount = 0;
};
