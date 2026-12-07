#pragma once

#include "Components/ActorComponent.h"
#include "Containers/Array.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "UObject/Class.h"

class UPackage;

namespace AcWorldTeardown
{
	/** Package owning AcBridge UActorComponent subclasses (/Script/AcBridge). */
	const UPackage* GetPluginPackage();

	/**
	 * True while the world is being torn down (PIE end, map unload, engine exit).
	 * UWorld::CleanupWorld has already unregistered components and cleaned up levels,
	 * and the imminent GC collects every object in the world, so per-actor Destroy()
	 * calls from subsystem Deinitialize/OnBridgeLost are redundant (#7359).
	 * Live bridge-loss/reconnect leaves bIsTearingDown false.
	 */
	inline bool IsWorldTearingDown(const UWorld* World)
	{
		return World != nullptr && World->bIsTearingDown;
	}

	/**
	 * Destroys Actor during live teardown; when the world is already tearing down,
	 * skips UWorld::DestroyActor() (which does O(N) level-list removal and per-actor
	 * editor notifications across thousands of streamed actors) while still running
	 * DestroyComponent() on any AcBridge-owned components while World/Owner are live
	 * so custom OnComponentDestroyed() overrides never fire inside CollectGarbage().
	 */
	inline void DestroyActorUnlessTearingDown(AActor* Actor)
	{
		if (Actor == nullptr)
		{
			return;
		}
		if (!IsWorldTearingDown(Actor->GetWorld()))
		{
			Actor->Destroy();
			return;
		}
		const UPackage* PluginPackage = GetPluginPackage();
		TInlineComponentArray<UActorComponent*, 4> PluginComponents;
		for (UActorComponent* Component : Actor->GetComponents())
		{
			if (IsValid(Component) && !Component->IsBeingDestroyed() &&
				Component->GetClass()->GetPackage() == PluginPackage)
			{
				PluginComponents.Add(Component);
			}
		}
		for (UActorComponent* Component : PluginComponents)
		{
			if (IsValid(Component) && !Component->IsBeingDestroyed())
			{
				Component->DestroyComponent();
			}
		}
	}
}
