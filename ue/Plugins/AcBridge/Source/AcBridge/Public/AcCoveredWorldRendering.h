#pragma once

#include "UObject/WeakObjectPtrTemplates.h"

class UGameViewportClient;

/** Game-thread claim shared by the opaque pre-world and portal screens. */
class FAcCoveredWorldRendering final
{
public:
	FAcCoveredWorldRendering() = default;
	~FAcCoveredWorldRendering();
	FAcCoveredWorldRendering(const FAcCoveredWorldRendering&) = delete;
	FAcCoveredWorldRendering& operator=(const FAcCoveredWorldRendering&) = delete;

	/** Null releases this cover; the last cover restores the viewport's prior flag. */
	void SetViewport(UGameViewportClient* Viewport);

private:
	TWeakObjectPtr<UGameViewportClient> SuspendedViewport;
};
