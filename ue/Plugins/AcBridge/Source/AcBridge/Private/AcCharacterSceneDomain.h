#pragma once

#include "AcCharacterSceneFraming.h"
#include "AcDomain.h"
#include "Containers/ArrayView.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Misc/DateTime.h"
#include "Misc/Optional.h"
#include "Templates/PimplPtr.h"
#include "AcCharacterSceneDomain.generated.h"

class ACameraActor;
class UAcCharacterSceneFigure;
class UAcCharacterSceneLights;
class UAcCharacterSceneVeil;
class UAcWorldStreamer;
struct AcBridgeFrame;
struct FAcCharacterSceneStance;
struct FAcCharacterSceneState;
struct FAcComposedLook;

/**
 * The world behind character select (#9476). While a scene is shown, the domains that draw the outdoors
 * (UAcDomain::DrawsCharacterScene) are dispatched a stand-in frame, one still player at the heritage's spot, in a
 * smaller streamed window, so the ground, buildings, plants, sky and light are the game's own and unchanged. Every
 * other domain keeps the session's frame and stays out of the world.
 */
UCLASS()
class UAcCharacterSceneDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	/** Follows the character selected at the character list, while AcCharacterScreens::IsEnabled. */
	void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	void OnBridgeLost() override;

	/**
	 * Shows Heritage's scene (0: unknown). Its figure stands as soon as it is dressed, alone in the dark while the place
	 * is built out of sight; the place then comes up around it. A later one takes over from the one shown in a short fade
	 * once it is dressed, together with its place when that stands; else the place follows in a fade of its own.
	 */
	void Show(uint32 Heritage);
	/**
	 * Character create's way in: Place's scene (a heritage, as Show takes) with a body of Heritage that no record holds,
	 * while the creator is up. Call it when the
	 * choices change, not every frame: each call dresses a new body out of sight, and the one standing stays until that
	 * is whole. The character list takes the figure back by itself. Nothing happens while the scene is switched off.
	 */
	void ShowLook(uint32 Place, uint32 Heritage, FAcComposedLook Look, const FAcCharacterSceneStance& Stance);
	/**
	 * The heritages whose places the screen may ask for, most likely first. They are made ready one at a time once the
	 * one shown stands, while memory allows, and stay up, so going to one is a short fade. Call it when the list
	 * changes. It stops when a character enters the world, whose first frame lets go of them all.
	 */
	void WantPlaces(TConstArrayView<uint32> Heritages, int32 AheadCount = MAX_int32);
	/** The pointer or the focus is on the choice of Heritage's place, or on none (0): it is made ready first. */
	void PointAt(uint32 Heritage);
	/** Shows a spot that is in no table, to compose one (ac.CharacterScene.Show). */
	void TrySpot(const struct FAcCharacterSceneSpot& Spot);
	/** Ends the scene; the domains let go of its world on the next frame. */
	void Hide();
	/** A place is asked for, and its world is there from the next frame on. */
	bool IsShown() const { return bShown; }
	/** The view shows a figure (or the frame held from one), its place whole or still out of sight. */
	bool IsReady() const;
	/** A figure will stand in the view shortly, and none does yet. */
	bool IsComing() const;
	/** The scene's last frame covers the world's first ones, for portal space to come up over; EndEntryCover lets it go. */
	bool CoversEntry() const;
	void EndEntryCover();
	/** Portal space takes that frame in (AcTeleportGatePortalVisualMath.h, FPortalEntryVisual). */
	void PullEntryCover(float Warp, const FLinearColor& Motion);
	/** The view does not show the character asked for yet, and has not for long enough to say so. */
	bool IsOnTheWay() const;
	/** The name of the place still being built that the player asked for; empty while there is none, or it has no name. */
	FText FindPlaceOnTheWay() const;
	/** The figure of the screen before (the list's, the creator's) is still going, and the next screen's words wait for it. */
	bool IsFigureLeaving() const;
	/** The view has something of the scene to draw. */
	bool DrawsView() const;
	/** The place's stage is in the view, whole or dark: the server list lets the view show through from here on. */
	bool IsStageInView() const;
	/** Whether anyone was played with the account chosen on the server list; unset until that is known. */
	TOptional<bool> FindLastPlayed() const;
	/** The character the server list found for AccountScope, if still current; false otherwise. */
	bool FindServerListLastPlayed(const FString& AccountScope, uint32& OutCharacterId, FString& OutName) const;
	/** The place shown is whole and has come up. */
	bool IsPlaceInView() const;
	/** Where across the view the figure stands, 0 to 1: the middle of what the screen's panels leave free. */
	void SetFigureFraction(float Fraction) { FigureFraction = Fraction; }
	/** How much of the view's height the screen covers over the figure and under it, 0 to 1: it stands between the two.
	 *  Nothing over it leaves the head where the figure's usual size puts it. */
	void SetCover(float Over, float Under) { Cover = FVector2f(Over, Under); }
	void TurnFigure(float DeltaDegrees);
	/** Has the figure play one of retail's motion commands, to try it. */
	void TryGesture(uint32 Command);
	/** How far it has been turned from the way it stood (-180 to 180). */
	float GetFigureTurned() const;
	/** The body ShowLook asked for is standing or on its way; false once something else has taken its place. */
	bool IsShowingLook() const { return bShown && Figure && FollowedGid == INDEX_NONE; }
	/** The heritage whose place is shown or being built; 0 for none. */
	uint32 GetPlaceHeritage() const;
	/** How near the camera stands (AcCharacterSceneFraming): 0 the whole figure, 1 its face. It moves there smoothly. */
	void SetCloseUp(float Closeness) { CloseUp = FMath::Clamp(Closeness, 0.0f, 1.0f); }
	/** The selected character has a look to show; false: nobody has been seen here yet. */
	bool HasLook() const { return bHasLook; }
	/** The figure's feet and facing in the current world origin; false until the ground is known. */
	bool FindFigurePlace(FTransform& OutPlace) const;
	/** The middle of a level square field, HalfSizeCm each way, that lies wholly behind the figure as the camera looks. */
	FVector FindFieldBehind(const FVector& FigurePlace, double HalfSizeCm) const;

	/**
	 * The subsystem's, before the domains tick: the stand-in frame for the domains that draw the scene, or null for the
	 * session's own. bOutReleased: a scene has ended, and those domains let go of it first.
	 */
	const struct FAcFrameContextV2* BeginFrame(const FAcFrameContextV2& Session, bool& bOutReleased);
	/** The stand-in frame, for the world origin; null while no scene is drawn. */
	const AcBridgeFrame* GetFrame() const;
	/** The player waits for a place built where nobody sees it, so it may take more of each frame. */
	bool IsBuildingCovered() const;
	/** The subsystem's, after the domains ticked. */
	void EndFrame(UWorld& World);

private:
	/** How far the figure standing now is turned off the camera, in degrees. */
	double GetFigureTurn() const;
	/** How many times its model the figure that stands is drawn; a heritage and gender have their own. */
	double FindShownSize() const;
	void SampleLight();
	void PublishFrame(const FAcFrameContextV2& Session);
	void PlaceCamera(UWorld& World);
	void FollowSelection();
	/** While the server list is up: the place, and the character, last played with the account chosen there. */
	void FollowServerList();
	/** The place of whoever was played last, unless one shows already. */
	void ShowLastPlace();
	void DressFigure(int64 Gid, TOptional<FAcComposedLook> Look, const FAcCharacterSceneStance& Stance);
	/** Gid's look and stance, a stranger's for a character without a record; false when there is nobody to dress. */
	bool ComposeFigure(int64 Gid, FAcComposedLook& OutLook, FAcCharacterSceneStance& OutStance) const;
	/** Dresses the characters nearest the selected one on the list, out of sight and one at a time, so that a step to
	 *  one shows it at once. */
	void MakeFiguresReady();
	/** Original View has the screen. */
	bool IsRetailScreenUp() const;
	/** The native server list is up, coming back over a scene that stands, or a login is on its way to the character list. */
	bool IsBeforeList() const;
	/** Character select or the creator is up. */
	bool IsPicking() const;
	/** The server chosen on the server list, or logging in, uses other DAT files than the scene was built from. */
	bool UsesOtherDats() const;
	/** The heritages of the places last wanted on this PC, the one last played first; empty for none. */
	static TArray<uint32> FindLastHeritages();
	void RememberHeritages() const;
	void WantRosterPlaces();
	/** Another place fits in memory besides those that stand. */
	bool HasRoomAhead() const;
	/** The player is using the mouse, the keyboard or a gamepad, and has not been for so long that the places ahead must go on. */
	bool IsRestingForPlayer();
	void AdvanceSwitch(float DeltaSeconds);
	/** #10179: coarser while a place comes in; also on a frame with no ground, or it would stay so while the next one waits. */
	void CoarsenLampShadows(const UWorld& World);
	/** The figure stands at Spot from now on, the place whole or to be built: only where nobody sees the cut. */
	void GoToPlace(const FAcCharacterSceneSpot& Spot);
	/** With little memory, what the last place was made of goes before the next one is built. */
	void AdvanceClearing();
	/** Another place is asked for and stands, or must be gone to before it does, as with little memory. */
	bool MayGoToPlace(bool bSettled);
	/** The place asked for is built out of sight while the figure stands on where it is; false: it may go now, or must go
	 *  to a place still to be built. */
	bool WaitsForPlace(bool bSettled);
	/** The place shown goes dark round the figure, at once, for one asked for that is still to be built. */
	bool GoesDark() const;
	/** Holds the frame shown and starts the change to the figure and the place asked for, once the figure is dressed. */
	void BeginChange(bool bSettled);
	/** The player waits for a place: none stands yet, or the one asked for is still to be built. */
	bool IsPlaceAwaited() const;
	/** While the place shown is still built: has the graphics driver compile its own grounds. */
	void CompileOwnGrounds();
	/** While the place shown stands: has the graphics driver compile the grounds the player may go to next. */
	void CompileGroundsAhead();
	/** Standing with nowhere to go: makes the places wanted ready, or lets one go when memory is short. */
	void PrepareAhead(bool bSettled);
	void Release();

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem;
	UPROPERTY(Transient)
	TObjectPtr<UAcWorldStreamer> Streamer;
	UPROPERTY(Transient)
	TObjectPtr<ACameraActor> Camera;
	UPROPERTY(Transient)
	TObjectPtr<UAcCharacterSceneFigure> Figure;
	UPROPERTY(Transient)
	TObjectPtr<UAcCharacterSceneLights> Lights;
	UPROPERTY(Transient)
	TObjectPtr<UAcCharacterSceneVeil> Veil;
	/** The camera the view had before the scene's. */
	TWeakObjectPtr<AActor> PreviousView;
	TPimplPtr<FAcCharacterSceneState> State;
	bool bShown = false;
	bool bDrawn = false;
	bool bHasLook = false;
	/** The character (INDEX_NONE: ShowLook's) and the look records' revision the figure was last dressed for. */
	int64 FollowedGid = 0;
	uint32 FollowedRevision = 0;
	/** When the character the figure was last dressed for was last played: which of its records that was. */
	FDateTime FollowedPlayed = FDateTime(0);
	float FigureFraction = 0.38f;
	/** The cover asked for, where the camera is on its way to standing clear of it, and how fast. */
	FVector2f Cover = FVector2f(0.0f, 0.0f);
	FVector2f CameraCover = FVector2f(0.0f, 0.0f);
	FVector2f CameraCoverRate = FVector2f(0.0f, 0.0f);
	/** The closeness asked for, how much of each frame the camera is in on its way there
	 *  (AcCharacterSceneFraming::FindShares), and how fast that changes. */
	float CloseUp = AcCharacterSceneFraming::FullFigure;
	FVector3f CameraShares = AcCharacterSceneFraming::FindShares(AcCharacterSceneFraming::FullFigure);
	FVector3f CameraSharesRate = FVector3f::ZeroVector;
	/** 1 as a place comes up, settling to 0: how much farther off the camera still is. */
	float CameraArrival = 0.0f;
	float CameraArrivalRate = 0.0f;
	/** How much nearer (below 0) or farther the camera still stands than its place's view: a figure keeps its size as
	 *  the place changes round it, and the camera then goes to the new view. */
	float CameraStep = 0.0f;
	float CameraStepRate = 0.0f;
	/** 1 when the camera has moved in as far as it does for an entry into the world. */
	float CameraEntry = 0.0f;
	float CameraEntryRate = 0.0f;
	/** The heritage of the look asked for last, and of the body that stands, for its size and where its face is; 0
	 *  unknown. */
	uint32 LookHeritage = 0;
	uint32 ShownHeritage = 0;
	/** When the player last took the controls, in Slate's time; 0 while they are free. */
	double AtControlsSince = 0.0;
};
