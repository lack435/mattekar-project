#pragma once

#include "Widgets/SCompoundWidget.h"

struct FAcGamepadHint;
class SBox;
class UGameViewportClient;

/** What the pad's buttons do now, in a line along the foot of the view (#9506); there only while the pad leads. */
class SAcGamepadHintBar final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SAcGamepadHintBar) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	void Show(UGameViewportClient& InViewport, const TArray<FAcGamepadHint>& Hints);
	void Remove();
	/** The hints in a row, each its buttons' pictures and what they do. Held is how far a held one is, from 0 to 1. */
	static TSharedRef<SWidget> MakeLine(const TArray<FAcGamepadHint>& Hints, const TAttribute<float>& Held = 0.0f);

private:
	TWeakObjectPtr<UGameViewportClient> Viewport;
	TSharedPtr<SBox> Line;
	/** The hints on show, to make the line again only when they change. */
	FString Shown;
	FSlateBrush Plate;
};
