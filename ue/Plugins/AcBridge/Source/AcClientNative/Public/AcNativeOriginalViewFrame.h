#pragma once

#include "AcNativeCamera.h"
#include "AcNativePaletteStamps.h"
#include "AcCore/AcCreateObject.h"
#include "AcCore/AcPartTranslucency.h"
#include "AcCore/AcPhysicsDat.h"
#include "Containers/Map.h"
#include "Misc/Optional.h"
#include "ac_bridge_protocol.h"

// Render inputs paired with an in-process native world frame. Texture changes
// keep their part indices for both world composition and Original View.
struct FAcNativeOriginalViewAppearance
{
	uint32 Palette = 0;
	float Translucency = 0.0f;
	std::vector<AcCore::FSubpalette> Subpalettes;
	std::vector<AcCore::FTextureMapChange> Textures;
	std::vector<AcCore::FAnimationPartChange> Parts;
	std::vector<AcCore::FPartTranslucencyDrawOverride> PartTranslucency;
};

struct FAcNativeRemoteLandingSample
{
	uint16 Instance = 0;
	uint16 TeleportStamp = 0;
	uint16 GroundPositionStamp = 0;
	uint16 MotionStamp = 0;
	uint32 Style = 0;
	uint32 ForwardCommand = 0;
	bool bGrounded = false;
	FVector Velocity{FVector::ZeroVector}; // World axes, UE centimeters per second.
	// The forward motion's own ground speed (a run's rate x 4 m/s, a walk's x 3.12 m/s), UE cm/s; 0 otherwise.
	double ForwardSpeed = 0.0;
	// From the simulated location to the newest grounded server position, UE centimeters; unset before one arrives.
	TOptional<FVector> GroundServerOffset;
};

// Original View's landscape light and fog under the server's AdminEnvirons (#9654). Remastered keeps the schedule's.
struct FAcNativeEnvironment
{
	uint32 AmbientColor = 0;
	uint32 AmbientSourceColor = 0;
	float AmbientLevel = 0.0f;
	float FogNearMeters = 0.0f;
	float FogFarMeters = 0.0f;
	uint32 FogColor = 0;
	bool bFogsSky = false;
};

struct FAcNativeOriginalViewFrame
{
	uint64 FrameIndex = 0;
	// What the paired world frame's palette slots hold. A copy into another frame needs another of these.
	FAcNativePaletteStamps Palettes;
	uint64 ParticleSequence = 0;
	// The particle sequence when the current teleport began: a presentation world it starts reads only after it.
	uint64 TeleportParticleSequence = 0;
	double PlayerPhysicsSeconds = 0.0;
	// #7283: the object the local player is stuck to in that pose (sticky melee), or 0.
	uint32 PlayerStickyTargetId = 0;
	TOptional<FAcNativeViewerPose> Viewer;
	AcOriginalViewEntityFog Fog{};
	// Set only while the server's fog has an effect.
	TOptional<FAcNativeEnvironment> Environment;
	TMap<uint32, uint16> ObjectInstances;
	// Native-only presentation inputs, paired with the published placement and playback.
	TMap<uint32, FAcNativeRemoteLandingSample> RemoteLandings;
	// These rows and overrides are for drawing only. ObjectInstances still describes live objects.
	TMap<uint32, AcObject> DyingCreatures;
	// Corpse IID -> dying body IID. Only the world draw of the corpse waits.
	TMap<uint32, uint32> HiddenCorpses;
	// The caller requests Original View's extra appearance and room data for this copy.
	bool bIncludeOriginalView = false;
	TMap<uint32, FAcNativeOriginalViewAppearance> Appearance;
	TMap<uint32, TArray<uint32, TInlineAllocator<2>>> ShadowRooms;
};
