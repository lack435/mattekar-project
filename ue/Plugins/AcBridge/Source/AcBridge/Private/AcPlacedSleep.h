#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "AcPlacedSleep.generated.h"

class UActorComponent;
class UMeshComponent;

/**
 * A placed component whose tick only makes the scene match state that rarely changes (#9328). Once a tick finds
 * nothing to do it sleeps: its tick is off, and UAcPlacedSleepSubsystem compares its signature at the interval it
 * ticked at, so a change arrives as soon as it did before. A component that animates, follows a flickering light or
 * waits on a load does not offer to sleep, and ticks as ever.
 */
class FAcPlacedSleeper
{
public:
	/** Everything the component's tick reads that can change without a call to it. The rendition choices and the
	 *  surface tier are left out: the subsystem adds those for every sleeper. Called often, and from
	 *  worker threads while the game thread waits: keep it cheap, and only read. */
	virtual uint32 GetSleepSignature() const = 0;

protected:
	~FAcPlacedSleeper() = default;
	/** Call at the end of a tick. bIdle: this tick had nothing left to finish or animate. Sleeps once two such ticks in
	 *  a row saw the same signature. */
	void SleepWhenIdle(UActorComponent& Component, bool bIdle);
	/** For a component that stays awake to follow its light: call Remember at the end of a full tick with whether it left
	 *  nothing to finish; while IsUnchanged, a tick needs only the part that follows the light. */
	void Remember(const UActorComponent& Component, bool bIdle);
	bool IsUnchanged(const UActorComponent& Component) const;

private:
	static UAcPlacedSleepSubsystem* FindSubsystem(const UActorComponent& Component);
	friend class UAcPlacedSleepSubsystem;
	friend class FAcPlacedSleepTestClock;
	double RefreshSeconds = 0.0;
	uint32 LastSignature = 0;
	uint32 LastSettings = 0;
	/** Counts the sleeps, so an entry of an earlier one is told from the current one's. */
	uint32 SleepSerial = 0;
	bool bWasIdle = false;
};

/** Watches a world's sleeping placed components and wakes each whose state changed. */
UCLASS()
class UAcPlacedSleepSubsystem final : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	void Tick(float DeltaTime) override;
	TStatId GetStatId() const override;
	/** One value for every setting a placed component follows (rendition choices, surface tier), once a frame. */
	uint32 GetSettings();
	void Sleep(UActorComponent& Component, FAcPlacedSleeper& Sleeper);

protected:
	bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	struct FEntry
	{
		double NextCheckSeconds = 0.0;
		double RefreshSeconds = 0.0;
		TWeakObjectPtr<UActorComponent> Component;
		FAcPlacedSleeper* Sleeper = nullptr;
		uint32 Serial = 0;
		float IntervalSeconds = 0.0f;
	};
	/** Wake also drops the entry of a component that is gone or already awake. */
	enum class ECheck : uint8 { Sleep, Wake };
	/** Runs on worker threads. */
	static ECheck Check(FEntry& Entry, double Now, uint32 Current);
	uint32 ReadSettings();
	friend class FAcPlacedSleepTestClock;

	TArray<FEntry> Entries;
	TArray<ECheck> Checks;
	TWeakObjectPtr<const class UAcAssetLibrary> Assets;
	TWeakObjectPtr<const class UAcCharacterPresentationDomain> Characters;
	uint64 SettingsFrame = MAX_uint64;
	uint32 Settings = 0;
};

namespace AcPlacedSleep
{
	/** What a placed component reads of the mesh it presents: its mesh, whether it draws, where it stands, its custom
	 *  primitive data, and how many components its owner has (a light, emitter or overlay that came or went). */
	uint32 HashSource(const UMeshComponent& Source);
	uint32 Combine(uint32 Hash, const void* Pointer);
	uint32 Combine(uint32 Hash, uint32 Value);
}
