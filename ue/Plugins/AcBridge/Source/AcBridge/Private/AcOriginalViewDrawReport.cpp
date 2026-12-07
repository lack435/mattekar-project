#include "AcOriginalViewDrawReport.h"

#include "AcBridgeLog.h"
#include "HAL/IConsoleManager.h"
#include "Math/UnrealMathUtility.h"
#include "ac_bridge_protocol.h"

namespace AcOriginalViewScenePrivate
{
static uint32 PendingObjectId = 0;

static FAutoConsoleCommand ReportObjectCommand(
	TEXT("ac.OriginalView.ReportObject"),
	TEXT("Log the next submitted Original View frame's draw decisions for one object. Usage: ac.OriginalView.ReportObject 0x50000001"),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Arguments)
	{
		if (Arguments.Num() == 1)
		{
			const TCHAR* const Start = *Arguments[0];
			TCHAR* End = nullptr;
			const uint64 Value = FCString::Strtoui64(Start, &End, 0);
			if (End && End != Start && !*End && Value && Value <= MAX_uint32)
			{
				PendingObjectId = static_cast<uint32>(Value);
				return;
			}
		}
		UE_LOG(LogAcBridge, Display, TEXT("Usage: ac.OriginalView.ReportObject 0x50000001"));
	}));

uint32 RequestedObjectDrawReport()
{
	return PendingObjectId;
}

void ClearObjectDrawReportRequest()
{
	PendingObjectId = 0;
}

void FParticleEmitterDrawReport::Reject(const TCHAR* Reason, uint32 Count)
{
	Rejections.FindOrAdd(Reason) += Count;
}

FString FParticleEmitterDrawReport::Describe() const
{
	FString Text = FString::Printf(TEXT("%s emitter=%08X info=%08X occupied_slots=%u submitted_sections=%u"),
		bRooms ? TEXT("rooms") : TEXT("landscape"), EmitterId, InfoId, OccupiedSlots, SubmittedSections);
	TArray<FString> Reasons;
	Rejections.GetKeys(Reasons);
	Reasons.Sort();
	for (const FString& Reason : Reasons)
	{
		Text += FString::Printf(TEXT(" | %s (%u)"), *Reason, Rejections.FindChecked(Reason));
	}
	if (AdmittedSlots > ProcessedSlots)
	{
		Text += FString::Printf(TEXT(" | culled: no cell draw pass (%u)"), AdmittedSlots - ProcessedSlots);
	}
	return Text;
}

int32 FObjectDrawReport::AddEmitter()
{
	constexpr int32 MaximumReportedEmitters = 64;
	if (Emitters.Num() == MaximumReportedEmitters)
	{
		++OmittedEmitters;
		return INDEX_NONE;
	}
	return Emitters.AddDefaulted();
}

void FObjectDrawReport::Log(const AcBridgeFrame& Source) const
{
	UE_LOG(LogAcBridge, Display, TEXT("Original View object %08X prepared_entity_parts=%d submitted_entity_sections=%u particle_emitter_rows=%d omitted_rows=%u"),
		ObjectId, EntityOutcomes.Num(), SubmittedEntitySections, Emitters.Num(), OmittedEmitters);
	TMap<FString, uint32> EntityRejections;
	for (const TPair<const AcOriginalViewEntityPart*, const TCHAR*>& Part : EntityOutcomes)
	{
		if (Part.Value)
		{
			// The pose cell says which room a part waits on, as one culled on cell visibility needs.
			++EntityRejections.FindOrAdd(FString::Printf(TEXT("%s, pose cell %08X (%.2f %.2f %.2f)"), Part.Value,
				Part.Key->pose.cell_id, Part.Key->pose.origin.x, Part.Key->pose.origin.y, Part.Key->pose.origin.z));
		}
	}
	for (const TPair<FString, uint32>& Rejection : EntityRejections)
	{
		UE_LOG(LogAcBridge, Display, TEXT("  entity parts %s (%u)"), *Rejection.Key, Rejection.Value);
	}
	for (const FParticleEmitterDrawReport& Emitter : Emitters)
	{
		UE_LOG(LogAcBridge, Display, TEXT("  %s"), *Emitter.Describe());
	}
	TArray<FString> CaptureNotes;
	AppendCaptureNotes(Source, CaptureNotes);
	for (const FString& Note : CaptureNotes)
	{
		UE_LOG(LogAcBridge, Display, TEXT("  %s"), *Note);
	}
}

void FObjectDrawReport::AppendCaptureNotes(const AcBridgeFrame& Source, TArray<FString>& OutNotes) const
{
	if (!(Source.particles.flags & AC_PARTICLE_FRAME_READY))
	{
		return;
	}
	const bool bPairedGeometry = (Source.particle_visuals.flags & AC_PARTICLE_VISUAL_FRAME_READY) &&
		Source.particles.epoch == Source.particle_visuals.epoch &&
		Source.particles.event_sequence == Source.particle_visuals.event_sequence;
	const uint32 ObjectCount = FMath::Min(Source.header.object_count, AC_BRIDGE_MAX_OBJECTS);
	for (uint32 Index = 0; Index < ObjectCount; ++Index)
	{
		const AcParticleOwnerState& Owner = Source.particles.owners[Index];
		if (Owner.object_id != ObjectId)
		{
			continue;
		}
		if ((Owner.flags & AC_PARTICLE_OWNER_CENSUS_TRUNCATED) != 0)
		{
			OutNotes.Add(TEXT("source particle emitter census truncated by capture budget"));
		}
		if ((Owner.flags & AC_PARTICLE_OWNER_CENSUS_FAULT) != 0)
		{
			OutNotes.Add(TEXT("source particle emitter census faulted, earlier emitters may still be retained"));
		}
		if (!bPairedGeometry)
		{
			break;
		}
		const uint32 RangeCount = FMath::Min3(Source.particles.emitter_count,
			Source.particle_visuals.emitter_count, AC_BRIDGE_MAX_PARTICLE_EMITTERS);
		if (Owner.first_emitter >= RangeCount)
		{
			break;
		}
		const uint32 End = Owner.first_emitter + FMath::Min(Owner.emitter_count, RangeCount - Owner.first_emitter);
		for (uint32 Emitter = Owner.first_emitter; Emitter < End; ++Emitter)
		{
			const uint32 Flags = Source.particle_visuals.ranges[Emitter].flags;
			const uint32 EmitterId = Source.particles.emitters[Emitter].emitter_id;
			if ((Flags & AC_PARTICLE_VISUAL_RANGE_TRUNCATED) != 0)
			{
				OutNotes.Add(FString::Printf(TEXT("emitter=%08X source particle geometry truncated by capture budget"), EmitterId));
			}
			if ((Flags & AC_PARTICLE_VISUAL_RANGE_FAULT) != 0)
			{
				OutNotes.Add(FString::Printf(
					TEXT("emitter=%08X source particle geometry capture fault, earlier geometry may still be retained"),
					EmitterId));
			}
		}
		break;
	}
}
}
