#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"

struct AcBridgeFrame;
struct AcOriginalViewEntityPart;

namespace AcOriginalViewScenePrivate
{
	struct FParticleEmitterDrawReport
	{
		uint32 EmitterId = 0;
		uint32 InfoId = 0;
		uint32 OccupiedSlots = 0;
		uint32 AdmittedSlots = 0;
		uint32 ProcessedSlots = 0;
		uint32 SubmittedSections = 0;
		bool bRooms = false;
		TMap<FString, uint32> Rejections;

		void Reject(const TCHAR* Reason, uint32 Count = 1);
		FString Describe() const;
	};

	struct FObjectDrawReport
	{
		uint32 ObjectId = 0;
		uint32 SubmittedEntitySections = 0;
		uint32 OmittedEmitters = 0;
		TArray<FParticleEmitterDrawReport> Emitters;
		TMap<const AcOriginalViewEntityPart*, const TCHAR*> EntityOutcomes;

		int32 AddEmitter();
		void AppendCaptureNotes(const AcBridgeFrame& Source, TArray<FString>& OutNotes) const;
		void Log(const AcBridgeFrame& Source) const;
	};

	uint32 RequestedObjectDrawReport();
	void ClearObjectDrawReportRequest();
}
