#pragma once

#include "AcHudPanel.h"
#include "AcMenuBarDomain.h"
#include "AcMenuBarWidget.generated.h"

class UAcUiButton;
class UHorizontalBox;
class USizeBox;
class UTexture2D;
struct FAcUiPayload;

/**
 * ADR 0046 P4-7 (#2225) and P4-7b (#2247): the menu bar in the HUD's MenuBar zone, bottom-right. One row
 * of nine Compact kit buttons (36 square, 3 apart, 348 wide; Edit HUD joined in P5-1, #2304, and the stance button at
 * the left end in #7432), each an authored glyph (ue/SourceArt/Mattekar/UI/
 * MenuBarIcons): color.text at rest, color.accent on the kit's toggled plate while its panel is open, and
 * disabled while its toggle is refused. The panel's name and key are its tooltip and accessible label
 * ("Inventory (B)"; the tooltip fitted to its words and without "open", #2318; a screen reader hears "Inventory (B), open"). Unspent skill credits are a line in
 * Character's tooltip, with no dot on the button. The whole bar blocks world presses. UAcMenuBarDomain owns it in world and paints it.
 * The stance button (MenuBarStance, #7432) shows the character's combat stance, its glyph faded while a change is on its
 * way; its tooltip names the stance, the stance key and what a click does.
 */
UCLASS()
class ACBRIDGE_API UAcMenuBarWidget final : public UAcHudPanel
{
	GENERATED_BODY()

public:
	/**
	 * A button's side, the gap between buttons, and the glyph's side inside a button (layout units). The user's
	 * choice on #2304: slimmer buttons for the eighth (36 square, 3 apart; the glyph 24 square, what the Compact
	 * plate leaves inside 36), so the bar (309 wide) stays near its seven-button 304 and 1080p at UI Scale 1.25
	 * keeps its layout. The stance button (#7432) makes it 348, still narrower than the item shortcuts over it.
	 */
	static constexpr float ButtonSize = 36.0f;
	static constexpr float ButtonGap = 3.0f;
	static constexpr float GlyphSize = 24.0f;

	UAcMenuBarWidget(const FObjectInitializer& ObjectInitializer);

	/** Send clicks to Domain (null detaches). */
	void SetMenuBarDomain(UAcMenuBarDomain* InDomain);
	/** Paint every button from its state, and Character's tooltip from the credits. */
	void ShowButtons(TConstArrayView<FAcMenuBarButtonState> States, int32 InSkillCredits);
	/** #7432: paint the stance button from its state. */
	void ShowStance(const FAcMenuBarStanceState& InStance);

	/** The button that toggles PanelId, once built; null for any other id. */
	UAcUiButton* GetButton(FName PanelId) const;
	/** #7432: the stance button, once built. */
	UAcUiButton* GetStanceButton() const { return StanceButton; }
	/** The key hint PanelId's tooltip names (empty when unbound). */
	FText GetHintText(FName PanelId) const;

	/** The glyph texture of Entry's button: /Game/Mattekar/UI/MenuBarIcons/T_MenuBar_<Icon>. Null when it cannot load. */
	static UTexture2D* LoadGlyph(const FAcMenuBarEntry& Entry);
	/** #7432: Stance's glyph texture: T_MenuBar_Stance<Peace|Melee|Missile|Magic>. Null when it cannot load. */
	static UTexture2D* LoadStanceGlyph(EAcMenuBarStance Stance);
	/** #7432: the glyph's opacity while a stance change is on its way (the kit's pending item art). */
	static float GetPendingGlyphOpacity();

protected:
	virtual bool PaintsFromCache() const override { return true; }
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;

private:
	void HandleButtonClicked(UAcUiButton& Button, const FAcUiPayload& Payload, FName PanelId);
	void HandleStanceClicked(UAcUiButton& Button, const FAcUiPayload& Payload);
	/** One button under its tooling name, its glyph on the plate. */
	UWidget* BuildButton(const FAcMenuBarEntry& Entry);
	/** A square Compact kit button named Name in its box. */
	UWidget* BuildSquareButton(FName Name, UAcUiButton*& OutButton);
	/** #8689: update inter-gem gap and frame width for ACUI gem overhang (or restore Mattekar defaults). */
	void ApplyThemeSpacing();
	/** #7432: the stance button from the last stance state. */
	void PaintStance();
	/** States and labels from the last states. */
	void Paint();
	/** The state shown for PanelId, if any. */
	const FAcMenuBarButtonState* FindState(FName PanelId) const;

	UPROPERTY(Transient)
	TObjectPtr<UAcMenuBarDomain> Domain = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<USizeBox> BarFrame = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UHorizontalBox> BarRow = nullptr;
	/** Per entry (UAcMenuBarDomain::GetEntries order). */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UAcUiButton>> Buttons;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiButton> StanceButton = nullptr;

	FDelegateHandle PresentationRefreshHandle;
	TArray<FAcMenuBarButtonState> States;
	FAcMenuBarStanceState Stance;
	/** The stance whose glyph the button carries, so a refresh swaps the texture only on a change. */
	TOptional<EAcMenuBarStance> StanceGlyphShown;
	int32 SkillCredits = 0;
};
