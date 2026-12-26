#pragma once

#include "AcDomain.h"
#include "Math/Box2D.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "UObject/WeakObjectPtr.h"

#include "AcGamepadSpellsDomain.generated.h"

class SAcGamepadWheel;
class UAcActionBarDomain;
class UAcActionBarWidget;
class UAcBridgeInput;
class UAcBridgeSubsystem;
class UAcHudPanel;
class UAcSpellDragOperation;
class UGameViewportClient;
class UTexture2D;
struct FAcGamepadHint;

/**
 * #9506: runs the gamepad's spell bar buttons in the magic stance: the walk along the bar (FAcGamepadSpellWalk), the way
 * back to the tab used before, and the wheel of the eight tabs (FAcGamepadWheel on the right stick), which it draws. What
 * they select is the spell bar's own (UAcActionBarDomain), so it ticks after it. From the spellbook it also puts spells on
 * that bar and takes them off (FAcGamepadSpellPlacer), in every stance. Nothing exists while ac.Gamepad is off.
 */
UCLASS()
class ACBRIDGE_API UAcGamepadSpellsDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	void OnBridgeLost() override;

	/** The spell bar is there to put spells on. */
	bool CanPlace() const;
	/** The pad goes from Asker, an open window, to the spell bar, to put a spell on it; then it goes back. OnPut hears the tab. */
	void StartPlacing(const UAcHudPanel& NewAsker, int64 SpellId, const FString& Name, TFunction<void(int32)> NewOnPut);
	/** The same with nothing in hand, to move the bar's spells and take them off. */
	void StartBrowsing(const UAcHudPanel& NewAsker);
	/** Meanwhile: where on the bar the pad is, in absolute pixels, what is there, and what its buttons do. */
	void DescribePlacing(TOptional<FBox2D>& OutMark, const void*& OutMarkOn, TArray<FAcGamepadHint>& OutHints) const;

private:
	/** The pad comes to the stance with a spell to cast: the tab's first, if none was selected yet. */
	void StartWithSpell(bool bLeads);
	void TickPlacer(UAcBridgeInput& Input, float DeltaSeconds);
	/** The mark of where a spell goes shows in Window alone, or nowhere. */
	void ShowPlaceIn(UAcActionBarWidget* Window, const UAcSpellDragOperation* Drag, int32 Place);
	/** Follow the tab in use, however it came to be, and keep the selected spell in view. */
	void Follow();
	void Show(const UAcBridgeInput& Input);
	void Hide();
	void Close();

	UPROPERTY(Transient) TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcActionBarDomain> ActionBar = nullptr;
	/** The spells' pictures on the wheel, kept while it shows them. */
	UPROPERTY(Transient) TArray<TObjectPtr<UTexture2D>> Icons;

	TWeakObjectPtr<UGameViewportClient> OverlayViewport;
	TSharedPtr<SAcGamepadWheel> Overlay;
	int32 TabInUse = INDEX_NONE;
	int32 TabBefore = INDEX_NONE;
	int64 SpellInView = 0;
	bool bWasOpen = false;
	bool bStarted = false;

	/** The spell in hand, as a mouse would drag it. */
	UPROPERTY(Transient) TObjectPtr<UAcSpellDragOperation> Drag = nullptr;
	TWeakObjectPtr<const UAcHudPanel> Asker;
	TFunction<void(int32)> OnPut;
	TWeakObjectPtr<UAcActionBarWidget> PlaceShownIn;
	/** Out of the magic stance the bar stays this much longer, so that what was put there is seen. */
	float LingerSeconds = 0.0f;
};
