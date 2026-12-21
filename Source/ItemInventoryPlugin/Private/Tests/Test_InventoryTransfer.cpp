// Copyright Daniel Raquel. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "Components/InventoryComponent.h"
#include "Data/ItemDefinition.h"
#include "Subsystems/ItemDatabaseSubsystem.h"
#include "Tags/CGFGameplayTags.h"
#include "Testing/CGFTestGameInstance.h"
#include "Types/CGFItemTypes.h"
#include "Types/ItemInstanceFragments.h"

#if WITH_AUTOMATION_TESTS

// ---------------------------------------------------------------------------
// The transfer: one request through a player's own inventory that moves a stack between the inventories that player
// can reach (its own and a container opened to it), into a slot, onto a stack of the same item, or in exchange for
// the item in the slot. A standalone game instance holds the definitions; a client's request is delivered to the
// server's component with CGFTesting::FRPCCall.
// ---------------------------------------------------------------------------
namespace InventoryTransferTestHelpers
{
	/** A component on the owner with Slots pre-allocated slots (play has not begun). */
	UInventoryComponent* MakeInventory(AActor* Owner, int32 Slots, float MaxWeight = 0.0f)
	{
		UInventoryComponent* Comp = NewObject<UInventoryComponent>(Owner);
		Comp->MaxSlots = Slots;
		Comp->MaxWeight = MaxWeight;
		Comp->InventorySlots.Items.SetNum(Slots);
		for (int32 i = 0; i < Slots; ++i)
		{
			Comp->InventorySlots.Items[i].SlotIndex = i;
			Comp->InventorySlots.Items[i].bIsOccupied = false;
		}
		Comp->InventorySlots.OwningComponent = Comp;
		return Comp;
	}

	/** Place an item straight into a slot (no stacking). */
	void Place(UInventoryComponent* Comp, const FItemInstance& Item, int32 Slot)
	{
		FInventorySlot& S = Comp->InventorySlots.Items[Slot];
		S.Item = Item;
		S.bIsOccupied = true;
	}

	/** A registered definition, rooted until Release. */
	FPrimaryAssetId Register(UItemDatabaseSubsystem* Database, const TCHAR* Name, int32 StackSize, float Weight = 0.0f,
		const FGameplayTagContainer& Tags = FGameplayTagContainer())
	{
		UItemDefinition* Definition = NewObject<UItemDefinition>(GetTransientPackage(), Name);
		Definition->AddToRoot();
		Definition->MaxStackSize = StackSize;
		Definition->Weight = Weight;
		Definition->ItemTags = Tags;
		Database->RegisterDefinition(Definition->GetPrimaryAssetId(), Definition);
		return Definition->GetPrimaryAssetId();
	}

	void Release(UItemDatabaseSubsystem* Database, std::initializer_list<FPrimaryAssetId> Ids)
	{
		for (const FPrimaryAssetId& Id : Ids)
		{
			if (UItemDefinition* Definition = Database->GetDefinition(Id))
			{
				Definition->RemoveFromRoot();
			}
		}
	}

	int32 R(EInventoryOperationResult Value)
	{
		return static_cast<int32>(Value);
	}

	/** One player on the server: a controller that owns a pawn with a bag. */
	struct FPlayer
	{
		AActor* Controller = nullptr;
		AActor* Pawn = nullptr;
		UInventoryComponent* Bag = nullptr;

		FPlayer(const CGFTesting::FTestGameInstance& Game, int32 Slots, float MaxWeight = 0.0f)
		{
			Controller = Game.SpawnOwner();
			Pawn = Game.SpawnOwner();
			Pawn->SetOwner(Controller);
			Bag = MakeInventory(Pawn, Slots, MaxWeight);
		}
	};

	/** A container's inventory: on an actor of its own, reached only when opened. */
	UInventoryComponent* MakeChest(const CGFTesting::FTestGameInstance& Game, int32 Slots)
	{
		UInventoryComponent* Chest = MakeInventory(Game.SpawnOwner(), Slots);
		Chest->SetReachedOnlyWhenOpened(true);
		return Chest;
	}

	/** The transfer as a client's request arriving at the player's bag on the server. */
	bool Request(UInventoryComponent* Through, UInventoryComponent* Source, const FGuid& Id, UInventoryComponent* Target, int32 TargetSlot = -1)
	{
		return CGFTesting::FRPCCall(Through, TEXT("ServerRPC_RequestTransferItem"))
			.Set(TEXT("Source"), Source).Set(TEXT("InstanceId"), Id).Set(TEXT("Target"), Target).Set(TEXT("TargetSlot"), TargetSlot).Send();
	}

	/** The slot holds this instance with this count. */
	bool Holds(const UInventoryComponent* Inventory, int32 Slot, const FItemInstance& Item, int32 Count)
	{
		const FItemInstance There = Inventory->GetItemInSlot(Slot);
		return There.InstanceId == Item.InstanceId && There.StackCount == Count;
	}

	/** An item with a durability state of the given value. */
	FItemInstance Worn(UItemDatabaseSubsystem* Database, FPrimaryAssetId Definition, float Durability)
	{
		FItemInstance Item = Database->CreateItemInstance(Definition, 1);
		UInstanceFragment_DurabilityState* State = NewObject<UInstanceFragment_DurabilityState>();
		State->CurrentDurability = Durability;
		Item.InstanceFragments.Add(State);
		return Item;
	}

	float DurabilityIn(const UInventoryComponent* Inventory, int32 Slot)
	{
		const FItemInstance There = Inventory->GetItemInSlot(Slot);
		const UInstanceFragment_DurabilityState* State = There.FindFragment<UInstanceFragment_DurabilityState>();
		return State ? State->CurrentDurability : -1.0f;
	}
}

#define TRANSFER_TEST(Class, Name) \
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(Class, "ItemInventory.Transfer." Name, EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

TRANSFER_TEST(FInventoryTransferPutAndTakeTest, "PutAndTake")
bool FInventoryTransferPutAndTakeTest::RunTest(const FString& Parameters)
{
	using namespace InventoryTransferTestHelpers;
	CGFTesting::FTestGameInstance Game;
	UItemDatabaseSubsystem* Database = Game.GetSubsystem<UItemDatabaseSubsystem>();
	if (!TestNotNull(TEXT("The item database"), Database))
	{
		return true;
	}
	const FPrimaryAssetId Ore = Register(Database, TEXT("TransferOre"), 20);
	const FPrimaryAssetId Pick = Register(Database, TEXT("TransferPick"), 1);
	FPlayer A(Game, 4);
	UInventoryComponent* Chest = MakeChest(Game, 2);
	Chest->SetOpenTo(A.Pawn, true);

	const FItemInstance Stack = Database->CreateItemInstance(Ore, 5);
	Place(A.Bag, Stack, 0);

	// Into the chest, no slot named: its first empty slot.
	TestEqual(TEXT("Put, no slot"), R(A.Bag->TryTransferItem(A.Bag, Stack.InstanceId, Chest)), R(EInventoryOperationResult::Success));
	TestTrue(TEXT("Put, no slot: the same instance is in the chest's slot 0"), Holds(Chest, 0, Stack, 5));
	TestEqual(TEXT("Put, no slot: the bag is empty"), A.Bag->GetFilledSlotCount(), 0);

	// Back, into a named empty slot.
	TestEqual(TEXT("Take, slot 2"), R(A.Bag->TryTransferItem(Chest, Stack.InstanceId, A.Bag, 2)), R(EInventoryOperationResult::Success));
	TestTrue(TEXT("Take, slot 2: the same instance is in the bag's slot 2"), Holds(A.Bag, 2, Stack, 5));
	TestEqual(TEXT("Take, slot 2: the chest is empty"), Chest->GetFilledSlotCount(), 0);

	// Into a named empty slot of the chest, as a client's request.
	TestTrue(TEXT("The request reached the server"), Request(A.Bag, A.Bag, Stack.InstanceId, Chest, 1));
	TestTrue(TEXT("Put by request, slot 1"), Holds(Chest, 1, Stack, 5));

	// No slot named and no room for the whole stack: nothing moves.
	const FItemInstance PickA = Database->CreateItemInstance(Pick, 1);
	const FItemInstance PickB = Database->CreateItemInstance(Pick, 1);
	Place(Chest, PickA, 0);
	Place(A.Bag, PickB, 0);
	TestEqual(TEXT("A full chest takes nothing"), R(A.Bag->TryTransferItem(A.Bag, PickB.InstanceId, Chest)), R(EInventoryOperationResult::InsufficientSpace));
	TestTrue(TEXT("A full chest: the pick stays in the bag"), Holds(A.Bag, 0, PickB, 1));
	TestEqual(TEXT("A full chest: still two stacks"), Chest->GetFilledSlotCount(), 2);

	Release(Database, { Ore, Pick });
	return true;
}

TRANSFER_TEST(FInventoryTransferInsideTest, "InsideTheContainer")
bool FInventoryTransferInsideTest::RunTest(const FString& Parameters)
{
	using namespace InventoryTransferTestHelpers;
	CGFTesting::FTestGameInstance Game;
	UItemDatabaseSubsystem* Database = Game.GetSubsystem<UItemDatabaseSubsystem>();
	if (!TestNotNull(TEXT("The item database"), Database))
	{
		return true;
	}
	const FPrimaryAssetId Ore = Register(Database, TEXT("InsideOre"), 20);
	const FPrimaryAssetId Wood = Register(Database, TEXT("InsideWood"), 20);
	FPlayer A(Game, 2);
	UInventoryComponent* Chest = MakeChest(Game, 4);
	Chest->SetOpenTo(A.Pawn, true);
	const FItemInstance OreStack = Database->CreateItemInstance(Ore, 5);
	const FItemInstance WoodStack = Database->CreateItemInstance(Wood, 7);
	Place(Chest, OreStack, 0);
	Place(Chest, WoodStack, 1);

	// To an empty slot of the same chest, by request through the bag.
	Request(A.Bag, Chest, OreStack.InstanceId, Chest, 3);
	TestTrue(TEXT("Moved inside: the ore is in slot 3"), Holds(Chest, 3, OreStack, 5));
	TestFalse(TEXT("Moved inside: slot 0 is empty"), Chest->GetItemInSlot(0).IsValid());

	// Onto another item of the same chest: the two exchange.
	Request(A.Bag, Chest, OreStack.InstanceId, Chest, 1);
	TestTrue(TEXT("Exchanged inside: the ore is in slot 1"), Holds(Chest, 1, OreStack, 5));
	TestTrue(TEXT("Exchanged inside: the wood is in slot 3"), Holds(Chest, 3, WoodStack, 7));
	TestEqual(TEXT("Exchanged inside: two stacks"), Chest->GetFilledSlotCount(), 2);

	Release(Database, { Ore, Wood });
	return true;
}

TRANSFER_TEST(FInventoryTransferMergeTest, "Merge")
bool FInventoryTransferMergeTest::RunTest(const FString& Parameters)
{
	using namespace InventoryTransferTestHelpers;
	CGFTesting::FTestGameInstance Game;
	UItemDatabaseSubsystem* Database = Game.GetSubsystem<UItemDatabaseSubsystem>();
	if (!TestNotNull(TEXT("The item database"), Database))
	{
		return true;
	}
	const FPrimaryAssetId Ore = Register(Database, TEXT("MergeOre"), 20);
	FPlayer A(Game, 2);
	UInventoryComponent* Chest = MakeChest(Game, 2);
	Chest->SetOpenTo(A.Pawn, true);

	// 5 onto 10 of a stack of 20: one stack of 15, and the source slot is empty.
	const FItemInstance Five = Database->CreateItemInstance(Ore, 5);
	const FItemInstance Ten = Database->CreateItemInstance(Ore, 10);
	Place(A.Bag, Five, 0);
	Place(Chest, Ten, 0);
	TestEqual(TEXT("5 onto 10"), R(A.Bag->TryTransferItem(A.Bag, Five.InstanceId, Chest, 0)), R(EInventoryOperationResult::Success));
	TestTrue(TEXT("5 onto 10: the chest's stack is 15, the stack that was there"), Holds(Chest, 0, Ten, 15));
	TestEqual(TEXT("5 onto 10: the bag is empty"), A.Bag->GetFilledSlotCount(), 0);

	// 15 onto 15 does not fit one stack: the two exchange, and both counts are as they were.
	const FItemInstance Fifteen = Database->CreateItemInstance(Ore, 14);
	Place(A.Bag, Fifteen, 1);
	TestEqual(TEXT("14 onto 15"), R(A.Bag->TryTransferItem(A.Bag, Fifteen.InstanceId, Chest, 0)), R(EInventoryOperationResult::Success));
	TestTrue(TEXT("14 onto 15: the 14 is in the chest"), Holds(Chest, 0, Fifteen, 14));
	TestTrue(TEXT("14 onto 15: the 15 is in the bag's slot 1"), Holds(A.Bag, 1, Ten, 15));
	TestEqual(TEXT("14 onto 15: 29 ore in all"), Chest->GetItemCount(Ore) + A.Bag->GetItemCount(Ore), 29);

	Release(Database, { Ore });
	return true;
}

TRANSFER_TEST(FInventoryTransferExchangeKeepsFragmentsTest, "ExchangeKeepsFragments")
bool FInventoryTransferExchangeKeepsFragmentsTest::RunTest(const FString& Parameters)
{
	using namespace InventoryTransferTestHelpers;
	CGFTesting::FTestGameInstance Game;
	UItemDatabaseSubsystem* Database = Game.GetSubsystem<UItemDatabaseSubsystem>();
	if (!TestNotNull(TEXT("The item database"), Database))
	{
		return true;
	}
	// A stack size of 5: without the rule the two would merge and one item's durability would be lost.
	const FPrimaryAssetId Tool = Register(Database, TEXT("FragmentTool"), 5);
	FPlayer A(Game, 2);
	UInventoryComponent* Chest = MakeChest(Game, 2);
	Chest->SetOpenTo(A.Pawn, true);
	const FItemInstance Mine = Worn(Database, Tool, 40.0f);
	const FItemInstance Theirs = Worn(Database, Tool, 75.0f);
	Place(A.Bag, Mine, 0);
	Place(Chest, Theirs, 1);

	TestEqual(TEXT("A tool onto a tool"), R(A.Bag->TryTransferItem(A.Bag, Mine.InstanceId, Chest, 1)), R(EInventoryOperationResult::Success));
	TestTrue(TEXT("The bag's tool is in the chest"), Holds(Chest, 1, Mine, 1));
	TestTrue(TEXT("The chest's tool is in the bag"), Holds(A.Bag, 0, Theirs, 1));
	TestEqual(TEXT("The tool in the chest kept its durability"), DurabilityIn(Chest, 1), 40.0f);
	TestEqual(TEXT("The tool in the bag kept its durability"), DurabilityIn(A.Bag, 0), 75.0f);

	// No slot named: an item with fragments goes to an empty slot, never onto a stack.
	TestEqual(TEXT("A tool with no slot named"), R(A.Bag->TryTransferItem(A.Bag, Theirs.InstanceId, Chest)), R(EInventoryOperationResult::Success));
	TestTrue(TEXT("It took the chest's empty slot"), Holds(Chest, 0, Theirs, 1));
	TestEqual(TEXT("And kept its durability"), DurabilityIn(Chest, 0), 75.0f);
	TestEqual(TEXT("The other tool is untouched"), DurabilityIn(Chest, 1), 40.0f);

	Release(Database, { Tool });
	return true;
}

TRANSFER_TEST(FInventoryTransferExchangeRefusalsTest, "ExchangeRefusals")
bool FInventoryTransferExchangeRefusalsTest::RunTest(const FString& Parameters)
{
	using namespace InventoryTransferTestHelpers;
	CGFTesting::FTestGameInstance Game;
	UItemDatabaseSubsystem* Database = Game.GetSubsystem<UItemDatabaseSubsystem>();
	if (!TestNotNull(TEXT("The item database"), Database))
	{
		return true;
	}
	FGameplayTagContainer QuestTags;
	QuestTags.AddTag(CGFGameplayTags::Item_Category_Quest);
	const FPrimaryAssetId Relic = Register(Database, TEXT("RefusalRelic"), 1, 1.0f, QuestTags);
	const FPrimaryAssetId Feather = Register(Database, TEXT("RefusalFeather"), 1, 1.0f);
	const FPrimaryAssetId Anvil = Register(Database, TEXT("RefusalAnvil"), 1, 50.0f);

	// The bag carries 10 at most; the chest takes no quest items.
	FPlayer A(Game, 2, 10.0f);
	UInventoryComponent* Chest = MakeChest(Game, 2);
	Chest->DeniedItemTags.AddTag(CGFGameplayTags::Item_Category_Quest);
	Chest->SetOpenTo(A.Pawn, true);
	const FItemInstance RelicItem = Database->CreateItemInstance(Relic, 1);
	const FItemInstance FeatherItem = Database->CreateItemInstance(Feather, 1);
	const FItemInstance FeatherInChest = Database->CreateItemInstance(Feather, 1);
	const FItemInstance AnvilItem = Database->CreateItemInstance(Anvil, 1);
	Place(A.Bag, RelicItem, 0);
	Place(A.Bag, FeatherItem, 1);
	Place(Chest, FeatherInChest, 0);
	Place(Chest, AnvilItem, 1);

	auto Unchanged = [&](const TCHAR* What)
	{
		TestTrue(FString::Printf(TEXT("%s: the bag's slot 0"), What), Holds(A.Bag, 0, RelicItem, 1));
		TestTrue(FString::Printf(TEXT("%s: the bag's slot 1"), What), Holds(A.Bag, 1, FeatherItem, 1));
		TestTrue(FString::Printf(TEXT("%s: the chest's slot 0"), What), Holds(Chest, 0, FeatherInChest, 1));
		TestTrue(FString::Printf(TEXT("%s: the chest's slot 1"), What), Holds(Chest, 1, AnvilItem, 1));
	};

	TestEqual(TEXT("The chest's filter refuses the relic in an exchange"),
		R(A.Bag->TryTransferItem(A.Bag, RelicItem.InstanceId, Chest, 0)), R(EInventoryOperationResult::FilterRejected));
	Unchanged(TEXT("Filter"));
	TestEqual(TEXT("The bag's weight limit refuses the anvil in an exchange"),
		R(A.Bag->TryTransferItem(A.Bag, FeatherItem.InstanceId, Chest, 1)), R(EInventoryOperationResult::WeightExceeded));
	Unchanged(TEXT("Weight"));
	TestEqual(TEXT("The same exchange asked from the chest's side is refused too"),
		R(A.Bag->TryTransferItem(Chest, AnvilItem.InstanceId, A.Bag, 1)), R(EInventoryOperationResult::WeightExceeded));
	Unchanged(TEXT("Weight, from the chest"));

	// The exchange that fits both: the two feathers.
	TestEqual(TEXT("Feather for feather"), R(A.Bag->TryTransferItem(A.Bag, FeatherItem.InstanceId, Chest, 0)), R(EInventoryOperationResult::Success));
	TestTrue(TEXT("Feather for feather: exchanged"), Holds(Chest, 0, FeatherItem, 1) && Holds(A.Bag, 1, FeatherInChest, 1));

	Release(Database, { Relic, Feather, Anvil });
	return true;
}

TRANSFER_TEST(FInventoryTransferReachTest, "Reach")
bool FInventoryTransferReachTest::RunTest(const FString& Parameters)
{
	using namespace InventoryTransferTestHelpers;
	CGFTesting::FTestGameInstance Game;
	UItemDatabaseSubsystem* Database = Game.GetSubsystem<UItemDatabaseSubsystem>();
	if (!TestNotNull(TEXT("The item database"), Database))
	{
		return true;
	}
	const FPrimaryAssetId Ore = Register(Database, TEXT("ReachOre"), 20);
	FPlayer A(Game, 4);
	FPlayer B(Game, 4);
	FPlayer C(Game, 4);
	UInventoryComponent* Chest = MakeChest(Game, 4);
	const FItemInstance Mine = Database->CreateItemInstance(Ore, 5);
	const FItemInstance Theirs = Database->CreateItemInstance(Ore, 3);
	const FItemInstance Stored = Database->CreateItemInstance(Ore, 9);
	Place(A.Bag, Mine, 0);
	Place(B.Bag, Theirs, 0);
	Place(Chest, Stored, 0);

	auto Unchanged = [&](const TCHAR* What)
	{
		TestTrue(FString::Printf(TEXT("%s: A's ore"), What), Holds(A.Bag, 0, Mine, 5));
		TestTrue(FString::Printf(TEXT("%s: B's ore"), What), Holds(B.Bag, 0, Theirs, 3));
		TestTrue(FString::Printf(TEXT("%s: the chest's ore"), What), Holds(Chest, 0, Stored, 9));
		TestEqual(FString::Printf(TEXT("%s: C has nothing"), What), C.Bag->GetFilledSlotCount(), 0);
	};

	AddExpectedMessage(TEXT("named an inventory it cannot reach"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 7);

	Request(A.Bag, A.Bag, Mine.InstanceId, Chest, 1);
	Unchanged(TEXT("Into a chest that is not open"));
	Request(A.Bag, Chest, Stored.InstanceId, A.Bag, 1);
	Unchanged(TEXT("Out of a chest that is not open"));
	Request(A.Bag, B.Bag, Theirs.InstanceId, A.Bag, 1);
	Unchanged(TEXT("Out of another player's bag"));
	Request(A.Bag, A.Bag, Mine.InstanceId, B.Bag, 1);
	Unchanged(TEXT("Into another player's bag"));

	// Opened to A: A's requests work, and a third player's do not.
	Chest->SetOpenTo(A.Pawn, true);
	Request(C.Bag, Chest, Stored.InstanceId, C.Bag, 0);
	Unchanged(TEXT("A third player, out of a chest opened to A"));
	Request(C.Bag, Chest, Stored.InstanceId, Chest, 2);
	Unchanged(TEXT("A third player, inside a chest opened to A"));
	Request(A.Bag, Chest, Stored.InstanceId, A.Bag, 1);
	TestTrue(TEXT("Opened to A: A takes the chest's ore"), Holds(A.Bag, 1, Stored, 9));
	TestEqual(TEXT("Opened to A: the chest is empty"), Chest->GetFilledSlotCount(), 0);

	// Closed again.
	Chest->SetOpenTo(A.Pawn, false);
	Request(A.Bag, A.Bag, Stored.InstanceId, Chest, 0);
	TestTrue(TEXT("Closed again: the ore stays with A"), Holds(A.Bag, 1, Stored, 9));
	TestEqual(TEXT("Closed again: the chest stays empty"), Chest->GetFilledSlotCount(), 0);

	// The server's own call is game code: no reach rule.
	TestEqual(TEXT("The server's own transfer between two players' bags"),
		R(A.Bag->TryTransferItem(A.Bag, Mine.InstanceId, B.Bag, 2)), R(EInventoryOperationResult::Success));

	Release(Database, { Ore });
	return true;
}

TRANSFER_TEST(FInventoryTransferTwoPlayersOneStackTest, "TwoPlayersOneStack")
bool FInventoryTransferTwoPlayersOneStackTest::RunTest(const FString& Parameters)
{
	using namespace InventoryTransferTestHelpers;
	CGFTesting::FTestGameInstance Game;
	UItemDatabaseSubsystem* Database = Game.GetSubsystem<UItemDatabaseSubsystem>();
	if (!TestNotNull(TEXT("The item database"), Database))
	{
		return true;
	}
	const FPrimaryAssetId Ore = Register(Database, TEXT("RaceOre"), 20);
	FPlayer A(Game, 2);
	FPlayer B(Game, 2);
	UInventoryComponent* Chest = MakeChest(Game, 2);
	Chest->SetOpenTo(A.Pawn, true);
	Chest->SetOpenTo(B.Pawn, true);
	TestTrue(TEXT("The chest is open to both"), Chest->IsReachableBy(A.Pawn) && Chest->IsReachableBy(B.Pawn));
	const FItemInstance Stored = Database->CreateItemInstance(Ore, 9);
	Place(Chest, Stored, 0);

	// Both ask for the one stack; the server handles them in the order they arrive.
	Request(A.Bag, Chest, Stored.InstanceId, A.Bag, 0);
	Request(B.Bag, Chest, Stored.InstanceId, B.Bag, 0);
	TestTrue(TEXT("The first request got the stack"), Holds(A.Bag, 0, Stored, 9));
	TestEqual(TEXT("The second got nothing"), B.Bag->GetFilledSlotCount(), 0);
	TestEqual(TEXT("9 ore in all"), A.Bag->GetItemCount(Ore) + B.Bag->GetItemCount(Ore) + Chest->GetItemCount(Ore), 9);
	TestEqual(TEXT("The second request, asked of the server directly, names a stack that is gone"),
		R(B.Bag->TryTransferItem(Chest, Stored.InstanceId, B.Bag, 0)), R(EInventoryOperationResult::ItemNotFound));

	Release(Database, { Ore });
	return true;
}

TRANSFER_TEST(FInventoryTransferEdgesTest, "Edges")
bool FInventoryTransferEdgesTest::RunTest(const FString& Parameters)
{
	using namespace InventoryTransferTestHelpers;
	CGFTesting::FTestGameInstance Game;
	UItemDatabaseSubsystem* Database = Game.GetSubsystem<UItemDatabaseSubsystem>();
	if (!TestNotNull(TEXT("The item database"), Database))
	{
		return true;
	}
	const FPrimaryAssetId Ore = Register(Database, TEXT("EdgeOre"), 20);
	FPlayer A(Game, 2);
	UInventoryComponent* Chest = MakeChest(Game, 2);
	UInventoryComponent* NoSlots = MakeChest(Game, 0);
	Chest->SetOpenTo(A.Pawn, true);
	NoSlots->SetOpenTo(A.Pawn, true);
	const FItemInstance Mine = Database->CreateItemInstance(Ore, 5);
	Place(A.Bag, Mine, 0);

	auto Unchanged = [&](const TCHAR* What)
	{
		TestTrue(FString::Printf(TEXT("%s: the ore is where it was"), What), Holds(A.Bag, 0, Mine, 5));
		TestEqual(FString::Printf(TEXT("%s: the chest is empty"), What), Chest->GetFilledSlotCount(), 0);
	};

	TestEqual(TEXT("Onto its own slot: nothing to do"), R(A.Bag->TryTransferItem(A.Bag, Mine.InstanceId, A.Bag, 0)), R(EInventoryOperationResult::Success));
	Unchanged(TEXT("Its own slot"));
	TestEqual(TEXT("Its own inventory with no slot named: nothing to do"), R(A.Bag->TryTransferItem(A.Bag, Mine.InstanceId, A.Bag)), R(EInventoryOperationResult::Success));
	Unchanged(TEXT("Its own inventory, no slot"));
	TestEqual(TEXT("A slot past the end"), R(A.Bag->TryTransferItem(A.Bag, Mine.InstanceId, Chest, 2)), R(EInventoryOperationResult::InvalidSlot));
	Unchanged(TEXT("A slot past the end"));
	TestEqual(TEXT("A slot far under -1 is no slot named"), R(A.Bag->TryTransferItem(A.Bag, Mine.InstanceId, A.Bag, -7)), R(EInventoryOperationResult::Success));
	Unchanged(TEXT("A slot far under -1"));
	TestEqual(TEXT("An id nobody holds"), R(A.Bag->TryTransferItem(A.Bag, FGuid::NewGuid(), Chest, 0)), R(EInventoryOperationResult::ItemNotFound));
	Unchanged(TEXT("An id nobody holds"));
	TestEqual(TEXT("An invalid id"), R(A.Bag->TryTransferItem(A.Bag, FGuid(), Chest, 0)), R(EInventoryOperationResult::ItemNotFound));
	Unchanged(TEXT("An invalid id"));
	TestEqual(TEXT("An id held by the other inventory than the one named"), R(A.Bag->TryTransferItem(Chest, Mine.InstanceId, A.Bag, 1)), R(EInventoryOperationResult::ItemNotFound));
	Unchanged(TEXT("The wrong source"));
	TestEqual(TEXT("No source"), R(A.Bag->TryTransferItem(nullptr, Mine.InstanceId, Chest, 0)), R(EInventoryOperationResult::ItemNotFound));
	TestEqual(TEXT("No target"), R(A.Bag->TryTransferItem(A.Bag, Mine.InstanceId, nullptr, 0)), R(EInventoryOperationResult::ItemNotFound));
	Unchanged(TEXT("No inventory"));
	TestEqual(TEXT("An inventory of no slots, no slot named"), R(A.Bag->TryTransferItem(A.Bag, Mine.InstanceId, NoSlots)), R(EInventoryOperationResult::InsufficientSpace));
	TestEqual(TEXT("An inventory of no slots, slot 0"), R(A.Bag->TryTransferItem(A.Bag, Mine.InstanceId, NoSlots, 0)), R(EInventoryOperationResult::InvalidSlot));
	Unchanged(TEXT("No slots"));

	// The same as requests: nothing changes and nothing crashes.
	Request(A.Bag, nullptr, Mine.InstanceId, Chest, 0);
	Request(A.Bag, A.Bag, Mine.InstanceId, nullptr, 0);
	Request(A.Bag, A.Bag, FGuid(), Chest, 0);
	Request(A.Bag, A.Bag, Mine.InstanceId, Chest, 99);
	Unchanged(TEXT("The requests"));

	Release(Database, { Ore });
	return true;
}

#undef TRANSFER_TEST

#endif // WITH_AUTOMATION_TESTS
