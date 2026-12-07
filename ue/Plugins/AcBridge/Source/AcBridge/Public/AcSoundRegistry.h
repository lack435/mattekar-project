#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "AcSoundRegistry.generated.h"

class USoundWave;

/**
 * ADR 0025 P3 -- the DID -> USoundWave lookup for Mattekar audio. GENERATED (never hand-edited)
 * from the P1 `sound_assets.json` manifest by the AcBridgeCommandlets audio-bus generator: each
 * client Wave DID (e.g. 0x0A0003AC) maps to a SOFT reference of the imported wave at its
 * deterministic `/Game/AcAssets/Sounds/{DIDhex}` path.
 *
 * The refs are soft on purpose: the imported waves are a gitignored, per-machine, DAT-derived cook
 * The soft paths remain catalog metadata for authored providers and readiness accounting. Classic
 * playback is supplied by the cookless runtime wave store; a missing/not-yet-resident
 * wave drops one voice and is counted -- it never blocks a frame or a mode transition (ADR
 * "Asset resolution failures are silent to the player and loud in the log"). The registry asset
 * itself is a committed, deterministic-content data asset under /Game/Mattekar/Audio.
 */
UCLASS(BlueprintType)
class ACBRIDGE_API UAcSoundRegistry : public UDataAsset
{
	GENERATED_BODY()
public:
	/**
	 * Key = the client Wave DID (a 0x0A...... id; always well within positive int32 range, so a
	 * signed key is exact). Value = the imported USoundWave, soft. Populated only by the generator.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ac Audio")
	TMap<int32, TSoftObjectPtr<USoundWave>> Waves;
};
