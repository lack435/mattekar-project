#pragma once

#include "AcOriginalViewRaster.h"

namespace AcOriginalView
{
	inline constexpr TCHAR LandscapeTextureDetailPreference[] = TEXT("Render.LandscapeTextureDetail");
	inline constexpr TCHAR EnvironmentTextureDetailPreference[] = TEXT("Render.EnvironmentTextureDetail");
	inline constexpr TCHAR TextureFilteringPreference[] = TEXT("Render.TextureFiltering");
	inline constexpr TCHAR BuildingDetailTexturesPreference[] = TEXT("Render.BuildingDetailTextures");
	inline constexpr TCHAR MultiPassAlphaPreference[] = TEXT("Render.MultiPassAlpha");

	// Detail values use the renderer's order: Very High is 0, Very Low is 4.
	struct FTexturePreferences
	{
		int32 LandscapeDetail = 2;
		int32 EnvironmentDetail = 1;
		ETextureFiltering Filtering = ETextureFiltering::Trilinear;
		bool bBuildingDetail = true;
		bool bMultiPassAlpha = false;
	};
}
