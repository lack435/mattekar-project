#include "AcPrecisionFieldGraph.h"

#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionAdd.h"
#include "Materials/MaterialExpressionCollectionParameter.h"
#include "Materials/MaterialExpressionComponentMask.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionObjectPositionWS.h"
#include "Materials/MaterialExpressionSubtract.h"
#include "Materials/MaterialExpressionWorldPosition.h"
#include "Materials/MaterialParameterCollection.h"

template <typename ExpressionType>
static ExpressionType* CreateExpression(UMaterial& Material, int32 X, int32 Y)
{
	return Cast<ExpressionType>(UMaterialEditingLibrary::CreateMaterialExpression(
		&Material, ExpressionType::StaticClass(), X, Y));
}

static UMaterialExpressionWorldPosition* CreateWorldPosition(UMaterial& Material, int32 X, int32 Y)
{
	UMaterialExpressionWorldPosition* Position = CreateExpression<UMaterialExpressionWorldPosition>(Material, X, Y);
	if (Position)
	{
		Position->WorldPositionShaderOffset = WPT_ExcludeAllShaderOffsets;
	}
	return Position;
}

static UMaterialExpressionComponentMask* CreateMaskXY(UMaterial& Material, UMaterialExpression& Input, int32 X, int32 Y)
{
	UMaterialExpressionComponentMask* Mask = CreateExpression<UMaterialExpressionComponentMask>(Material, X, Y);
	if (Mask)
	{
		Mask->R = true;
		Mask->G = true;
		Mask->B = false;
		Mask->A = false;
		Mask->Input.Connect(0, &Input);
	}
	return Mask;
}

UMaterialExpression* AcPrecisionField::AddObjectFrameCm(UMaterial& Material, int32 X, int32 Y)
{
	UMaterialExpressionWorldPosition* Position = CreateWorldPosition(Material, X - 250, Y);
	UMaterialExpressionObjectPositionWS* Object = CreateExpression<UMaterialExpressionObjectPositionWS>(Material, X - 250, Y + 120);
	UMaterialExpressionSubtract* Frame = CreateExpression<UMaterialExpressionSubtract>(Material, X, Y);
	if (!Position || !Object || !Frame)
	{
		return nullptr;
	}
	Frame->Desc = TEXT("Bounded object frame (cm)");
	Frame->A.Connect(0, Position);
	Frame->B.Connect(0, Object);
	return Frame;
}

UMaterialExpression* AcPrecisionField::AddWorldAnchoredUv(UMaterial& Material, UMaterialExpression& Scale,
	UMaterialExpression* Offset, int32 X, int32 Y)
{
	UMaterialParameterCollection* World = LoadObject<UMaterialParameterCollection>(nullptr,
		TEXT("/Game/Mattekar/RuntimeContent/MPC_AcWorld.MPC_AcWorld"));
	UMaterialExpressionWorldPosition* Position = CreateWorldPosition(Material, X - 700, Y);
	UMaterialExpressionCollectionParameter* Origin =
		CreateExpression<UMaterialExpressionCollectionParameter>(Material, X - 700, Y + 120);
	if (!World || !Position || !Origin)
	{
		return nullptr;
	}
	Origin->Collection = World;
	Origin->ParameterName = TEXT("WorldOriginCm");
	Origin->ParameterId = World->GetParameterId(Origin->ParameterName);
	// Every step below stays large-world: the masks, the sum and the affine map all keep
	// WorldPosition's double-float type, so nothing is rounded until the final node.
	UMaterialExpressionComponentMask* PositionXY = CreateMaskXY(Material, *Position, X - 550, Y);
	UMaterialExpressionComponentMask* OriginXY = CreateMaskXY(Material, *Origin, X - 550, Y + 120);
	UMaterialExpressionAdd* Absolute = CreateExpression<UMaterialExpressionAdd>(Material, X - 400, Y);
	UMaterialExpressionMultiply* Scaled = CreateExpression<UMaterialExpressionMultiply>(Material, X - 250, Y);
	UMaterialExpressionCustom* Demote = CreateExpression<UMaterialExpressionCustom>(Material, X, Y);
	if (!PositionXY || !OriginXY || !Absolute || !Scaled || !Demote)
	{
		return nullptr;
	}
	Absolute->A.Connect(0, PositionXY);
	Absolute->B.Connect(0, OriginXY);
	Scaled->A.Connect(0, Absolute);
	Scaled->B.Connect(0, &Scale);
	UMaterialExpression* Mapped = Scaled;
	if (Offset)
	{
		UMaterialExpressionAdd* Shifted = CreateExpression<UMaterialExpressionAdd>(Material, X - 120, Y);
		if (!Shifted)
		{
			return nullptr;
		}
		Shifted->A.Connect(0, Scaled);
		Shifted->B.Connect(0, Offset);
		Mapped = Shifted;
	}
	Demote->Description = TEXT("World-anchored UV");
	Demote->OutputType = CMOT_Float2;
	Demote->Inputs.Reset();
	FCustomInput& Pin = Demote->Inputs.AddDefaulted_GetRef();
	Pin.InputName = TEXT("Uv");
	Pin.Input.Connect(0, Mapped);
	Demote->Code = TEXT("return Uv;");
	return Demote;
}
