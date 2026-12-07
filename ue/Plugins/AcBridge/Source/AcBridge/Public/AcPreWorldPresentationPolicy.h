#pragma once

#include <cmath>
#include <stdint.h>

struct FAcPreWorldResponsiveSizeInput
{
	float PreferredWidth = 0.0f;
	float PreferredHeight = 0.0f;
	float MinimumWidth = 0.0f;
	float MinimumHeight = 0.0f;
	float ViewportWidth = 0.0f;
	float ViewportHeight = 0.0f;
	float Margin = 0.0f;
};

struct FAcPreWorldResponsiveSize
{
	float Width = 0.0f;
	float Height = 0.0f;
};

struct FAcPreWorldPreviewSize
{
	float Width = 0.0f;
	float Height = 0.0f;
};

inline float AcPreWorldClampResponsiveExtent(
	float Preferred, float Minimum, float Viewport, float Margin)
{
	const float SafeMargin = Margin > 0.0f ? Margin : 0.0f;
	const float Available =
		Viewport > SafeMargin * 2.0f
			? Viewport - SafeMargin * 2.0f : 1.0f;
	const float SafeMinimum =
		Minimum > 1.0f
			? (Minimum < Available ? Minimum : Available) : 1.0f;
	const float SafePreferred =
		Preferred > 0.0f ? Preferred : SafeMinimum;
	return SafePreferred < SafeMinimum
		? SafeMinimum
		: (SafePreferred > Available ? Available : SafePreferred);
}

inline FAcPreWorldResponsiveSize AcPreWorldResponsiveSize(
	const FAcPreWorldResponsiveSizeInput& Input)
{
	return {
		AcPreWorldClampResponsiveExtent(
			Input.PreferredWidth, Input.MinimumWidth,
			Input.ViewportWidth, Input.Margin),
		AcPreWorldClampResponsiveExtent(
			Input.PreferredHeight, Input.MinimumHeight,
			Input.ViewportHeight, Input.Margin)
	};
}

inline FAcPreWorldPreviewSize AcPreWorldPreviewSize(
	float FrameWidth, float FrameHeight)
{
	const float Width = FrameWidth < 760.0f
		? 220.0f
		: FrameWidth * 0.54f < 320.0f
			? 320.0f
			: FrameWidth * 0.54f > 720.0f
				? 720.0f : FrameWidth * 0.54f;
	const float AvailableHeight = FrameHeight - 90.0f;
	const float Height = AvailableHeight < 160.0f
		? 160.0f
		: AvailableHeight > 720.0f ? 720.0f : AvailableHeight;
	const float Edge = Width < Height ? Width : Height;
	return {Edge, Edge};
}

/**
 * A creator context picture's extent (the preview's edge, an illustration's height, the map's edge)
 * fitted to the context column's measured height, less what stands under it (the preview's controls).
 * An unmeasured column (a negative height) keeps the frame-derived extent; a measured one, however
 * short, fits it, never under 96 units.
 */
inline float AcPreWorldFitContextExtent(float Extent, float ColumnHeight, float Reserved)
{
	if (ColumnHeight < 0.0f)
	{
		return Extent;
	}
	const float Room = ColumnHeight - Reserved;
	const float Fitted = Extent < Room ? Extent : Room;
	return Fitted < 96.0f ? 96.0f : Fitted;
}

/**
 * The height the creator's art (a heritage or profession illustration, the town map) may take in a
 * context column of ColumnHeight shared with the lore page under it, which needs LoreNeed (its desired
 * height and the gap above it). The lore takes what it needs; the art gives way first, from three
 * quarters of the column down to MinArt, and only once the art is at that floor does the lore scroll.
 * An unmeasured column (a negative height) is returned as is, so the art keeps its frame-derived size;
 * unmeasured lore (a negative need) leaves the art its three quarters.
 */
inline float AcPreWorldSplitContextColumn(float ColumnHeight, float LoreNeed, float MinArt = 160.0f)
{
	if (ColumnHeight < 0.0f)
	{
		return ColumnHeight;
	}
	const float MaxArt = ColumnHeight * 0.75f;
	if (LoreNeed < 0.0f)
	{
		return MaxArt;
	}
	const float Floor = MinArt < MaxArt ? MinArt : MaxArt;
	const float Art = ColumnHeight - LoreNeed;
	return Art > MaxArt ? MaxArt : (Art < Floor ? Floor : Art);
}

inline float AcPreWorldClampPreviewDistance(float Distance)
{
	return Distance < 120.0f
		? 120.0f : Distance > 500.0f ? 500.0f : Distance;
}

/** The preview camera's field of view, in degrees (AcCharacterPreview::ConfigureCapture). */
#define AC_PREWORLD_PREVIEW_FOV_DEGREES 32.0f

/**
 * The preview's pan limit at a camera distance: the figure's half-height (90) plus half of what the
 * view shows above its centre there, so a far view pans as far as it looks and some of the figure
 * always stays in the frame.
 */
inline float AcPreWorldPreviewPanLimit(float Distance)
{
	const float HalfFov = AC_PREWORLD_PREVIEW_FOV_DEGREES * 0.5f * 3.14159265f / 180.0f;
	const float SafeDistance = Distance > 0.0f ? Distance : 0.0f;
	return 90.0f + 0.5f * SafeDistance * std::tan(HalfFov);
}

inline float AcPreWorldClampPreviewPan(float Offset, float Distance)
{
	const float Limit = AcPreWorldPreviewPanLimit(Distance);
	return Offset < -Limit
		? -Limit : Offset > Limit ? Limit : Offset;
}

/**
 * World units the view moves for one unit of pointer travel over a presented preview PresentedWidth
 * units wide, with the camera Distance from its target: the (horizontal) field of view spans
 * 2 * D * tan(FOV / 2) across it there, so a pan by this much per unit keeps the grabbed point under the
 * pointer. Zero for an unmeasured preview.
 */
inline float AcPreWorldPreviewPanPerUnit(float Distance, float PresentedWidth)
{
	if (PresentedWidth <= 1.0f || Distance <= 0.0f)
	{
		return 0.0f;
	}
	const float HalfFov = AC_PREWORLD_PREVIEW_FOV_DEGREES * 0.5f * 3.14159265f / 180.0f;
	return 2.0f * Distance * std::tan(HalfFov) / PresentedWidth;
}

/** Degrees the figure turns for one unit of pointer travel: a drag across the preview's width is a full turn. */
inline float AcPreWorldPreviewDegreesPerUnit(float PresentedWidth)
{
	return PresentedWidth > 1.0f ? 360.0f / PresentedWidth : 0.0f;
}

/** The camera distance after Notches of zoom (positive in): each notch is a tenth closer, within the clamp. */
inline float AcPreWorldZoomPreviewDistance(float Distance, float Notches)
{
	if (!std::isfinite(Notches))
	{
		return AcPreWorldClampPreviewDistance(Distance);
	}
	return AcPreWorldClampPreviewDistance(Distance * std::pow(0.9f, Notches));
}

/**
 * The preview's render-target edge for a preview presented PresentedPixels wide: the pixels it shows,
 * rounded up to a multiple of 64, never under 256 or over 1024; 512 while unmeasured.
 */
inline int AcPreWorldPreviewTargetEdge(float PresentedPixels)
{
	if (!(PresentedPixels > 0.0f))
	{
		return 512;
	}
	const int Rounded = (static_cast<int>(std::ceil(PresentedPixels)) + 63) / 64 * 64;
	return Rounded < 256 ? 256 : (Rounded > 1024 ? 1024 : Rounded);
}

inline float AcPreWorldNormalizePreviewYaw(float YawDegrees)
{
	if (!std::isfinite(YawDegrees))
	{
		return 0.0f;
	}
	const float Wrapped = std::fmod(YawDegrees, 360.0f);
	return Wrapped < 0.0f ? Wrapped + 360.0f : Wrapped;
}

/**
 * The creation flow follows the client's own page taxonomy, which retail publishes in
 * its character-generation progress bar: Heritage, Profession, Skills, Appearance,
 * Town, Summary.
 */
#define AC_PREWORLD_CREATION_PAGE_COUNT 6

inline int AcPreWorldCycleCreationPage(
	int CurrentPage, int Direction,
	int PageCount = AC_PREWORLD_CREATION_PAGE_COUNT)
{
	if (PageCount <= 0)
	{
		return 0;
	}
	const int Normalized =
		CurrentPage >= 0 && CurrentPage < PageCount
			? CurrentPage : 0;
	return Direction < 0
		? (Normalized + PageCount - 1) % PageCount
		: Direction > 0
			? (Normalized + 1) % PageCount
			: Normalized;
}

struct FAcPreWorldMapPlacement
{
	/** Marker top-left in presented map space. */
	float OffsetX = 0.0f;
	float OffsetY = 0.0f;
	/** Marker edge in presented map space. */
	float Size = 0.0f;
};

/**
 * Place one start-town marker over the presented map.
 *
 * The exporter records each marker's centre in map-image pixels, so presentation scales
 * that centre by the presented size and offsets by half the scaled marker. Markers are
 * clamped inside the map so a marker at the very edge stays fully visible and clickable.
 */
inline FAcPreWorldMapPlacement AcPreWorldMapMarkerPlacement(
	int MapWidth, int MapHeight, int MarkerX, int MarkerY, int MarkerSize,
	float PresentedWidth, float PresentedHeight)
{
	if (MapWidth <= 0 || MapHeight <= 0 ||
		PresentedWidth <= 0.0f || PresentedHeight <= 0.0f)
	{
		return {};
	}
	const float ScaleX = PresentedWidth / static_cast<float>(MapWidth);
	const float ScaleY = PresentedHeight / static_cast<float>(MapHeight);
	const float Scale = ScaleX < ScaleY ? ScaleX : ScaleY;
	const float Edge = MarkerSize > 0
		? static_cast<float>(MarkerSize) * Scale : 0.0f;
	const float ClampedEdge =
		Edge < 12.0f ? 12.0f : (Edge > PresentedWidth ? PresentedWidth : Edge);
	const float CentreX = static_cast<float>(MarkerX) * ScaleX;
	const float CentreY = static_cast<float>(MarkerY) * ScaleY;
	const float MaxX = PresentedWidth - ClampedEdge;
	const float MaxY = PresentedHeight - ClampedEdge;
	float OffsetX = CentreX - ClampedEdge * 0.5f;
	float OffsetY = CentreY - ClampedEdge * 0.5f;
	OffsetX = OffsetX < 0.0f ? 0.0f : (OffsetX > MaxX ? (MaxX > 0.0f ? MaxX : 0.0f) : OffsetX);
	OffsetY = OffsetY < 0.0f ? 0.0f : (OffsetY > MaxY ? (MaxY > 0.0f ? MaxY : 0.0f) : OffsetY);
	return {OffsetX, OffsetY, ClampedEdge};
}

/**
 * Square edge for the presented start-town map inside a context column of the given
 * size, leaving room for the town's lore beneath it.
 */
inline float AcPreWorldMapPresentedEdge(float ColumnWidth, float ColumnHeight)
{
	const float Available = ColumnHeight * 0.58f;
	const float Edge = ColumnWidth < Available ? ColumnWidth : Available;
	return Edge < 180.0f ? 180.0f : (Edge > 560.0f ? 560.0f : Edge);
}

inline bool AcPreWorldCanUseFocusedIdentityActions(
	uint64_t FocusedGid, uint64_t SelectedGid, bool OperationPending)
{
	return !OperationPending && FocusedGid != 0u &&
		FocusedGid == SelectedGid;
}

inline bool AcPreWorldShouldResubmitRosterSelection(
	uint64_t FocusedGid, uint64_t SelectedGid)
{
	return FocusedGid != 0u && FocusedGid != SelectedGid;
}

/** What the creator's context column shows above its lore. */
enum class EAcPreWorldContextPicture : uint8_t
{
	Preview,
	Illustration,
	Map,
};

/**
 * The creator's context picture: the map on the town page once its texture is ready; the client's
 * illustration where the page's choice has one, once its texture is ready -- or, while it is still
 * loading, the illustration already showing (the previous choice's), so flipping through choices never
 * flashes the 3D preview as a loading fallback (a load that has failed falls back to the preview);
 * otherwise the 3D preview, the intended view on every other page.
 */
inline EAcPreWorldContextPicture AcPreWorldChooseContextPicture(bool bTownPage, bool bMapReady,
	bool bChoiceHasIllustration, bool bIllustrationReady, bool bIllustrationLoading, bool bIllustrationShowing)
{
	if (bTownPage && bMapReady)
	{
		return EAcPreWorldContextPicture::Map;
	}
	if (bChoiceHasIllustration && (bIllustrationReady || (bIllustrationLoading && bIllustrationShowing)))
	{
		return EAcPreWorldContextPicture::Illustration;
	}
	return EAcPreWorldContextPicture::Preview;
}

inline bool AcPreWorldShouldRestoreRememberedRosterFocus(
	uint64_t RememberedGid, bool HadFocusedDescendant)
{
	return RememberedGid != 0u && !HadFocusedDescendant;
}

inline uint64_t AcPreWorldResolveRosterFocusGidForRefresh(
	uint64_t RememberedGid, uint64_t PlannedFocusGid,
	bool HadFocusedDescendant)
{
	return PlannedFocusGid != 0u &&
		(!HadFocusedDescendant || RememberedGid == 0u)
		? PlannedFocusGid : RememberedGid;
}

inline bool AcPreWorldShouldFocusEmptyRosterAction(
	bool HasRosterFocusTarget, bool RosterHadFocus,
	bool HadFocusedDescendant)
{
	return !HasRosterFocusTarget &&
		(RosterHadFocus || !HadFocusedDescendant);
}
