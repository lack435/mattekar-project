#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"

class UWorld;
struct FImage;

/**
 * The item studio: a registered Remastered item (and its Classic mesh, and a candidate under review when
 * there is one) rendered alone, far above the map, under its own lights, from a camera orbiting the item.
 * Nothing needs to be wielded and the world's sun, sky and weather never reach it, so shots compare like for
 * like. ac_item_studio (MCP) and ac.ItemStudio drive it.
 */
namespace AcItemStudio
{
	enum class ELighting : uint8
	{
		/** Neutral key, fill and rim. */
		Studio,
		/** Soft, even light from all around. */
		Overcast,
		/** A low warm key from one side, a cool fill from the other. */
		Sunset,
		/** One close orange light. */
		Torch,
		/** A striped environment reflected by the surface, on a dark ground: flat panels reflect straight
		 *  bands, waves, creases and facets break them (a car body's zebra check). */
		Stripes,
	};

	enum class EView : uint8
	{
		Lit,
		BaseColor,
		Normal,
		/** Each texel coloured by the Classic palette range it recolours with (one colour per range of eight
		 *  indices, the same colour on every side), grey where nothing recolours: a range bleeding onto the wrong
		 *  part shows here before a loot palette reveals it in game. */
		Regions,
	};

	enum class ESide : uint8
	{
		/** The accepted payload. */
		Remastered,
		Classic,
		/** Classic, the accepted payload and its candidate (each when it has one) side by side, from the same
		 *  camera, in that order. */
		Compare,
		/** The candidate under review (AcItemReplacement::FindCandidate). */
		Candidate,
	};

	/** How the item is held for the shot. */
	enum class EPose : uint8
	{
		/** In its own frame: the camera orbits it, its long axis up the picture. */
		Item,
		/** Held in the world (FOptions::PosePitch, PoseRoll), so what falls under gravity falls down the picture; the
		 *  camera's yaw and pitch are world angles. */
		World,
	};

	/** Scripted motion, stepped at a fixed frame rate (FOptions::Frames). */
	enum class EMotion : uint8
	{
		None,
		/** An edge-leading arc about the hand, in the blade's own plane (FOptions::Arc). */
		Swing,
		/** Carried forward at a run, bobbing with the stride; the camera keeps pace. */
		Run,
		/** A slow sway in the hand. */
		Idle,
	};

	/** A spot on the item someone pointed at: where a ray from the picture hit the mesh. */
	struct FMark
	{
		/** The mesh it is on. */
		ESide Side = ESide::Remastered;
		/** In the mesh's own frame (the Setup frame): a payload's mesh.json positions, in centimetres. */
		FVector Position{FVector::ZeroVector};
		FVector Normal{FVector::ZeroVector};
		/** The triangle hit, as an index into the mesh's triangles (the drawn LOD's mesh.json indices / 3 for a
		 *  payload). */
		int32 Triangle = INDEX_NONE;
		FVector2D Uv{FVector2D::ZeroVector};
	};

	struct FOptions
	{
		/** A registered item: its Setup id ("0x0200014B") or payload or candidate directory name ("takuba"). */
		FString Item;
		ESide Side = ESide::Compare;
		ELighting Lighting = ELighting::Studio;
		EView View = EView::Lit;
		/** Degrees around the item's long axis from its broad face. Held in the world: degrees around the vertical
		 *  from the held item's broad face, 90 looking down its length from behind the hand. */
		double Yaw = 25.0;
		/** Degrees from the broad face toward the item's long axis; past 90 the camera tumbles over its end. Held in
		 *  the world: the camera's elevation above level, within 89 either way. */
		double Pitch = 10.0;
		/** 1 frames the whole item; larger moves the camera in toward Focus. */
		double Zoom = 1.0;
		/** Where along the item's length to aim, 0 (one end) to 1 (the other); negative aims at its centre. Held in the
		 *  world, 0 is the end at the hand and 1 the striking end; a motion aims at the middle of its sweep. */
		double Focus = -1.0;
		/** Exposure in stops: positive brightens. */
		double Exposure = 0.0;
		/** The Remastered payload's and candidate's LOD to draw: 0 the detail mesh, 1 the budget mesh the game draws
		 *  once the item is small on screen (a one-mesh payload has only 0). Framing always follows the detail mesh,
		 *  so the sides compare from the same camera; Pick and the marks read the LOD drawn. */
		int32 Lod = 0;
		int32 Size = 1024;
		/** A loot palette to draw every side in (the palette template wield_item and @ci take), composed as the game
		 *  composes it from the item's weenie, without the client, with the texture changes the weenie's ClothingBase
		 *  makes on the item (#3342); INDEX_NONE draws the default palette. Not with the regions view. */
		int32 Palette = INDEX_NONE;
		/** The palette's shade, 0..1; negative takes the weenie's own (0 when it has none), as @ci does. */
		double Shade = -1.0;
		/** The weenie whose ClothingBase and PaletteBase compose the palette; 0 takes the pair most weenies drawing the
		 *  item share. Without a palette, a weenie here draws its ClothingBase's texture changes alone, as the game
		 *  draws a weenie that sets no palette template (the Totem Buadren); the regions view ignores it. */
		int32 Wcid = 0;
		/** False leaves Classic out of a compare (the authored sides only), when its mesh has not loaded. */
		bool bWithClassic = true;
		/** An element effect on every side drawn, placed by the game's blade solve: hooks from the item's Setup or
		 *  the registered alias that carries that element, the blade from its Classic mesh; at full strength after
		 *  WarmUp seconds. Framing stays the item's geometry. An element or a motion holds the item in the world. The
		 *  element registry's name for it (FAcWeaponElementRegistry, as ParseElement gives it); empty for none. */
		FString Element;
		/** The element's User.Strength, 0..1; below 0 (the default), what the game gives the item: full, or the glow
		 *  card's strength where that card is the whole retail effect (docs/weapon-element-effects.md). */
		double Strength = -1.0;
		EPose Pose = EPose::Item;
		/** World pose: degrees the item's length points above level (toward the striking end); -90 is tip down. */
		double PosePitch = 0.0;
		/** World pose: degrees the item turns about its length; 0 keeps its broad face (a blade's flat) toward yaw 0. */
		double PoseRoll = 0.0;
		/** Seconds the element effect runs before the shot (or the motion) starts, so its steady layers have built. */
		double WarmUp = 2.0;
		EMotion Motion = EMotion::None;
		/** A motion's frames, drawn as one contact sheet, Size per frame. */
		int32 Frames = 12;
		double FramesPerSecond = 15.0;
		/** Seconds into the motion of the first frame, up to 30 (the studio simulates its way there). */
		double Seek = 0.0;
		/** A swing's arc in degrees. */
		double Arc = 120.0;
		/** The motion's pace: 2 swings, runs or sways twice as fast. */
		double Speed = 1.0;
		/** Drawn as numbered rings on every side, 1 first. */
		TArray<FMark> Marks;
	};

	ACBRIDGE_API bool ParseLighting(const FString& Text, ELighting& OutLighting);
	ACBRIDGE_API bool ParseView(const FString& Text, EView& OutView);
	ACBRIDGE_API bool ParseSide(const FString& Text, ESide& OutSide);
	/** none (empty) or an element the weapon element registry names (docs/weapon-element-effects.md, issue #3277), as
	 *  the registry spells it. */
	ACBRIDGE_API bool ParseElement(const FString& Text, FString& OutElement);
	/** The elements ParseElement takes besides none, in the registry's order. */
	ACBRIDGE_API TArray<FString> GetElementNames();
	/** none, swing, run or idle. */
	ACBRIDGE_API bool ParseMotion(const FString& Text, EMotion& OutMotion);
	/** A named world pose into Options: item (its own frame), level (pitch 0), raised (55, as in a melee stance) or down
	 *  (-90, tip down); the roll is left as it is. */
	ACBRIDGE_API bool ParsePose(const FString& Text, FOptions& InOutOptions);

	/** Seconds into the motion of frame Index. */
	ACBRIDGE_API double GetFrameSeconds(const FOptions& Options, int32 Index);

	/**
	 * Render the item. Fails with bOutPending set while its Classic mesh is still loading: call again on a
	 * later frame. The Classic side is skipped (with a note in OutError) when the player's content is not
	 * mounted, so a Remastered shot still works. OutPanels, when given, receives the sides drawn, left to right.
	 * A motion draws one side (a compare draws the Remastered side, else the candidate, else Classic) and OutImage is
	 * its contact sheet, frames left to right then down, numbered from 1; OutFrames, when given, receives each frame.
	 */
	ACBRIDGE_API bool Render(UWorld& World, const FOptions& Options, FImage& OutImage, FString& OutError, bool& bOutPending,
		TArray<ESide>* OutPanels = nullptr, TArray<FImage>* OutFrames = nullptr);

	/**
	 * Compose Options' loot palette ahead of Render, which otherwise reports it pending: the first composition for an
	 * item, palette, shade and weenie runs tools/items/loot_palette.py over the ACE world database and the DATs (a few
	 * seconds), later ones are instant; a weenie without a palette lists its texture changes the same way. True when
	 * there is nothing to compose; fails with bOutPending set while it composes, or with OutError (the item has no loot
	 * palettes, no such template, no ACE world dump, a shipping build).
	 */
	ACBRIDGE_API bool ResolvePalette(const FOptions& Options, FString& OutError, bool& bOutPending);

	/** A loot palette an item offers: its palette template (FOptions::Palette) and ACE's name for it, empty when ACE
	 *  has none. */
	struct FPaletteChoice
	{
		int32 Template = INDEX_NONE;
		FString Name;
	};

	/**
	 * The loot palettes Item offers (its weenie's ClothingBase's templates, by template), for a picker; Wcid 0 takes the
	 * default weenie, as FOptions::Wcid does. Listed once per item and weenie (a few seconds, through
	 * tools/items/loot_palette.py), then instant. Fails with bOutPending set while it lists, or with OutError (the item
	 * has no loot palettes, no ACE world dump, a shipping build).
	 */
	ACBRIDGE_API bool ListPalettes(const FString& Item, int32 Wcid, TArray<FPaletteChoice>& OutChoices, FString& OutError,
		bool& bOutPending);

	/**
	 * The surface under a point of a picture Render drew for Options (0..1 across the whole image). Panels is the
	 * sides that picture showed, left to right (Render's OutPanels). False when the point misses.
	 */
	ACBRIDGE_API bool Pick(const FOptions& Options, const FVector2D& ImagePoint, TConstArrayView<ESide> Panels, FMark& OutMark);

	/** The mark drawn nearest a point of the picture, if one is within about a ring's width of it; else INDEX_NONE. */
	ACBRIDGE_API int32 FindMark(const FOptions& Options, const FVector2D& ImagePoint, TConstArrayView<ESide> Panels);

	/** Write Options.Marks beside a saved shot (<png>.marks.json): each mark's mesh, triangle with its corners,
	 *  position, normal and UV. The path, or empty on failure. */
	ACBRIDGE_API FString SaveMarks(const FOptions& Options, const FString& PngPath);

	/** Write a PNG under Saved/Screenshots/<platform>/ItemStudio; the full path, or empty on failure. */
	ACBRIDGE_API FString Save(const FImage& Image, const FString& Stem);

	/** The default file stem for these options. */
	ACBRIDGE_API FString DefaultStem(const FOptions& Options);

	/** "slug setup" lines for every registered item, "(candidate)" after those with one. */
	ACBRIDGE_API FString DescribeItems();

	/** The batch list's entry for every item with a candidate under review. */
	inline constexpr const TCHAR* CandidatesBatch = TEXT("candidates");

	/** The directory names of every registered item (one per payload or candidate), sorted; only those of one
	 *  remaster batch ("batch-03") when Batch is not empty, or those with a candidate for CandidatesBatch. */
	ACBRIDGE_API TArray<FString> ListItemNames(const FString& Batch = FString());

	/** The remaster batches the registrations name, sorted (oldest first), then CandidatesBatch when any item has
	 *  a candidate. */
	ACBRIDGE_API TArray<FString> ListBatches();
}
