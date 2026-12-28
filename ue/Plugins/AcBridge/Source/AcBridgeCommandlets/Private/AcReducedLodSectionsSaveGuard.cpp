#include "AcReducedLodSectionsSaveGuard.h"
#include "AcAuthoredMeshTangents.h"
#include "AcReducedLodSections.h"
#include "AcRenditionCommandletLog.h"
#include "AcRenditionTextureCompression.h"

#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Misc/OutputDevice.h"
#include "StaticMeshCompiler.h"
#include "TextureCompiler.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"

static FCoreUObjectDelegates::FIsPackageOKToSaveDelegate ChainedDelegate;
static FDelegateHandle GuardHandle;
static bool bInstalled = false;

static FString FindProblem(UPackage& Package)
{
	if (!Package.GetName().StartsWith(TEXT("/Game/Mattekar/Rendition/")))
	{
		return FString();
	}
	FString Problem;
	ForEachObjectWithPackage(&Package, [&Problem](UObject* Object)
	{
		if (UStaticMesh* Mesh = Cast<UStaticMesh>(Object))
		{
			if (Mesh->IsCompiling())
			{
				FStaticMeshCompilingManager::Get().FinishCompilation({Mesh});
			}
			// A mesh with no built render data is not the section rule's to judge; the validator reports it.
			if (Mesh->GetRenderData())
			{
				Problem = AcReducedLodSections::Check(*Mesh);
			}
			if (Problem.IsEmpty())
			{
				Problem = AcAuthoredMeshTangents::Check(*Mesh);
			}
			return Problem.IsEmpty();
		}
		if (UTexture2D* Texture = Cast<UTexture2D>(Object))
		{
			FTextureCompilingManager::Get().FinishCompilation({Texture});
			Problem = AcRenditionTextureCompression::Check(*Texture);
			return Problem.IsEmpty();
		}
		return true;
	}, false);
	return Problem;
}

static bool IsPackageOkToSave(UPackage* Package, const FString& Filename, FOutputDevice* Error)
{
	if (Package)
	{
		if (const FString Problem = FindProblem(*Package); !Problem.IsEmpty())
		{
			UE_LOG(LogAcRenditionCommandlet, Error, TEXT("Refusing to save %s: %s"), *Package->GetName(), *Problem);
			// A refusal fails the save; it must not end the process. FSavePackageArgs defaults its error
			// device to GError, where any line is fatal, so a C++ save with default arguments would crash
			// the editor (#4543). The engine reports the refusal itself when the caller asks for save
			// errors, pointing at the log line above; other devices (the editor's own saves) still get it.
			if (Error && Error != GError)
			{
				Error->Logf(ELogVerbosity::Error, TEXT("Refusing to save %s: %s"), *Package->GetName(), *Problem);
			}
			return false;
		}
	}
	return ChainedDelegate.IsBound() ? ChainedDelegate.Execute(Package, Filename, Error) : true;
}

void AcReducedLodSectionsSaveGuard::Install()
{
	if (bInstalled)
	{
		return;
	}
	ChainedDelegate = FCoreUObjectDelegates::IsPackageOKToSaveDelegate;
	FCoreUObjectDelegates::IsPackageOKToSaveDelegate.BindStatic(&IsPackageOkToSave);
	GuardHandle = FCoreUObjectDelegates::IsPackageOKToSaveDelegate.GetHandle();
	bInstalled = true;
}

void AcReducedLodSectionsSaveGuard::Uninstall()
{
	if (!bInstalled)
	{
		return;
	}
	// Unwind only while the guard is still the top binding (a copy keeps its handle). If another
	// binder (Concert's lock manager) installed over it, that binder holds a copy of the guard and
	// will restore it; overwriting it here would drop that binder's check, and clearing the chain
	// would drop the editor's own. Leave both as they are.
	if (FCoreUObjectDelegates::IsPackageOKToSaveDelegate.GetHandle() == GuardHandle)
	{
		FCoreUObjectDelegates::IsPackageOKToSaveDelegate = ChainedDelegate;
		ChainedDelegate.Unbind();
	}
	GuardHandle.Reset();
	bInstalled = false;
}
