#pragma once

#include "AcCharacterSceneGrounds.h"
#include "AcCharacterScenePipelines.h"
#include "AcCharacterScenePlaces.h"
#include "AcCharacterSceneSpots.h"
#include "AcCore/AcDatRegionLighting.h"
#include "AcFrameContext.h"
#include "AcHeldView.h"
#include "AcHoldAssetPacer.h"
#include "AcLastPlayedLook.h"
#include "AcPresentationFrame.h"
#include "Util/AcConsoleVariableOverride.h"
#include "Util/AcPlacePipelines.h"

/** Ultra's lamp shadows, whatever the tier: hard ones band a wall seen this still and this close. */
inline const TCHAR* const SceneLampShadows[][2] = {
	{TEXT("r.Shadow.Virtual.SMRT.RayCountLocal"), TEXT("7")},
	{TEXT("r.Shadow.Virtual.SMRT.SamplesPerRayLocal"), TEXT("8")},
	{TEXT("r.Shadow.Virtual.ResolutionLodBiasLocal"), TEXT("0")},
};

/** Where a scene stands on its way to the view. */
enum class ESceneStep : uint8
{
	/** Nobody stands in the view yet: it is out of sight, or under the frame held from the last. */
	Empty,
	/** A figure stands, in its place or before the veil that hides one still building. */
	Standing,
	/** Another figure is whole: the frame shown is being kept, to cover the cut to it and its place. */
	Taking,
	/** The cut is made and the held frame covers it. */
	Settling,
	Fading,
};

/** Everything the character scene (UAcCharacterSceneDomain) knows of the place and the figure it shows. */
struct FAcCharacterSceneState : IAcPresentationFrameProvider
{
	const FAcCharacterSceneSpot* Spot = nullptr;
	/** The spot asked for last, and since when. */
	const FAcCharacterSceneSpot* Wanted = nullptr;
	double WantedSeconds = 0.0;
	/** Since when a figure or place asked for is not the one shown; 0 while they are. */
	double BehindSeconds = 0.0;
	/** Every place that is up or building; its shown one is Spot. */
	FAcCharacterScenePlaces Places;
	double AheadSeconds = 0.0;
	/** The grounds of the places wanted, and of the one the selected character enters the world at. */
	FAcCharacterSceneGrounds Grounds;
	/** That character's landblock outdoors; 0 when it is not known. */
	uint32 EntryLandblock = 0;
	/** Spot has been whole since WholeSeconds; else it is being built since PlaceSeconds. */
	bool bPlaceWhole = false;
	double WholeSeconds = 0.0;
	double PlaceSeconds = 0.0;
	/** Since when a figure is being dressed; 0 while none is. */
	double DressingSeconds = 0.0;
	/** How much of the place is out of sight, 1 all of it. */
	double Veil = 1.0;
	ESceneStep Step = ESceneStep::Empty;
	double StepSeconds = 0.0;
	/** How much of the fade has passed. */
	double FadedSeconds = 0.0;
	/** Leaving for the world: the scene stays alive, and changes no more, until the first frame in the world. */
	bool bLeaving = false;
	/** While leaving, the latest frame is kept, for the world's first frames to come up over. */
	bool bKeepsLatest = false;
	/** In the world, the scene's last frame still covers the view. */
	bool bCoversEntry = false;
	/** Another screen's figure was asked for: the one standing goes first, not under the new one's name. */
	bool bFigureLeaves = false;
	/** Whoever stands does so on the server list, for nobody's name. */
	bool bNameless = false;
	/** It has gone from the place, and its last frame still fades. */
	bool bFigureFades = false;
	/** The place left goes, and its memory with it, before the one shown is built. */
	bool bClearing = false;
	FAcCharacterScenePipelines Pipelines;
	FAcOtherPipelinesHold OtherPipelines;
	FAcHeldView HeldView;
	FAcHoldAssetPacer AssetPacer;
	FAcConsoleVariableOverride LampShadows[UE_ARRAY_COUNT(SceneLampShadows)];
	/** Spots framed from the console (TrySpot). */
	TArray<TUniquePtr<FAcCharacterSceneSpot>> Tried;
	TUniquePtr<AcBridgeFrame> Frame;
	FAcFrameContextV2 Context;
	TSharedPtr<FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe> Presentation;
	TSharedPtr<FWorldPresentationContextV1, ESPMode::ThreadSafe> World;
	AcCore::FDatRegionLighting Light;
	/** The DATs the scene was built from; a login to a server with its own changes them. */
	FString DatDirectory;
	/** The server DAT assignment last checked on the server list, so it is resolved only when it changes. */
	bool bCheckedServerDats = false;
	FString CheckedServerDatFolderId;
	FString CheckedServerDatDirectory;
	bool bServerUsesOtherDats = false;
	/** The server/account selection last observed on the server list. */
	FString ServerListSelectionKey;
	uint64 SceneEpoch = 0;
	uint64 FrameIndex = 0;
	/** Since when everything in the window stands; 0 while it does not. */
	double StreamedSeconds = 0.0;
	/** What is not built yet, and since when that is what is waited for. */
	const TCHAR* Missing = nullptr;
	double MissingSeconds = 0.0;
	float GroundCm = 0.0f;
	bool bHaveGround = false;
	bool bLightLoaded = false;
	/** Who stands on the server list. */
	FAcLastPlayedLookFinder LastPlayed;
	uint32 LastPlayedRevision = 0;
	double LastPlayedSeconds = 0.0;

	TSharedPtr<const FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe> GetPresentationFrame() const override
	{
		return Presentation;
	}
	TSharedPtr<const FWorldPresentationContextV1, ESPMode::ThreadSafe> GetWorldPresentationContext() const override
	{
		return World;
	}
};
