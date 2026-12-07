#include "AcOriginalViewPicking.h"

#include "AcCore/AcDatPartPicking.h"
#include "AcBridgeSubsystem.h"
#include "AcLegacyViewDomain.h"
#include "AcLobbyDomain.h"
#include "AcNativeSessionTypes.h"
#include "AcOriginalViewEntities.h"
#include "AcOriginalViewScene.h"
#include "AcOriginalViewUiLayout.h"
#include "Misc/Paths.h"
#include "Util/AcFrameMath.h"
#include <filesystem>
#include <vector>

uint32 UAcLegacyViewDomain::PickEmulatedWorldObject(FVector2D ViewportFraction,
	TFunctionRef<bool(uint32)> IsCandidate) const
{
	if (!UsesEmulatedWorldPicking() || !Emulation || !Emulation->CanPickAt(ViewportFraction))
	{
		return 0;
	}
	ObserveSelectionView(EAcNativeSelectionViewEvent::WorldProbe);
	return Emulation->PickObject(ViewportFraction, IsCandidate);
}

void UAcLegacyViewDomain::ObserveSelectionView(EAcNativeSelectionViewEvent Event) const
{
	if (const UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr)
	{
		Lobby->ObserveNativeSelectionView(CurrentBridgeEpoch, Event, [this](uint32 ObjectId)
		{
			return Emulation && Emulation->WasObjectDrawn(ObjectId);
		});
	}
}

namespace AcOriginalView
{
	void FPicking::BeginFrame()
	{
		AdmittedParts.Reset();
	}

	void FPicking::RecordAdmittedPart(const FEntityDraw& Draw, bool bSubmitted)
	{
		if (Draw.Part->object_id)
		{
			AdmittedParts.Add({Draw.Part->object_id, Draw.Part->part_index, Draw.Mesh, Draw.Transform, Draw.bRejectWorldPick,
				bSubmitted});
		}
	}

	void FPicking::PublishFrame(FVector InCamera, const FMatrix44f& InProjection, FIntPoint InSize,
		const FBox2D& InViewBox)
	{
		Camera = InCamera;
		Projection = InProjection;
		Size = InSize;
		ViewBox = InViewBox;
		Swap(PublishedParts, AdmittedParts);
	}

	FVector2D FPicking::ToViewFraction(FVector2D ViewportFraction) const
	{
		// Retail finds the object under the pointer in the 3D view's own coordinates.
		const FVector2D Extent = ViewBox.GetSize();
		return Extent.X > 0.0 && Extent.Y > 0.0 ? (ViewportFraction - ViewBox.Min) / Extent : FVector2D(-1.0, -1.0);
	}

	bool FPicking::CanPickAt(FVector2D ViewportFraction) const
	{
		const FVector2D Fraction = ToViewFraction(ViewportFraction);
		return Size.X > 0 && Size.Y > 0 && Fraction.X >= 0.0 && Fraction.Y >= 0.0 && Fraction.X < 1.0 && Fraction.Y < 1.0;
	}

	bool FPicking::WasObjectDrawn(uint32 ObjectId) const
	{
		return PublishedParts.ContainsByPredicate([ObjectId](const FPart& Part)
		{
			return Part.ObjectId == ObjectId && Part.bSubmitted;
		});
	}

	const AcCore::FDatGfxObjDrawing* FPicking::FindDrawing(uint32 Model) const
	{
		if (const TUniquePtr<AcCore::FDatGfxObjDrawing>* Existing = Geometry.Find(Model))
		{
			return Existing->Get();
		}
		if (!bTriedPortal)
		{
			bTriedPortal = true;
			const FString Directory = FindOriginalViewDatDirectory(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()));
			Portal = MakeUnique<AcCore::FDatContainer>();
			if (Directory.IsEmpty() || !Portal->Open(std::filesystem::path(*Directory) / "client_portal.dat"))
			{
				Portal.Reset();
			}
		}
		if (!Portal)
		{
			return nullptr;
		}
		std::vector<uint8_t> Bytes;
		TUniquePtr<AcCore::FDatGfxObjDrawing> Drawing = MakeUnique<AcCore::FDatGfxObjDrawing>();
		if (!Portal->ReadBytes(Model, Bytes) || !AcCore::DecodeDatGfxObjDrawing(Bytes.data(), Bytes.size(), *Drawing))
		{
			Drawing.Reset();
		}
		return Geometry.Add(Model, MoveTemp(Drawing)).Get();
	}

	static AcCore::FDatVector PickDatVector(const FVector& Vector)
	{
		return {static_cast<float>(Vector.X), static_cast<float>(-Vector.Y), static_cast<float>(Vector.Z)};
	}

	uint32 FPicking::Pick(FVector2D ViewportFraction, TFunctionRef<bool(uint32)> IsCandidate) const
	{
		if (!CanPickAt(ViewportFraction))
		{
			return 0;
		}
		const FMatrix ViewProjection(Projection);
		const FVector2D Fraction = ToViewFraction(ViewportFraction);
		const FVector4 Point = ViewProjection.Inverse().TransformFVector4(
			FVector4(2.0 * Fraction.X - 1.0, 1.0 - 2.0 * Fraction.Y, 1.0, 1.0));
		const FVector Direction = FVector(Point.X, Point.Y, Point.Z).GetSafeNormal();
		AcCore::FDatPartPicker Picker;
		for (const FPart& Part : PublishedParts)
		{
			if (!IsCandidate(Part.ObjectId))
			{
				continue;
			}
			const AcCore::FDatGfxObjDrawing* Drawing = FindDrawing(Part.Model);
			if (!Drawing)
			{
				continue;
			}
			const FVector LocalOrigin = Part.Transform.InverseTransformPosition(Camera) / AcUtil::AcToUe;
			const FVector LocalDirection = Part.Transform.InverseTransformVector(Direction);
			Picker.ConsiderPart(Part.ObjectId, Part.PartIndex, *Drawing,
				PickDatVector(LocalOrigin), PickDatVector(LocalDirection));
		}
		const std::optional<AcCore::FDatPartPick> Hit = Picker.GetHit();
		if (!Hit)
		{
			return 0;
		}
		// Retail validates the winner after scoring. An ineligible front object does not pick through to a farther one.
		const FPart* Winner = PublishedParts.FindByPredicate([Id = Hit->ObjectId](const FPart& Part)
		{
			return Part.ObjectId == Id;
		});
		return Winner && !Winner->bRejectWorldPick ? Winner->ObjectId : 0;
	}
}
