#include "AcNativeSelectionIndicator.h"

#include "AcCore/AcPhysicsDat.h"
#include "AcCore/AcShadowState.h"
#include "AcNativeRadar.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

AcSelectionIndicator AcBuildNativeSelectionIndicator(const AcCore::FShadowState& World, uint32 SelectedId,
	bool bDisplayOn, const std::function<std::optional<AcCore::FDatSphere>(uint32)>& FindSphere)
{
	AcSelectionIndicator Out{};
	Out.flags = AC_SELECTION_INDICATOR_VALID | (bDisplayOn ? AC_SELECTION_INDICATOR_DISPLAY_ON : 0u);
	const uint32 PlayerId = World.GetPlayerId();
	const auto Object = World.GetObjects().find(SelectedId);
	if (!SelectedId || SelectedId == PlayerId || Object == World.GetObjects().end())
	{
		return Out;
	}
	// Owned by the player (in its packs or wielded by it) or inside any container: no physics object.
	const auto Item = World.GetItems().find(SelectedId);
	if (Item != World.GetItems().end() && Item->second.ParentId &&
		(!Item->second.bWielded || Item->second.ParentId == PlayerId))
	{
		return Out;
	}
	const AcCore::FPhysicsDesc& Physics = Object->second.Description.Physics;
	if (!(Physics.Flags & AcCore::PhysicsDescFlags::HasPosition) && !Physics.Parent.ObjectId)
	{
		return Out;
	}
	const FLinearColor Color = AcNativeRadarBlipColor(Object->second.Description.Weenie,
		World.GetFellowship().HasMember(SelectedId));
	const float Scale = Physics.Scale > 0.0f ? Physics.Scale : 1.0f;
	AcSelectionIndicator Target = Out;
	Target.flags |= AC_SELECTION_INDICATOR_HAS_TARGET;
	Target.target_iid = SelectedId;
	Target.color_rgba[0] = Color.R;
	Target.color_rgba[1] = Color.G;
	Target.color_rgba[2] = Color.B;
	Target.color_rgba[3] = Color.A;
	if (const std::optional<AcCore::FDatSphere> Sphere = FindSphere ? FindSphere(Physics.SetupId) : std::nullopt)
	{
		Target.sphere_center = {Sphere->Center.X * Scale, Sphere->Center.Y * Scale, Sphere->Center.Z * Scale};
		Target.sphere_radius = Sphere->Radius * Scale;
	}
	else
	{
		Target.sphere_center = {0.0f, 0.0f, 0.1f};
		Target.sphere_radius = 0.1f;
	}
	return Target;
}
