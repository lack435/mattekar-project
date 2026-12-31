#pragma once

#include "AcCreatureVariantTint.h"
#include "AcCreaturePilotMaterial.h"
#include "AcRuntimeSkeletalMesh.h"
#include "AcItemReplacement.h"
#include "Templates/Function.h"
#include "AcRuntimeStaticMesh.h"
#include "Containers/BitArray.h"
#include "UObject/Object.h"
#include "UObject/ObjectKey.h"
#include "Tasks/Task.h"
#include "AcWornGarments.generated.h"

struct FAcGarmentHinge;
class FAcCharacterTextureRemaps;
class UMaterialInterface;
class USkeletalMesh;
class UStaticMesh;
struct FAcCreaturePilotSurface;
struct FAcWornPartWidths;

/** The colours a garment is for in one palette range: a checksum per colour ramp (AcWornGarments::ColorCheck). */
struct FAcWornColors
{
	int32 Offset = 0;
	int32 Count = 0;
	TSet<uint32> Checks;
};

/** One look of a garment's meshes: the textures the covered parts draw (0x05 old -> new; one they keep is listed as
 *  itself) and, where other clothing shares those too, the colours. */
struct FAcWornGarmentLook
{
	TMap<uint32, uint32> Textures;
	TSharedPtr<const FAcWornColors> Colors;
};

/** One registered garment (ADR 0056): the part swaps it replaces, keyed by (part index, drawn GfxObj),
 *  and its authored payload directory. A hidden part's blank GfxObj is an entry like any other. */
struct FAcWornGarmentRegistration
{
	FString Directory;
	TArray<TPair<int32, uint32>> Entries;
	/** What else the wearer must draw, though the garment leaves those parts alone: the bare shin under leggings that end at
	 *  the knee (a Tumerok's). It then goes before a garment with the same entries and no such condition. */
	TArray<TPair<int32, uint32>> Beside;
	/** The looks it is for: any when unset, none (switched off) when empty. */
	TOptional<TArray<FAcWornGarmentLook>> Looks;
	/** Work in progress: drawn only where unfinished garments are on (ac.WornPreview, the test channel). */
	bool bPreview = false;
};

/** What tells one item from another on the same meshes: the wearer's texture changes (null while they are not known) and
 *  the palette a part draws with (empty for none). */
struct FAcWornWearer
{
	const FAcCharacterTextureRemaps* Textures = nullptr;
	TFunctionRef<TConstArrayView<uint32>(int32 Part)> PaletteFor;
};

/** One registered piece (ADR 0056): an item-format payload (mattekar-authored-item-*) that replaces one part GfxObj, in
 *  that GfxObj's own frame, for one texture set (0x05 old -> new; empty for the GfxObj's own textures). */
struct FAcWornPieceRegistration
{
	uint32 GfxObj = 0;
	FString Directory;
	TMap<uint32, uint32> Textures;
};

/** A garment catalog: its garments and pieces. */
struct FAcWornCatalog
{
	TArray<FAcWornGarmentRegistration> Garments;
	TArray<FAcWornPieceRegistration> Pieces;
};

/** A piece drawn on one part: its payload mesh (finest LOD, one section per finish) and a material per section.
 *  Non-owning; valid until the service's next Reset. */
struct FAcWornPieceDraw
{
	FString Directory;
	const FAcRuntimeStaticMeshData* Mesh = nullptr;
	TArray<UMaterialInterface*> Materials;
};

/** The shape some bodies wear a garment in (male.json for the other sex, broad.json for a broad heritage, #4940): its levels with the reshaped vertices, on the same bones,
 *  unwrap and maps. */
struct FAcWornShape
{
	TSet<uint32> Setups;
	/** A body on any Setup that draws one of these (part, GfxObj) wears it too: retail's own cut of the piece for the other
	 *  sex, which every woman of every heritage draws and no man does. */
	TArray<TPair<int32, uint32>> Cuts;
	/** A listed body that draws one of these (part, GfxObj) keeps the garment's own shape: a woman on a Setup both sexes
	 *  share. */
	TArray<TPair<int32, uint32>> Unless;
	FAcRuntimeSkeletalMeshData Mesh;
	/** Its coarser levels (lod1 onward), as many as male.json holds. */
	TArray<FAcRuntimeSkeletalMeshData> Coarser;
	/** Where a hinge's bone turns on this shape, when not at FAcWornHinge::At: about the middle of a thicker arm. */
	TMap<FName, FVector> HingeAt;

	bool IsFor(uint32 SetupId, TConstArrayView<uint32> PartGfx) const;
};

/** A stiff plate of a garment and where it hangs (hinges.json, #4486): the vertices weighted to Bone, an authored bone the
 *  garment has no other use for, ride the pelvis and turn about At when the thigh swings toward them (FAcGarmentHinge). */
struct FAcWornHinge
{
	FName Bone;
	FName Thigh;
	/** In mesh.json's space (cm). */
	FVector At = FVector::ZeroVector;
	double SlackDegrees = 0;
	double Gain = 1;
	/** A joint's cap (FAcGarmentHinge::JointShare): its upper part's bone (none for the rest; Thigh is its lower one) and share. */
	FName Upper;
	double Share = 0;
	/** The cap's share of the twist, when it is not that of the swing (FAcGarmentHinge::JointTwistShare). */
	double TwistShare = 0;
	/** How far such a cap stays behind when retail moves its upper part off the joint (FAcGarmentHinge::JointLagShare). */
	double LagShare = 0;
	/** Mail: the bone of the plate it hangs from (none for a plate), and its swing (FAcGarmentHinge): Hz, damping, limit. */
	FName Hangs;
	/** Mail behind the split of two plates: their bones (none for the rest). */
	FName Between[2];
	double Swing[3] = {};
	/** How it leans out with a thigh that spreads (FAcGarmentHinge): cm out from At, slack degrees and share. */
	double Spread[3] = {};
};

/** An authored bone that stands for a hinge: the mesh bone placed for it, and the authored bone of the part it is posed with
 *  (INDEX_NONE for a bone that is only itself). */
struct FAcWornHingeBone
{
	int32 Mesh = INDEX_NONE;
	int32 Home = INDEX_NONE;
	/** Moves what is posed as Home to where a joint's cap rests between its two parts (CapTurn). */
	FTransform Turn = FTransform::Identity;
};

/** A garment drawn on one body: its fitted payload and the parts it takes over. Non-owning; valid
 *  until the service's next Reset. */
struct FAcWornGarmentDraw
{
	FString Directory;
	const FAcRuntimeSkeletalMeshData* Authored = nullptr;
	/** The payload's coarser levels (lod1/mesh.json onward, on the same bones), drawn far away; empty when it has none. */
	TArray<const FAcRuntimeSkeletalMeshData*, TInlineAllocator<3>> Coarser;
	const TArray<FTransform>* AuthoredRest = nullptr;
	const TArray<FTransform>* Fitted = nullptr;
	const TArray<int32>* BoneParts = nullptr;
	/** The retail part widths of the body the garment was made on (widths.json, #4892); empty when it has none. */
	const TArray<FAcWornPartWidths>* ReferenceWidths = nullptr;
	/** The plates that hang from hinges; empty when it has none. */
	const TArray<FAcWornHinge>* Hinges = nullptr;
	/** The drawn shape's own hinge points (FAcWornShape::HingeAt); null for the garment's. */
	const TMap<FName, FVector>* HingeAt = nullptr;
	UMaterialInterface* Material = nullptr;
	TBitArray<> Covered;
};

/** One retail part's outline on a body (#4892): its extent side to side (X) and front to back (Y) across the part, in
 *  slices spread evenly along its length (cm in the fit's space), and where it sits on its joint. */
struct FAcWornPartWidths
{
	static constexpr int32 SliceCount = 5;

	/** Each slice's extents at the middle of its share of the length; zero where the part was not measured. */
	FVector2D Slices[SliceCount] = {FVector2D::ZeroVector, FVector2D::ZeroVector, FVector2D::ZeroVector,
		FVector2D::ZeroVector, FVector2D::ZeroVector};
	/** The part's start along its length from its joint, and its length (cm); not part of widths.json. */
	double Start = 0.0;
	double Length = 0.0;
	/** Where the piece sits on its joint: the middle of its box, as (along, across, front to back) from the joint. */
	FVector Center = FVector::ZeroVector;

	bool IsMeasured() const;
};

/** How a fitted garment moves onto one part of the body it is drawn on (#4892), in the fit's (unscaled rig root) space:
 *  an arm segment remapped onto the body's own joints (bRemap), then widened about Center along Width (side to side) and
 *  Depth (front to back), both across the part's length (Along), by factors that change along that length, slice by
 *  slice (FAcWornPartWidths), then shifted across the part by Shift. */
struct FAcWornPartWidening
{
	FVector Center = FVector::ZeroVector;
	FVector Width = FVector::XAxisVector;
	FVector Depth = FVector::YAxisVector;
	FVector Along = FVector::ZAxisVector;
	/** The part's span along Along, from its joint, which the slices divide evenly. */
	double Start = 0.0;
	double Length = 0.0;
	/** Factors along Width and Depth at each slice's middle, blended linearly between; 1 is the garment as fitted. */
	FVector2D Scale[FAcWornPartWidths::SliceCount] = {FVector2D::UnitVector, FVector2D::UnitVector, FVector2D::UnitVector,
		FVector2D::UnitVector, FVector2D::UnitVector};
	/** After widening, the move across the part (never along it). */
	FVector Shift = FVector::ZeroVector;
	/** Before widening, an arm segment of the garment as fitted (its joint FromStart to its next joint FromEnd) moved onto
	 *  the body's own (ToStart to ToEnd), so its sleeve folds at the body's elbow. */
	bool bRemap = false;
	FVector FromStart = FVector::ZeroVector;
	FVector FromEnd = FVector::ZeroVector;
	FVector ToStart = FVector::ZeroVector;
	FVector ToEnd = FVector::ZeroVector;

	bool IsIdentity() const;
	/** The factors at Position's height along the part (held past the end slices). */
	FVector2D ScaleAt(const FVector& Position) const;
};

/** One retail surface a tinted garment covers (ADR 0056): the part drawing it, the default palette its texture is
 *  authored in, and its texels per palette index (AcCountPaletteIndices). */
struct FAcWornTintSurface
{
	int32 Part = INDEX_NONE;
	uint32 BasePaletteId = 0;
	TArray<uint32> Counts;
};

namespace AcWornGarments
{
	/**
	 * A tinted garment's region tints, as a creature's variant tint (palette.json): each region with reach takes the
	 * texel-weighted mean live colour of the covered retail surfaces inside its ranges, each surface coloured by
	 * ColorsFor (its part's live palette, else its default palette), against the region's reference and authored
	 * colours (AcCreatureRegionTint). A region without reach, or with no texel in its ranges, stays white (authored).
	 * OutTexels, when given, receives the measured texels.
	 */
	void MeasureTints(const FAcCreaturePilotPalette& Palette, TConstArrayView<FAcWornTintSurface> Surfaces,
		TFunctionRef<TConstArrayView<uint32>(const FAcWornTintSurface&)> ColorsFor,
		FLinearColor (&OutTints)[FAcCreaturePilotPalette::RegionCount], FAcPaletteTexels* OutTexels = nullptr);

	/**
	 * Parse a worn catalog (mattekar-worn-registrations-1): {"version": 1, "garments": [{"directory", "entries":
	 * [[part, "0x01xxxxxx"], ...]}], "pieces": [{"gfxobj": "0x01xxxxxx", "directory", "textures": {"0x05..":
	 * "0x05.."}}]} ("pieces" optional). A garment may add "looks": [{"textures": {"0x05..": "0x05.."}, "colors": <name>}],
	 * and the catalog "colors": {<name>: {"range": [offset, count], "checks": ["0x........", ...]}}. A garment still in progress carries
	 * "preview": true (bPreview). A promoted catalog (bLocal false) names simple directories under Root; a local
	 * developer override may name any path. Two garments of one size that could match at once and share a part are
	 * refused, so matching never has to break a tie; so are two pieces for one GfxObj and texture set.
	 */
	bool ReadRegistrations(const FString& Json, const FString& Root, bool bLocal, FAcWornCatalog& Out, FString& OutError);

	/** Turns unfinished garments on for a player's install on the test channel (#4486), below every setting of the
	 *  player's own. A beta is the same build, so this is decided at run time. */
	void ApplyPreviewStartupDefault();

	/** Drops the garments still in progress unless bShowPreviews. */
	void FilterPreviews(TArray<FAcWornGarmentRegistration>& InOutGarments, bool bShowPreviews);

	/** The piece drawn for a part that draws GfxObj: the one registered for exactly the texture set the object's
	 *  overrides (Retarget, old -> new) make on the textures that GfxObj draws (PartTextures); INDEX_NONE when none. */
	int32 SelectPiece(TConstArrayView<FAcWornPieceRegistration> Pieces, uint32 GfxObj, TConstArrayView<uint32> PartTextures,
		const TMap<uint32, uint32>& Retarget);

	/** Whether two garments of one size share a part and could match one body together (a tie Match could not
	 *  break); OutError names them. */
	bool FindTie(TConstArrayView<FAcWornGarmentRegistration> Garments, FString& OutError);

	/** The checksum of a ramp of ARGB colours, alpha aside (tools/garments/looks.py color_check). */
	uint32 ColorCheck(TConstArrayView<uint32> Colors);

	/** The garments drawn for a body whose part I draws PartGfx[I]: a garment matches only when every entry is
	 *  the live GfxObj on its part and the wearer has one of its looks, larger groups first, and a chosen garment
	 *  reserves its parts. */
	TArray<int32> Match(TConstArrayView<FAcWornGarmentRegistration> Garments, TConstArrayView<uint32> PartGfx,
		const FAcWornWearer& Wearer);

	/** Widening never goes past this factor, so an odd retail part (a pauldron) cannot balloon the cloth. */
	inline constexpr double MaxWidening = 1.6;
	/** A body less than this much wider than the garment's reference leaves it as fitted (it is never narrowed). */
	inline constexpr double MinWidening = 1.05;
	/** A part shifts no further than this from where the reference body's retail piece would have it. */
	inline constexpr double MaxPlacementShiftCm = 15.0;

	/**
	 * The outlines of the retail parts a garment covers on one body (#4892), which widening compares between bodies:
	 * per covered pelvis, chest, arm, forearm, thigh and shin of the human order (the head, hands and feet are left
	 * out), the retail part mesh (RetailParts[Part], part-local, placed at PartBinds[Part] times PartScales[Part]) cut
	 * across its length (up the body for the pelvis and chest, toward the next joint for a limb) at each slice's
	 * middle, and the middle of its box. One entry per part, unmeasured where the garment does not cover it.
	 */
	TArray<FAcWornPartWidths> MeasureRetailWidths(const TBitArray<>& Covered, TConstArrayView<FTransform> PartBinds,
		TConstArrayView<FVector3f> PartScales, TConstArrayView<const FAcRuntimeStaticMeshData*> RetailParts);

	/**
	 * How a fitted garment moves onto each part of the body it is drawn on (#4892). The fit places a garment by the
	 * wearer's joints and the garment's own bone lengths, so its arms keep its mannequin's elbow and it stays as thin, and
	 * as shaped, as the body it was made on.
	 * - With bPlace, each arm segment of the garment (shoulder to elbow, elbow to wrist, as fitted) is remapped onto the
	 *   body's own, so a sleeve folds at the body's elbow; overhangs past a joint (a puffed shoulder, a cuff) ride along
	 *   unstretched. This needs no reference.
	 * - With bWiden, slice by slice along each covered trunk and limb part, where this body's retail outline (Widths,
	 *   MeasureRetailWidths) is wider than the garment's reference (ReferenceWidths: the same measure on the body it was
	 *   made on, its payload's widths.json) by MinWidening or more, the garment widens there by the ratio, up to
	 *   MaxWidening, about its own middle across the part, blending between slices; the length and joints do not move.
	 * - With bPlace, each such part then shifts across itself, up to MaxPlacementShiftCm, by where this body's retail
	 *   piece sits on its joint against the reference's.
	 * Widen only, and nothing but the remap without a reference, so the body a garment was made on draws it widened by
	 * nothing. One entry per part (PartBinds.Num()).
	 */
	TArray<FAcWornPartWidening> MeasureWidening(const FAcRuntimeSkeletalMeshData& Authored, TConstArrayView<FTransform> AuthoredRest,
		TConstArrayView<FTransform> Fitted, TConstArrayView<int32> BoneParts, TConstArrayView<FTransform> PartBinds,
		TConstArrayView<FAcWornPartWidths> Widths, TConstArrayView<FAcWornPartWidths> ReferenceWidths, bool bWiden, bool bPlace);

	/**
	 * Place a garment's arms where the body's arm parts lie against the man's (ManBinds, by part), for a garment made on
	 * the man's own joints (Celdon). The fit only aims an arm at the next joint, but most women's arm parts rest turned some
	 * 27 degrees from his, and retail's arm hangs beside the line of its joints and at an angle to it: a sleeve fitted by its
	 * aim alone sits centimetres off hers. A garment with joints of its own, down the middle of its
	 * sleeves (the robe), keeps its fit, and so does a body whose arm parts lie as the man's.
	 */
	void TurnArms(TConstArrayView<FTransform> AuthoredRest, TConstArrayView<int32> BoneParts, TConstArrayView<FTransform> PartBinds,
		TConstArrayView<FTransform> ManBinds, TArray<FTransform>& InOutFitted);
	/** A cap of an arm's joint (Hinge) on a garment TurnArms turns, on a body whose part binds are PartOf(part): what moves it
	 *  from where its upper part's own turn puts it to its share of both parts' turns. Identity for any other. */
	FTransform CapTurn(const FAcGarmentHinge& Hinge, TConstArrayView<FTransform> AuthoredRest, TConstArrayView<int32> BoneParts,
		int32 UpperPart, int32 LowerPart, TFunctionRef<FTransform(int32 Part)> PartOf, TConstArrayView<FTransform> ManBinds);
	/** Where the arm, forearm and hand parts rest on the man's body (Setup 0x02000001), by part; the other parts are identity. */
	TArray<FTransform> ManArmBinds();

	/** A DAT id written "0xKKxxxxxx", of the given Kind (its high byte). */
	bool ParseId(const FString& Text, uint32 Kind, uint32& OutId);
	/** Parse a payload's widths.json ({"version": 1, "setup": "0x02xxxxxx", "parts": {"<part>": {"slices": [[width,
	 *  depth], ... one per slice], "center": [along, across, front to back]}}}, cm; setup names the reference body, for
	 *  people): OutWidths is indexed by part, unmeasured for a part not listed. */
	bool ReadWidths(const FString& Json, TArray<FAcWornPartWidths>& OutWidths, FString& OutError);
	/** Parse a payload's male.json over its levels (Coarser empty when it has one level): {"version": 1, "setups":
	 *  ["0x02xxxxxx", ...], "cuts": [[part, "0x01xxxxxx"], ...] (optional; one of the two names a body), "unless": the same, "mesh": {"vertices": <mesh.json's count>, "moved":
	 *  [[index, x, y, z, normal x, y, z, tangent x, y, z], ...]}, "coarse": <the same for lod1>, "lod2", "lod3": (optional; the shape has no
	 *  level past the last it holds), "at": {hinge bone: [x, y, z], ...} (optional, HingeAt)}. */
	bool ReadShape(const FString& Json, const FAcRuntimeSkeletalMeshData& Mesh, TConstArrayView<FAcRuntimeSkeletalMeshData> Coarser,
		FAcWornShape& Out, FString& OutError);
	/** Parse a payload's mail.json: {"version": 1, "uv_cm": the size of the whole unwrap, in cm on the mail}. */
	bool ReadMail(const FString& Json, float& OutUvCm, FString& OutError);
	/** Parse a payload's hinges.json over its bones: {"version": 1, "hinges": [{"bone": name, "thigh": name, "at": [x, y, z],
	 *  "slack": degrees, "gain": share, "spread": [cm out, slack degrees, share] (optional)}, ...]}. The cap of a joint, on a garment that
	 *  covers its upper part: {"bone": name, "joint": [the upper part's bone, the lower's], "at": [x, y, z], "share": of the bend}.
	 *  Mail behind the split of two plates comes after them: {"bone": name, "between": [a plate's bone, the other's], "at": [x, y, z]}. Mail that swings on below
	 *  either comes after that: {"bone": name, "hangs": the plate's bone, "at": [x, y, z], "swing": [hertz, damping, limit degrees]}. */
	bool ReadHinges(const FString& Json, const FAcRuntimeSkeletalMeshData& Mesh, TArray<FAcWornHinge>& OutHinges, FString& OutError);
	/** Append a mesh bone to Outfit for each of Garment's hinges whose part it covers (the pelvis, or a joint cap's upper part),
	 *  and record them in OutHinges. Returns each authored bone's hinge, for Bake. */
	TArray<FAcWornHingeBone> PlaceHinges(const FAcWornGarmentDraw& Garment, FAcRuntimeSkeletalMeshData& InOutOutfit,
		TArray<FAcGarmentHinge>& InOutHinges);
	/** A widths.json for Widths measured on SetupId (ac.WornWriteWidths). */
	FString WriteWidths(uint32 SetupId, TConstArrayView<FAcWornPartWidths> Widths);

	/**
	 * Append a fitted garment to an outfit mesh built on a rig whose bone I+1 is part I: each authored vertex is
	 * posed from its rest by its bones' fitted transforms, each influence widened by its part's Widening (indexed by
	 * part; empty for none, MeasureWidening), then RootBind (the rig root's component pose), and its weights move to
	 * the parts those bones ride (the four heaviest, renormalised). A triangle whose three vertices are all mostly on
	 * parts outside Covered is dropped: the head and hands an image-to-3D garment comes fused to are cut away, while
	 * its cuffs and collar (weighted toward the hand or neck) stay, as does a skirt that swings with the thighs but
	 * keeps a share on a covered pelvis. One section, drawn with MaterialSlot. A bone with a hinge (HingeOfBone,
	 * PlaceHinges) is posed as the pelvis and keeps its weight on the hinge's mesh bone.
	 */
	bool Bake(const FAcRuntimeSkeletalMeshData& Authored, TConstArrayView<FTransform> AuthoredRest,
		TConstArrayView<FTransform> Fitted, TConstArrayView<int32> BoneParts, const TBitArray<>& Covered,
		TConstArrayView<FAcWornPartWidening> Widening, const FTransform& RootBind, int32 MaterialSlot,
		FAcRuntimeSkeletalMeshData& InOutOutfit, FString& OutError, TConstArrayView<FAcWornHingeBone> HingeOfBone = {});

	/**
	 * The live palette recolour of a garment (ADR 0056) projects its texels onto the retail GfxObj of the part each sits
	 * on, as an item's project onto its Classic mesh: the garment triangles of Section (in Outfit, mostly on Part by
	 * their first corner's heaviest bone) moved back into that part's own frame (Bind, the part bone's component bind,
	 * and the part's Scale), as one section of static mesh data for AcItemReplacement::BuildRegionMap.
	 */
	FAcRuntimeStaticMeshData PartSubMesh(const FAcRuntimeSkeletalMeshData& Outfit, const FAcRuntimeSkeletalMeshSection& Section,
		int32 Part, const FTransform& Bind, const FVector3f& Scale);

	/**
	 * Map with each indexed texel given the dominant palette index of its colour group: the garment's authored base
	 * colour (Pixels, Width x Height) over the texels Map indexes, grouped into up to Count colour clusters. A
	 * remastered garment's shape is not retail's, so single texels project onto the wrong retail feature (a trim band, a
	 * shading step) and tint in blotches; a group takes the index most of its texels land on, so one authored colour
	 * (the cloth, the trim) tints as one.
	 */
	AcItemReplacement::FRegionMap UnifyRegionsByColor(TConstArrayView<FColor> Pixels, int32 Width, int32 Height,
		const AcItemReplacement::FRegionMap& Map, int32 Count);

	/**
	 * Body without the triangles a remastered creature's worn layers hide (ADR 0056 section 4): those whose three
	 * corners each ride a part in WornParts (a bit per part) by their heaviest bone (BoneParts maps a bone to its Local
	 * part, -1 for none). A triangle reaching an unworn part (the neck, a wrist) stays, so the edge tucks under the
	 * garment. Vertices are kept; sections keep their materials and drop when nothing of them remains.
	 */
	FAcRuntimeSkeletalMeshData CoverBody(const FAcRuntimeSkeletalMeshData& Body, TConstArrayView<int32> BoneParts,
		uint64 WornParts);

	/** One region map from a garment's per-part maps: a texel takes the first map that indexes it; a map on another
	 *  default palette than the first indexing one is left out. False when no map indexes a texel. */
	bool MergeRegionMaps(TConstArrayView<AcItemReplacement::FRegionMap> Maps, AcItemReplacement::FRegionMap& Out);
}

/**
 * Remastered worn garments on Restored outfits (ADR 0056, #4486). Reads the promoted catalog
 * (Content/Mattekar/WornPayloads/registrations.json) and, outside shipping builds, the local override
 * (Saved/WornPilot/registrations.json); loads each garment's authored humanoid payload (the creature payload
 * format) once; and fits it to each body's 17 human-order parts once per rig with the creature pilot's fit.
 */
UCLASS(Transient)
class UAcWornGarments final : public UObject
{
	GENERATED_BODY()

public:
	/** The garments the body SetupId on RigidMesh draws for PartGfx in Wearer's looks, fitted to its rest pose. A garment whose payload or fit
	 *  fails is left out (its parts stay Restored) and logged once. */
	void Resolve(uint32 SetupId, const USkeletalMesh& RigidMesh, TConstArrayView<uint32> PartGfx,
		const FAcWornWearer& Wearer, TArray<FAcWornGarmentDraw>& Out);
	/** Whether any piece is registered for GfxObj. */
	bool HasPieces(uint32 GfxObj);
	/** The piece a part drawing GfxObj takes (SelectPiece), loaded; false when none applies or it cannot load (logged
	 *  once), and the part stays Restored. False with bOutPending while its mesh is prepared off the game thread
	 *  (#4526): ask again on a later frame. */
	bool ResolvePiece(uint32 GfxObj, TConstArrayView<uint32> PartTextures, const TMap<uint32, uint32>& Retarget,
		FAcWornPieceDraw& Out, bool& bOutPending);
	void Reset();
	/** Start reading every registered garment's payload off the game thread, so the first outfit that wears one does
	 *  not parse megabytes of mesh on the game thread (#8607). Cheap to repeat; Resolve waits for a read still running. */
	void Prewarm();
	/** Every payload directory the catalog read names (garments and pieces). */
	TArray<FString> GetDirectories() const;

private:
	struct FPayload
	{
		FAcRuntimeSkeletalMeshData Mesh;
		TArray<FAcRuntimeSkeletalMeshData> Coarser;
		/** Its shapes for other bodies (male.json, then broad.json); the first that is for a body wins. */
		TArray<FAcWornShape> Shapes;
		TArray<FTransform> Rest;
		/** What every body's fit measures on Mesh, taken once with the read. */
		TSharedPtr<const FAcCreaturePilotSurface> Surface;
		TArray<FAcWornPartWidths> ReferenceWidths;
		TArray<FAcWornHinge> Hinges;
		/** The unwrap's size in cm where its mail keeps one scale (mail.json, #4485); 0: the rings are projected instead. */
		float MailUvCm = 0.0f;
		UMaterialInterface* Material = nullptr;
	};
	/** A payload's files, read and parsed off the game thread; the game thread makes its material. */
	struct FPayloadRead
	{
		FPayload Payload;
		FAcCreaturePilotMaterialMaps Maps;
		/** Why the payload cannot load; empty when it can. */
		FString Error;
		/** Optional parts it goes without, logged on the game thread. */
		TArray<FString> Warnings;
		UE::Tasks::FTask Task;
	};
	struct FFit
	{
		TArray<FTransform> Fitted;
		TArray<int32> BoneParts;
	};

	void EnsureCatalog();
	const FPayload* FindPayload(const FString& Directory);
	static void ReadPayload(const FString& Directory, FPayloadRead& Out);
	const FFit* FindFit(const FString& Directory, const FPayload& Payload, const USkeletalMesh& RigidMesh);

	bool bCatalogRead = false;
	TArray<FAcWornGarmentRegistration> Garments;
	TArray<FAcWornPieceRegistration> Pieces;
	TSet<FString> FailedPieces;
	TMap<FString, TUniquePtr<FPayload>> Payloads;
	TSet<FString> FailedPayloads;
	TMap<FString, TSharedPtr<FPayloadRead, ESPMode::ThreadSafe>> PayloadReads;
	TMap<TPair<FString, FObjectKey>, TUniquePtr<FFit>> Fits;
	TSet<TPair<FString, FObjectKey>> FailedFits;

	/** Roots the garments' authored materials. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInterface>> Materials;

	/** Roots the pieces' built item meshes (AcItemReplacement::FindMesh keeps them weakly). */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMesh>> PieceMeshes;
};
