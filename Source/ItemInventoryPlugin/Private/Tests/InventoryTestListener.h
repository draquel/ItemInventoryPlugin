// Copyright Daniel Raquel. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "Types/CGFCommonEnums.h"
#include "InventoryTestListener.generated.h"

/**
 * Test-only: records an inventory's events, which are dynamic delegates and need a UFUNCTION to bind to. Used by the
 * resize tests.
 */
UCLASS(Transient)
class UInventoryTestListener : public UObject
{
	GENERATED_BODY()

public:
	/** How many times OnInventoryChanged fired. */
	int32 Changed = 0;

	/** The refusals OnOperationFailed reported, in order. */
	TArray<EInventoryOperationResult> Failures;

	UFUNCTION()
	void OnChanged()
	{
		++Changed;
	}

	UFUNCTION()
	void OnFailed(EInventoryOperationResult Result)
	{
		Failures.Add(Result);
	}
};
