#pragma once

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/StringView.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectKey.h"
#include "UObject/WeakObjectPtrTemplates.h"

class AActor;
class UMaterial;
class UWorld;

/**
 * A world master's weather exemption (#2770): package metadata MattekarWeather=Exempt:<reason> on a lit
 * master that deliberately has no weather stage. Editor-only data; a cooked build reads nothing.
 */
namespace AcMaterialWeatherExemption
{
	inline const FName Key{TEXT("MattekarWeather")};

	/** Whether the weather rule governs Material at all: a lit opaque or masked surface master. Translucent,
	 *  unlit and non-surface materials take no weather stage, so neither a stage nor an exemption applies. */
	ACBRIDGE_API bool IsGoverned(const UMaterial& Material);

	/** The raw exemption value on Material's package, or empty. */
	ACBRIDGE_API FString Get(const UMaterial& Material);

	/** Whether Exemption is a claim about where the master's placements stand (Exempt:interior), as opposed to
	 *  one about the finish itself (emissive, liquid) or about faces its own model covers (sheltered: a soffit). */
	ACBRIDGE_API bool ClaimsInterior(FStringView Exemption);
}

/**
 * Issue #4596: the editor checks, on what it actually draws, the two ways a world finish ends up dry in rain.
 *
 * - A master exempt from weather as interior, worn by a placed object. A placed Setup or model
 *   can stand anywhere -- another static placement, or the same Setup spawned by the server -- so the claim
 *   holds only for an env cell's own room geometry. Placements are the actors the setup light service tags
 *   (UAcSetupLightService::IsPlacement), indoors or out.
 * - A gated exterior finish (the AuthoredExterior gate) on an outdoor placement whose slot no owner bound
 *   to the placement's weather, so its gate stays shut.
 *
 * Each master is logged once per kind, naming the placement. It fires only where someone visits. In a cooked
 * build it does nothing.
 */
class ACBRIDGE_API FAcWeatherExemptionAudit
{
public:
	/** Every SweepIntervalSeconds, list the world's placements, then check them a slice at a time
	 *  (SliceSeconds a tick): a replacement's parts and finishes arrive after the placement, and an owner
	 *  can swap a slot's finish later, so each pass checks every placement again. */
	void Tick(const UWorld& World, double NowSeconds);
	/** Whether Master has been logged as an interior-exempt finish on a placement this session. */
	bool HasReportedExemption(const UMaterial& Master) const;
	/** Whether Master has been logged as a gated finish left unbound on an outdoor placement. */
	bool HasReportedUnbound(const UMaterial& Master) const;

	static constexpr double SweepIntervalSeconds = 5.0;
	static constexpr double SliceSeconds = 0.0002;

private:
	struct FMasterFacts
	{
		bool bClaimsInterior = false;
		bool bExteriorGated = false;
	};

	void CheckActor(const AActor& Actor);
	const FMasterFacts& FactsOf(UMaterial& Master);

	/** A master's exemption and gate, read once. */
	TMap<FObjectKey, FMasterFacts> Facts;
	/** The placements this pass has still to check. */
	TArray<TWeakObjectPtr<const AActor>> Pending;
	TSet<FObjectKey> ReportedExemptions;
	TSet<FObjectKey> ReportedUnbound;
	double NextSweepSeconds = 0.0;
};
