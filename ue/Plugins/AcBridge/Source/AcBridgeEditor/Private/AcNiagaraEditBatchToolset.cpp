#include "AcNiagaraEditBatchToolset.h"

#include "HAL/IConsoleManager.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Modules/ModuleManager.h"
#include "NiagaraSystem.h"
#include "ToolsetRegistry/UToolsetRegistry.h"
#include "Util/AcConsoleVariableOverride.h"

static const FName NiagaraToolsetsModule(TEXT("NiagaraToolsets"));

// The editor's frame-rate cap (t.MaxFPS, the player's Frame Rate Limit) paces every editor MCP call: at 10 fps each
// waits for a 100 ms frame. A recipe lifts it while it authors and puts it back, set-by priority included (#4851).
static FAcConsoleVariableOverride GAuthoringMaxFps;

static FAutoConsoleCommand GAcNiagaraLiftFrameRateCommand(
	TEXT("ac.Niagara.LiftFrameRate"),
	TEXT("ac.Niagara.LiftFrameRate 1|0 -- lift t.MaxFPS while a Niagara recipe authors through editor MCP (1), or put "
		"it back exactly as it was (0)."),
	FConsoleCommandWithArgsDelegate::CreateStatic([](const TArray<FString>& Args)
	{
		if (Args.Num() == 1 && Args[0] == TEXT("1"))
		{
			GAuthoringMaxFps.Apply(TEXT("t.MaxFPS"), TEXT("0"));
		}
		else
		{
			GAuthoringMaxFps.Restore();
		}
	}));

// The edit's stack reference, on the batch's system, with the module or renderer an earlier edit added filled in.
static bool ResolveReference(const FAcNiagaraEdit& Edit, const TArray<FAcNiagaraEditResult>& Earlier,
	UNiagaraSystem& System, FNiagaraExt_StackItemReference& OutReference, FString& OutError)
{
	OutReference = Edit.Ref;
	if (OutReference.System && OutReference.System != &System)
	{
		OutError = TEXT("its reference names another system than the batch's");
		return false;
	}
	OutReference.System = &System;
	if (Edit.ModuleFrom != INDEX_NONE)
	{
		if (!Earlier.IsValidIndex(Edit.ModuleFrom) || Earlier[Edit.ModuleFrom].Module.ModuleName.IsNone())
		{
			OutError = FString::Printf(TEXT("ModuleFrom %d is not an earlier edit that added a module"), Edit.ModuleFrom);
			return false;
		}
		OutReference.ModuleName = Earlier[Edit.ModuleFrom].Module.ModuleName;
	}
	if (Edit.RendererFrom != INDEX_NONE)
	{
		if (!Earlier.IsValidIndex(Edit.RendererFrom) || Earlier[Edit.RendererFrom].Renderer.RendererIndex == INDEX_NONE)
		{
			OutError = FString::Printf(TEXT("RendererFrom %d is not an earlier edit that added a renderer"), Edit.RendererFrom);
			return false;
		}
		OutReference.RendererIndex = Earlier[Edit.RendererFrom].Renderer.RendererIndex;
	}
	return true;
}

// One edit through the utility the Niagara toolset function of the same name wraps. False for an unknown Op.
static bool ApplyEdit(const FAcNiagaraEdit& Edit, const FNiagaraExt_StackItemReference& Reference,
	FNiagaraExternalEditContext& Context, FAcNiagaraEditResult& OutResult)
{
	using Utilities = UNiagaraExternalEditUtilities;
	const FString& Op = Edit.Op;
	if (Op == TEXT("SetStackInputData"))
	{
		Utilities::SetStackInputData(Reference, Edit.InputData, Context);
	}
	else if (Op == TEXT("AddSetParametersModule"))
	{
		Utilities::AddSetParametersModule(Reference, Edit.Parameters, OutResult.Module, Context);
	}
	else if (Op == TEXT("AddModule"))
	{
		Utilities::AddModule(Reference, Edit.ModuleAsset, OutResult.Module, Context);
	}
	else if (Op == TEXT("RemoveModule"))
	{
		Utilities::RemoveModule(Reference, Context);
	}
	else if (Op == TEXT("AddEmitter"))
	{
		Utilities::AddEmitter(Edit.TemplateEmitter, Edit.EmitterName, OutResult.Emitter, Context);
	}
	else if (Op == TEXT("RemoveEmitter"))
	{
		Utilities::RemoveEmitter(Reference, Context);
	}
	else if (Op == TEXT("SetEmitterData"))
	{
		Utilities::SetEmitterData(Reference, Edit.EmitterData, Context);
	}
	else if (Op == TEXT("AddRenderer"))
	{
		Utilities::AddRenderer(Reference, Edit.RendererClass, OutResult.Renderer, Context);
	}
	else if (Op == TEXT("RemoveRenderer"))
	{
		Utilities::RemoveRenderer(Reference, Context);
	}
	else if (Op == TEXT("SetRendererData"))
	{
		Utilities::SetRendererData(Reference, Edit.RendererData, Context);
	}
	else
	{
		return false;
	}
	return true;
}

TArray<FAcNiagaraEditResult> UAcNiagaraEditBatchToolset::ApplyEdits(UNiagaraSystem* System, const TArray<FAcNiagaraEdit>& Edits)
{
	TArray<FAcNiagaraEditResult> Results;
	if (!System)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("ApplyEdits: System is required"));
		return Results;
	}
	FNiagaraExternalEditContext Context(System);
	for (int32 Index = 0; Index < Edits.Num(); ++Index)
	{
		const FAcNiagaraEdit& Edit = Edits[Index];
		FNiagaraExt_StackItemReference Reference;
		FString Error;
		FAcNiagaraEditResult Result;
		const bool bResolved = ResolveReference(Edit, Results, *System, Reference, Error);
		if (bResolved && !ApplyEdit(Edit, Reference, Context, Result))
		{
			Error = TEXT("unknown Op");
		}
		else if (bResolved && Context.HasErrors())
		{
			TArray<FString> Messages;
			for (const FText& Message : Context.Errors)
			{
				Messages.Add(Message.ToString());
			}
			Error = FString::Join(Messages, TEXT("; "));
		}
		if (!Error.IsEmpty())
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("ApplyEdits: edit %d (%s) failed after %d applied: %s"),
				Index, *Edit.Op, Index, *Error));
			return Results;
		}
		Results.Add(MoveTemp(Result));
	}
	return Results;
}

bool UAcNiagaraEditBatchToolset::Register()
{
	if (!UToolsetRegistry::IsAvailable() || !FModuleManager::Get().ModuleExists(*NiagaraToolsetsModule.ToString()))
	{
		return false;
	}
	// A class bakes its argument schema when it registers, through the converters registered by then; the edit
	// fields' Niagara values and types need the Niagara toolsets' converters.
	if (!FModuleManager::Get().LoadModule(NiagaraToolsetsModule))
	{
		return false;
	}
	UToolsetRegistry::RegisterToolsetClass(StaticClass());
	return true;
}

void UAcNiagaraEditBatchToolset::Unregister()
{
	UToolsetRegistry::UnregisterToolsetClass(StaticClass());
}

void UAcNiagaraEditBatchToolset::RestoreFrameRate()
{
	GAuthoringMaxFps.Restore();
}
