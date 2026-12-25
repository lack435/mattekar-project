#pragma once

#include "Math/Color.h"
#include "Templates/SharedPointer.h"

class FAcHeldViewExtension;

/**
 * The last frame the game view drew, held over the new ones and faded out (#9476): it covers a camera cut while the
 * place it cuts to is still settling. It is drawn into the view itself, under the interface, from the finished
 * picture, so no exposure or colour changes. Game thread.
 */
class FAcHeldView
{
public:
	FAcHeldView();
	~FAcHeldView();

	/** Keeps the next frame the view draws. */
	void Take();
	/** Keeps every frame the view draws from now on, none of them shown, until ShowLatest or SetOpacity(0). */
	void KeepLatest();
	/** The last frame KeepLatest kept covers the view from the next one on; false when it has kept none. */
	bool ShowLatest();
	/** That frame is kept and covers the view from now on. */
	bool IsHeld() const;
	/** How much of the held frame shows: 0 lets go of it. */
	void SetOpacity(float Opacity);
	/** Pulls the held frame into its middle, as the portal composite pulls the tunnel, until it is let go of. */
	void SetPull(float Warp, const FLinearColor& Motion);

private:
	TSharedRef<FAcHeldViewExtension, ESPMode::ThreadSafe> Extension;
};
