#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "AcDomain.generated.h"

struct FAcFrameContextV2;
class UAcBridgeSubsystem;

/**
 * Base class for the bridge subsystem's feature domains (ADR 0010). Each domain is a
 * self-contained UObject registered on UAcBridgeSubsystem, owning its own members (state
 * maps, caches, spawned-actor registries) and its own tick body. Domains never get
 * independent engine ticks: the subsystem copies the active frame once and dispatches to
 * the registered domains in registration order -- the registration list IS the tick-order
 * contract, and it is also the dependency order (a domain may only depend on domains
 * registered BEFORE it; cache sibling pointers in Initialize, where registration order
 * guarantees they already exist). UHT-safe: never includes ac_bridge_protocol.h.
 */
UCLASS(Abstract)
class ACBRIDGE_API UAcDomain : public UObject
{
	GENERATED_BODY()
public:
	/** Called once at subsystem Initialize, in registration order (dependencies first). */
	virtual void Initialize(UAcBridgeSubsystem& Owner) {}
	/** Called at subsystem Deinitialize, in REVERSE registration order. */
	virtual void Deinitialize() {}
	// Called each subsystem tick while a valid frame exists -- INCLUDING the out-of-world
	// (char-select) and writer-stall ticks, where Ctx.bInWorld is false. A domain that only
	// makes sense in-world (anything anchored to mirrored actors) must guard on Ctx.bInWorld
	// first; channel-tracking domains (the overlay composite) deliberately do not.
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) {}
	// Writer lost / world teardown: each domain reaps its own actors.
	virtual void OnBridgeLost() {}
	/** True when this domain owns 3D world presentation (actors, meshes, textures, VFX, RTs)
	 *  that pauses and tears down during Status-only hibernation (#8437). Semantic, network,
	 *  UI, and teleport-ack domains keep returning false. */
	virtual bool IsWorldPresentationDomain() const { return false; }
	/** True when this domain draws the outdoor scene behind character select (#9476): while one is shown it ticks on the
	 *  scene's stand-in frame (Ctx.bCharacterScene) instead of the session's, and OnBridgeLost ends it. */
	virtual bool DrawsCharacterScene() const { return false; }
	/** Tear down 3D world actors and flush GPU caches for Status-only hibernation (#8437).
	 *  Default reaps actors via OnBridgeLost(); domains retaining GPU caches across OnBridgeLost
	 *  override this to release them too while keeping session configuration intact for resume. */
	virtual void OnWorldPresentationHibernated() { OnBridgeLost(); }
};
