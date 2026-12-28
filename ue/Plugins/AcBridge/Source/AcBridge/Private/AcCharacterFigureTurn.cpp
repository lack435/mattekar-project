#include "AcCharacterFigureTurn.h"

#include "AcCharacterSceneDomain.h"

#include "Components/Widget.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Layout/Geometry.h"

static float FindFigurePointer(const FGeometry& Geometry, const FPointerEvent& MouseEvent)
{
	return static_cast<float>(Geometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()).X);
}

bool FAcCharacterFigureTurn::IsPossible(const UAcCharacterSceneDomain* Scene)
{
	return Scene && Scene->DrawsView() && Scene->IsReady();
}

bool FAcCharacterFigureTurn::IsOverAny(TConstArrayView<const UWidget*> Panels, const FVector2D& ScreenPosition)
{
	return Panels.ContainsByPredicate([&ScreenPosition](const UWidget* Panel)
	{
		return Panel && Panel->GetVisibility() != ESlateVisibility::Collapsed &&
			Panel->GetVisibility() != ESlateVisibility::Hidden &&
			Panel->GetCachedGeometry().IsUnderLocation(ScreenPosition);
	});
}

float FAcCharacterFigureTurn::FindStickDegrees(float StickX, float DeltaSeconds)
{
	/** At full tilt: a turn in a little over two seconds. */
	static constexpr float DegreesPerSecond = 160.0f;
	return -StickX * DegreesPerSecond * DeltaSeconds;
}

bool FAcCharacterFigureTurn::Start(const FGeometry& Geometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return false;
	}
	bDragging = true;
	LastPointer = FindFigurePointer(Geometry, MouseEvent);
	return true;
}

float FAcCharacterFigureTurn::Step(const FGeometry& Geometry, const FPointerEvent& MouseEvent)
{
	// About a third of a 1080p view for a full turn.
	static constexpr float DegreesPerUnit = 0.55f;
	const float Pointer = FindFigurePointer(Geometry, MouseEvent);
	const float Degrees = bDragging ? (LastPointer - Pointer) * DegreesPerUnit : 0.0f;
	LastPointer = Pointer;
	return Degrees;
}

bool FAcCharacterFigureTurn::Finish(const FPointerEvent& MouseEvent)
{
	if (!bDragging || MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return false;
	}
	bDragging = false;
	return true;
}
