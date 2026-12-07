#pragma once

#include "Containers/Array.h"
#include "Containers/StaticArray.h"
#include "Containers/UnrealString.h"
#include "HAL/CriticalSection.h"

enum class EAcNativePresentationKind : uint8
{
	Script,
	Effect,
	ParticleHook,
	Sound,
	Teleport,
	Logout,
	Count
};

enum class EAcNativePresentationResult : uint8 { Started, Skipped, Failed };

struct FAcNativePresentationCounts
{
	uint64 Received = 0;
	uint64 Started = 0;
	uint64 Skipped = 0;
	uint64 Unmatched = 0;
	uint32 Pending = 0;
};

struct ACCLIENTNATIVE_API FAcNativePresentationReport
{
	TStaticArray<FAcNativePresentationCounts, static_cast<uint8>(EAcNativePresentationKind::Count)> Families;
	TArray<FString> Failures;
	bool IsClean() const;
	FString Describe() const;
};

/** Session-local bounded request/consumer accounting. Transport and game threads may both call it. */
class ACCLIENTNATIVE_API FAcNativePresentationAudit final
{
public:
	uint64 Expect(EAcNativePresentationKind Kind, uint32 ObjectId, uint32 Detail, double Now, uint64 Delivery = 0);
	void BindDelivery(uint64 Ticket, uint64 Delivery);
	void Complete(uint64 Ticket, EAcNativePresentationResult Result, double Now, const TCHAR* Reason = TEXT(""));
	void CompleteDelivery(EAcNativePresentationKind Kind, uint64 Delivery, EAcNativePresentationResult Result,
		double Now, const TCHAR* Reason = TEXT(""));
	FAcNativePresentationReport Snapshot(double Now);
	void Reset();

private:
	struct FPending
	{
		uint64 Ticket = 0;
		uint64 Delivery = 0;
		EAcNativePresentationKind Kind = EAcNativePresentationKind::Script;
		uint32 ObjectId = 0;
		uint32 Detail = 0;
		double Deadline = 0.0;
	};
	void ExpireLocked(double Now);
	void FinishLocked(int32 Index, EAcNativePresentationResult Result, const TCHAR* Reason);
	FCriticalSection Mutex;
	uint64 NextTicket = 0;
	TArray<FPending> Pending;
	FAcNativePresentationReport Report;
};
