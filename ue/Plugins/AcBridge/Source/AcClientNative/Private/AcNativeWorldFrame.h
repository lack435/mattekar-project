#pragma once

#include "Containers/Map.h"
#include "HAL/Platform.h"
#include "ac_solid_fixture.h"

#include <vector>

namespace AcCore
{
	class FShadowState;
	struct FPhysicsDesc;
	struct FPlayerMovementSnapshot;
	struct FRemoteMovementSnapshot;
	struct FRemoteObjectAttachment;
	struct FQualityTables;
}
struct AcAnimationPartFrame;
struct AcBridgeFrame;
struct AcNameplateFrame;
struct AcAttachmentFrame;
struct AcTranslucencyFrame;
struct AcVitals;

enum class EAcNativeFrameGate : uint8
{
	NotPolled,
	SessionPhase,
	PlayerIdentity,
	MissingObject,
	MissingPosition,
	MissingCell,
	MissingSetup,
	InvalidScale,
	InvalidPose,
	Ready,
};

struct FAcNativeRadarOptions
{
	uint32 SelectedObjectId = 0;
	bool bCoordinatesEnabled = false;
};

EAcNativeFrameGate AcGetNativePlacementGate(const AcCore::FPhysicsDesc& Physics);
const AcCore::FRemoteMovementSnapshot* AcFindNativeRemotePrediction(
	const std::vector<AcCore::FRemoteMovementSnapshot>* RemotePredictions, uint32 Id, uint16 Instance);

class FAcNativePlacementSamples final
{
public:
	void Project(const AcCore::FShadowState& State, AcBridgeFrame& Frame, uint64 NowMs);
	void Reset() { Entries.Reset(); }

private:
	struct FEntry
	{
		AcStaticPlacementSample Sample;
		uint64 SeenGeneration = 0;
		uint16 Instance = 0;
	};
	TMap<uint32, FEntry> Entries;
	uint64 Generation = 0;
};

/** Make the placed-object view of one decoded model, with the local player first. OutTranslucency, when
 *  given, gets the objects whose parts the remote predictions have translucent (#5673), as the bridge's
 *  AcTranslucencyFrame carries them. OutParts, when given, gets each row's retained part poses (#5715), as the
 *  bridge's AcAnimationPartFrame carries them. Both leave frame_index for the caller to stamp. */
bool AcBuildNativeWorldFrame(const AcCore::FShadowState& State, uint32 PlayerId,
	AcBridgeFrame& Out, uint16& OutTeleportStamp, const AcCore::FPlayerMovementSnapshot* Prediction = nullptr,
	const std::vector<AcCore::FRemoteMovementSnapshot>* RemotePredictions = nullptr,
	FAcNativeRadarOptions RadarOptions = {}, EAcNativeFrameGate* OutGate = nullptr,
	AcTranslucencyFrame* OutTranslucency = nullptr,
	const std::vector<AcCore::FRemoteObjectAttachment>* Attachments = nullptr, AcAttachmentFrame* OutAttachments = nullptr,
	AcAnimationPartFrame* OutParts = nullptr);

/** The floating-nameplate roster for a built world frame (#5664): the creatures retail would put on
 *  the radar, nearest first within AC_NAMEPLATE_MAX_RANGE_METERS, as the bridge's AcNameplateFrame
 *  carries them. An out-of-world frame leaves an invalid roster. */
void AcBuildNativeNameplates(const AcCore::FShadowState& State, const AcBridgeFrame& Frame, AcNameplateFrame& Out);

AcVitals AcProjectNativeVitals(const AcCore::FShadowState& State, const AcCore::FQualityTables& Tables);
