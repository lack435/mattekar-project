#include "AcPreWorldPresentationPolicy.h"

#include <assert.h>

int main()
{
	const FAcPreWorldResponsiveSize Full =
		AcPreWorldResponsiveSize(
			{760.0f, 640.0f, 480.0f, 320.0f, 1920.0f, 1080.0f, 16.0f});
	assert(Full.Width == 760.0f);
	assert(Full.Height == 640.0f);

	const FAcPreWorldResponsiveSize Small =
		AcPreWorldResponsiveSize(
			{760.0f, 640.0f, 480.0f, 320.0f, 640.0f, 360.0f, 16.0f});
	assert(Small.Width == 608.0f);
	assert(Small.Height == 328.0f);

	const FAcPreWorldResponsiveSize Tiny =
		AcPreWorldResponsiveSize(
			{760.0f, 640.0f, 480.0f, 320.0f, 24.0f, 18.0f, 16.0f});
	assert(Tiny.Width == 1.0f);
	assert(Tiny.Height == 1.0f);

	const FAcPreWorldPreviewSize FullPreview =
		AcPreWorldPreviewSize(1120.0f, 700.0f);
	assert(std::fabs(FullPreview.Width - 604.8f) < 0.01f);
	assert(std::fabs(FullPreview.Height - 604.8f) < 0.01f);
	const FAcPreWorldPreviewSize SmallPreview =
		AcPreWorldPreviewSize(608.0f, 328.0f);
	assert(SmallPreview.Width == 220.0f);
	assert(SmallPreview.Height == 220.0f);
	// A context picture fits the column the creator measured, less what stands under it; an unmeasured
	// column (negative) keeps the frame's extent, and nothing goes under 96 units, even with no room left.
	assert(AcPreWorldFitContextExtent(720.0f, -1.0f, 45.0f) == 720.0f);
	assert(AcPreWorldFitContextExtent(720.0f, 0.0f, 45.0f) == 96.0f);
	assert(AcPreWorldFitContextExtent(720.0f, 900.0f, 45.0f) == 720.0f);
	assert(AcPreWorldFitContextExtent(470.0f, 300.0f, 65.0f) == 235.0f);
	assert(AcPreWorldFitContextExtent(470.0f, 120.0f, 65.0f) == 96.0f);
	assert(AcPreWorldClampPreviewDistance(100.0f) == 120.0f);
	assert(AcPreWorldClampPreviewDistance(300.0f) == 300.0f);
	assert(AcPreWorldClampPreviewDistance(600.0f) == 500.0f);
	// The lore under the creator's art takes what it needs: a short passage leaves the art its three
	// quarters, a longer one shrinks the art to the rest of the column, and past the art's floor (160) the
	// lore scrolls instead. An unmeasured column keeps the frame's extent; unmeasured lore, three quarters.
	assert(AcPreWorldSplitContextColumn(800.0f, 120.0f) == 600.0f);
	assert(AcPreWorldSplitContextColumn(800.0f, 300.0f) == 500.0f);
	assert(AcPreWorldSplitContextColumn(800.0f, 700.0f) == 160.0f);
	assert(AcPreWorldSplitContextColumn(800.0f, 700.0f, 250.0f) == 250.0f);
	assert(AcPreWorldSplitContextColumn(160.0f, 700.0f) == 120.0f);
	assert(AcPreWorldSplitContextColumn(-1.0f, 300.0f) == -1.0f);
	assert(AcPreWorldSplitContextColumn(800.0f, -1.0f) == 600.0f);
	// Pan per unit: at the default 235 cm with a 32 degree view, a 500-unit preview spans 2 * 235 *
	// tan(16) = 134.77 cm, so one unit of pointer travel is 0.2695 cm; twice the distance, twice as far.
	assert(std::fabs(AcPreWorldPreviewPanPerUnit(235.0f, 500.0f) - 0.26954f) < 0.0005f);
	assert(std::fabs(AcPreWorldPreviewPanPerUnit(470.0f, 500.0f) - 0.53908f) < 0.0005f);
	assert(AcPreWorldPreviewPanPerUnit(235.0f, 0.0f) == 0.0f);
	// A drag across the preview's width is a full turn.
	assert(AcPreWorldPreviewDegreesPerUnit(480.0f) == 0.75f);
	assert(AcPreWorldPreviewDegreesPerUnit(0.0f) == 0.0f);
	// Zoom is multiplicative: each notch in is a tenth closer, out a tenth farther, within 120-500.
	assert(std::fabs(AcPreWorldZoomPreviewDistance(235.0f, 1.0f) - 211.5f) < 0.01f);
	assert(std::fabs(AcPreWorldZoomPreviewDistance(235.0f, -1.0f) - 261.11f) < 0.01f);
	assert(std::fabs(AcPreWorldZoomPreviewDistance(200.0f, 2.0f) - 162.0f) < 0.01f);
	assert(AcPreWorldZoomPreviewDistance(130.0f, 5.0f) == 120.0f);
	assert(AcPreWorldZoomPreviewDistance(480.0f, -3.0f) == 500.0f);
	// The pan limit grows with the distance: the figure's half-height plus half the view's half-height.
	assert(std::fabs(AcPreWorldPreviewPanLimit(235.0f) - 123.69f) < 0.01f);
	assert(AcPreWorldClampPreviewPan(-200.0f, 235.0f) == -AcPreWorldPreviewPanLimit(235.0f));
	assert(AcPreWorldClampPreviewPan(25.0f, 235.0f) == 25.0f);
	assert(AcPreWorldClampPreviewPan(200.0f, 500.0f) == AcPreWorldPreviewPanLimit(500.0f));
	assert(AcPreWorldPreviewPanLimit(500.0f) > AcPreWorldPreviewPanLimit(120.0f));
	// The render target follows the presented pixels, in 64s, between 256 and 1024; 512 unmeasured.
	assert(AcPreWorldPreviewTargetEdge(0.0f) == 512);
	assert(AcPreWorldPreviewTargetEdge(600.0f) == 640);
	assert(AcPreWorldPreviewTargetEdge(100.0f) == 256);
	assert(AcPreWorldPreviewTargetEdge(1400.0f) == 1024);
	assert(AcPreWorldNormalizePreviewYaw(-15.0f) == 345.0f);
	assert(AcPreWorldNormalizePreviewYaw(375.0f) == 15.0f);

	// The creation flow carries the client's own six pages: Heritage, Profession,
	// Skills, Appearance, Town, Summary.
	assert(AC_PREWORLD_CREATION_PAGE_COUNT == 6);
	assert(AcPreWorldCycleCreationPage(0, -1) == 5);
	assert(AcPreWorldCycleCreationPage(5, 1) == 0);
	assert(AcPreWorldCycleCreationPage(4, 1) == 5);
	assert(AcPreWorldCycleCreationPage(2, 1) == 3);
	assert(AcPreWorldCycleCreationPage(2, -1) == 1);
	assert(AcPreWorldCycleCreationPage(2, 0) == 2);
	assert(AcPreWorldCycleCreationPage(99, 1) == 1);
	assert(AcPreWorldCycleCreationPage(2, 1, 0) == 0);

	// Start-town markers scale from the exporter's map-image pixels into whatever
	// size the map is presented at, and stay fully inside it.
	const FAcPreWorldMapPlacement Centre =
		AcPreWorldMapMarkerPlacement(471, 471, 236, 236, 38, 471.0f, 471.0f);
	assert(std::fabs(Centre.Size - 38.0f) < 0.01f);
	assert(std::fabs(Centre.OffsetX - 217.0f) < 0.01f);
	assert(std::fabs(Centre.OffsetY - 217.0f) < 0.01f);

	// Holtburg at half scale: centre halves, marker halves with it.
	const FAcPreWorldMapPlacement Half =
		AcPreWorldMapMarkerPlacement(471, 471, 312, 139, 38, 235.5f, 235.5f);
	assert(std::fabs(Half.Size - 19.0f) < 0.01f);
	assert(std::fabs(Half.OffsetX - (156.0f - 9.5f)) < 0.01f);
	assert(std::fabs(Half.OffsetY - (69.5f - 9.5f)) < 0.01f);

	// A marker on the very edge is pulled inside so all of it stays clickable.
	const FAcPreWorldMapPlacement TopLeft =
		AcPreWorldMapMarkerPlacement(471, 471, 0, 0, 38, 471.0f, 471.0f);
	assert(TopLeft.OffsetX == 0.0f && TopLeft.OffsetY == 0.0f);
	const FAcPreWorldMapPlacement BottomRight =
		AcPreWorldMapMarkerPlacement(471, 471, 471, 471, 38, 471.0f, 471.0f);
	assert(std::fabs(BottomRight.OffsetX - (471.0f - 38.0f)) < 0.01f);
	assert(std::fabs(BottomRight.OffsetY - (471.0f - 38.0f)) < 0.01f);

	// Markers never shrink below a usable target, and a degenerate map places nothing.
	const FAcPreWorldMapPlacement Tiny2 =
		AcPreWorldMapMarkerPlacement(471, 471, 236, 236, 38, 40.0f, 40.0f);
	assert(Tiny2.Size == 12.0f);
	const FAcPreWorldMapPlacement Degenerate =
		AcPreWorldMapMarkerPlacement(0, 0, 10, 10, 38, 400.0f, 400.0f);
	assert(Degenerate.Size == 0.0f);
	assert(Degenerate.OffsetX == 0.0f && Degenerate.OffsetY == 0.0f);
	const FAcPreWorldMapPlacement NoColumn =
		AcPreWorldMapMarkerPlacement(471, 471, 236, 236, 38, 0.0f, 0.0f);
	assert(NoColumn.Size == 0.0f);

	// The presented map is square, bounded, and leaves room for the town's lore.
	assert(std::fabs(AcPreWorldMapPresentedEdge(604.8f, 700.0f) - 406.0f) < 0.01f);
	assert(std::fabs(
		AcPreWorldMapPresentedEdge(220.0f, 328.0f) - 190.24f) < 0.01f);
	assert(AcPreWorldMapPresentedEdge(120.0f, 200.0f) == 180.0f);
	assert(AcPreWorldMapPresentedEdge(900.0f, 1600.0f) == 560.0f);

	assert(AcPreWorldCanUseFocusedIdentityActions(
		0x50000001u, 0x50000001u, false));
	assert(!AcPreWorldCanUseFocusedIdentityActions(
		0x50000001u, 0x50000002u, false));
	assert(!AcPreWorldCanUseFocusedIdentityActions(
		0x50000001u, 0x50000001u, true));
	assert(!AcPreWorldCanUseFocusedIdentityActions(0u, 0u, false));

	assert(AcPreWorldShouldResubmitRosterSelection(
		0x50000001u, 0x50000002u));
	assert(!AcPreWorldShouldResubmitRosterSelection(
		0x50000001u, 0x50000001u));
	assert(!AcPreWorldShouldResubmitRosterSelection(
		0u, 0x50000001u));

	assert(AcPreWorldShouldRestoreRememberedRosterFocus(
		0x50000001u, false));
	assert(!AcPreWorldShouldRestoreRememberedRosterFocus(
		0x50000001u, true));
	assert(!AcPreWorldShouldRestoreRememberedRosterFocus(0u, false));

	assert(AcPreWorldResolveRosterFocusGidForRefresh(
		0u, 0x50000001u, false) == 0x50000001u);
	assert(AcPreWorldResolveRosterFocusGidForRefresh(
		0x50000002u, 0x50000001u, false) == 0x50000001u);
	assert(AcPreWorldResolveRosterFocusGidForRefresh(
		0x50000002u, 0x50000001u, true) == 0x50000002u);
	assert(AcPreWorldResolveRosterFocusGidForRefresh(
		0u, 0x50000001u, true) == 0x50000001u);
	assert(AcPreWorldResolveRosterFocusGidForRefresh(
		0x50000002u, 0u, false) == 0x50000002u);

	assert(AcPreWorldShouldFocusEmptyRosterAction(
		false, false, false));
	assert(AcPreWorldShouldFocusEmptyRosterAction(
		false, true, true));
	assert(!AcPreWorldShouldFocusEmptyRosterAction(
		true, true, false));
	assert(!AcPreWorldShouldFocusEmptyRosterAction(
		false, false, true));

	// #2163 review 16: a choice whose illustration is still loading keeps the one showing, never the
	// 3D preview as a loading fallback; the preview stays the view where no illustration is meant.
	assert(AcPreWorldChooseContextPicture(false, false, true, true, false, false) ==
		EAcPreWorldContextPicture::Illustration);
	assert(AcPreWorldChooseContextPicture(false, false, true, false, true, true) ==
		EAcPreWorldContextPicture::Illustration);
	// A failed load (no longer loading) does not keep the previous choice's art.
	assert(AcPreWorldChooseContextPicture(false, false, true, false, false, true) ==
		EAcPreWorldContextPicture::Preview);
	assert(AcPreWorldChooseContextPicture(false, false, true, false, true, false) ==
		EAcPreWorldContextPicture::Preview);
	assert(AcPreWorldChooseContextPicture(false, false, false, false, false, true) ==
		EAcPreWorldContextPicture::Preview);
	assert(AcPreWorldChooseContextPicture(true, true, false, false, false, true) ==
		EAcPreWorldContextPicture::Map);
	assert(AcPreWorldChooseContextPicture(true, false, false, false, false, false) ==
		EAcPreWorldContextPicture::Preview);
	return 0;
}
