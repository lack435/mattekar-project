#pragma once

#include "AcItemStudio.h"
#include "Containers/Map.h"
#include "RHIShaderPlatform.h"

class AStaticMeshActor;
class UAcRuntimeContentCacheDomain;
class UStaticMesh;
class UWorld;
struct FAcLootPalette;
struct FAcStudioStage;

/**
 * The item studio's recoloured views (AcItemStudio::Render): the regions view's false colours and a loot palette drawn
 * as the game draws it, plus the lookups of the studio's sides they share with the render.
 */

/** The world's runtime content cache; null without a bridge. */
UAcRuntimeContentCacheDomain* AcStudioContentCache(UWorld& World);

/** The Classic Setup mesh from the runtime content cache; pending while it loads, null when unavailable. */
UStaticMesh* AcFindClassicMesh(UWorld& World, uint32 SetupId, bool& bOutPending);

/** The authored directory a side draws under Textures (AcStudioTextures): the accepted payload's, for a Setup with
 *  materials the one of that texture set (AcItemReplacement::FindMaterialPayload), or the candidate's, which stands
 *  for the Setup's own textures only; empty for Classic or none. */
FString AcStudioDirectory(uint32 SetupId, AcItemStudio::ESide Side, const TMap<uint32, uint32>& Textures);

/**
 * The regions view: every studio mesh's base colour replaced by the false colour of the default palette ramp of the
 * Classic palette index it recolours with. An authored side shows its drawn LOD's region map, built as the game builds
 * it (AcItemReplacement::FindRecoloredMaterials, without a weenie's texture overrides); Classic shows each section's
 * own palette index buffer, or under Textures (a material payload's texture set) the changed texture's. Only the
 * studio's components change. Fails (pending while it loads) without the Classic composition, rather than draw
 * colours that mean nothing; OutNote says when nothing on the item recolours.
 */
bool AcApplyRegionMaterials(UWorld& World, uint32 SetupId, const AcItemStudio::FOptions& Options,
	const TMap<uint32, uint32>& Textures, const TMap<AcItemStudio::ESide, AStaticMeshActor*>& Actors,
	EShaderPlatform ShaderPlatform, FAcStudioStage& Stage, FString& OutError, FString& OutNote, bool& bOutPending);

/**
 * Every studio mesh drawn in a loot palette as the game draws it: Classic's palette-indexed sections rebuilt from
 * their index buffers and the composed palette (the client's own recolour), an authored side's base colour tinted
 * per palette index (AcItemReplacement::FindRecoloredMaterials, the game's path for a Remastered item). The palette's
 * texture changes apply as the game applies a weenie's: a changed Classic section recolours the new texture's index
 * buffer (or draws it flat when unpaletted), and the authored side takes them as its overrides; a palette without
 * colours draws the texture changes alone, as the game draws a weenie with no palette template. Only the studio's
 * components change. Fails (pending while it loads) without the Classic composition both read, or while a changed
 * texture loads; OutNote says which sides keep their own colours.
 */
bool AcApplyLootPalette(UWorld& World, uint32 SetupId, const FAcLootPalette& Palette,
	const TMap<AcItemStudio::ESide, AStaticMeshActor*>& Actors, EShaderPlatform ShaderPlatform, FAcStudioStage& Stage,
	FString& OutError, FString& OutNote, bool& bOutPending);
