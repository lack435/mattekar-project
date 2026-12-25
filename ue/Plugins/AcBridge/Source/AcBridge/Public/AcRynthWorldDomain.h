#pragma once

#include "AcDomain.h"
#include "AcNativeRynthUi.h"
#include "Math/IntVector.h"

#include "AcRynthWorldDomain.generated.h"

class UAcLobbyDomain;
class UProceduralMeshComponent;
class UWorld;

/**
 * Rynth's shapes in the world on the native backend (RynthLink's "draw3d"; re/wire/native-rynthlink.md "Shapes in the
 * world"): RynthAi's route lines and rings and RynthVision's slope and water overlay, drawn unlit and see-through on
 * the ground where Rynth puts them in the colours Rynth sends (M_RynthShape draws them display-referred, #8335), and the camera Rynth projects its windows' labels with (CAMERA), sent as it
 * changes. ac.Rynth.Shapes turns the shapes off.
 */
UCLASS()
class ACBRIDGE_API UAcRynthWorldDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void OnBridgeLost() override;
	void TickDomain(const FAcFrameContextV2& Context, float DeltaSeconds) override;
	bool IsWorldPresentationDomain() const override { return true; }

private:
	/** Compiles what the shapes draw with, once, when Rynth connects: a procedural mesh does not ask for it itself. */
	void RequestShapePipelines();
	void Redraw(UWorld& World);
	void ClearShapes();
	void SendCamera(class FAcNativeSession& Session, UWorld& World);

	UPROPERTY(Transient)
	TObjectPtr<UAcLobbyDomain> Lobby = nullptr;
	/** Every shape as one mesh section, coloured per vertex with Rynth's ARGB. */
	UPROPERTY(Transient)
	TObjectPtr<UProceduralMeshComponent> ShapeMesh = nullptr;

	FAcRynthShapesRef Shapes;
	uint32 SessionEpoch = 0;
	uint32 Revision = 0;
	/** The world origin the drawn shapes were placed for: a rebase moves them. */
	FIntVector DrawnOrigin = FIntVector::ZeroValue;
	bool bDrawn = false;
	bool bPipelinesRequested = false;
};
