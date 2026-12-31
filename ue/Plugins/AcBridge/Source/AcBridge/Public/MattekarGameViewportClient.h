#pragma once

#include "CoreMinimal.h"
#include "AcPresentationOwners.h"
#include "Engine/GameViewportClient.h"

#include "MattekarGameViewportClient.generated.h"

class UMattekarCursorSubsystem;

/**
 * Game-viewport presentation seams: cursor queries and render-target naming.
 *
 * The game-instance cursor subsystem owns policy, resources, and lifecycle.
 * Cursor queries forward viewport eligibility and return Custom when that
 * authority has installed a complete resource for this viewport. Draw preserves
 * the engine target names needed by Streamline in Shipping builds.
 * A mouse wheel over Mattekar UI that the UI left unhandled never reaches the
 * player's input (#2430). Alt+Enter and F11 take their size from our settings
 * rather than the graphics driver's largest mode (#10489).
 */
UCLASS(Transient)
class ACBRIDGE_API UMattekarGameViewportClient final : public UGameViewportClient
{
	GENERATED_BODY()

public:
	FString DescribeP0State() const;
	void Draw(FViewport* InViewport, FCanvas* SceneCanvas) override;
	virtual EMouseCursor::Type GetCursor(FViewport* InViewport, int32 X, int32 Y) override;
	virtual void MouseEnter(FViewport* InViewport, int32 X, int32 Y) override;
	virtual void MouseLeave(FViewport* InViewport) override;
	virtual void LostFocus(FViewport* InViewport) override;
	virtual void ReceivedFocus(FViewport* InViewport) override;
	virtual void Tick(float DeltaTime) override;
	virtual bool InputKey(const FInputKeyEventArgs& EventArgs) override;
	virtual bool InputAxis(const FInputKeyEventArgs& EventArgs) override;
	virtual bool Exec(UWorld* InWorld, const TCHAR* Cmd, FOutputDevice& Ar) override;
	virtual void BeginDestroy() override;

#if WITH_DEV_AUTOMATION_TESTS
	void AddViewportWidgetContent(TSharedRef<SWidget> ViewportContent, int32 ZOrder = 0) override;
	void AddViewportWidgetForPlayer(ULocalPlayer* Player, TSharedRef<SWidget> ViewportContent, int32 ZOrder) override;
	void AddGameLayerWidget(TSharedRef<SWidget> ViewportContent, int32 ZOrder) override;
	TArray<FString> FindVisibleMattekarWidgets() const;
#endif

private:
#if WITH_DEV_AUTOMATION_TESTS
	FAcPresentationOwners PresentationOwners;
#endif

	UMattekarCursorSubsystem* GetCursorSubsystem() const;
	/** The engine's full screen toggle, with the settings' size; false where the engine's own applies (Play in the editor). */
	bool ToggleFullscreen();
	/** The wheel event arriving is over Mattekar UI (UAcBridgeInput::IsWheelKeyOverHud) and Key is a wheel key. */
	bool IsWheelOverMattekarUi(const FKey& Key) const;
};
