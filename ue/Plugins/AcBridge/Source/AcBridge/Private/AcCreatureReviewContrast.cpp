#include "AcCreatureReviewSession.h"
#include "AcCreaturePilotComponent.h"
#include "AcLightingController.h"
#include "AcObjectMirror.h"
#include "AcPresentationFrameDomain.h"
#include "GameFramework/Actor.h"

bool FAcCreatureReviewSession::SetContrast(const FString& Mode)
{
	if (bCapturing) { return false; }
	if (Mode != TEXT("normal") && Mode != TEXT("objects") && Mode != TEXT("slots") && Mode != TEXT("regions")) { return false; }
	if (Mode != TEXT("normal") && !ReviewMaterials.IsAvailable())
	{
		Message = TEXT("Inspection material unavailable in this build.");
		return false;
	}
	if (Mode == TEXT("regions") && (!Pilot.IsValid() || !ReviewMaterials.LoadRegions(Pilot->AuthoredDirectory, Message)))
	{
		return false;
	}
	ContrastMode = Mode;
	Message = TEXT("Preview only. Close restores the starting values. Copy edits exports authored parameters.");
	UpdateContrast();
	return true;
}

void FAcCreatureReviewSession::UpdateContrast()
{
	if (ContrastMode == TEXT("normal") || !Pilot.IsValid())
	{
		ReviewMaterials.Restore();
		ContrastLegend = TEXT("Original materials");
		return;
	}
	static const FLinearColor Palette[] = {
		{0,1,1}, {1,0,1}, {1,1,0}, {0.1f,1,0.05f}, {1,0.15f,0}, {0.2f,0.3f,1}, {1,1,1}, {1,0.3f,0.6f}};
	static const TCHAR* Names[] = {TEXT("Cyan"),TEXT("Magenta"),TEXT("Yellow"),TEXT("Green"),
		TEXT("Orange"),TEXT("Blue"),TEXT("White"),TEXT("Pink")};
	// Cancel the world's manual exposure bias for these unlit colors only. Keep
	// the environment and the user's exposure setting intact.
	const float EV = bCapturing ? CaptureExposure : UAcLightingController::GetEffectiveExposureEV() + UAcLightingController::GetWeatherExposureOffsetEV();
	const float Gain = FMath::Pow(2.0f, -FMath::Clamp(EV, -20.0f, 20.0f));
	ReviewMaterials.BeginFrame();
	ContrastLegend.Reset();
	int32 NextSlotColor = 0;
	const auto Paint = [&](UMeshComponent& Mesh, const FString& Label, int32 ObjectColor)
	{
		const TArray<FName> SlotNames = Mesh.GetMaterialSlotNames();
		if (ContrastMode == TEXT("objects"))
		{
			ContrastLegend += FString::Printf(TEXT("%s: %s (%d slots)\n"), Names[ObjectColor % 8], *Label, Mesh.GetNumMaterials());
		}
		for (int32 Slot = 0; Slot < Mesh.GetNumMaterials(); ++Slot)
		{
			const int32 Color = (ContrastMode == TEXT("slots") ? NextSlotColor++ : ObjectColor) % 8;
			ReviewMaterials.Color(Mesh, Slot, Palette[Color] * Gain);
			if (ContrastMode == TEXT("slots"))
			{
				ContrastLegend += FString::Printf(TEXT("%s: %s / %s slot %d (%s)\n"), Names[Color], *Label,
					*Mesh.GetName(), Slot, SlotNames.IsValidIndex(Slot) ? *SlotNames[Slot].ToString() : TEXT("unnamed"));
			}
		}
	};
	if (ContrastMode == TEXT("regions"))
	{
		for (int32 Slot = 0; Slot < Pilot->GetNumMaterials(); ++Slot) { ReviewMaterials.Regions(*Pilot, Slot, Gain); }
		ContrastLegend = TEXT("Cyan: skin | Orange: leather\nBlue: cloth | Yellow: metal\nBlended colors show mixed coverage.\nMagenta: equipment (no region mask)\n");
	}
	else { Paint(*Pilot, TEXT("Creature"), 0); }
	const auto Frame = Pilot->Presentation.IsValid() ? Pilot->Presentation->GetPresentationFrame() : nullptr;
	if (Frame && Pilot->Mirror.IsValid())
	{
		TArray<uint32> Items;
		for (const FAcObjectAttachmentV1& Attachment : Frame->Attachments)
		{
			if (Attachment.ParentId == Pilot->TargetObjectId) { Items.AddUnique(Attachment.ObjectId); }
		}
		Items.Sort();
		for (int32 Index = 0; Index < Items.Num(); ++Index)
		{
			AActor* Actor = Pilot->Mirror->FindMirroredActor(Items[Index]);
			if (!Actor || Actor->IsHidden()) { continue; }
			TInlineComponentArray<UMeshComponent*> Meshes(Actor);
			Meshes.Sort([](const UMeshComponent& A, const UMeshComponent& B) { return A.GetName() < B.GetName(); });
			for (UMeshComponent* Mesh : Meshes)
			{
				if (Mesh->IsVisible() && !Mesh->bHiddenInGame)
				{
					Paint(*Mesh, FString::Printf(TEXT("Item 0x%08X"), Items[Index]), ContrastMode == TEXT("regions") ? 1 : Index + 1);
				}
			}
		}
	}
	ReviewMaterials.EndFrame();
}
