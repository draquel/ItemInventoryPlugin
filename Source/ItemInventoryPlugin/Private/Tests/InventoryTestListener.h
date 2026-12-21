// Copyright Daniel Raquel. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "Components/ContainerComponent.h"
#include "Types/CGFCommonEnums.h"
#include "InventoryTestListener.generated.h"

/**
 * Test-only: records an inventory's and a container's events, which are dynamic delegates and need a UFUNCTION to bind
 * to. Used by the resize and container tests.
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

	/** What a player's inventory reported, in order: "+Name" a container opened, "-Name" one closed ("-None" for one that is gone). */
	TArray<FString> Shown;

	/** How many times a container's OnOpened and OnClosed fired. */
	int32 Opened = 0;
	int32 Closed = 0;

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

	UFUNCTION()
	void OnContainerShown(UContainerComponent* Container)
	{
		Shown.Add(TEXT("+") + GetNameSafe(Container));
	}

	UFUNCTION()
	void OnContainerHidden(UContainerComponent* Container)
	{
		Shown.Add(TEXT("-") + GetNameSafe(Container));
	}

	UFUNCTION()
	void OnUseOpened(UContainerComponent* Container, AActor* PlayerPawn)
	{
		++Opened;
	}

	UFUNCTION()
	void OnUseClosed(UContainerComponent* Container, AActor* PlayerPawn)
	{
		++Closed;
	}
};
