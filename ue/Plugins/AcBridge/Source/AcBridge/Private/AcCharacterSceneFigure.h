#pragma once

#include "AcCharacterLookDomain.h"
#include "AcCharacterSceneGestures.h"
#include "Misc/Optional.h"
#include "UObject/Object.h"
#include "AcCharacterSceneFigure.generated.h"

class AActor;
class UDecalComponent;
class UMaterialInterface;
class UAcBridgeSubsystem;
class UAcWorldStreamer;
class UWorld;

/** How a figure is shown, beyond its look. */
struct FAcCharacterSceneStance
{
	/** Nobody known: lit from behind only. */
	bool bShadowed = false;
	/** Turned and lit the other way round, for a bow: carried in the left hand, it would hang across the view. */
	bool bMirrored = false;
	/** With its shield or crossbow raised, which would hide the face: how far it turns to look past, instead of the place's
	 *  own turn. */
	TOptional<double> Turn;
	/** Retail's combat style it stands ready in, with its weapon in hand; 0 at ease. */
	uint32 Style = 0;
};

/** A dressed body with what it holds. */
USTRUCT()
struct FAcCharacterSceneBody
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	TObjectPtr<AActor> Actor;
	/** By FAcComposedLook::Held's index; null while an item's model still loads. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<AActor>> Held;
	TArray<bool> HeldDressed;
	bool bDressed = false;
	/** The cloaked shape for nobody this PC has seen: no rig, so nothing on it moves or is held. */
	bool bUnknown = false;
	bool bEmittersPending = true;
	/** All it wears can be drawn; until then, since when it has only waited for that. */
	bool bDrawable = false;
	double DrawableSeconds = 0.0;
	double NextEmitterSeconds = 0.0;
	/** The soft dark under the body and under each foot, where the ground is too shaded to take a shadow. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UDecalComponent>> Shadows;
	/** Mesh bones of the head and what rides it; empty for a body whose head is not where a person's is. */
	TArray<int32> HeadBones;
	float HeadYaw = 0.0f;
};

/** What a body that stood was made of. */
USTRUCT()
struct FAcCharacterSceneBodyAssets
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	TArray<TObjectPtr<UObject>> Assets;
};

/** A body dressed before it is asked for, or one that stood and may be asked for again; out of sight. */
USTRUCT()
struct FAcCharacterSceneReadyBody
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	FAcCharacterSceneBody Body;
	FAcComposedLook Look;
	/** The character it is. */
	int64 Key = 0;
	bool bWhole = false;
};

/**
 * The character standing in a character scene (#9476): the body and held items of a look, in the main view and lit by
 * the scene. A new look is dressed out of sight until whole and stands when the scene says so (TakeNext), so a switch
 * never shows a bare body, an empty spot or a figure in another's town. A body that only changes its dress then takes
 * it where it stands, its clip running on; any other gives way to the new one, which goes on from its pose. The
 * character screens place and turn it.
 */
UCLASS()
class UAcCharacterSceneFigure final : public UObject
{
	GENERATED_BODY()

public:
	/** The look to stand here next; unset for nobody. Key names the character it is, whose body is then kept for the next
	 *  time (KeepReady); 0 for one that is seen once. */
	void SetLook(TOptional<FAcComposedLook> InLook, const FAcCharacterSceneStance& InStance = FAcCharacterSceneStance(),
		int64 Key = 0);
	/** Key's body stands here, is on its way, or is ready or being made so. */
	bool Holds(int64 Key) const;
	/** Dresses Key's body out of sight, a little a frame while nothing else is on its way. */
	void MakeReady(int64 Key, FAcComposedLook InLook);
	/** A body is being made ready. */
	bool IsMakingReady() const;
	/** The bodies to keep out of sight; every other one goes. */
	void KeepReady(TConstArrayView<int64> Keys);
	/** The looks have changed: no body dressed so far is any character's now, but for the one shown if it is to be kept. */
	void ForgetReady(bool bKeepShown = false);
	/** The stance of the figure standing now. */
	const FAcCharacterSceneStance& GetStance() const { return ShownStance; }
	/** How far the one standing is turned from the camera, SpotTurn being the usual at this place: another stance turns it
	 *  there softly, as it takes that up. */
	double FindStandTurn(double SpotTurn) const;
	/** What the one standing wears; null while nobody stands. */
	const FAcComposedLook* GetShownLook() const { return ShownLook.GetPtrOrNull(); }
	/** Once a frame, with the feet's place and facing, the camera the figure looks toward and SpotTurn; bMayMove lets it do more
	 *  than stand, bTakeNow has the next look stand as soon as it is dressed. */
	void Update(UWorld& World, UAcBridgeSubsystem& Subsystem, const FTransform& Place, const FVector& Eye, double SpotTurn,
		bool bMayMove, bool bTakeNow);
	/** Once a frame after Update, with the place's own Ground under the figure: lifts it so that no stone of Landblock's paving
	 *  hides any of its soles. */
	void StandOnPaving(const UAcBridgeSubsystem& Subsystem, const UAcWorldStreamer& Streamer, uint32 Landblock, const FVector& Ground,
		float DeltaSeconds);
	/** How far over the ground it stands, in centimetres. */
	double GetPavingRise() const { return PavingRise; }
	/** The figure was just chosen: it nods once it stands. */
	void Greet() { Gestures.Greet(); }
	void TryGesture(uint32 Command) { Gestures.Try(Command); }
	/** The look set last is the one standing. */
	bool IsWhole() const { return !bChanging; }
	/** The look set last is dressed and could stand now, whether it stands yet or not. */
	bool IsNextWhole() const { return bChanging ? bNextWhole && !WaitsForEase() : !bRestoring; }
	/** The look set last takes the place of the one standing, if it is dressed. */
	void TakeNext(UAcBridgeSubsystem& Subsystem);
	/** The one standing leaves; whoever was asked for comes once dressed. */
	void Leave();
	/** Somebody stands here. */
	bool IsShown() const { return Shown.Actor != nullptr; }
	void Turn(float DeltaDegrees);
	/** The next one stands facing as the scene places it, however far the one standing is turned. */
	void ResetTurn() { bTurnBack = true; }
	float GetTurn() const { return YawDegrees; }
	/** Nobody stands here, from now until SetLook. */
	void Clear();
	/** Enables custom-depth writes on figure meshes only while the veil needs them (#9738). */
	void SetCustomDepth(bool bNeeded);
	/** Appends the figure's body and held actors so world-light traces never treat the figure as a wall (#9738). */
	void AppendActors(TArray<const AActor*>& OutActors) const;

private:
	/** Brings Body, out of sight, closer to all of the look Of; true once it is. */
	bool Dress(UWorld& World, UAcBridgeSubsystem& Subsystem, const FTransform& Place, const FAcComposedLook& Of,
		FAcCharacterSceneBody& Body);
	/** The one standing is to change its stance or what it holds: like retail's, it goes to standing at ease for that. */
	bool ChangesStance() const;
	bool WaitsForEase() const { return ChangesStance() && !Gestures.IsAtEase(); }
	/** How far Of turns the figure from the camera, as far as it has been taken up. */
	double FindStanceTurn(const FAcCharacterSceneStance& Of, double SpotTurn) const;
	/** Shown is whole: it comes into view. */
	void Reveal(UAcBridgeSubsystem& Subsystem);
	/** Has every body dressed again once the world's answer for a character's body has changed (its setting, its content). */
	void RefreshBodies(UAcBridgeSubsystem& Subsystem);
	/** Puts the look on the body standing, what it holds from Next, which has shown that all of it is loaded; false: it
	 *  needs another body. */
	bool RedressShown(UAcBridgeSubsystem& Subsystem);
	/** To stands as From does: as far through the idle, the head turned as far. */
	static void TakePose(const FAcCharacterSceneBody& From, FAcCharacterSceneBody& To);
	/** Hangs what a body holds on its rig. */
	static void Attach(const FAcComposedHeldItem& Item, AActor& Held, const FAcCharacterSceneBody& Body);
	void AttachEffects(UAcBridgeSubsystem& Subsystem, FAcCharacterSceneBody& Body, uint32 SetupId);
	void LookTowards(FAcCharacterSceneBody& Body, const FVector& Eye, float DeltaSeconds) const;
	void GroundShadows(FAcCharacterSceneBody& Body);
	/** Points on the undersides of the feet of the one standing, seen from its place and turned as it is; false while its body
	 *  cannot say. */
	bool FindSoles(const UAcBridgeSubsystem& Subsystem, TArray<FVector>& OutSoles) const;
	/** Dress, for nobody this PC has seen. */
	bool DressUnknown(UWorld& World, const FTransform& Place, FAcCharacterSceneBody& Body) const;
	/** Body can be drawn without waiting for its pipelines, or has waited long enough. */
	static bool IsDrawable(FAcCharacterSceneBody& Body);
	/** Body writes custom depth: for the veil while that is up, and always for a cloak, whose light edge is found by it. */
	bool WritesCustomDepth(const FAcCharacterSceneBody& Body) const { return bCustomDepth || Body.bUnknown; }
	static void Destroy(FAcCharacterSceneBody& Body);
	/** Everything Body is made of is lit and seen as the figure. */
	void Present(const FAcCharacterSceneBody& Body) const;
	static void SetHidden(const FAcCharacterSceneBody& Body, bool bHidden);
	/** Out of sight with Body: kept ready when it is a character's and whole, else gone. */
	void PutAway(FAcCharacterSceneBody& Body, int64& Key, const TOptional<FAcComposedLook>& Of, bool bWhole);
	/** Holds on to what Body is made of, so the player finds it at once when they come back to it. */
	void KeepAssets(const FAcCharacterSceneBody& Body);

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> ShadowMaterial;

	UPROPERTY(Transient)
	FAcCharacterSceneBody Shown;
	UPROPERTY(Transient)
	FAcCharacterSceneBody Next;
	/** Newest last. */
	UPROPERTY(Transient)
	TArray<FAcCharacterSceneReadyBody> Ready;
	/** Who Shown and Next are; 0 for no character. */
	int64 ShownKey = 0;
	int64 NextKey = 0;
	/** The last few bodies that stood, newest last. */
	UPROPERTY(Transient)
	TArray<FAcCharacterSceneBodyAssets> Kept;
	TOptional<FAcComposedLook> Look;
	FAcCharacterSceneStance Stance;
	FAcCharacterSceneStance ShownStance;
	/** The look Shown wears. */
	TOptional<FAcComposedLook> ShownLook;
	FAcCharacterSceneGestures Gestures;
	float YawDegrees = 0.0f;
	/** FindSoles' as SolesOf last stood without a gesture. */
	TArray<FVector> Soles;
	TWeakObjectPtr<const AActor> SolesOf;
	/** How far the stones lift it over PavingGround. */
	double PavingRise = 0.0;
	double PavingRiseRate = 0.0;
	/** Where PavingRise is going, and the way the figure faced when that was found. */
	double PavingRiseWanted = 0.0;
	double PavingYaw = 0.0;
	FVector PavingGround{FVector::ZeroVector};
	/** What is left of the turn from the last stance to this one, in degrees. */
	float TurnLeft = 0.0f;
	float TurnLeftRate = 0.0f;
	/** The body standing has just taken another stance. */
	bool bStanceTaken = false;
	bool bChanging = false;
	/** Next is all there, out of sight. */
	bool bNextWhole = false;
	bool bTurnBack = false;
	/** Shown lost its mesh and is being dressed anew. */
	bool bRestoring = false;
	/** UAcCharacterPresentationDomain::GetPreviewBodyRevision the bodies were dressed at. */
	uint32 BodyRevision = 0u;
	/** The body standing still waits for its other mesh. */
	bool bShownStale = false;
	/** The shown body has not drawn a frame yet. */
	bool bNewBody = false;
	/** But for a cloak, custom depth is needed only while UAcCharacterSceneVeil hides the place (#9738). */
	bool bCustomDepth = true;
};
