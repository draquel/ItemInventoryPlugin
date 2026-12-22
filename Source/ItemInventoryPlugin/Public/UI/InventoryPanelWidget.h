// Copyright Daniel Raquel. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "UI/InventorySlotWidget.h"
#include "InventoryPanelWidget.generated.h"

class UInventoryComponent;
class UBorder;
class UVerticalBox;
class UUniformGridPanel;
class UTextBlock;

/**
 * Floating inventory panel widget.
 *
 * Shows a grid of inventory slots starting from StartSlotIndex
 * (typically after the hotbar slots). Toggle-visible when the
 * player opens the inventory UI. It shows the slots its machine has
 * (UInventoryComponent::GetSlotCount: a client is sent the slots, not
 * MaxSlots) and builds its grid again when their number changes.
 */
UCLASS(BlueprintType, Blueprintable)
class ITEMINVENTORYPLUGIN_API UInventoryPanelWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	// --- Style ---

	/** Background brush for the panel. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "InventoryPanel|Style")
	FSlateBrush PanelBackgroundBrush;

	/** Background tint color. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "InventoryPanel|Style")
	FLinearColor PanelBackgroundTint = FLinearColor(0.05f, 0.05f, 0.1f, 0.85f);

	/** Title text displayed at the top of the panel. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "InventoryPanel|Style")
	FText PanelTitle = NSLOCTEXT("InventoryPanel", "Title", "Inventory");

	/** Number of columns in the slot grid. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "InventoryPanel|Style")
	int32 GridColumns = 5;

	/** Spacing between slots in the grid. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "InventoryPanel|Style")
	float SlotSpacing = 4.f;

	/** Padding around the panel content. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "InventoryPanel|Style")
	FMargin PanelPadding = FMargin(8.f);

	/** Override class for slot widgets (for Blueprint skinning). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "InventoryPanel|Style")
	TSubclassOf<UInventorySlotWidget> SlotWidgetClass;

	// --- API ---

	/** Initialize the panel. StartSlot is the first inventory slot to display (skipping hotbar). */
	UFUNCTION(BlueprintCallable, Category = "InventoryPanel")
	void InitPanel(UInventoryComponent* InInventory, int32 StartSlot = 9);

	/** Refresh all slot widgets. */
	UFUNCTION(BlueprintCallable, Category = "InventoryPanel")
	void RefreshAllSlots();

	/**
	 * Sets the title at the top of the panel (PanelTitle), now or when the panel builds.
	 * @param Title the text to show
	 */
	UFUNCTION(BlueprintCallable, Category = "InventoryPanel")
	void SetPanelTitle(const FText& Title);

	/** @return The title the panel shows (empty before it has built) */
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "InventoryPanel")
	FText GetShownTitle() const;

	/** @return How many slot widgets the panel shows */
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "InventoryPanel")
	int32 GetSlotWidgetCount() const { return SlotWidgets.Num(); }

	/** Set the held (grabbed) highlight on a specific inventory slot. */
	UFUNCTION(BlueprintCallable, Category = "InventoryPanel")
	void SetSlotHeld(int32 InSlotIndex, bool bHeld);

	/** Relayed when any child slot is left-clicked. */
	UPROPERTY(BlueprintAssignable, Category = "InventoryPanel")
	FOnInventorySlotClicked OnSlotClicked;

	/** Relayed when any child slot is right-clicked. */
	UPROPERTY(BlueprintAssignable, Category = "InventoryPanel")
	FOnInventorySlotClicked OnSlotRightClicked;

	/** Relayed when any child slot is double-clicked. */
	UPROPERTY(BlueprintAssignable, Category = "InventoryPanel")
	FOnInventorySlotClicked OnSlotDoubleClicked;

protected:
	virtual void NativeOnInitialized() override;

private:
	void BuildWidgetTree();

	/** Make one slot widget per slot of the bound inventory from the start slot on, replacing what was there. */
	void RebuildSlots();

	/** The bound inventory changed: the grid is built again when its number of slots is no longer what was built. */
	UFUNCTION()
	void HandleInventoryChanged();

	UFUNCTION()
	void HandleChildSlotClicked(int32 ChildSlotIndex, UInventoryComponent* Inventory);

	UFUNCTION()
	void HandleChildSlotRightClicked(int32 ChildSlotIndex, UInventoryComponent* Inventory);

	UFUNCTION()
	void HandleChildSlotDoubleClicked(int32 ChildSlotIndex, UInventoryComponent* Inventory);

	UPROPERTY()
	TObjectPtr<UBorder> RootBorder;

	UPROPERTY()
	TObjectPtr<UTextBlock> TitleText;

	UPROPERTY()
	TObjectPtr<UUniformGridPanel> GridPanel;

	UPROPERTY()
	TArray<TObjectPtr<UInventorySlotWidget>> SlotWidgets;

	UPROPERTY()
	TObjectPtr<UInventoryComponent> BoundInventory;

	int32 CachedStartSlot = 9;

	/** The bound inventory's number of slots when the grid was built. */
	int32 BuiltSlotCount = 0;
};
