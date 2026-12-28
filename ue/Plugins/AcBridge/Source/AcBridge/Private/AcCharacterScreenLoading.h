#pragma once

#include "Internationalization/Text.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"

#include "AcCharacterScreenLoading.generated.h"

class UOverlay;
class USizeBox;
class UTextBlock;
class UWidget;
class UWidgetTree;

/**
 * What a character screen says while the place asked for is on its way (#9989): one large line low on the figure, over
 * the name and the view's controls. It has a layer of its own, so nothing moves for it. It comes a moment after the
 * dark does, so that a place that is there at once never flashes it, and goes with the dark.
 */
UCLASS()
class UAcCharacterScreenLoading final : public UObject
{
	GENERATED_BODY()

public:
	/** Under whatever is added to Frame after it. */
	void Build(UWidgetTree& Tree, UOverlay& Frame, const TCHAR* Stem);
	/** Empty: nothing is on its way, and the words last said leave. */
	void Say(const FText& Words);
	/** The room it is centred in, from the view's left edge. */
	void Fit(float Left, float Width);
	/** Bottom: how far over the view's bottom edge the parts under it reach. */
	void Tick(float DeltaSeconds, float Bottom, bool bStill);
	/** How much of it shows, 0..1. */
	float GetShare() const { return Share; }

private:
	UPROPERTY(Transient) TObjectPtr<USizeBox> Box = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> Text = nullptr;
	float Left = 0.0f;
	float Share = 0.0f;
	float WaitedSeconds = 0.0f;
	bool bOnTheWay = false;
};
