#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"

namespace AcDecal { struct FMarkersSection; struct FWorldMarker; }

/**
 * Reads the native session's Decal markers section (ac_decal_markers.h, #5544) on the game thread:
 * the world markers the sidecar's plugins made through D3DService, as AcMarker records for the marker
 * mirror. Only a live producer's markers count, so a sidecar that exited or restarted never leaves
 * stale marks in the world.
 */
class FAcDecalMarkersReader final
{
public:
	FAcDecalMarkersReader() = default;
	FAcDecalMarkersReader(const FAcDecalMarkersReader&) = delete;
	FAcDecalMarkersReader& operator=(const FAcDecalMarkersReader&) = delete;
	~FAcDecalMarkersReader();

	bool Open(const FString& InEndpoint);
	/** Maps a section by its full name. Open uses it; tests name their own section. */
	bool OpenSection(const FString& SectionName);
	void Close();
	bool IsOpen() const { return Section != nullptr; }
	const FString& GetEndpoint() const { return Endpoint; }

	/** True when the live set changed since the last read; Out then holds it (empty once the producer
	 *  withdrew its markers or is gone). Records with a non-finite position or scale are dropped. */
	bool Read(TArray<AcDecal::FWorldMarker>& Out);

private:
	bool IsProducerAlive();

	FString Endpoint;
	void* Mapping = nullptr;
	AcDecal::FMarkersSection* Section = nullptr;
	uint32 LastSequence = 0;
	uint32 LastGeneration = 0;
	uint32 CheckedProcessId = 0;
	uint64 CheckedCreationTime = 0;
	double NextLivenessCheck = 0.0;
	bool bProducerAlive = false;
	bool bHaveSet = false;
};
