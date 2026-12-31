#pragma once

#include "AcRuntimeStaticMesh.h"
#include "Containers/ArrayView.h"
#include "Math/Color.h"
#include "Misc/Optional.h"
#include "Math/Transform.h"

class FJsonObject;
struct FImage;
class UAcRuntimeContentCacheDomain;
class UMaterialInterface;
class UStaticMesh;
struct FAcRuntimeMaterialBindingData;
struct FAcRuntimePaletteIndexMap;
struct FAcRuntimeStaticMeshCompose;
class UWorld;

/**
 * Remastered portable-item replacements (ADR 0045): authored meshes that replace an item Setup's Classic
 * mesh, wielded or dropped. A payload is a static mesh in the Setup's canonical (Variant 0) mesh frame
 * plus PNG maps, either one mesh or a detail LOD and a budget LOD, each with its own unwrap and maps;
 * registrations.json maps Setup ids to payload directories. A wield pose (Variant N) is
 * placed by the rigid transform between the Classic canonical and Variant N meshes, solved at runtime
 * from the player's own content, so no DAT-derived frame is committed.
 */
namespace AcItemReplacement
{
	/** Payload directory for SetupId, or empty when none is registered. */
	FString FindPayload(uint32 SetupId);

	/** Every Setup registered to a payload directory (FindPayload's), its owner and its aliases, sorted. */
	TArray<uint32> FindRegisteredSetups(const FString& Directory);

	/** For an alias that draws its base's geometry with other surfaces (registrations.json surface_map), its
	 *  surfaces mapped to the base's (variant -> base, one-to-one): the payload's gems name the base's. Null when
	 *  SetupId draws the payload's own surfaces. */
	const TMap<uint32, uint32>* FindSurfaceMap(uint32 SetupId);

	/**
	 * Materials (#4293). An armour or clothing world model is shared by items that draw it in other materials: their
	 * clothing bases put other textures on its surfaces (one coif Setup is a chainmail coif, a leather cowl and a
	 * scalemail basinet), which no palette or hue shift turns one painted payload into. Its registration row lists
	 * materials, each a payload authored for one such texture set ({"directory": "coif-leather", "textures":
	 * {"0x05000EC2": "0x05000EC9"}}, old -> new SurfaceTexture); its own payload stands for its own textures. The
	 * Setup then draws the payload of exactly its object's texture set, and Classic for a set with none, rather than
	 * one material in another's place. Its payloads take no surface swaps or hue shifts: each is its set's look.
	 */
	bool HasMaterials(uint32 SetupId);

	/** One material of a Setup with materials: the payload authored for one texture set. */
	struct FMaterial
	{
		/** The payload directory: its name in a registration row, a full path once registered. */
		FString Directory;
		/** The texture overrides it was authored for, old -> new SurfaceTexture, each changing a texture. */
		TMap<uint32, uint32> Textures;
		/** The remaster batch it came in; empty when the row names none. */
		FString Batch;
	};

	/** A registration row's materials ([{"directory": "coif-leather", "textures": {"0x05000EC2": "0x05000EC9"},
	 *  "batch": "armour-batch-01"}, ...]), empty when it has none. False, leaving them empty, when they are malformed:
	 *  on an alias; a directory that is not a payload name, OwnDirectory (the row's own) or named twice; a texture set
	 *  that is empty, not SurfaceTexture ids, changes a texture to itself, or repeats another's. */
	bool ReadMaterials(const FJsonObject& Row, const FString& OwnDirectory, TArray<FMaterial>& OutMaterials);

	/** Whether Retarget (an object's texture overrides, old -> new) draws exactly the texture set Textures names:
	 *  every override that changes a texture is one Textures lists, and Textures lists no other. An override to the
	 *  same texture changes nothing, so empty Textures matches no change at all. */
	bool DrawsTextureSet(const TMap<uint32, uint32>& Retarget, const TMap<uint32, uint32>& Textures);

	/** The payload directory SetupId draws under Retarget: for a Setup with materials, the payload of exactly that
	 *  texture set (its own for its own textures) or empty, so it draws Classic, when it has none; FindPayload's
	 *  otherwise. An override of a texture the Setup's Classic mesh does not draw changes nothing (a clothing base
	 *  can list one). */
	FString FindMaterialPayload(uint32 SetupId, const TMap<uint32, uint32>& Retarget);

	/** For a material payload's directory name ("coif-leather"), the texture overrides it was authored for; false,
	 *  leaving OutTextures empty, for any other name. */
	bool FindMaterialTextures(const FString& Slug, TMap<uint32, uint32>& OutTextures);

	/**
	 * Weenie variants (props batch 24). Retail draws one simple model for very different items, telling them apart
	 * only by palette or name: one lump is a sealed salvage bag, a snowball and a summoning gem. A registration row
	 * can list weenies, each entry a payload authored for those weenie classes ({"directory": "snowball", "wcids":
	 * [5762, 5763]}) or, with "retail": true and no directory, weenie classes that keep the Classic model. An object
	 * of a listed class draws its entry whatever its texture set; any other draws as the row says without it. A
	 * variant takes its object's palette like any payload.
	 */
	struct FWeenieVariant
	{
		/** The payload directory: its name in a registration row, a full path once registered; empty for retail. */
		FString Directory;
		/** The weenie classes that draw it, each listed once across the row. */
		TArray<uint32> WeenieClassIds;
		/** The remaster batch it came in; empty when the row names none. */
		FString Batch;
	};

	/** A registration row's weenie variants ([{"directory": "snowball", "wcids": [5762], "batch": "props-batch-24"},
	 *  {"retail": true, "wcids": [7701]}]), empty when it has none. False, leaving them empty, when they are
	 *  malformed: on an alias; a directory that is not a payload name, OwnDirectory or named twice; an entry with both
	 *  or neither of a directory and "retail": true; no weenie classes, or one that is not a positive integer or is
	 *  listed twice. */
	bool ReadWeenieVariants(const FJsonObject& Row, const FString& OwnDirectory, TArray<FWeenieVariant>& OutVariants);

	/** The variant Variants names for WeenieClassId: set to its directory (empty for a retail entry), unset when no
	 *  entry lists the class or the class is 0 (unknown). */
	TOptional<FString> PickWeenieVariant(TConstArrayView<FWeenieVariant> Variants, uint32 WeenieClassId);

	/** SetupId's registered variant for WeenieClassId as PickWeenieVariant gives it (a full path, or empty for
	 *  retail); unset when it has none. */
	TOptional<FString> FindWeeniePayload(uint32 SetupId, uint32 WeenieClassId);

	/** The payload directory an object of SetupId and WeenieClassId draws under Retarget: its weenie variant when
	 *  it has one, FindMaterialPayload's otherwise. Empty draws Classic. */
	FString FindObjectPayload(uint32 SetupId, uint32 WeenieClassId, const TMap<uint32, uint32>& Retarget);

	/** For a weenie variant's directory name ("snowball"), the weenie classes it was authored for; false for any
	 *  other name. */
	bool FindVariantWeenies(const FString& Slug, TArray<uint32>& OutWeenieClassIds);

	/**
	 * Alias surface tints (#3291). A surface map assumes the mapped surfaces look alike, as the Weeping set's do; an
	 * elemental sibling's crystal is another texture altogether (acid green on the base, frost blue on the variant).
	 * Such a surface's payload parts take the variant's colour as a hue shift: the authored pixels of the base
	 * texture's hue turn to the variant texture's, keeping their own saturation, brightness and shading, while every
	 * pixel of another hue (wraps, brass, grey metal tagged with the same surface) keeps its authored colour.
	 */
	struct FSurfaceTint
	{
		/** The dominant hues (FindDominantHue), in degrees. */
		float BaseHue = 0.0f;
		float VariantHue = 0.0f;
	};

	/** For an alias with a surface map, its tints by base surface: the mapped pairs whose Classic surfaces (texture,
	 *  or solid colour) both have a clear hue and the hues differ. Empty for a Setup that draws the payload's own
	 *  surfaces, when every mapped pair keeps its hue (the Weeping set) or one side has none, or without the Classic
	 *  corpus. Cached. These are the alias's surfaces as their own textures draw them: a weenie's texture override can
	 *  draw a surface with another texture, which FindRecoloredMaterials then takes the hue from instead. */
	const TMap<uint32, FSurfaceTint>& FindSurfaceTints(uint32 SetupId);

	/** The tint that turns BaseSurface's Classic look (its texture's or solid colour's dominant hue, cached) into
	 *  VariantTexels' (sRGB): false when either has no clear hue or the two hues lie too close to shift. The one rule
	 *  FindSurfaceTints applies to each mapped pair. */
	bool FindSurfaceTint(uint32 BaseSurface, TConstArrayView<FColor> VariantTexels, FSurfaceTint& OutTint);

	/** The dominant hue of sRGB Texels in degrees, 0..360: their hues averaged round the circle, each weighted by its
	 *  saturation, value and alpha (HSV over the sRGB values). False when they have no clear hue: their weighted
	 *  saturation is low (a grey or black texture). tools/items/retail_mesh.py computes the same. */
	bool FindDominantHue(TConstArrayView<FColor> Texels, float& OutHue);

	/**
	 * A candidate: a payload under review (pipeline payload --candidate), written to the checkout's
	 * Saved/ItemCandidates with its own registrations.json and never staged or shipped. Only the item studio
	 * reads it, beside the accepted payload, so a refit can be judged before it replaces anything. The
	 * directory for SetupId, or empty when it has none (always empty in a shipping build).
	 */
	FString FindCandidate(uint32 SetupId);

	/** A Setup that owns a payload or a candidate (not an alias reusing another's), its directory name, and the
	 *  remaster batch it came in (empty when its registration names none). */
	struct FRegisteredItem
	{
		uint32 SetupId = 0;
		FString Slug;
		FString Batch;
		/** False for an item that has only a candidate, or only its retail mesh, so far. */
		bool bHasPayload = true;
		bool bHasCandidate = false;
	};

	/** Every Setup that owns a payload or a candidate, or is listed retail-only, sorted by directory name. */
	TArray<FRegisteredItem> ListItems();

	/** A registered Setup (payload or candidate) from "0x0200014B" or a directory name ("takuba"); 0 when
	 *  unknown. */
	uint32 FindItem(const FString& SetupOrSlug);

#if WITH_DEV_AUTOMATION_TESTS
	/** Read candidates from Root instead of Saved/ItemCandidates; empty restores the default. */
	void SetCandidateRootForTest(const FString& Root);
#endif

	/** A payload LOD's CPU mesh: its mesh.json's vertices, with the triangles grouped into one section per finish
	 *  (SplitByFinish; one section when nothing has a finish of its own). LOD 0 is a one-mesh payload's only mesh.
	 *  Null when it does not load or has no such LOD. Cached. */
	const FAcRuntimeStaticMeshData* FindPayloadMesh(const FString& Directory, int32 Lod);

	/** Every LOD's FindPayloadMesh mesh, finest first; null when the payload does not load. Cached. */
	const TArray<FAcRuntimeStaticMeshData>* FindPayloadLods(const FString& Directory);

	/** Whether Directory's payload is read, without waiting for it: a payload not read yet is read and parsed on a
	 *  worker (#4526), and is pending (bOutPending) until it is, so the game thread never pays for a mesh.json. True
	 *  once read, when FindPayloadLods and its siblings return at once; false without pending when it does not load.
	 *  Those siblings read a payload that is not read yet on the calling thread, which tools and tests may do. */
	bool RequestPayload(const FString& Directory, bool& bOutPending);

	/** Per triangle of FindPayloadMesh's mesh, the retail Surface id it stands in for: every triangle in an item-4
	 *  payload, a gem's triangles in item-3 (0 for the rest); an empty array when no triangle names one. Null when
	 *  the payload does not load or has no such LOD. Cached. */
	const TArray<uint32>* FindPayloadTriangleSurfaces(const FString& Directory, int32 Lod);

	/** How a Remastered part draws, from the retail surface it stands in for: Plain (the payload's lit PBR
	 *  material), FullBright (the same, also emitting its own colour at retail's luminosity, as Classic draws
	 *  it), Glow (the same, glowing in its own colour) or Crystal (M_ItemCrystal, lit translucent glass with a
	 *  glowing core). Retail's numbers seed the look; they are not copied as is. */
	enum class EFinish : uint8
	{
		Plain,
		FullBright,
		Glow,
		Crystal,
	};

	struct FFinish
	{
		EFinish Kind = EFinish::Plain;
		/** The retail surface's opacity, 1 - its translucency (Crystal). */
		float Opacity = 1.0f;
		/** The retail surface's luminosity, 0..16 (FullBright, Glow and Crystal); 1 for one flagged luminous
		 *  without a luminosity of its own. */
		float Luminosity = 0.0f;
	};

	/** The finish a retail surface's material binding implies: Crystal for a translucent one (the Atlan crystals,
	 *  the Assault limbs), Glow for an opaque one with a luminosity of its own (the Aegis), FullBright for an
	 *  opaque one only flagged luminous (the Repugnant Staff's wood), Plain otherwise (additive surfaces too). */
	FFinish FinishFor(const FAcRuntimeMaterialBindingData& Binding);

	/** A registration row's authored finishes (finishes: {"0x08000A6A": "fullbright"}, retail surface -> finish),
	 *  empty when it has none. False when it is malformed. Retail cannot tell a glowing face from dark wood it
	 *  also marks luminous (the Aegis at luminosity 0.75, the Repugnant Staff at 1), so the author says. */
	bool ReadAuthoredFinishes(const FJsonObject& Row, TMap<uint32, EFinish>& OutFinishes);

	/** Draw InOutFinish as Authored, keeping retail's luminosity. Only an opaque luminous surface's finish (Glow
	 *  or FullBright) can be authored, and only as FullBright; false, leaving it as it is, otherwise. */
	bool AuthorFinish(FFinish& InOutFinish, EFinish Authored);

	/** Regroup Mesh's triangles into sections by finish, keeping their order within each: first every Plain
	 *  triangle (SurfaceId 0), then one section per surface Finishes gives another finish, by surface id. A
	 *  triangle's surface is TriangleSurfaces' entry (empty: all Plain), which is permuted with the triangles. */
	void SplitByFinish(FAcRuntimeStaticMeshData& Mesh, TArray<uint32>& TriangleSurfaces,
		const TMap<uint32, FFinish>& Finishes);

	/** The finish a payload section draws with (FindPayloadMesh's Sections[n].SurfaceId); Plain for 0, for a
	 *  payload that does not load, or when the Classic corpus is missing. */
	FFinish FindPayloadFinish(const FString& Directory, uint32 SurfaceId);

	/** The material slots of a payload's LOD in FindMesh's mesh: slots run LOD by LOD, one per section of
	 *  FindPayloadMesh's mesh. False when the payload does not load or has no such LOD. */
	bool FindLodSlots(const FString& Directory, int32 Lod, int32& OutFirst, int32& OutCount);

	/** A Setup's canonical Classic mesh from the player's corpus (geometry and UVs, no materials); null when the
	 *  corpus or the Setup is missing. Cached. */
	const FAcRuntimeStaticMeshData* FindClassicMesh(uint32 SetupId);

	/** Have a worker read SetupId's Classic mesh, so FindClassicMesh does not wait for the disk on the game thread
	 *  (#9434). True once it can answer without a read; false while the read runs: ask again next frame. */
	bool PrepareClassicMesh(uint32 SetupId);

	/** The finish a Classic surface draws with (FinishFor its binding in the player's corpus); Plain without the
	 *  corpus or the surface. Cached. */
	FFinish FindClassicFinish(uint32 SurfaceId);

	/** Points across the crystal of Mesh, a Classic mesh or, when PayloadDirectory names one, that payload's LOD:
	 *  the corners, edge midpoints and centre of every triangle whose surface draws Crystal, from PosedVerticesCm
	 *  (Mesh's vertices as the caller posed them). Empty when nothing is crystal. */
	TArray<FVector3f> FindCrystalPoints(const FAcRuntimeStaticMeshData& Mesh, TConstArrayView<FVector3f> PosedVerticesCm,
		const FString& PayloadDirectory);

	/** Parse a mesh.json into one-section static mesh data per LOD, finest first: mattekar-authored-item-1
	 *  is one mesh, mattekar-authored-item-2 a detail LOD then a budget LOD, mattekar-authored-item-3 the same two
	 *  LODs each with its gems ({"surface": "0x0800050A", "triangles": [...]}: the triangles that replace that
	 *  retail surface's crystal), mattekar-authored-item-4 the same two LODs each with its surfaces (the same form,
	 *  listing every triangle exactly once under the retail surface it stands in for). OutTriangleSurfaces holds
	 *  one entry per LOD: per triangle its surface id or 0, or empty when the LOD names none (always for item-1 and
	 *  item-2). Triangle order is the file's. */
	bool ReadPayload(const FString& Json, TArray<FAcRuntimeStaticMeshData>& OutLods,
		TArray<TArray<uint32>>& OutTriangleSurfaces, FString& OutError);

	/** Where LOD N's maps live: the payload directory itself for LOD 0, its lod<N> subdirectory otherwise. */
	FString LodDirectory(const FString& Directory, int32 Lod);

	/** Drop everything read or built from the payload in Directory (its mesh, maps, region maps, built meshes and
	 *  recoloured materials), so the next use reads it again: a payload rebuilt in place (ac.WornReload). What was
	 *  handed out stays alive. */
	void ForgetPayload(const FString& Directory);
	/** ForgetPayload's share in AcItemReplacementRecolor.cpp: the maps, region maps and recoloured materials. */
	void ForgetPayloadMaps(const FString& Directory);
	/** Drop everything read from the player's corpus, and every payload with what was built from it (its finishes and
	 *  recolours follow the corpus): another content slot was selected (AcBoundMeshCorpus::Reload). */
	void ForgetClassic();

	/** Solve the rigid transform mapping Canonical onto Posed (same vertices re-posed). Fails, leaving
	 *  OutTransform untouched, when the vertex lists do not correspond under a rigid transform. */
	bool SolvePoseTransform(const FAcRuntimeStaticMeshData& Canonical, const FAcRuntimeStaticMeshData& Posed,
		FTransform& OutTransform);

	/** The pose transform for SetupId's Variant from the Classic corpus; identity for Variant 0. Cached. */
	bool FindPoseTransform(uint32 SetupId, uint32 Variant, FTransform& OutTransform);

	/** The item Setup whose payload replaces a weapon or shield GfxObj the world places directly (#9069): a reviewed list
	 *  of exact equivalents. 0 for any other GfxObj, which stays Classic. */
	uint32 FindPlacedItemSetup(uint32 GfxObjId);

	/** Where that Setup's payload stands in the GfxObj's own frame: the inverse of the Setup's resting frame for its one
	 *  part, from the player's corpus. False, leaving OutTransform untouched, for a GfxObj with no listed item or when the
	 *  Setup is missing or draws another part. */
	bool FindPlacedPose(uint32 GfxObjId, FTransform& OutTransform);

	/** The built replacement mesh for a payload directory, shared per world: one LOD per payload LOD, each with
	 *  its own maps, and a material slot per section (FindLodSlots) drawn in its finish. Null when it cannot load. */
	UStaticMesh* FindMesh(const UObject& Owner, const FString& Directory);
	/** FindMesh without waiting (#4526): the payload (RequestPayload), its render data and its maps' files are prepared
	 *  on workers, and the game thread creates prepared meshes within a slice (at least one a frame). Null with
	 *  bOutPending until then: draw Classic meanwhile and ask again on a later frame. */
	UStaticMesh* RequestMesh(const UObject& Owner, const FString& Directory, bool& bOutPending);
	/** Keep Look (a held item's replacement mesh and the materials it drew) alive in Owner's world among the most
	 *  recently put-away looks (#7413). The caches above hold meshes and materials weakly, so a weapon swapped back in
	 *  after a collection rebuilt them and showed nothing Remastered meanwhile. Bounded per world; the world's end
	 *  drops them. */
	void RetainLook(const UObject& Owner, TConstArrayView<UObject*> Look);

	/**
	 * Loot-material recolor. The payload's base colour was authored against the Classic textures'
	 * default palettes, so a live composed palette tints it by live / default at each palette index.
	 * Which index a payload texel shows is found by projecting the texel onto the player's own Classic
	 * canonical mesh and sampling that section's palette index buffer, then, where the authored colour
	 * is clearly another of that section's default colours, taking that colour's index instead; at
	 * runtime, so nothing derived from retail pixels is committed.
	 */
	struct FRegionMap
	{
		int32 Size = 0;
		/** Size x Size palette indices in payload texture space; NoIndex where the Classic surface is
		 *  not palette-indexed (that texel keeps its authored colour). */
		TArray<uint16> Indices;
		/** The default palette the Classic textures were authored against. */
		uint32 BasePaletteId = 0;
		static constexpr uint16 NoIndex = 0xFFFF;
	};

	/** The authored colours a region map matches indices by: the payload LOD's base colour (sRGB, Width x Height,
	 *  FindPayloadBaseColor) and the map's default palette (FindRegionPaletteId's). */
	struct FRegionColors
	{
		TConstArrayView<FColor> BaseColor;
		int32 Width = 0;
		int32 Height = 0;
		TConstArrayView<uint32> DefaultColors;
	};

	/** The default palette a region map built from SectionMaps tints against: the first valid index buffer's; 0
	 *  when no section is paletted. */
	uint32 FindRegionPaletteId(TConstArrayView<const FAcRuntimePaletteIndexMap*> SectionMaps);

	/** A payload LOD's base-color.png (sRGB BGRA8, full size); null when it does not load. Cached. The recolour does
	 *  not read it (it prepares its own guide off the game thread); a worn garment's region unification does. */
	const FImage* FindPayloadBaseColor(const FString& Directory, int32 Lod);

	/** Build the region map for Payload against Classic (same canonical frame). SectionMaps holds one
	 *  entry per Classic section: its palette index buffer, or null when the section is unpaletted.
	 *  The first paletted section's default palette is the map's; a section from another palette
	 *  family counts as unpaletted. TriangleSurfaces is empty (every payload triangle searches every
	 *  Classic section) or one entry per payload triangle (FindPayloadTriangleSurfaces): a tagged triangle
	 *  searches only the Classic sections of its own surface, an untagged one (0) only the sections whose
	 *  surface no triangle names; either falls back to every section when it has none to search. SurfaceMap
	 *  (FindSurfaceMap) names a Classic section's surface as the payload's tags do, when Classic is an alias's.
	 *  With Colors, a texel whose authored colour its nearest index does not show takes the index of its section
	 *  whose default colour does, when that is clearly closer (the payload need not follow retail's layout);
	 *  without, every texel keeps its nearest index. */
	bool BuildRegionMap(const FAcRuntimeStaticMeshData& Payload, const FAcRuntimeStaticMeshData& Classic,
		TConstArrayView<const FAcRuntimePaletteIndexMap*> SectionMaps, TConstArrayView<uint32> TriangleSurfaces,
		int32 Size, FRegionMap& OutMap, const TMap<uint32, uint32>* SurfaceMap = nullptr,
		const FRegionColors* Colors = nullptr);

	/** Build the region map from a payload's optional palette.json and regions-skin-cloth-metal.png (ADR 0045
	 *  creature/worn format), matching each masked region's texels strictly inside its declared palette ranges.
	 *  Returns false without logging when palette.json is absent; logs once and returns false on malformed or
	 *  wrong-size files so callers fall back to BuildRegionMap. Unlisted or zero-reach regions keep NoIndex. */
	bool LoadAuthoredRegionMap(const FString& Directory, int32 Lod,
		TConstArrayView<const FAcRuntimePaletteIndexMap*> SectionMaps, int32 Size, const FRegionColors& Colors,
		FRegionMap& OutMap);

	/**
	 * Surface swaps (#3254). A weenie's clothing base can move an item's own retail textures between its surfaces
	 * (the Buadren drums deal their three totem textures out differently per drum), which no palette reproduces.
	 * The payload has authored each of those surfaces already, so a surface whose sections now show the texture
	 * another surface owns draws that surface's authored look instead, matched texel by texel through the Classic
	 * UVs, as Classic draws the other texture with its own UVs.
	 *
	 * The swaps Retarget (texture overrides, old -> new) makes: surface -> the surface whose look it takes, both
	 * named as the payload's tags name them (SurfaceMap, as BuildRegionMap). SectionTextures holds each Classic
	 * section's own texture. A surface swaps only when every section of it is retargeted to a texture that one
	 * other surface's sections own; an override to a texture the item does not own leaves the surface as authored.
	 */
	TMap<uint32, uint32> FindSurfaceSwaps(const FAcRuntimeStaticMeshData& Classic, TConstArrayView<uint32> SectionTextures,
		const TMap<uint32, uint32>& Retarget, const TMap<uint32, uint32>* SurfaceMap = nullptr);

	/** Per pixel of a Width x Height payload map (row 0 at UV v = 0), the pixel it draws under Swaps: a pixel of a
	 *  swapped surface's triangles (TriangleSurfaces, as FindPayloadTriangleSurfaces) takes the pixel of the target
	 *  surface's triangles that shows the same Classic texel, every other pixel itself. Each pixel finds its Classic
	 *  texel on its own tagged surface only, so a part shaped or placed unlike retail's keeps its tag's look. UV
	 *  gutters next to a swapped island follow it. False, leaving OutSource empty, when no pixel swaps or the inputs
	 *  do not match. */
	bool BuildSurfaceSwap(const FAcRuntimeStaticMeshData& Payload, TConstArrayView<uint32> TriangleSurfaces,
		const FAcRuntimeStaticMeshData& Classic, const TMap<uint32, uint32>& Swaps, int32 Width, int32 Height,
		TArray<int32>& OutSource, const TMap<uint32, uint32>* SurfaceMap = nullptr);

	/** Per pixel of a Width x Height payload map (row 0 at UV v = 0), 1 + the entry of OutTable its triangle's tinted
	 *  surface takes (TriangleSurfaces, as FindPayloadTriangleSurfaces; the UV gutters beside a tinted island follow
	 *  it), 0 for any other pixel. OutTable holds Tints by surface id. False, leaving both empty, when no pixel stands
	 *  for a tinted surface or the inputs do not match. */
	bool BuildSurfaceTintMap(const FAcRuntimeStaticMeshData& Payload, TConstArrayView<uint32> TriangleSurfaces,
		const TMap<uint32, FSurfaceTint>& Tints, int32 Width, int32 Height, TArray<uint8>& OutEntries,
		TArray<FSurfaceTint>& OutTable);

	/** Shift the hue of a Width x Height payload base colour (sRGB, row 0 at UV v = 0) in place by Tints
	 *  (FindSurfaceTints): among the pixels of the triangles tagged with a tinted surface (TriangleSurfaces, as
	 *  FindPayloadTriangleSurfaces) and the UV gutters beside them, those whose own hue is the base's turn to the
	 *  variant's, fading out with distance from that hue and toward grey. False, leaving BaseColor as it is, when no
	 *  pixel stands for a tinted surface or the inputs do not match. */
	bool TintSurfaces(TArrayView<FColor> BaseColor, int32 Width, int32 Height, const FAcRuntimeStaticMeshData& Payload,
		TConstArrayView<uint32> TriangleSurfaces, const TMap<uint32, FSurfaceTint>& Tints);

	/** The payload's materials as an alias with surface tints draws them without a palette or texture overrides, one
	 *  per material slot of FindMesh's mesh, cached per world and Setup. Empty when SetupId has no tint, or the
	 *  materials cannot be built: it then draws the authored ones. Empty with bOutPending while the hue map is still
	 *  being prepared off the game thread: ask again on a later frame. */
	TArray<UMaterialInterface*> FindVariantMaterials(const UObject& Owner, const FString& Directory, uint32 SetupId,
		bool* bOutPending = nullptr);

	/** The payload's materials recolored to a live composed palette, one per material slot of FindMesh's mesh,
	 *  cached per world, Setup, palette hash and texture overrides. Compose is the resident Classic bound mesh's
	 *  composition (its palette index buffers); Retarget maps a section's texture to the object's override
	 *  texture (old -> new), whose index buffer the client recolours instead, and whose surface swaps
	 *  (FindSurfaceSwaps) the materials draw. An alias's hue shifts (FindSurfaceTints) apply first, so the palette
	 *  and the swaps work on the variant's look; a mapped surface whose sections show an override texture takes its
	 *  hue from that texture's default colours, since that is what Classic draws there. Empty LiveColors draws the tints and swaps alone, without a palette.
	 *  Empty when there is nothing to recolour, tint or swap, or the item cannot be; it then keeps its default look.
	 *  bMatchAuthoredColors false keeps each texel on its nearest Classic index (BuildRegionMap without Colors): for a
	 *  payload not painted in the default palette's colours (a worn piece, ADR 0056).
	 *
	 *  The materials draw the recolour on the GPU over the payload's baked maps (AcItemRecolor, #4408): what does not
	 *  depend on the palette (the region maps, hue and swap maps) is prepared once per payload, Setup and override set
	 *  off the game thread, and a palette adds only a few entries. Empty with bOutPending while that preparation (or
	 *  the default palette it matches against) is not ready yet: ask again on a later frame. */
	TArray<UMaterialInterface*> FindRecoloredMaterials(const UObject& Owner, const FString& Directory,
		uint32 SetupId, const FAcRuntimeStaticMeshCompose& Compose, const TMap<uint32, uint32>& Retarget,
		TConstArrayView<uint32> LiveColors, uint32 PaletteHash, UAcRuntimeContentCacheDomain& Cache,
		bool bMatchAuthoredColors = true, bool* bOutPending = nullptr);
}
