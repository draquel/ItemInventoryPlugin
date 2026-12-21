// Copyright Daniel Raquel. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Types/CGFItemTypes.h"

#include "ItemTestFragments.generated.h"

/** Test support: an instance fragment with nothing to show (the base class's empty display text) and nothing to send. */
UCLASS(NotBlueprintType, HideDropdown)
class UInstanceFragment_TestSilent : public UItemInstanceFragment
{
	GENERATED_BODY()
};
