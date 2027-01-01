#pragma once

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"

/**
 * One mod's saved settings (#10577): a bounded map of text, number and yes/no values, and its file's JSON,
 * `{"version": 1, "values": {"key": "text" | 1.5 | true}}`. Keys ignore case.
 */
class FAcUiModData
{
public:
	static constexpr int32 MaxKeys = 256;
	static constexpr int32 MaxKeyLength = 64;
	static constexpr int32 MaxTextLength = 4096;
	/** All keys and text together, in UTF-8. */
	static constexpr int32 MaxBytes = 256 * 1024;
	/** A file is never larger: JSON writes one byte as six at most, and a number or a flag in under 64. */
	static constexpr int64 MaxFileBytes = 2 * 1024 * 1024;

	enum class EType : uint8 { Text, Number, Bool };
	struct FValue
	{
		EType Type = EType::Text;
		FString Text;
		double Number = 0.0;
		bool bFlag = false;

		bool operator==(const FValue& Other) const;
	};

	enum class EParse : uint8
	{
		Read,
		/** Written by a later game: keep the file as it is. */
		Newer,
		/** Not one of these files. */
		Corrupt,
	};

	/** False, changing nothing, when the key, the value or the total is over a limit. */
	bool Set(const FString& Key, const FValue& Value);
	bool Remove(const FString& Key);
	const FValue* Find(const FString& Key) const { return Values.Find(Key); }
	const TMap<FString, FValue>& GetValues() const { return Values; }

	FString Serialize() const;
	/** A value that is not of a kind above, or is over a limit, is left out and counted; the rest are kept. */
	EParse Parse(const FString& Text, int32& OutLeftOut);

private:
	static int32 CountBytes(const FString& Key, const FValue& Value);

	TMap<FString, FValue> Values;
	int32 Bytes = 0;
};
