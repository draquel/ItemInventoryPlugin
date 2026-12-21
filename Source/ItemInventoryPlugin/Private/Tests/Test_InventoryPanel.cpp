// Copyright Daniel Raquel. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "Blueprint/UserWidget.h"
#include "Components/InventoryComponent.h"
#include "Testing/CGFTestGameInstance.h"
#include "Types/CGFItemTypes.h"
#include "UI/InventoryPanelWidget.h"

#if WITH_AUTOMATION_TESTS

// ---------------------------------------------------------------------------
// The inventory panel shows the slots its machine has: a client is not told an inventory's MaxSlots, it is sent the
// slots, and an inventory can change size after the panel was built (a trunk whose vehicle changed).
// ---------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInventoryPanelFollowsSlotCountTest,
	"ItemInventory.Panel.FollowsSlotCount",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FInventoryPanelFollowsSlotCountTest::RunTest(const FString& Parameters)
{
	CGFTesting::FTestGameInstance Game;

	// A trunk as a client first sees it: MaxSlots is the class default (20) and no slot has arrived.
	UInventoryComponent* Trunk = NewObject<UInventoryComponent>(Game.SpawnOwner());
	Trunk->InventorySlots.OwningComponent = Trunk;
	TestEqual(TEXT("The class default is not what the panel reads"), Trunk->MaxSlots, 20);

	UInventoryPanelWidget* Panel = CreateWidget<UInventoryPanelWidget>(Game.World, UInventoryPanelWidget::StaticClass());
	if (!TestNotNull(TEXT("The panel"), Panel))
	{
		return true;
	}
	Panel->InitPanel(Trunk, 0);
	TestEqual(TEXT("No slots: no slot widgets"), Panel->GetSlotWidgetCount(), 0);

	TArray<FItemInstance> Overflow;
	TestTrue(TEXT("To 4"), Trunk->SetMaxSlots(4, Overflow));
	TestEqual(TEXT("Four slots: four slot widgets"), Panel->GetSlotWidgetCount(), 4);
	TestTrue(TEXT("To 2"), Trunk->SetMaxSlots(2, Overflow));
	TestEqual(TEXT("Two slots: two slot widgets"), Panel->GetSlotWidgetCount(), 2);

	// The player's bag, shown from the slot after the hotbar.
	UInventoryComponent* Bag = NewObject<UInventoryComponent>(Game.SpawnOwner());
	Bag->InventorySlots.OwningComponent = Bag;
	Bag->InventorySlots.Items.SetNum(20);
	for (int32 i = 0; i < 20; ++i)
	{
		Bag->InventorySlots.Items[i].SlotIndex = i;
	}
	UInventoryPanelWidget* BagPanel = CreateWidget<UInventoryPanelWidget>(Game.World, UInventoryPanelWidget::StaticClass());
	BagPanel->InitPanel(Bag, 9);
	TestEqual(TEXT("20 slots from slot 9: 11 slot widgets"), BagPanel->GetSlotWidgetCount(), 11);

	// Bound to another inventory, the panel no longer follows the first.
	Panel->InitPanel(Bag, 9);
	TestEqual(TEXT("Rebound to the bag: 11 slot widgets"), Panel->GetSlotWidgetCount(), 11);
	TestTrue(TEXT("The trunk to 5"), Trunk->SetMaxSlots(5, Overflow));
	TestEqual(TEXT("The panel shows the bag still"), Panel->GetSlotWidgetCount(), 11);

	// No inventory: nothing shown.
	Panel->InitPanel(nullptr, 0);
	TestEqual(TEXT("No inventory: no slot widgets"), Panel->GetSlotWidgetCount(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInventoryPanelTitleTest,
	"ItemInventory.Panel.Title",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FInventoryPanelTitleTest::RunTest(const FString& Parameters)
{
	CGFTesting::FTestGameInstance Game;
	UInventoryPanelWidget* Panel = CreateWidget<UInventoryPanelWidget>(Game.World, UInventoryPanelWidget::StaticClass());
	if (!TestNotNull(TEXT("The panel"), Panel))
	{
		return true;
	}

	// Set before the panel has built anything (a widget made without a player builds on its first use).
	Panel->SetPanelTitle(FText::FromString(TEXT("Trunk  0 / 12")));
	Panel->InitPanel(nullptr, 0);
	TestEqual(TEXT("A title set before the panel was built is shown"), Panel->GetShownTitle().ToString(), FString(TEXT("Trunk  0 / 12")));

	Panel->SetPanelTitle(FText::FromString(TEXT("Trunk  1 / 12")));
	TestEqual(TEXT("A title set afterwards is shown"), Panel->GetShownTitle().ToString(), FString(TEXT("Trunk  1 / 12")));
	return true;
}

#endif // WITH_AUTOMATION_TESTS
