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

/** #7432: the four stances the stance button shows (retail's combat modes). */
enum class EAcMenuBarStance : uint8
{
	Peace,
	Melee,
	Missile,
	Magic
};

/** #7432: the character's combat stance as the stance button reads it. */
struct FAcMenuBarStanceReading
{
	/** The character's stance is known (in world, the action bar's state valid). */
	bool bKnown = false;
	/** Retail's combat-mode value (1 peace, 2 melee, 4 missile, 8 magic), as the hotkey path reads it (#3698). */
	uint32 Mode = 0;
	/** The stance a change is on its way to (the same values), 0 while none is pending. */
	uint32 RequestedMode = 0;
	/** The committed binding of combat.toggle ("`"), empty when unbound. */
	FString KeyHint;
};

/** #7432: how the stance button shows. */
struct FAcMenuBarStanceState
{
	/** The stance its glyph shows: the one a pending change goes to, else the character's. */
	EAcMenuBarStance Shown = EAcMenuBarStance::Peace;
	/** A change is on its way: the glyph is faded until the character arrives. */
	bool bPending = false;
	/** The stance is known, so a click can ask for a change. */
	bool bEnabled = false;
	FString KeyHint;
};

/** What the bar reads at a refresh: the gate its toggles pass, its panels' rows, the credits and the stance. */
struct FAcMenuBarReading
{
	/** As AcUiPanels::Control gates an opening request (its Tier is each panel's own). */
	FAcUiGateInputs Gate;
	TArray<FAcMenuBarPanelReading> Panels;
	/** The player's unspent skill credits (0 while the character model is not valid). */
	int32 SkillCredits = 0;
	FAcMenuBarStanceReading Stance;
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
 * ADR 0046 P4-7 (#2225, icons #2247): the HUD's menu bar, bottom-right in its zone. Eight panel glyph buttons (Inventory,
 * Character, Magic, Social, Journal, Map, Edit HUD since P5-1 (#2304), System Menu), each running the same owner
 * toggle and gate as its panel's key (AcUiPanels::Control), lit while its panel is open (Edit HUD: while editing), disabled while the gate refuses
 * the toggle, and Character's tooltip counting unspent skill credits. It reads the registry's
 * snapshot about five times a second and once after each click; it takes no keyboard focus and adds
 * no Escape step. In world only; ShowHUD and Original View hide it as they hide every HUD panel.
 * Registered after every owner whose panel it toggles (the Map last), so a refresh reads this frame.
 * #7432: a stance button at the bar's left end shows the character's combat stance (peace, melee, missile, magic; faded
 * while a change is on its way) from the state the stance hotkey reads, and a click sends the hotkey's own request
 * (UAcBridgeInput::RequestCombatToggle): peace to the stance for what is wielded, any combat stance to peace.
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
	/** #7432: the stance button's state from Reading. Pure. */
	static FAcMenuBarStanceState ResolveStance(const FAcMenuBarStanceReading& Reading);

	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;

	/**
	 * A click on PanelId's button: toggle the panel as its key does (AcUiPanels::Control), then
	 * refresh. A disabled button does nothing and says nothing. True when the toggle ran.
	 */
	bool ToggleFromBar(FName PanelId);
	/**
	 * #7432: a click on the stance button: the stance hotkey's request (peace <-> combat), then a refresh. While the
	 * stance is unknown it does nothing. True when the request was taken.
	 */
	bool ToggleStanceFromBar();
	/** Read the registry and repaint the bar now. */
	void Refresh();

	UAcMenuBarWidget* GetWidget() const { return Widget; }
	TConstArrayView<FAcMenuBarButtonState> GetButtons() const { return Buttons; }
	const FAcMenuBarStanceState& GetStance() const { return Stance; }

private:
	friend struct FAcMenuBarTestAccess;

	/** The skill credits changed: repaint Character's tooltip now rather than at the next refresh. */
	UFUNCTION()
	void HandleCharacterChanged();
	bool ReadLive(FAcMenuBarReading& OutReading) const;
	bool ToggleLive(FName PanelId, FAcUiControlOutcome& OutOutcome) const;
	void ReadStanceLive(FAcMenuBarStanceReading& OutReading) const;
	bool ToggleStanceLive() const;
	void EnsureWidget();
	void TeardownWidget();

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcMenuBarWidget> Widget = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcCharacterModel> CharacterModel = nullptr;

	TArray<FAcMenuBarButtonState> Buttons;
	FAcMenuBarStanceState Stance;
	int32 SkillCredits = 0;
	double SinceRefresh = 0.0;
	/** Tests read and toggle through these instead of the live registry (no bridge in a test). */
	TFunction<bool(FAcMenuBarReading&)> ReadOverride;
	TFunction<bool(FName, FAcUiControlOutcome&)> ToggleOverride;
	TFunction<bool()> StanceToggleOverride;
};
