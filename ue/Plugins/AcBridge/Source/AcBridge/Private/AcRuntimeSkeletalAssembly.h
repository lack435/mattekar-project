#pragma once

#include "CoreMinimal.h"
#include "AcRuntimeMaterialBinding.h"
#include "AcRuntimeRigidAnimation.h"
#include "AcRuntimeSkeletalMesh.h"
#include "AcRuntimeTexture.h"
#include "AcTextureBorderClamp.h"
#include "HAL/CriticalSection.h"
#include "Templates/Atomic.h"

class FAcRuntimeContentArchive;

/**
 * One material slot of an assembled rig: the worker-decoded AC surface binding plus an optional
 * index into FAcRuntimeSkeletalAssembly::Textures. bHasBinding is false when the archive carries no
 * material binding for the slot's surface (an untextured/legacy corpus), so the game thread leaves
 * that section on the engine default material. Slots are indexed by
 * FAcRuntimeSkeletalMeshSection::MaterialIndex. (Textures and UMIDs are built on the game thread.)
 */
struct FAcRuntimeSkeletalMaterialSlot
{
	FAcRuntimeMaterialBindingData Binding;
	int32 TextureIndex = INDEX_NONE;
	bool bHasBinding = false;
	/** Owning AC part for a textured skeletal slot. Solid surfaces can share a slot. */
	int32 PartIndex = INDEX_NONE;
	/** Index into FAcRuntimeSkeletalAssembly::PaletteIndexMaps for this slot's per-pixel palette
	 *  index buffer (A2b-2b palette recolor), or INDEX_NONE when the slot's surface is not
	 *  palette-indexed (unpaletted texture, solid color, or a legacy corpus with no index map). */
	int32 PaletteIndexMap = INDEX_NONE;
	/** An earlier material slot with the same default surface, for a split textured slot. */
	int32 SharedDefaultSlot = INDEX_NONE;
	/** How a texture recoloured for this slot meets its borders. */
	FAcTextureBorderClamp BorderClamp;

	/** The clamp for a slot that stands for every slot here with SurfaceId, of one part or (INDEX_NONE) of any. */
	static FAcTextureBorderClamp FindSharedBorderClamp(
		TConstArrayView<FAcRuntimeSkeletalMaterialSlot> Slots, uint32 SurfaceId, int32 Part);
};

/**
 * CPU-side result of assembling a runtime skeletal character from an .accontent archive: the
 * skinned mesh data (partitioned into per-surface sections), the worker-decoded material bindings
 * and textures for those sections, a key-major pose stream for the anim codec, and (optionally) the
 * decoded rigid animation kept for evaluator-driven diagnostics. No UObjects are created here --
 * constructing the USkeletalMesh / UMaterialInstanceDynamic / UTexture2D / UAnimSequence from this
 * is a separate game-thread step, so the assembly itself is safe to run on a worker task.
 */
/** A palette index buffer that copies share: every outfit keeps the maps of the meshes it draws from (#9608). Nothing
 *  can write to the indices once they are here; assigning gives this one another buffer and leaves the copies alone. */
class FAcPaletteIndices final
{
public:
	FAcPaletteIndices() = default;
	FAcPaletteIndices(TArray<uint16>&& Indices)
		: Shared(MakeShared<const FBuffer, ESPMode::ThreadSafe>(MoveTemp(Indices)))
	{
	}
	FAcPaletteIndices(std::initializer_list<uint16> Indices)
		: FAcPaletteIndices(TArray<uint16>(Indices))
	{
	}
	/** Valid while this holds the buffer, so never of a temporary. */
	TConstArrayView<uint16> View() const& { return Shared ? TConstArrayView<uint16>(Shared->Indices) : TConstArrayView<uint16>(); }
	TConstArrayView<uint16> View() const&& = delete;
	operator TConstArrayView<uint16>() const& { return View(); }
	operator TConstArrayView<uint16>() const&& = delete;
	int32 Num() const { return View().Num(); }
	bool IsEmpty() const { return View().IsEmpty(); }
	uint16 operator[](int32 Index) const { return View()[Index]; }
	const uint16* begin() const { return View().GetData(); }
	const uint16* end() const { return View().GetData() + Num(); }
	SIZE_T GetAllocatedSize() const { return Shared ? Shared->Indices.GetAllocatedSize() : 0; }
	/** How many texels draw each palette entry, by index; one past the largest palette counts as its last entry. Counted
	 *  the first time it is asked for: a creature's colours are measured again at every animation change. */
	TConstArrayView<uint32> Counts() const&;
	TConstArrayView<uint32> Counts() const&& = delete;

private:
	struct FBuffer
	{
		explicit FBuffer(TArray<uint16>&& InIndices) : Indices(MoveTemp(InIndices)) {}
		const TArray<uint16> Indices;
		mutable FCriticalSection CountsLock;
		mutable TArray<uint32> Counts;
	};
	TSharedPtr<const FBuffer, ESPMode::ThreadSafe> Shared;
};

/**
 * One slot's per-pixel palette index buffer (A2b-2b palette recolor). AC palette-indexed textures
 * store an 8/16-bit index per texel into a 0x04 palette; the baked ACTX flattens them to RGBA with
 * the default palette, so recoloring to a live composed palette needs the raw indices back. The
 * game thread rebuilds a transient RGBA texture as ComposedPalette[Indices[texel]] on a palette
 * shift. Width*Height == Indices.Num(); BasePaletteId is the surface's default 0x04 palette.
 */
struct FAcRuntimePaletteIndexMap
{
	int32 Width = 0;
	int32 Height = 0;
	uint32 BasePaletteId = 0;
	FAcPaletteIndices Indices;

	/** Decode an ACPI v1 payload (see AcRuntimeSkeletalAssembly.cpp). BasePaletteId is carried in the
	 *  payload. Shared by the skeletal and static bound-mesh caches (A2b-2b composition). */
	static bool Decode(const TArray<uint8>& Payload, FAcRuntimePaletteIndexMap& Out, FString& OutError);
};

/** A palette-indexed section's texture rebuilt from Map's indices and a composed palette (Colors, ARGB with A high,
 *  NumColors of them), as the client draws it; a clipmap or inverted-alpha surface takes its alpha as the flattened
 *  texture does. Original View's ordinary opaque palette draws can request a linear encoded mip chain, which
 *  keeps retail's wrapping; BorderClamp applies to the others.
 *  A transient the caller roots; null when Map or the palette is empty. */
class UTexture2D* BuildRuntimeRecolorTexturePixels(const FAcRuntimePaletteIndexMap& Map, const uint32* Colors,
	uint32 NumColors, bool bClipmap, bool bInvAlpha, bool bGenerateLinearMips = false,
	const FAcTextureBorderClamp& BorderClamp = FAcTextureBorderClamp());

/**
 * A base Palette DID's full ARGB colour ramp (ACPL record, kind DefaultPalette). Lets the runtime
 * rebuild a texture-override's clipmap / inverted-alpha alpha from its PaletteIndex buffer: the
 * override's flat ACTX carries neither cutout nor inverted alpha, because its new_tex is a bare 0x05
 * with no Surface -- the alpha semantic belongs to the SLOT being replaced (carried in the slot's
 * TextureVariant). Colours are ARGB (A high byte), matching the live AcPalette.colors the dye path
 * already consumes.
 */
struct FAcRuntimeDefaultPalette
{
	uint32 BasePaletteId = 0;
	TArray<uint32> Colors;

	/** Decode an ACPL v1 payload (see AcRuntimeSkeletalAssembly.cpp). */
	static bool Decode(const TArray<uint8>& Payload, uint32 BasePaletteId,
		FAcRuntimeDefaultPalette& Out, FString& OutError);
};

struct FAcRuntimeSkeletalAssembly
{
	FAcRuntimeSkeletalMeshData MeshData;
	TArray<FAcRuntimeSkeletalMaterialSlot> MaterialSlots;
	TArray<FAcRuntimeTextureData> Textures;
	/** Per-pixel palette index buffers, referenced by FAcRuntimeSkeletalMaterialSlot::PaletteIndexMap.
	 *  Empty on a legacy/unpaletted corpus (composition falls back to the flattened ACTX). */
	TArray<FAcRuntimePaletteIndexMap> PaletteIndexMaps;
	/** Per-part scale (setup DefaultScale, indexed by rig part), retained for part-swap follower
	 *  placement on the Part%02d bones (A2b-2b). */
	TArray<FVector3f> PartScales;
	/** Per-part default GfxObj (0 = no renderable geometry), retained for Restored outfits. */
	TArray<uint32> PartGfx;
	/** Rig part -> the material slots it draws with. */
	TMap<int32, TArray<int32>> PartToSlots;
	/** Only present when a textured surface was split. Legacy shifts still recolor all of its slots. */
	TMap<int32, TArray<int32>> LegacyPalettePartToSlots;
	TArray<uint8> PoseStream;
	int32 TrackCount = 0;
	int32 RawPartCount = 0;
	int32 KeyCount = 0;
	float Duration = 0.0f;
	FVector3f StaticAngularVelocity = FVector3f::ZeroVector;
	FAcRuntimeRigidAnimationData Animation;
	/** Successfully read payload bytes (including records released after decoding), for profiling. */
	uint64 PayloadBytesRead = 0;
};

/**
 * Retained per-(Setup, Motion) composition inputs (A2b-2b): the assembled material slots (each
 * carrying its owning part, AC surface, base texture, base palette, and palette-index-map index)
 * and the CPU palette index buffers. Slots are parallel to the built USkeletalMesh's material array,
 * so the character domain applies live part-swap / texture-override / palette-shift deltas by
 * SetMaterial(slotIndex, perInstanceMID) on the actor's component -- never mutating the shared MIDs.
 */
struct FAcRuntimeSkeletalCompose
{
	TArray<FAcRuntimeSkeletalMaterialSlot> Slots;
	TArray<FAcRuntimePaletteIndexMap> IndexMaps;
	/** Per-part scale (setup DefaultScale, indexed by rig part), baked into the base vertices but
	 *  needed again to place a part-swap follower on the Part%02d bone (A2b-2b part swaps). */
	TArray<FVector3f> PartScales;
	/** Per-part default GfxObj (0 for a part with no renderable geometry): what an unswapped part
	 *  draws, so a Restored outfit (issue #2722) can pick each part's piece. */
	TArray<uint32> PartGfx;
	/** Rig part -> the material slots it draws with. */
	TMap<int32, TArray<int32>> PartToSlots;
	TMap<int32, TArray<int32>> LegacyPalettePartToSlots;

	const TMap<int32, TArray<int32>>& SlotsForPalettes(bool bPartScoped) const
	{
		return bPartScoped || LegacyPalettePartToSlots.IsEmpty() ? PartToSlots : LegacyPalettePartToSlots;
	}
};

/**
 * The same composition inputs for a STATIC bound mesh (A2b-2b): per-section material binding + the
 * CPU palette index buffers, so a part-swap follower (or any static world-art mesh) can be recolored
 * to a live composed palette. Slots are parallel to the built UStaticMesh's material slots; the
 * FAcRuntimeSkeletalMaterialSlot::PartIndex field is unused here (a follower is a single part).
 */
struct FAcRuntimeStaticMeshCompose
{
	TArray<FAcRuntimeSkeletalMaterialSlot> Slots;
	TArray<FAcRuntimePaletteIndexMap> IndexMaps;
};

/** Typed outcome of Assemble, so a caller can distinguish a budget rejection or a cooperative
 *  cancellation from a genuine decode error. */
enum class EAcSkeletalAssembleResult : uint8
{
	Success,
	Error,
	BudgetRejected,
	Cancelled,
};

/** Bounds the assembly so it fails closed instead of allocating past a cache budget, and lets a
 *  cache cancel a worker mid-assembly. Defaults leave the assembly unbounded (the proof path). */
struct FAcSkeletalAssembleControl
{
	/** Reject before allocating past this many bytes of mesh + pose-stream data. */
	int64 MaxBytes = MAX_int64;
	/** Polled between records/keys; when set true the assembly returns Cancelled. */
	const TAtomic<bool>* Cancellation = nullptr;
	/** Keep the decoded animation for evaluator diagnostics. A cache that only needs the pose
	 *  stream sets this false so the animation is not retained or charged. */
	bool bRetainAnimation = true;
	/** The caller already owns this immutable setup's render assets. Decode only rig and motion. */
	bool bPrepareSetup = true;
};

/**
 * Reads a Setup's rig, per-part meshes, and rigid animation from an already-open archive and
 * bakes them into an FAcRuntimeSkeletalAssembly. AC rigs are rigid part hierarchies, so each
 * part becomes one bone and its geometry binds to that bone with a single influence; a
 * synthetic root is prepended so FReferenceSkeleton has one root and every part's local bone
 * transform equals its absolute pose. Worker-safe: touches no UObjects and no game-thread
 * state. On any non-Success outcome, Out holds no partial mesh/stream/animation data. Lifted
 * from the codec proof's LoadRealSetup so the runtime skeletal cache and the proofs share one
 * assembly path.
 */
namespace AcRuntimeSkeletalAssembly
{
	/** Build only the pose stream from decoded animation. Raw clips keep their authored
	 *  frames at 30 fps; semantic descriptors use an evenly sampled presentation grid.
	 *  MaxBytes applies to the stream here. Failure clears the stream and its metadata. */
	EAcSkeletalAssembleResult BuildPoseStream(
		const FAcRuntimeRigidAnimationData& Animation, FAcRuntimeSkeletalAssembly& Out,
		FString& OutError,
		const FAcSkeletalAssembleControl& Control = FAcSkeletalAssembleControl());

	EAcSkeletalAssembleResult Assemble(
		FAcRuntimeContentArchive& Archive, uint32 SetupId, uint32 MotionKey,
		FAcRuntimeSkeletalAssembly& Out, FString& OutError,
		const FAcSkeletalAssembleControl& Control = FAcSkeletalAssembleControl());
}
