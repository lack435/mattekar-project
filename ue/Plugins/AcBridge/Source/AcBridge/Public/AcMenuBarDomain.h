#pragma once

#include "AcDomain.h"
#include "AcUiPanelRegistry.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Internationalization/Text.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"
#include "AcMenuBarDomain.generated.h"

class UAcBridgeSubsystem;
class UAcCharacterModel;
class UAcMenuBarWidget;
struct FAcFrameContextV2;

/** One menu bar button: the panel it toggles, its tooling name, its name and its glyph's texture name. */
struct FAcMenuBarEntry
{
	FName PanelId = NAME_None;
	FName ButtonName = NAME_None;
	FText Label;
	/** T_MenuBar_<Icon> under /Game/Mattekar/UI/MenuBarIcons (UAcMenuBarWidget::LoadGlyph). */
	const TCHAR* Icon = nullptr;
};

/** One panel's row of the registry snapshot, as the bar reads it. */
struct FAcMenuBarPanelReading
{
	FName PanelId = NAME_None;
	bool bOpen = false;
	/** The committed binding of the panel's key ("B"), empty when unbound. */
	FString KeyHint;
};

/** What the bar reads at a refresh: the gate its toggles pass, its panels' rows, and the credits. */
struct FAcMenuBarReading
{
	/** As AcUiPanels::Control gates an opening request (its Tier is each panel's own). */
	FAcUiGateInputs Gate;
	TArray<FAcMenuBarPanelReading> Panels;
	/** The player's unspent skill credits (0 while the character model is not valid). */
	int32 SkillCredits = 0;
};

/** How one button shows. */
struct FAcMenuBarButtonState
{
	FName PanelId = NAME_None;
	bool bOpen = false;
	/** The toggle its panel's key would run now is not refused (closing never is). */
	bool bEnabled = false;
	/** The key its tooltip names: the binding, "Esc" for the System Menu, empty when unbound. */
	FString KeyHint;
};

/**
 * ADR 0046 P4-7 (#2225, icons #2247): the HUD's menu bar, bottom-right in its zone. Eight glyph buttons (Inventory,
 * Character, Magic, Social, Journal, Map, Edit HUD since P5-1 (#2304), System Menu), each running the same owner
 * toggle and gate as its panel's key (AcUiPanels::Control), lit while its panel is open (Edit HUD: while editing), disabled while the gate refuses
 * the toggle, and Character's tooltip counting unspent skill credits. It reads the registry's
 * snapshot about five times a second and once after each click; it takes no keyboard focus and adds
 * no Escape step. In world only; ShowHUD and Original View hide it as they hide every HUD panel.
 * Registered after every owner whose panel it toggles (the Map last), so a refresh reads this frame.
 */
UCLASS()
class ACBRIDGE_API UAcMenuBarDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	/** Seconds between refreshes (presentation policy: about 5 Hz). */
	static constexpr double RefreshSeconds = 0.2;

	/** The buttons, in order. */
	static TConstArrayView<FAcMenuBarEntry> GetEntries();
	/** The index of Id's button in GetEntries(), or INDEX_NONE. */
	static int32 FindEntryIndex(FName PanelId);
	/** Each button's state from Reading: open, enabled and its key hint. Pure. */
	static TArray<FAcMenuBarButtonState> ResolveButtons(const FAcMenuBarReading& Reading);

	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;

	/**
	 * A click on PanelId's button: toggle the panel as its key does (AcUiPanels::Control), then
	 * refresh. A disabled button does nothing and says nothing. True when the toggle ran.
	 */
	bool ToggleFromBar(FName PanelId);
	/** Read the registry and repaint the bar now. */
	void Refresh();

	UAcMenuBarWidget* GetWidget() const { return Widget; }
	TConstArrayView<FAcMenuBarButtonState> GetButtons() const { return Buttons; }

private:
	friend struct FAcMenuBarTestAccess;

	/** The skill credits changed: repaint Character's tooltip now rather than at the next refresh. */
	UFUNCTION()
	void HandleCharacterChanged();
	bool ReadLive(FAcMenuBarReading& OutReading) const;
	bool ToggleLive(FName PanelId, FAcUiControlOutcome& OutOutcome) const;
	void EnsureWidget();
	void TeardownWidget();

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcMenuBarWidget> Widget = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcCharacterModel> CharacterModel = nullptr;

	TArray<FAcMenuBarButtonState> Buttons;
	int32 SkillCredits = 0;
	double SinceRefresh = 0.0;
	/** Tests read and toggle through these instead of the live registry (no bridge in a test). */
	TFunction<bool(FAcMenuBarReading&)> ReadOverride;
	TFunction<bool(FName, FAcUiControlOutcome&)> ToggleOverride;
};
