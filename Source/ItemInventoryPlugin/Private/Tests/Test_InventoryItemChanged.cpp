// Copyright Daniel Raquel. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "Components/InventoryComponent.h"
#include "Testing/CGFTestGameInstance.h"
#include "Types/CGFItemTypes.h"
#include "Types/ItemInstanceFragments.h"

#if WITH_AUTOMATION_TESTS

// A held item whose fragment was changed in place (FItemInstance::EditFragment on the slot's own item) is sent, saved
// and announced through UInventoryComponent::MarkItemChanged: code outside the plugin has no other way to say so.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInventoryMarkItemChangedTest, "ItemInventory.Operations.MarkItemChanged",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FInventoryMarkItemChangedTest::RunTest(const FString& Parameters)
{
	CGFTesting::FTestGameInstance Game;
	const auto MakeInventory = [](AActor* Owner)
	{
		UInventoryComponent* Inventory = NewObject<UInventoryComponent>(Owner);
		Inventory->InventorySlots.Items.SetNum(4);
		for (int32 Index = 0; Index < 4; ++Index)
		{
			Inventory->InventorySlots.Items[Index].SlotIndex = Index;
		}
		Inventory->InventorySlots.OwningComponent = Inventory;
		return Inventory;
	};
	const auto MakeWorn = []()
	{
		FItemInstance Item;
		Item.InstanceId = FGuid::NewGuid();
		Item.ItemDefinitionId = FPrimaryAssetId(TEXT("ItemDefinition"), TEXT("MarkChangedTestItem"));
		Item.InstanceFragments.Add(NewObject<UInstanceFragment_DurabilityState>());
		return Item;
	};

	UInventoryComponent* Inventory = MakeInventory(Game.SpawnOwner());
	FInventorySlot& Slot = Inventory->InventorySlots.Items[2];
	Slot.Item = MakeWorn();
	Slot.bIsOccupied = true;
	Inventory->ClearDirty();
	const int32 KeyBefore = Slot.ReplicationKey;
	const int32 ArrayKeyBefore = Inventory->InventorySlots.ArrayReplicationKey;

	Slot.Item.EditFragment<UInstanceFragment_DurabilityState>()->CurrentDurability = 40.0f;
	TestTrue(TEXT("A held item is marked"), Inventory->MarkItemChanged(Slot.Item.InstanceId));
	TestTrue(TEXT("Its slot is due to be sent"), Slot.ReplicationKey != KeyBefore && Inventory->InventorySlots.ArrayReplicationKey != ArrayKeyBefore);
	TestTrue(TEXT("The inventory is due a save"), Inventory->IsDirty());

	Inventory->ClearDirty();
	TestFalse(TEXT("An item the inventory does not hold is not marked"), Inventory->MarkItemChanged(FGuid::NewGuid()));
	TestFalse(TEXT("No id is not marked"), Inventory->MarkItemChanged(FGuid()));
	TestFalse(TEXT("and nothing is due a save"), Inventory->IsDirty());

	// On a client the change is the server's to make: nothing is marked.
	UInventoryComponent* Remote = MakeInventory(Game.SpawnRemoteOwner());
	FInventorySlot& RemoteSlot = Remote->InventorySlots.Items[0];
	RemoteSlot.Item = MakeWorn();
	RemoteSlot.bIsOccupied = true;
	Remote->ClearDirty();
	TestFalse(TEXT("A client marks nothing"), Remote->MarkItemChanged(RemoteSlot.Item.InstanceId));
	TestFalse(TEXT("and saves nothing"), Remote->IsDirty());
	return true;
}

#endif // WITH_AUTOMATION_TESTS
