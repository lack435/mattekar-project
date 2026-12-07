#include "AcUiCommandPointer.h"

#if !UE_BUILD_SHIPPING

#include "AcChat.h"

#include "Components/Widget.h"

// ac_ui's pointer ops on a native chat log's lines (ADR 0046): a click on a speaker's name (P4-8) and a selection
// drag across the lines (P3-27c). Each line passes the pointer through; its window takes the press.

/**
 * A speaker's name on a native chat log line (ADR 0046 P4-8; ChatLogLine<n>, ChatLogLineLast): the
 * press at the name's centre. The line passes the pointer through; its window takes the press: a left
 * press holds the mouse until its release, as a button does, and a right press holds nothing and opens
 * the window's kit menu (ChatNameMenu), so a right press is routed up to the window and no further.
 */
const TCHAR* AcUiPointer::PlanChatSpeakerClick(UAcChatWidget& Chat, const UWidget& Line, const FRequest& Request,
	FPlan& OutPlan)
{
	FVector2D Press = FVector2D::ZeroVector;
	// As the window's own gate: a left press needs a name that acts; a right press, a locked HUD layout.
	const bool bActs = Request.Button == EButton::Left ? Chat.AreNamesActionable() : !Chat.IsHudLayoutUnlocked();
	// A line with no name but a plugin's link (#5489): a left press clicks its first link, the HUD layout locked.
	const bool bLink = Request.Count == 1 && Request.Button == EButton::Left && !Chat.IsHudLayoutUnlocked() &&
		!Chat.GetSpeakerPressPoint(Line, Press) && Chat.GetLinkPressPoint(Line, Press);
	if (!bLink && (Request.Count != 1 || !bActs || !Chat.GetSpeakerPressPoint(Line, Press)))
	{
		return TEXT("not_clickable");
	}
	OutPlan.Target = Chat.GetCachedWidget();
	if (!OutPlan.Target.IsValid())
	{
		return TEXT("no_geometry");
	}
	OutPlan.Captor = OutPlan.Target;
	OutPlan.CutAt = OutPlan.Target;
	OutPlan.Points.Add(Press);
	return nullptr;
}

/**
 * A selection across a native chat log (ADR 0046 P3-27c; ChatLogLine<n>, ChatLogLineLast): the press at the
 * line's text start, the steps and the release DeltaUnits away. The line passes the pointer through; its window
 * takes the press with a plain capture of itself and holds it to the release (a drag selects, the log scrolling
 * past its ends). Refused while the HUD layout is unlocked, where the press is the panel's drag, and for a line
 * out of the log's view.
 */
const TCHAR* AcUiPointer::PlanChatLogSelectDrag(UAcChatWidget& Chat, const UWidget& Line, const FRequest& Request,
	FPlan& OutPlan)
{
	FVector2D Press = FVector2D::ZeroVector;
	if (Chat.IsHudLayoutUnlocked())
	{
		return TEXT("widget_drag_unsafe_target");
	}
	if (!Chat.GetLogSelectPressPoint(Line, Press))
	{
		// Scrolled out of the log's view (or not laid out yet).
		return TEXT("widget_not_visible");
	}
	OutPlan.Target = Chat.GetCachedWidget();
	if (!OutPlan.Target.IsValid())
	{
		return TEXT("no_geometry");
	}
	OutPlan.Captor = OutPlan.Target;
	OutPlan.CutAt = OutPlan.Target;
	const float Scale = Line.GetCachedGeometry().GetAccumulatedLayoutTransform().GetScale();
	AddDragSteps(Press, Press + Request.DeltaUnits * Scale, OutPlan);
	return nullptr;
}

#endif // !UE_BUILD_SHIPPING
