#pragma once

#include "Containers/ArrayView.h"
#include "Containers/StaticArray.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Math/Vector4.h"

/** A Remastered weapon element: an index into the element registry (FAcWeaponElementRegistry,
 *  Resources/Effects/weapon_element_systems_v1.json, #3570), 1 for its first entry; None for no element. The
 *  registry names each one and says where its system lives and how it is placed, so an element needs no code. */
enum class EAcWeaponElement : uint8
{
	None,
};

/**
 * Remastered elemental weapon effects (issue #3244). An elemental weapon is its own Setup whose retail particle
 * emitters draw the element; each element is a small emitter vocabulary shared by about 500 weapon Setups
 * (FAcWeaponElementTable says which emitter draws which element). These helpers turn what the client runs into the
 * effect's placement: the blade (or head) the effect hugs, solved from the weapon's mesh and the emitters' hooks.
 */
namespace AcWeaponElement
{
	/** One step of the simulation an effect is warmed up by as it comes back into view (#9748), seconds. */
	inline constexpr double WarmUpTickSeconds = 0.1;
	/** The longest warm-up, seconds: by then every look has built up to its steady state. */
	inline constexpr double MaxWarmUpSeconds = 2.0;

	/** The warm-up steps for an effect whose weapon has shown its element for ShownSeconds. One that only just caught
	 *  still builds up from nothing. */
	inline int32 GetWarmUpTicks(double ShownSeconds)
	{
		return static_cast<int32>(FMath::Clamp(ShownSeconds, 0.0, MaxWarmUpSeconds) / WarmUpTickSeconds);
	}

	/** The registry's name for Element ("fire", "lostlight"), "none" for None or one it does not have. Valid until the
	 *  registry is reloaded. Defined with the registry (AcWeaponElementRegistry.cpp). */
	const TCHAR* GetName(EAcWeaponElement Element);

	/** How far along the weapon an effect reaches. */
	enum class EBladeExtent : uint8
	{
		/** The stretch the retail hooks mark, from a little before the nearest one (or just past a guard). */
		Hooks,
		/** Everything beyond the hand: just past a guard, otherwise from the grip, to the striking end. For an element
		 *  whose retail emitter is usually one point (lightning), where the hooks only say which end strikes. */
		WholeWeapon,
		/** The whole weapon beyond the hand and back past it as far as a hook reaches: a bow's lower limb, a claw's
		 *  blades behind the fist (stormwood, whose look covers the wood everywhere retail runs it). */
		WholeWeaponAndHooks,
		/** The whole weapon beyond the hand and, for one held partway along it (a bow at its middle), back past the
		 *  hand to its near end too, wherever retail's emitters sit: a bow tip to tip (the Singularity spiral, which
		 *  winds round the whole weapon). */
		EndToEnd,
		/** A held orb, a ball with no long axis: the blade runs through the mesh's bounds' middle out from the hand, as
		 *  long as the ball is across, and every hook becomes its centre (retail's hooks sit off to one side of an orb,
		 *  a few centimetres apart: the Orb of Black Fire, #3299). */
		Orb,
		/** A wand's or sceptre's head: the mesh round the retail hooks, as a held orb (Orb), so a look made for a long
		 *  blade gathers round the head instead of along the shaft (the Wand of Black Fire, #3299). */
		Head,
		/** The front of a long thin weapon, its last stretch to the striking end: an arrow's head and the shaft behind it,
		 *  where retail's lightning arcs (the lightning ammo, #3567; the head alone was too small). */
		Tip,
	};

	/** Stations the blade profile samples, evenly from the blade's start (the first) to its tip (the last). */
	inline constexpr int32 BladeProfileStations = 9;

	/** Retail hook points an effect is handed (a bow's tips and grip, an axe's head): where a glow card sits. */
	inline constexpr int32 MaxBladeHooks = 4;

	/** Gaps an effect is handed between a weapon's floating pieces (FBlade::BridgeStarts). */
	inline constexpr int32 MaxBladeBridges = 6;

	/** Where the effect lives, in the weapon actor's local frame (centimetres, unscaled). The effect's own frame
	 *  puts the blade along +X from Start, its flat across Y (WidthAxis) and its thickness along Z. */
	struct FBlade
	{
		FVector Start = FVector::ZeroVector;
		FVector Axis = FVector::ForwardVector;
		FVector WidthAxis = FVector::RightVector;
		double LengthCm = 0.0;
		/** The whole stretch's extent about one straight line: a curved blade's bow widens it. */
		double HalfWidthCm = 0.0;
		double HalfThicknessCm = 0.0;
		/** The metal itself at each station, in the effect's frame: its centre across Y and Z, then its half-width and
		 *  half-thickness. It follows a curved blade, a tapering tip or a staff's head where one line cannot. */
		TStaticArray<FVector4f, BladeProfileStations> Profile{InPlace, 0.0f, 0.0f, 0.0f, 0.0f};
		/** The same, of the metal at each station itself rather than the stretch around it: a curved bow limb's run
		 *  and a spike beside it do not widen it, so what hangs from an edge (blood's beads) stays on the limb. */
		TStaticArray<FVector4f, BladeProfileStations> CoreProfile{InPlace, 0.0f, 0.0f, 0.0f, 0.0f};
		/** The profile is the crystal's, not the metal's (FollowCrystal): a station with no crystal has no extent. */
		bool bCrystalProfile = false;
		/** The effect's sources, from the retail hooks, in the effect's frame (XYZ, cm from Start: along the blade, across
		 *  its flat, through it); nearly coincident hooks merged, spread along the blade when there are more than fit;
		 *  HookCount of them are set. Retail sets a hook at the base of an end piece (a bow's tip crystal, a staff's
		 *  crown) and draws a card big enough to cover it, so a hook in the weapon's outer stretch moves onto the mesh
		 *  beyond it, and W is that piece's radius; elsewhere W is 0 (the metal's own profile applies). */
		TStaticArray<FVector4f, MaxBladeHooks> Hooks{InPlace, FVector4f(0.0f, 0.0f, 0.0f, 0.0f)};
		int32 HookCount = 0;
		/** The gaps between the weapon's separate pieces (an axe's crescent and its haft, a sword's floating blade and
		 *  its hilt), in the effect's frame: BridgeCount gaps, each from BridgeStarts to BridgeEnds (FindBridges). Each
		 *  gap's far side also has a landing span: BridgeLefts and BridgeRights are points on the same piece either side
		 *  of BridgeEnds, so a fan of threads can spread across it. None for a weapon of one piece. */
		TStaticArray<FVector3f, MaxBladeBridges> BridgeStarts{InPlace, FVector3f::ZeroVector};
		TStaticArray<FVector3f, MaxBladeBridges> BridgeEnds{InPlace, FVector3f::ZeroVector};
		TStaticArray<FVector3f, MaxBladeBridges> BridgeLefts{InPlace, FVector3f::ZeroVector};
		TStaticArray<FVector3f, MaxBladeBridges> BridgeRights{InPlace, FVector3f::ZeroVector};
		int32 BridgeCount = 0;
	};

	/**
	 * Solve the blade from the weapon's mesh (its current placement, local cm) and the element emitters' hooks
	 * (the same frame). The blade runs along the mesh's long axis, toward the end that reaches clearly farther from
	 * the grip (the actor origin); a near-symmetric weapon is oriented toward its hooks (retail places them on the
	 * striking end). It runs from just beyond an identifiable sword guard, otherwise a little before the nearest
	 * hook (from the grip for EBladeExtent::WholeWeapon), to the mesh's far end. Width and thickness come from that stretch, excluding the guard, and the profile
	 * from the mesh around each station. Without a usable mesh it spans the hooks themselves, with a straight
	 * profile of that width. False when there is no hook. MeshTriangles index MeshVerticesCm in threes: with them, a
	 * source in open air beside the mesh moves onto it (#3276); without them, none moves.
	 */
	bool SolveBlade(TConstArrayView<FVector> HooksCm, TConstArrayView<FVector3f> MeshVerticesCm, EBladeExtent Extent,
		FBlade& OutBlade, TConstArrayView<uint32> MeshTriangles = {});

	/**
	 * Make Blade's profile the crystal's, for a look drawn on a crystal weapon's crystal alone (quiddity: a floating
	 * crescent and not its haft): each station the bounds of the CrystalPointsCm near it (points across the crystal,
	 * in the frame SolveBlade took the mesh in), and where there are none, the nearest crystal station's centre with no
	 * extent. False,
	 * leaving the profile as it is, when no crystal point lies on the blade.
	 */
	bool FollowCrystal(TConstArrayView<FVector3f> CrystalPointsCm, FBlade& InOutBlade);

	/**
	 * Fill Blade's bridges (a solved blade's frame) from the weapon's mesh: its vertices as SolveBlade took them and
	 * its triangles. The mesh splits into pieces that share no vertex (a Quiddity axe's haft, crescent and pommel
	 * crystal float apart). For each pair of pieces that do not touch, a gap runs from a piece's free end (the
	 * farthest vertex either way along its own length) to the nearest point on the other: the shortest such, and a
	 * second from another end well away from it (an axe's shaft cap to its crescent, and the crescent's lower tip to
	 * the shaft). A gap of a centimetre or two is a seam, and one passing through a third piece (a dagger's blade to
	 * its pommel) is none. The pairs' first gaps, shortest first, then the second ones, up to MaxBladeBridges. Each gap's
	 * landing span runs across the far piece's surface either side of where it lands, in the weapon's flat. None for a
	 * mesh of one piece or pieces that touch. The mesh is the one drawn: a Remastered replacement's when it shows.
	 */
	void FindBridges(TConstArrayView<FVector3f> MeshVerticesCm, TConstArrayView<uint32> MeshIndices, FBlade& InOutBlade);
}
