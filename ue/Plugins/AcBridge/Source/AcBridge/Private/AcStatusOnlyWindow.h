#pragma once

#include "GenericPlatform/GenericApplicationMessageHandler.h"
#include "GenericPlatform/GenericWindow.h"
#include "Math/IntRect.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

class SWindow;
class UGameViewportClient;
struct FDisplayMetrics;

/** Temporary geometry of the standalone game's main window. */
class FAcStatusOnlyWindow final
{
public:
	static TSharedPtr<FAcStatusOnlyWindow> Park(UGameViewportClient& Viewport);
	void RememberTile();
	void Restore();

private:
	friend class FAcStatusOnlyWindowPlacementTest;

	struct FOriginalPlacement
	{
		FIntRect ClientRect = FIntRect(0, 0, 0, 0);
		FIntRect NormalBounds = FIntRect(0, 0, 0, 0);
		FString MonitorId;
		FIntPoint MonitorOrigin = FIntPoint::ZeroValue;
		EWindowMode::Type Mode = EWindowMode::Windowed;
		bool bMaximized = false;

		int32 FindMonitor(const FDisplayMetrics& Displays) const;
		FIntRect ResolveRestoreRect(const FIntRect& Bounds, const FDisplayMetrics& Displays, int32 MonitorIndex) const;
	};

	static TOptional<FIntRect> LoadTile(const FString& Path);
	static bool SaveTile(const FString& Path, const FIntRect& Rect);
	static FIntRect FitTile(const FIntRect& Rect, const FIntRect& WorkArea);
	void RememberTile(const SWindow& Window);
	void SaveCurrentTile(const SWindow& Window);
	void OnWindowClosed(const TSharedRef<SWindow>& Window);

	TWeakPtr<SWindow> GameWindow;
	TWeakObjectPtr<UGameViewportClient> ViewportClient;
	FOriginalPlacement Original;
	FWindowSizeLimits OriginalSizeLimits;
	FString TilePath;
	TOptional<FIntRect> LastNormalTile;
	FDelegateHandle WindowClosedHandle;
};
