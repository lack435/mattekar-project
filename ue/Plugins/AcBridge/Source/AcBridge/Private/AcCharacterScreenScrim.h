#pragma once

#include "Components/Widget.h"

#include "AcCharacterScreenScrim.generated.h"

/** The edge of the view a scrim is darkest at. */
enum class EAcCharacterScreenEdge : uint8
{
	Top,
	Bottom,
	/** Not an edge: a soft pool behind what stands in front of it. */
	Around,
	/** The same, wider and softer, for a block of words. */
	Pool,
	/** Elliptical atmospheric halo behind a logo or emblem: no box edges or corners. */
	Halo,
	/** Not a shade: the dark stage itself, warm light on its floor, for a view with no scene to show. */
	Stage,
};

/**
 * A soft darkening from one edge of the view inward (#9476), so text set straight on the scene stays readable without
 * a box behind it. It fills its slot; the pointer passes through it. Make one with AcCharacterScreenStyle::MakeScrim.
 */
UCLASS(NotBlueprintable)
class UAcCharacterScreenScrim final : public UWidget
{
	GENERATED_BODY()

public:
	/** Before it is built. Strength: the darkness at the edge, 0 to 1. */
	void Configure(EAcCharacterScreenEdge InEdge, float InStrength);

	void ReleaseSlateResources(bool bReleaseChildren) override;

protected:
	TSharedRef<SWidget> RebuildWidget() override;

private:
	EAcCharacterScreenEdge Edge = EAcCharacterScreenEdge::Bottom;
	float Strength = 0.6f;
	TSharedPtr<class SAcCharacterScreenScrim> Scrim;
};
