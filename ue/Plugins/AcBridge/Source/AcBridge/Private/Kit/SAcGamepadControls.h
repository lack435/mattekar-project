#pragma once

#include "Rendering/RenderingCommon.h"
#include "Widgets/SCompoundWidget.h"

struct FAcInputBindingSet;

/** AcGamepadControls' panel: the pad drawn in the middle, a line from each of its buttons to what it does. */
class SAcGamepadControls final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SAcGamepadControls)
		: _Bindings(nullptr)
		, _OverMenu(false)
	{}
		/** Read while it is made only. */
		SLATE_ARGUMENT(const FAcInputBindingSet*, Bindings)
		SLATE_ARGUMENT(bool, OverMenu)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** The drawn pad's body, in units from its middle: its outline, not closed, and the triangles that fill it. */
	struct FPadBody
	{
		TArray<FVector2f> Outline;
		TArray<SlateIndex> Triangles;
	};
	static FPadBody MakePadBody();

private:
	FSlateBrush Plate;
};
