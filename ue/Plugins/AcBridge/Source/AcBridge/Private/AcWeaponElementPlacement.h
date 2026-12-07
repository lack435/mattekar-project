#pragma once

#include "AcWeaponElement.h"
#include "Math/Color.h"

struct FAcEnvironmentPresentationState;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UNiagaraComponent;
class UNiagaraSystem;

/**
 * Placing a Remastered element effect on a weapon (docs/weapon-element-effects.md): the element's system and overlay,
 * and the parameters both take from the solved blade. Shared by the game (UAcWeaponElementDomain) and the item studio,
 * so a studio shot draws the effect as the game places it.
 */
namespace AcWeaponElement
{
	/** The element's system's asset path; null for None. */
	const TCHAR* GetSystemPath(EAcWeaponElement Element);

	/** The element's overlay material's asset path (frost's hoarfrost, acid's wet coat); null for an element without one. */
	const TCHAR* GetOverlayPath(EAcWeaponElement Element);

	/** The element's system, loaded; null for None or when it does not load. */
	UNiagaraSystem* LoadSystem(EAcWeaponElement Element);

	/** The element's world system's asset path (FAcWeaponElementEntry::WorldSystemPath); null when it has none. */
	const TCHAR* GetWorldSystemPath(EAcWeaponElement Element);

	/** The element's world system, or null when it has none or it is missing. */
	UNiagaraSystem* LoadWorldSystem(EAcWeaponElement Element);

	/** The element's overlay material, loaded; null for an element without one or when it does not load. */
	UMaterialInterface* LoadOverlay(EAcWeaponElement Element);

	/** How far along the weapon the element reaches (its registry entry's extent; FAcWeaponElementRegistry): lightning's
	 *  retail emitter is usually a single point at the head, so it electrifies the whole weapon beyond the hand; most
	 *  reach as far as their hooks mark. */
	EBladeExtent GetBladeExtent(EAcWeaponElement Element);

	/** Whether the element is drawn on a crystal weapon's crystal alone (quiddity: its registry entry's crystal), its
	 *  profile the crystal's (FollowCrystal) rather than the metal's. */
	bool IsDrawnOnCrystal(EAcWeaponElement Element);

	/** Whether the element's system draws the weapon's light itself (hollow: its entry's replaces_lights), so the weapon's own retail lights go
	 *  dark while its effect presents and come back when it goes. */
	bool ReplacesWeaponLights(EAcWeaponElement Element);

	/** How see-through the element's weapon draws at least while its effect presents, on AC's scale (0 opaque, 1
	 *  invisible); 0 for an element that leaves it as the client draws it. */
	float GetWeaponTranslucency(EAcWeaponElement Element);

	/** 0 for a flat blade, 1 for a round head or shaft, judged from the half-extents as the element systems judge it. */
	float GetRoundness(const FBlade& Blade);

	/** The blade's sources for an overlay: each in the effect's frame (cm) with, in W, its radius: an end piece's own
	 *  (a bow's tip crystal), otherwise the metal's at the profile station nearest it (a sword's guard, a whole orb),
	 *  which an overlay scales its effect by. */
	TArray<FVector4f> GetOverlayHooks(const FBlade& Blade);

	/** Put Component (attached to the weapon's root) on Blade and hand its system the blade's User parameters. */
	void PlaceEffect(UNiagaraComponent& Component, const FBlade& Blade);

	/** The effect's fade, 0..1 (User.Intensity): in and out with the retail emitters' running state. */
	void SetIntensity(UNiagaraComponent& Component, float Intensity);

	/** How much of the element the weapon carries, 0..1 (User.Strength): 1 for the full effect, less for a weapon whose
	 *  retail effect is only the element's glow card (FAcWeaponElementClaim). */
	void SetStrength(UNiagaraComponent& Component, float Strength);

	/** The air's velocity at the weapon, cm/s in world space (User.Wind): what shed layers drift with (#3308). */
	void SetWind(UNiagaraComponent& Component, const FVector& WindCmPerSecond);

	/** How much of the wind reaches the player, 0 to 1: all of a dungeon's breeze, none in an ordinary interior, otherwise what shelter leaves. */
	float GetWindExposure(const FAcEnvironmentPresentationState& Environment);

	/** The colour the weapon's table row names (User.Tint, FAcWeaponElementClaim::Tint): alpha 1 for a row's colour, 0
	 *  (transparent) for none, where the system keeps its own. */
	void SetTint(UNiagaraComponent& Component, const FLinearColor& Tint);

	/** The same colour for the element's overlay (its "Tint" vector parameter): an overlay that reads it colours itself
	 *  as the system does (stormwood's veins), one that does not ignores it. */
	void SetOverlayTint(UMaterialInstanceDynamic& Overlay, const FLinearColor& Tint);

	/** The ground's height under the weapon, world Z in cm (User.Ground): where falling layers settle and pool. */
	void SetGround(UNiagaraComponent& Component, float GroundZ);

	/** The slope of that ground, its world unit normal (User.GroundNormal, #3276; straight up where none was found): what
	 *  lands lies flat on a hillside instead of half buried in it. */
	void SetGroundNormal(UNiagaraComponent& Component, const FVector& Normal);

	/** The way the weapon's wielder faces, a level unit vector in world space (User.Facing): what a layer that looks
	 *  somewhere (soulbound's face) looks along, rather than at the camera. */
	void SetFacing(UNiagaraComponent& Component, const FVector& Facing);

	/** Where an arc off the weapon could land (User.ArcTarget, #3276): a nearby surface's world point in XYZ (cm), W 1
	 *  when one was found and 0 when nothing is in reach. */
	void SetArcTarget(UNiagaraComponent& Component, const FVector4f& Target);

	/** Where the blade or its flame touches a surface now (User.Contact, #3276: AcWeaponElementWorld::FindContact), W 1
	 *  while it does and 0 when not, and that surface's world unit normal (User.ContactNormal): what marks a wall, a tree
	 *  or the ground lies on it. */
	void SetContact(UNiagaraComponent& Component, const FVector4f& Contact, const FVector& Normal);

	/** The wielder's last strike (User.Hit, #3276): the struck target's world point in XYZ (cm) and the seconds since
	 *  the blow landed in W (large when it has struck nothing); the bone under it (User.HitBone, world cm), which the
	 *  struck point stands out from toward the blade; and whether it was a critical hit (User.HitCritical, 1 or 0), so
	 *  the big look stays for the blows that earn it. */
	void SetHit(UNiagaraComponent& Component, const FVector4f& Hit, const FVector& Bone, bool bCritical);

	/** How many of the wielder's recent blows a system is handed (User.RecentHit0..). */
	inline constexpr int32 RecentHitCount = 3;

	/** The wielder's recent blows, newest first, each the bone under it (world cm, following it as the creature moves) in
	 *  XYZ and the seconds since it landed in W; a slot with no blow has a million in W. Something left on a wound finds
	 *  its own blow among them by its age, so it stays on its limb after another blow lands (frost's crystals stand for
	 *  two seconds; a fast weapon lands a blow every second or less, user). Up to RecentHitCount are handed. */
	void SetRecentHits(UNiagaraComponent& Component, TConstArrayView<FVector4f> Hits);

	/** Start the effect's hero moment now (User.HeroAt: the world time it starts), for review and capture. */
	void PlayHeroMoment(UNiagaraComponent& Component);

	/** True when System declares User.Strength. One that does not draws every weapon at full strength, so a weapon
	 *  that should draw weaker keeps its retail effect instead. */
	bool ReadsStrength(const UNiagaraSystem& System);

	/** True when System declares User.Tint (a linear colour). One that does not draws its own colour, so a weapon whose
	 *  row names a colour keeps its retail effect instead. */
	bool ReadsTint(const UNiagaraSystem& System);

	/** True when System declares User.Ground (a float); only those are handed it, so no other effect pays for the trace. */
	bool ReadsGround(const UNiagaraSystem& System);

	/** True when System declares User.GroundNormal (a vector); only those are handed it. */
	bool ReadsGroundNormal(const UNiagaraSystem& System);

	/** True when System declares User.Facing (a vector); only those are handed it. */
	bool ReadsFacing(const UNiagaraSystem& System);

	/** True when System declares User.ArcTarget (a vector 4); only those pay for the traces that find it. */
	bool ReadsArcTarget(const UNiagaraSystem& System);

	/** True when System declares User.Contact (a vector 4); only those pay for the trace that finds it. */
	bool ReadsContact(const UNiagaraSystem& System);

	/** True when System declares User.Hit (a vector 4); only those are told where their wielder struck. */
	bool ReadsHit(const UNiagaraSystem& System);

	/** The blade's profile for an overlay (FBlade::Profile, effect frame cm): where the metal is at each station, so an
	 *  overlay can tell its middle from its edges (hollow's void, inset from the head's outline). */
	TArray<FVector4f> GetOverlayProfile(const FBlade& Blade);

	/** Drive an overlay from a placed effect. Its blade frame and hooks (GetOverlayHooks) are in world space (from the
	 *  component along its +X), so drive it again whenever the weapon moves; the profile (GetOverlayProfile) stays in
	 *  the effect frame, with the frame's width axis beside it. */
	void DriveOverlay(UMaterialInstanceDynamic& Overlay, const UNiagaraComponent& Component, float Intensity,
		float Strength, float BladeLengthCm, float Roundness, TConstArrayView<FVector4f> Hooks,
		TConstArrayView<FVector4f> Profile);
}
