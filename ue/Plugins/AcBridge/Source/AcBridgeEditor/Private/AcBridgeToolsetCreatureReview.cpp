#include "AcBridgeToolset.h"
#include "AcBridgeToolsetInternal.h"
#include "AcCreatureReference.h"
#include "AcCreatureReview.h"

FString UAcBridgeToolset::ControlCreatureReview(const FString& Action, const FString& ObjectId,
	const FString& Property, double Value)
{
	UWorld* World = AcBridgeToolsetPrivate::GetActiveWorld();
	return World ? AcControlCreatureReview(*World, Action, ObjectId, Property, Value)
		: TEXT("{\"error\":\"No active world\"}");
}

FString UAcBridgeToolset::CaptureCreatureReference(const FString& ObjectId, const FString& Mode)
{
	UWorld* World = AcBridgeToolsetPrivate::GetActiveWorld();
	return World ? AcCaptureCreatureReference(*World, ObjectId, Mode)
		: TEXT("{\"error\":\"No active world\"}");
}
