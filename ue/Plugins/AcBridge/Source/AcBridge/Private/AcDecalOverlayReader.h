#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Math/IntRect.h"

struct FAcOverlayFrame;
namespace AcDecal { struct FOverlayHeader; struct FOverlayUiEdit; struct FOverlayUiElements; struct FPostedKey; }

enum class EAcDecalOverlayRead : uint8
{
	Unchanged,
	Updated,   // OutDirty bounds the pixels that changed
	Withdrawn, // the producer withdrew its frame or is gone; hide the overlay
};

/**
 * Reads the native session's Decal overlay section (ac_decal_overlay.h) on the game thread and
 * writes the size the presentation wants. Only a live producer's frames count: a sidecar that
 * exited or restarted never leaves a stale overlay on screen.
 */
class FAcDecalOverlayReader final
{
public:
	FAcDecalOverlayReader() = default;
	FAcDecalOverlayReader(const FAcDecalOverlayReader&) = delete;
	FAcDecalOverlayReader& operator=(const FAcDecalOverlayReader&) = delete;
	~FAcDecalOverlayReader();

	bool Open(const FString& InEndpoint);
	/** Maps a section by its full name. Open uses it; tests name their own section. */
	bool OpenSection(const FString& SectionName);
	void Close();
	bool IsOpen() const { return Header != nullptr; }
	const FString& GetEndpoint() const { return Endpoint; }

	/** Seeds the session's size request before its sidecar creates a device. */
	static void PrimeRequestedSize(const FString& Endpoint, uint32 Width, uint32 Height);
	void SetRequestedSize(uint32 Width, uint32 Height);
	/** Publish viewport-pixel boxes in the coordinate space of the requested sidecar viewport. */
	void PublishUiGeometry(AcDecal::FOverlayUiElements Elements, FIntPoint ViewportSize);
	/** Copies what changed since the last read into Out, which keeps the whole frame. */
	EAcDecalOverlayRead Read(FAcOverlayFrame& Out, FIntRect& OutDirty);
	/** The live producer's input window, else 0. */
	uint64 GetInputWindow();
	/** The live producer's process, else 0: the input window must belong to it. */
	uint32 GetProducerProcessId();
	/** Ordered plugin-origin key transitions, independent of image updates. Reset releases prior holds. */
	void ReadKeys(TArray<AcDecal::FPostedKey>& OutKeys, bool& bOutReset);
	/** Takes this producer's queued Original View layout edits in order. */
	void ReadUiEdits(TArray<AcDecal::FOverlayUiEdit>& OutEdits);

private:
	bool IsProducerAlive();
	EAcDecalOverlayRead Withdraw(FAcOverlayFrame& Out);

	FString Endpoint;
	void* Mapping = nullptr;
	AcDecal::FOverlayHeader* Header = nullptr;
	const uint8* Pixels = nullptr;
	uint32 LastSequence = 0;
	uint32 LastGeneration = 0;
	uint32 KeyGeneration = 0;
	uint32 KeyCursor = 0;
	uint32 CheckedProcessId = 0;
	uint64 CheckedCreationTime = 0;
	double NextLivenessCheck = 0.0;
	bool bProducerAlive = false;
	bool bPresent = false;
};
