#pragma once

#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SInvalidationPanel.h"

/**
 * #10450: a HUD panel's content, painted from Slate's cache while SetCanCache allows. The engine's panel takes its
 * content's changes in during the window's prepass, before the panel's own tick, so what that tick changes would show a
 * frame late. This one takes them in when the settle box ticks (TakeChanges), after the panel's tick and before its
 * content is painted.
 */
class SAcHudPanelCache final : public SInvalidationPanel
{
public:
	// As the engine's panel: the box itself takes no hits.
	SLATE_BEGIN_ARGS(SAcHudPanelCache)
	{
		_Visibility = EVisibility::SelfHitTestInvisible;
	}
		SLATE_DEFAULT_SLOT(FArguments, Content)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		SInvalidationPanel::Construct(SInvalidationPanel::FArguments()
			[
				InArgs._Content.Widget
			]);
		// Off until the settle pass allows it (UAcHudPanel::SetLayoutSettleCachesEnabled).
		SetCanCache(false);
	}

	/** Paint from the cache or in full, from this paint on. */
	void SetCaching(bool bCache)
	{
		if (GetCanCache() == bCache)
		{
			return;
		}
		if (!bCache)
		{
			// The engine leaves each widget its place in the cache's order, which a paint in full reads for the hit test:
			// a widget that came since would lie under the ones it paints over.
			ClearAllFastPathData(true);
		}
		SetCanCache(bCache);
		// Turned on, it lays the whole content out and paints it in full once, then caches that.
		SetNeedsSlowPath(true);
		if (!bCache)
		{
			// The window's prepass passed over the content while this still cached: lay it out for the paint to come.
			ChildSlot.GetWidget()->SlatePrepass(LayoutScale);
		}
	}

	/** While it caches: lay out what changed in the content since its last paint, for this paint. */
	void TakeChanges()
	{
		if (GetCanCache())
		{
			SInvalidationPanel::CustomPrepass(LayoutScale);
		}
	}

protected:
	virtual bool CustomPrepass(float LayoutScaleMultiplier) override
	{
		if (LayoutScale != LayoutScaleMultiplier || NeedsPrepass())
		{
			LayoutScale = LayoutScaleMultiplier;
			SetNeedsSlowPath(true);
		}
		// The content fills the panel, so nothing above needs its size before TakeChanges.
		return !GetCanCache();
	}

private:
	float LayoutScale = 1.0f;
};
