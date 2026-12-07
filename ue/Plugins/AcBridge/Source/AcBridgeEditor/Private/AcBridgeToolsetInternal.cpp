#include "AcBridgeToolsetInternal.h"

#include "AcBridgeSubsystem.h"
#include "Editor.h"
#include "Engine/World.h"
#include "Kismet/KismetSystemLibrary.h"

namespace AcBridgeToolsetPrivate
{
	void RaiseError(const FString& Message)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("AcBridgeToolset: %s"), *Message));
	}

	// The active world -- PIE if playing, else the editor world.
	UWorld* GetActiveWorld()
	{
		if (GEditor == nullptr)
		{
			return nullptr;
		}
		return GEditor->PlayWorld != nullptr
			? static_cast<UWorld*>(GEditor->PlayWorld)
			: GEditor->GetEditorWorldContext().World();
	}

	// The mirror subsystem in the active world -- PIE if playing, else the editor world.
	UAcBridgeSubsystem* GetMirrorSubsystem()
	{
		UWorld* World = GetActiveWorld();
		return World != nullptr ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	}
}
