#pragma once

#if WITH_EDITOR

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Math/Vector2D.h"
#include "Templates/SharedPointer.h"

struct FColor;
struct FGeometry;
class FJsonObject;
class FOutputDevice;
class IAcOriginalViewRetailWindow;
class UAcRetailWindowSurface;
class UWidget;
class UWorld;

/** Read-only, opt-in observations for the background Original View UI crawler. */
class FAcRetailUiCrawl final
{
public:
	// Geometry is the paint geometry, in its window's space; WindowToDesktop is the paint's
	// FPaintArgs::GetWindowToDesktopTransform, which Slate adds to make the tick (desktop) geometry.
	static void RecordPaint(const UAcRetailWindowSurface& Surface, const FGeometry& Geometry, const FVector2D& WindowToDesktop);
	static void Execute(const TArray<FString>& Arguments, UWorld* World, FOutputDevice& Output);
	/** The pixels a figure drew (alpha above zero): the box [left, top, right, bottom) and their count; false when
	 * none did. */
	static bool FindFigureContent(const TArray<FColor>& Pixels, int32 Width, int32 Height, int32 (&OutBox)[4],
		int32& OutCount);

private:
	static TSharedPtr<FJsonObject> Inspect(const UWidget& Surface, const IAcOriginalViewRetailWindow* Window,
		const FGeometry& Geometry);
	/** The examination figure a window surface draws in its viewport, read back for the snapshot. */
	static void AddViewportFigure(FJsonObject& Result, const UAcRetailWindowSurface& Surface);
};

#endif
