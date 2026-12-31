#pragma once

#include "CoreMinimal.h"
#include "Containers/StaticArray.h"
#include "HAL/CriticalSection.h"
#include "HAL/PlatformFile.h"

enum class EAcRuntimeContentKind : uint16
{
	Texture2D = 1,
	StaticMesh = 2,
	SkeletalMesh = 3,
	Animation = 4,
	MaterialBinding = 5,
	Sound = 6,
	Skeleton = 7,
	EffectDescriptor = 8,
	/** Per-pixel palette index buffer for a palette-indexed surface texture (A2b-2b runtime
	 *  composition): lets the runtime recolor a rig section to a live composed palette. */
	PaletteIndex = 9,
	/** Full default-palette ARGB ramp for a base Palette DID (0x04......). Lets the runtime rebuild a
	 *  texture-override's clipmap / inverted-alpha alpha from its PaletteIndex buffer -- the override's
	 *  flat ACTX carries neither, its new_tex being a bare 0x05 with no Surface. Keyed by paletteId. */
	DefaultPalette = 10,
	/** Explicit negative record. The ACUR payload names the attempted kind and a bounded reason,
	 *  distinguishing an intentionally unsupported source from an incomplete corpus. */
	Unsupported = 11,
	/** A Setup's part table (each part's GfxObj, DefaultScale and canonical frame) in the ACRG layout, in
	 *  the bound-mesh corpus (#4467). A static Setup's merged mesh keeps no part identity; this lets the
	 *  runtime draw it part by part. Keyed (SetupParts, setupId, 0). */
	SetupParts = 12,
	/** Original View developer bake: sort centre and ordered GfxObj degrade bands. */
	OriginalViewDegrade = 13,
	/** Original View entity bake: first-band surface IDs in retail slot order. */
	OriginalViewEntitySurfaces = 14,
	/** Original View entity bake: drawing-BSP root sphere as four AC-metre floats. */
	OriginalViewEntitySphere = 15,
};

/** Strict immutable reader for the editorless-content spike's ACARCH01 archive.
 *
 *  Integrity is split so opening stays cheap however large the archive is: Load reads only the
 *  header and index, verifying both SHA-256s and every entry's extent, order and alignment; Read
 *  verifies each record against its index digest, so a corrupt record fails when it is first used.
 *  Load never reads the data region (a Local set's artifacts are whole-file validated when the
 *  set is activated). Opening an archive that is already open reuses its verified index (57,000 records took
 *  5-14 ms per open, #9400) but takes a file handle of its own, so its readers never queue behind another's.
 *
 *  An archive of a further game data folder (format 1.2) leaves out the records its base, the default folder's archive,
 *  holds too (#10448). Its index is complete; the base is linked beside it as shared/<id>.accontent, and Load fails
 *  without it. */
class FAcRuntimeContentArchive final
	: public TSharedFromThis<FAcRuntimeContentArchive, ESPMode::ThreadSafe>
{
public:
	static TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> Load(
		const FString& Path, FString& OutError);
	/** One read-only view over several loaded archives, in order: a key present in more than one
	 *  resolves to the earliest. Lets a small archive carry only what larger shared corpora lack
	 *  (the Original View entity source, #5680). Each read is verified by its own archive. */
	static TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> Layer(
		const TArray<TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe>>& InLayers, FString& OutError);

	bool Read(
		EAcRuntimeContentKind Kind, uint32 SourceId, uint32 Variant,
		TArray<uint8>& OutPayload, FString& OutError) const;
	/** Cheap presence probe (binary-search index lookup, no payload read). Lets a caller treat an
	 *  absent optional record -- e.g. a material binding missing from an untextured/legacy corpus --
	 *  as a graceful skip rather than a read error. */
	bool Contains(
		EAcRuntimeContentKind Kind, uint32 SourceId, uint32 Variant) const;
#if WITH_DEV_AUTOMATION_TESTS
	/** The open archive that would satisfy this read, including the winning layer. */
	const FString* FindRecordArchivePath(EAcRuntimeContentKind Kind, uint32 SourceId, uint32 Variant) const;
	bool SharesIndexWith(const FAcRuntimeContentArchive& Other) const { return SharedIndex == Other.SharedIndex; }
#endif
	/** The size Read gives back, which a packed record takes less than in the file. */
	bool GetPayloadBytes(
		EAcRuntimeContentKind Kind, uint32 SourceId, uint32 Variant,
		uint64& OutPayloadBytes, FString& OutError) const;
	/** Collect the Variants of every record sharing this (Kind, SourceId), ascending. The index is sorted
	 *  (Kind, SourceId, Variant), so this is a lower-bound binary search + forward scan. Used to preload a
	 *  Setup's whole animation set -- every (Animation, SetupId, *) record -- ahead of first playback. */
	void EnumerateVariants(
		EAcRuntimeContentKind Kind, uint32 SourceId, TArray<uint32>& OutVariants) const;
	/** Collect the (SourceId, Variant) of every record of one kind, in index order (ascending
	 *  SourceId, then Variant). Lets a corpus walker visit every static mesh the archive holds
	 *  without knowing the world's placement manifests (issue #1182). */
	void EnumerateRecords(
		EAcRuntimeContentKind Kind, TArray<TPair<uint32, uint32>>& OutSourceIdAndVariant) const;
	int32 GetRecordCount() const { return Entries().Num(); }
	const TStaticArray<uint8, 32>& GetSourceIdentity() const { return SourceIdentity; }

private:
	struct FEntry
	{
		EAcRuntimeContentKind Kind = EAcRuntimeContentKind::Texture2D;
		uint32 SourceId = 0;
		uint32 Variant = 0;
		uint64 Offset = 0;
		/** In the file. Fewer than PayloadBytes when the record is an LZ4 block. */
		uint64 StoredBytes = 0;
		uint64 PayloadBytes = 0;
		/** Of the stored bytes. */
		TStaticArray<uint8, 32> Digest;
		/** For a layered view, the index into Layers that holds the record; INDEX_NONE reads File. */
		int32 Layer = INDEX_NONE;
		/** Offset is in BaseFile, not in File. */
		bool bIsInBase = false;
	};
	using FIndex = TArray<FEntry>;
	struct FOpenIndexes;
	const FIndex& Entries() const { return *SharedIndex; }
	const FEntry* FindEntry(
		EAcRuntimeContentKind Kind, uint32 SourceId, uint32 Variant) const;

	FString ArchivePath;
	TUniquePtr<IFileHandle> File;
	/** The archive a format 1.2 archive shares records with; null for a full archive. */
	TUniquePtr<IFileHandle> BaseFile;
	mutable FCriticalSection FileMutex;
	/** Immutable once loaded, and shared by every open reader of the same archive. Never null. */
	TSharedPtr<const FIndex, ESPMode::ThreadSafe> SharedIndex = MakeShared<const FIndex, ESPMode::ThreadSafe>();
	TArray<TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe>> Layers;
	TStaticArray<uint8, 32> SourceIdentity;
};
