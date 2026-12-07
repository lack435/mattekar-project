#pragma once

namespace AcCore
{
	class FByteReader;
	struct FObjDesc;

	bool ReadObjDesc(FByteReader& Reader, FObjDesc& OutDesc);
}
