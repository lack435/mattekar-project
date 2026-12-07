#pragma once

#include "AcCore/AcCoreApi.h"
#include "AcCore/AcMotionSequence.h"
#include "AcCore/AcPhysicsMessages.h"

#include <filesystem>
#include <memory>

namespace AcCore
{
	struct FPhysicsShadowPose
	{
		uint32_t CellId = 0;
		FDatVector Origin{};
		uint32_t ContactCellId = 0;
		std::optional<FDatPlane> Contact;
		bool bWaterContact = false;
		bool bWalkable = false;
		uint32_t MotionState = 0;
		uint32_t AuxiliaryMotion = 0;
		uint32_t AnimationId = 0;
		double AnimationFrame = 0.0;
		bool bCyclic = false;
	};

	enum class EPhysicsShadowDifference : uint32_t
	{
		Cell = 1u << 0,
		Position = 1u << 1,
		Contact = 1u << 2,
		ContactCell = 1u << 3,
		ContactPlane = 1u << 4,
		Walkability = 1u << 5,
		Motion = 1u << 6,
		Animation = 1u << 7,
		AnimationFrame = 1u << 8,
	};

	// For a live frame the completed retail substep count is unknown, so the
	// position comparison uses the policy floor of 0.1 mm.
	AC_CORE_API uint32_t ComparePhysicsShadowPoses(const FPhysicsShadowPose& Predicted,
		const FPhysicsShadowPose& Retail, uint32_t CommonSubsteps = 0);

	struct FPhysicsShadowDrive
	{
		enum class EKind : uint8_t { Motion, Heading, HoldRun, Jump };
		uint32_t PlayerId = 0;
		EKind Kind = EKind::Motion;
		uint32_t Command = 0;
		bool bDown = false;
		float Heading = 0.0f;
	};

	class FPhysicsShadow final
	{
	public:
		AC_CORE_API FPhysicsShadow();
		AC_CORE_API ~FPhysicsShadow();
		AC_CORE_API bool Open(const std::filesystem::path& DatDirectory);
		AC_CORE_API void Reset();
		AC_CORE_API void Observe(const uint8_t* Data, size_t Size, double Time);
		AC_CORE_API bool ApplyDrive(const FPhysicsShadowDrive& Drive, double Time);
		AC_CORE_API void Advance(double Time);
		AC_CORE_API void BeginRecordedTick(double Time);
		AC_CORE_API void AdvanceRecordedObject(uint32_t Id, double Time, double PreviousUpdateTime, bool bStaticAnimation);
		AC_CORE_API void ObserveActivation(uint32_t Id, double Time, const std::optional<FMotionCursor>& Cursor);
		AC_CORE_API void SeedStartupAnimation(uint32_t Id, double UpdateTime, const std::optional<FMotionCursor>& Cursor,
			uint32_t MotionState = 0, uint32_t AuxiliaryMotion = 0,
			const std::optional<FPhysicsShadowPose>& Pose = {});
		AC_CORE_API void SeedTargetNotificationClock(uint32_t ObjectId, double LastCheck);
		AC_CORE_API std::optional<FPhysicsShadowPose> FindPose(uint32_t Id) const;

	private:
		class FState;
		std::unique_ptr<FState> State;
	};
}
