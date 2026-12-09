#pragma once

#include "AcCore/AcDatContainer.h"
#include "AcCore/AcPhysicsDat.h"
#include "AcOriginalViewDatSource.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Math/Box2D.h"
#include "Math/IntPoint.h"
#include "Math/Matrix.h"
#include "Math/Transform.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"

#if WITH_DEV_AUTOMATION_TESTS
class FAcOriginalViewPickingTest;
#endif

namespace AcOriginalView
{
	struct FEntityDraw;

	/** The last complete Original View camera and portal admission, using installed DAT geometry. */
	class FPicking final
	{
	public:
		explicit FPicking(const FDatSource& InDatSource = {}) : DatSource(InDatSource) {}
		void BeginFrame();
		void RecordAdmittedPart(const FEntityDraw& Draw, bool bSubmitted);
		/** InViewBox: where the frame shows in the viewport, as fractions of it (the 3D view's box, #7145). */
		void PublishFrame(FVector InCamera, const FMatrix44f& InProjection, FIntPoint InSize,
			const FBox2D& InViewBox = FBox2D(FVector2D::ZeroVector, FVector2D::UnitVector));
		bool CanPickAt(FVector2D ViewportFraction) const;
		bool WasObjectDrawn(uint32 ObjectId) const;
		uint32 Pick(FVector2D ViewportFraction, TFunctionRef<bool(uint32)> IsCandidate) const;

	private:
#if WITH_DEV_AUTOMATION_TESTS
		friend class ::FAcOriginalViewPickingTest;
#endif
		const AcCore::FDatGfxObjDrawing* FindDrawing(uint32 Model) const;
		/** A viewport fraction as a fraction of the view box. */
		FVector2D ToViewFraction(FVector2D ViewportFraction) const;

		struct FPart
		{
			uint32 ObjectId = 0;
			uint32 PartIndex = 0;
			uint32 Model = 0;
			FTransform Transform = FTransform::Identity;
			bool bRejectWorldPick = false;
			bool bSubmitted = false;
		};
		FVector Camera = FVector::ZeroVector;
		FMatrix44f Projection = FMatrix44f::Identity;
		FIntPoint Size = FIntPoint::ZeroValue;
		FBox2D ViewBox = FBox2D(FVector2D::ZeroVector, FVector2D::UnitVector);
		TArray<FPart> PublishedParts;
		TArray<FPart> AdmittedParts;
		FDatSource DatSource;
		mutable TUniquePtr<AcCore::FDatContainer> Portal;
		mutable bool bTriedPortal = false;
		mutable TMap<uint32, TUniquePtr<AcCore::FDatGfxObjDrawing>> Geometry;
	};
}
