#pragma once

#include "AcWeatherExemptionAudit.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "AcWorldMaterialWeather.generated.h"

class UMaterial;
class UMaterialExpression;
struct FExpressionInput;

/**
 * Issue #2770: every lit opaque or masked world master under /Game/Mattekar/Rendition or
 * /Game/Mattekar/RuntimeContent either composes the object weather stage behind its surface tier
 * gates, or carries a declared exemption on the asset itself (MattekarWeather=Exempt:<reason>).
 * One rule, shared by the save-time validator, PromoteHoltburgMaterial and the content sweep.
 */
namespace AcWorldMaterialWeather
{
	/** Package metadata key of the exemption; its value is "Exempt:<reason>" (lowercase, digits, '-'). */
	inline const FName ExemptionKey = AcMaterialWeatherExemption::Key;

	/** Who reads each expression in a material graph: a shading root (Owner null) or another
	 *  expression's input. Built once per question; rebuild it after editing the graph. */
	class FConsumers
	{
	public:
		struct FLink
		{
			UMaterialExpression* Owner = nullptr;
			FExpressionInput* Input = nullptr;
		};

		explicit FConsumers(UMaterial& Material);
		TArray<FLink> Find(const UMaterialExpression& Source) const;
		/** Whether Source reaches a shading root through any chain of expressions. */
		bool ReachesRoot(const UMaterialExpression& Source) const;
		/** Whether Source reaches a shading root along a path that never enters a
		 *  SurfaceTierEnabled gate through its enabled pin, so the tier cannot switch it off. */
		bool ReachesRootUngated(const UMaterialExpression& Source) const;

	private:
		TMultiMap<const UMaterialExpression*, FLink> Links;
	};

	/** A world master the rule governs: a lit opaque/masked surface material under a content root. */
	bool IsInScope(const UMaterial& Material, FStringView PackagePath);
	/** Whether the graph holds a weather stage at all: the SurfaceResponseStrength parameter that
	 *  compose_wet_only and ComposeVegetationWeather add, or a call to MF_AcSurfaceWeather. */
	bool HasWeatherStage(UMaterial& Material);
	/** Both SurfaceTierEnabled and SurfaceTierHigh static switches are present. */
	bool HasTierGates(const UMaterial& Material);
	/** The raw exemption value on the material's package, or empty. */
	FString GetExemption(const UMaterial& Material);
	bool IsValidExemptionReason(FStringView Reason);
	/** Empty when the material satisfies the rule (or is out of scope); otherwise why it does not. */
	FString Check(UMaterial& Material, FStringView PackagePath);
}

/** Python surface of the rule for the art importers (ue/Tools/material_weather_intent.py). */
UCLASS()
class UAcWorldMaterialWeatherLibrary final : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** Declare that Material deliberately has no weather stage. Reason: lowercase words joined by
	 *  '-' (interior, sheltered, emissive, glass, ...). Returns false and changes nothing otherwise. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Weather")
	static bool SetWeatherExemption(UMaterial* Material, const FString& Reason);

	/** Remove a declared exemption, e.g. once the material composes the weather stage. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Weather")
	static bool ClearWeatherExemption(UMaterial* Material);

	UFUNCTION(BlueprintCallable, Category = "Mattekar|Weather")
	static FString GetWeatherExemption(UMaterial* Material);

	/** Empty when Material, saved at AssetPath, satisfies the world-material weather rule. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Weather")
	static FString CheckWorldMaterialWeather(UMaterial* Material, const FString& AssetPath);
};
