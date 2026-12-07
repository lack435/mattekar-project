#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"
#include "AcSurfaceMaterialGeneratorLibrary.generated.h"

/** Editor-only helpers for material roots that Unreal Python intentionally hides. */
UCLASS()
class ACBRIDGECOMMANDLETS_API UAcSurfaceMaterialGeneratorLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** Add coverage-aware vegetation wetness while preserving dry shading and motion. bTree selects
	 *  the bark/leaf film; otherwise bGrassFoliage selects the softer foliage lobe (M_BiomeFoliage)
	 *  over the glossy one biome stones and bark keep. */
	UFUNCTION(BlueprintCallable, CallInEditor, Category = "Mattekar|Weather")
	static bool ComposeVegetationWeather(class UMaterial* Material, bool bTree = false,
		bool bGrassFoliage = false);

	/** Add the SurfaceTierEnabled/SurfaceTierHigh gates to an already composed vegetation master,
	 *  leaving its weather code alone. ComposeVegetationWeather adds them itself. */
	UFUNCTION(BlueprintCallable, CallInEditor, Category = "Mattekar|Weather")
	static bool AddVegetationTierGates(class UMaterial* Material);

	/** Compose a biome dressing master's weather (#2770): its dry specular becomes an expression,
	 *  the coverage-aware vegetation film wets it, and a stale exemption is cleared. */
	static bool ComposeDressingWeather(class UMaterial& Material, float DrySpecular);

	/** Delete every expression of the material, so an in-place rebuild starts from an empty graph.
	 *  UMaterialEditingLibrary::DeleteAllMaterialExpressions skips about every other node (#3634). */
	static void ClearExpressions(class UMaterial& Material);

	/** Rebuild the biome dressing stone, tundra stone and bark masters alone; the kit's meshes and
	 *  profiles are untouched. Run their tier MICs afterwards (authored_surface_tiers). */
	UFUNCTION(BlueprintCallable, CallInEditor, Category = "Mattekar|Weather")
	static bool BuildBiomeDressingMaterials();

	/** Connect the hidden MP_Displacement root and configure Nanite's physical range. */
	UFUNCTION(BlueprintCallable, CallInEditor, Category = "Mattekar|Weather")
	static bool ConnectSnowDisplacement(class UMaterial* Material,
		class UMaterialExpression* Expression, float MagnitudeCm = 30.0f);

	/** Whether the instance itself overrides the static switch with exactly this value (an inherited
	 *  parent default does not count). Python reads only the effective value. */
	UFUNCTION(BlueprintCallable, CallInEditor, Category = "Mattekar|Weather")
	static bool IsStaticSwitchOverriddenTo(const class UMaterialInstanceConstant* Instance,
		FName ParameterName, bool bValue);

	/** Rebuild the instance's static permutation from its parent's current graph without dirtying a
	 *  clean package. UpdateMaterialInstance always marks it dirty, so an unchanged tier MIC would be
	 *  re-saved (thumbnail re-rendered) by the next save of dirty packages (#2776). */
	UFUNCTION(BlueprintCallable, CallInEditor, Category = "Mattekar|Weather")
	static void RefreshMaterialInstanceInMemory(class UMaterialInstanceConstant* Instance);
};
