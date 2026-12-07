#pragma once

#include "NiagaraExternalSystemEditorUtilities.h"
#include "ToolsetRegistry/ToolsetDefinition.h"

#include "AcNiagaraEditBatchToolset.generated.h"

class UNiagaraEmitter;
class UNiagaraRendererProperties;
class UNiagaraScript;
class UNiagaraSystem;

/**
 * One edit in a batch (#4851). Op names the Niagara toolset function it stands for (UNiagaraToolset_System):
 * AddEmitter, RemoveEmitter, SetEmitterData, AddRenderer, RemoveRenderer, SetRendererData, AddModule, RemoveModule,
 * AddSetParametersModule or SetStackInputData. Ref is that function's stack reference (its emitter, module, renderer
 * or input); the other fields are its remaining arguments under the same names.
 *
 * ModuleFrom and RendererFrom take the module or renderer an earlier edit of the same batch added (that edit's
 * index), so a batch can add a module and then set its inputs.
 */
USTRUCT()
struct FAcNiagaraEdit
{
	GENERATED_BODY()

	UPROPERTY()
	FString Op;

	UPROPERTY()
	FNiagaraExt_StackItemReference Ref;

	UPROPERTY()
	FNiagaraExt_StackInputValue InputData;

	UPROPERTY()
	TObjectPtr<UNiagaraEmitter> TemplateEmitter = nullptr;

	UPROPERTY()
	FName EmitterName;

	UPROPERTY()
	TObjectPtr<UNiagaraScript> ModuleAsset = nullptr;

	UPROPERTY()
	TArray<FNiagaraExt_SetParameterEntry> Parameters;

	UPROPERTY()
	TSubclassOf<UNiagaraRendererProperties> RendererClass;

	UPROPERTY()
	FNiagaraExt_EmitterData EmitterData;

	UPROPERTY()
	FNiagaraExt_RendererData RendererData;

	UPROPERTY()
	int32 ModuleFrom = INDEX_NONE;

	UPROPERTY()
	int32 RendererFrom = INDEX_NONE;
};

/** What one edit made: the emitter AddEmitter added, the module AddModule or AddSetParametersModule added, the
 * renderer AddRenderer added. Empty for the other edits. */
USTRUCT()
struct FAcNiagaraEditResult
{
	GENERATED_BODY()

	UPROPERTY()
	FNiagaraExt_EmitterTopology Emitter;

	UPROPERTY()
	FNiagaraExt_ModuleTopology Module;

	UPROPERTY()
	FNiagaraExt_RendererRef Renderer;
};

/**
 * Niagara system edits applied as a batch under one edit context (#4851). Each Niagara toolset call builds a fresh
 * system view model, about 100 ms of every call, and a recipe makes hundreds of them; a batch builds it once. The
 * edits run through the same UNiagaraExternalEditUtilities functions the toolset wraps, in order, each refreshing
 * the stack it changed, as the asset editor's own view model does across many edits.
 */
UCLASS()
class UAcNiagaraEditBatchToolset final : public UToolsetDefinition
{
	GENERATED_BODY()

public:
	/**
	 * Apply Edits to System in order, under one edit context, and return what each made. Stops at the first edit that
	 * fails, with its index and the toolset's error: the edits before it stay applied, as separate toolset calls
	 * would have left them.
	 */
	UFUNCTION(meta = (AICallable), Category = "AcBridge|Niagara")
	static TArray<FAcNiagaraEditResult> ApplyEdits(UNiagaraSystem* System, const TArray<FAcNiagaraEdit>& Edits);

	/** Register after the Niagara toolsets, whose JSON converters the edit fields need. Returns whether it registered. */
	static bool Register();
	static void Unregister();
	/** Put t.MaxFPS back if ac.Niagara.LiftFrameRate still holds it lifted: the module's shutdown calls this, so the
	 * original value and priority are not lost with the module. */
	static void RestoreFrameRate();
};
