#pragma once

#include "AcSeasonDomain.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Math/Color.h"
#include "Math/Transform.h"
#include "Math/Vector.h"
#include "UObject/NameTypes.h"

class UClass;

/**
 * Winter's festive dressing (ADR 0062 section 7, #7916): the curated placements a town wears while Winter is
 * effective. Mattekar data, never retail's seasonal DATs: each row stands an existing remastered prop (a candle
 * tree, a lantern, a snow pine) at a landblock-local spot chosen in game, clear of paths, doors, signs and
 * interactables, and outdoors.
 *
 * A hosted row (#7982) dresses an existing retail object in place instead of standing free: it binds to the live
 * placement of Host.ModelId nearest Host.At in its landblock, and attaches at a mount point in that host's own
 * frame, so it shows only while the host stands and is drawn, and never adds collision of its own (ADR 0062
 * section 7: Seasons cannot change retail collision).
 */
namespace AcWinterFestive
{
	/** FHost::Part of the host's root component, the building as the streamer placed it. */
	inline const FName ShellPart{TEXT("Shell")};

	/** Whether the engine numbered this name after the object's class (StaticMeshComponent_1). The editor counts up
	 *  from 0 and a packaged game down from about 2147483646, so such a name never identifies anything (#9531). */
	bool IsGeneratedName(FName Name, const UClass& Class);

	/** The retail object a hosted row dresses. */
	struct FHost
	{
		/** The host's retail Setup or GfxObj, as the streamer placed it. */
		uint32 ModelId = 0;
		/** Where the host stands, landblock-local AC metres; the nearest placement of ModelId within WithinM binds. */
		FVector At{FVector::ZeroVector};
		float WithinM = 1.0f;
		/** The host's remastered mesh component the piece hangs on and shows with: a host that is not remastered, or
		 *  whose remaster has not loaded, has none, so its piece waits. Required; its frame is the mount's. Named by
		 *  what the editor and a packaged game share: ShellPart, AcHoltburgDetailMesh::DetailTag, the static mesh
		 *  asset it draws (SM_SmithExterior), or the name our code gave the component (HoltburgWell). */
		FName Part;
	};

	/** The small warm light a dressing piece carries, in the piece's frame; shadowless, and it fades with Winter. */
	struct FLight
	{
		bool bPresent = false;
		FLinearColor Color{1.0f, 0.72f, 0.42f, 1.0f};
		/** Candelas at full Winter. */
		float IntensityCd = 0.0f;
		float RadiusM = 1.75f;
		/** Piece-local AC metres. */
		FVector Offset{FVector::ZeroVector};
	};

	struct FPlacement
	{
		/** Only unlit hosted dressing can opt out of Winter. Untagged rows keep their Winter behaviour. */
		EAcSeason Season = EAcSeason::Winter;
		/** The landblock word (0xXXYY) the spot is in; the prop stands while that landblock's scene is built. */
		uint32 Landblock = 0;
		/** The retail Setup or GfxObj to stand there; its remastered prop and its lights come with it. */
		uint32 ModelId = 0;
		/** Landblock-local AC metres; Z only where bHasZ, else the terrain under the spot. */
		FVector Position{FVector::ZeroVector};
		bool bHasZ = false;
		/** Heading in degrees, AC's: 0 faces north, 90 east. */
		float HeadingDegrees = 0.0f;
		float Scale = 1.0f;
		/** Hosted (#7982): Position is the mount point in the host's frame (AC metres, Z always given) and
		 *  HeadingDegrees turns the piece from the host's own heading. */
		bool bHosted = false;
		/** Defer other pieces (including lantern lights) until the building loses its Default dressing. */
		bool bSharesDefaultHost = false;
		/** Unlit fittings with a masked finish dissolve via primitive data slot 0. */
		bool bDissolve = false;
		FHost Host;
		/** The piece as remastered mesh assets (object paths), drawn together in the piece's frame. A hosted
		 *  piece is always meshes, lit by its host's own light when the host carries one, else by Light (or by a
		 *  derived warm lantern light for a Winter _Glow mesh), never by a retail light of its own; a
		 *  free-standing one is ModelId's remastered prop. */
		TArray<FString> Meshes;
		FLight Light;
	};

	/** The mesh visibility threshold of a fading piece: its light follows the eased Winter weight, and the piece
	 *  itself stands from the middle of the ease, since the remastered props are opaque. */
	inline constexpr float PieceShowWeight = 0.5f;

	/**
	 * As its season starts, a hosted piece is hidden and its light all but out, so the pieces go up over this many
	 * ticks (#9433); at SpawnSpreadWeight whatever is still missing goes up at once.
	 */
	inline constexpr uint32 SpawnSpreadTicks = 8;
	inline constexpr float SpawnSpreadWeight = 0.01f;

	/** Default small warm light for Winter hosted lanterns carrying a _Glow mesh without an explicit light (#8449). */
	inline const FLinearColor DefaultLanternColor{1.0f, 0.445f, 0.15f, 1.0f};
	inline constexpr float DefaultLanternIntensityCd = 100.0f;
	inline constexpr float DefaultLanternRadiusM = 2.25f;
	inline constexpr float DefaultLanternSourceRadiusCm = 6.0f;
	/** Distance culling for hosted festive lantern lights (shadowless, small radius, fade 35..45 m). */
	inline constexpr float LanternLightMaxDrawDistanceCm = 4500.0f;
	inline constexpr float LanternLightFadeRangeCm = 1000.0f;

	/** True when a static mesh asset name identifies a festive piece's luminous companion mesh. */
	inline bool IsGlowMeshName(const FString& Name) { return Name.EndsWith(TEXT("_Glow")); }

	/** The candidate a hosted row binds to: the nearest to Host.At within Host.WithinM (both landblock-local AC
	 *  metres), else INDEX_NONE. */
	int32 MatchHost(const FPlacement& Placement, TConstArrayView<FVector> CandidatesAcLocal);

	/** A hosted row's piece in its host's frame, in UE units (the streamer's C = (x, -y, z) * 100 frame). */
	FTransform MountTransform(const FPlacement& Placement);

	/** The schema a festive data file names. */
	inline const TCHAR* Schema() { return TEXT("mattekar.seasons.festive.v1"); }

	/**
	 * Parses a festive data file (Resources/Seasons/winter_festive_v1.json). A row with a malformed landblock,
	 * model or position is skipped and named in OutErrors; a wrong schema or unreadable JSON yields no rows.
	 */
	bool Parse(const FString& Text, TArray<FPlacement>& OutPlacements, TArray<FString>& OutErrors);

	/** A placement's rotation in AC's frame for HeadingDegrees (AC: 0 north, clockwise). */
	FQuat AcRotation(float HeadingDegrees);
}
