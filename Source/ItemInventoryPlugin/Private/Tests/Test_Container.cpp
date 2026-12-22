// Copyright Daniel Raquel. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "Components/ContainerComponent.h"
#include "Components/InventoryComponent.h"
#include "Components/SceneComponent.h"
#include "Data/ItemDefinition.h"
#include "Engine/Engine.h"
#include "Engine/LocalPlayer.h"
#include "GameFramework/PlayerController.h"
#include "InventoryTestListener.h"
#include "Subsystems/ItemDatabaseSubsystem.h"
#include "Testing/CGFTestGameInstance.h"
#include "Types/CGFItemTypes.h"

#if WITH_AUTOMATION_TESTS

// ---------------------------------------------------------------------------
// The container: an inventory in the world the server opens to a player and closes again. A standalone game instance
// plays the server; a player is a controller that owns a pawn with a bag, placed at a distance from the chest. The
// checks the container runs four times a second are run with RefreshOpenUses. A notice to the player's machine is a
// Client RPC, which a standalone world runs locally, so the bag's events fire here as they would on that machine.
// ---------------------------------------------------------------------------
namespace ContainerTestHelpers
{
	/** A plain actor with a root, at a location. */
	AActor* SpawnAt(const CGFTesting::FTestGameInstance& Game, const FVector& Location)
	{
		AActor* Actor = Game.SpawnOwner();
		USceneComponent* Root = NewObject<USceneComponent>(Actor);
		Actor->SetRootComponent(Root);
		Root->RegisterComponent();
		Actor->SetActorLocation(Location);
		return Actor;
	}

	UInventoryComponent* MakeInventory(AActor* Owner, int32 Slots)
	{
		UInventoryComponent* Comp = NewObject<UInventoryComponent>(Owner);
		Comp->MaxSlots = Slots;
		Comp->InventorySlots.Items.SetNum(Slots);
		for (int32 i = 0; i < Slots; ++i)
		{
			Comp->InventorySlots.Items[i].SlotIndex = i;
		}
		Comp->InventorySlots.OwningComponent = Comp;
		return Comp;
	}

	/** A player on the server: a controller that owns a pawn with a bag. */
	struct FPlayer
	{
		AActor* Controller = nullptr;
		AActor* Pawn = nullptr;
		UInventoryComponent* Bag = nullptr;

		FPlayer(const CGFTesting::FTestGameInstance& Game, const FVector& Location, AActor* InController = nullptr)
		{
			Controller = InController ? InController : Game.SpawnOwner();
			Pawn = SpawnAt(Game, Location);
			Pawn->SetOwner(Controller);
			Bag = MakeInventory(Pawn, 4);
		}
	};

	/** A chest: an actor with an inventory and a container on it, its place the actor's location. */
	struct FChest
	{
		AActor* Actor = nullptr;
		UInventoryComponent* Inventory = nullptr;
		UContainerComponent* Container = nullptr;

		FChest(const CGFTesting::FTestGameInstance& Game, const FVector& Location, const TCHAR* Name, int32 Slots = 4)
		{
			Actor = SpawnAt(Game, Location);
			Inventory = MakeInventory(Actor, Slots);
			Container = NewObject<UContainerComponent>(Actor, Name);
			Container->SetInventory(Inventory);
		}
	};

	/** A listener rooted for the test's length, bound to a container's events and to a bag's. */
	struct FListener
	{
		UInventoryTestListener* L = nullptr;

		FListener()
		{
			L = NewObject<UInventoryTestListener>();
			L->AddToRoot();
		}
		~FListener()
		{
			L->RemoveFromRoot();
		}
		FListener(const FListener&) = delete;
		FListener& operator=(const FListener&) = delete;

		void Hear(UContainerComponent* Container)
		{
			Container->OnOpened.AddDynamic(L, &UInventoryTestListener::OnUseOpened);
			Container->OnClosed.AddDynamic(L, &UInventoryTestListener::OnUseClosed);
		}
		void Hear(UInventoryComponent* Bag)
		{
			Bag->OnContainerOpened.AddDynamic(L, &UInventoryTestListener::OnContainerShown);
			Bag->OnContainerClosed.AddDynamic(L, &UInventoryTestListener::OnContainerHidden);
		}
		UInventoryTestListener* operator->() const { return L; }
	};

	const FVector Origin(0.0, 0.0, 0.0);
	const FVector Near(200.0, 0.0, 0.0);

	FString Joined(const TArray<FString>& Events)
	{
		return FString::Join(Events, TEXT(" "));
	}

	bool Request(UInventoryComponent* Through, UInventoryComponent* Source, const FGuid& Id, UInventoryComponent* Target, int32 TargetSlot = -1)
	{
		return CGFTesting::FRPCCall(Through, TEXT("ServerRPC_RequestTransferItem"))
			.Set(TEXT("Source"), Source).Set(TEXT("InstanceId"), Id).Set(TEXT("Target"), Target).Set(TEXT("TargetSlot"), TargetSlot).Send();
	}

	FItemInstance PlaceNew(UInventoryComponent* Inventory, int32 Slot, const TCHAR* DefinitionName)
	{
		FItemInstance Item;
		Item.InstanceId = FGuid::NewGuid();
		Item.ItemDefinitionId = FPrimaryAssetId(TEXT("ItemDefinition"), FName(DefinitionName));
		Item.StackCount = 1;
		FInventorySlot& S = Inventory->InventorySlots.Items[Slot];
		S.Item = Item;
		S.bIsOccupied = true;
		return Item;
	}
}

#define CONTAINER_TEST(Class, Name) \
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(Class, "ItemInventory.Container." Name, EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

CONTAINER_TEST(FContainerOpensTest, "Opens")
bool FContainerOpensTest::RunTest(const FString& Parameters)
{
	using namespace ContainerTestHelpers;
	CGFTesting::FTestGameInstance Game;
	FChest Chest(Game, Origin, TEXT("Chest"));
	FPlayer A(Game, Near);
	FListener Heard;
	Heard.Hear(Chest.Container);
	Heard.Hear(A.Bag);

	TestEqual(TEXT("The pawn is where it was put"), A.Pawn->GetActorLocation(), Near);
	TestEqual(TEXT("The container's place is its owner's location"), Chest.Container->GetPlaceWorld(), Origin);
	TestTrue(TEXT("The container's inventory is reached only when opened"), Chest.Inventory->bReachedOnlyWhenOpened);
	TestTrue(TEXT("The pawn's own inventory is its bag"), UContainerComponent::FindOwnInventory(A.Pawn) == A.Bag);
	TestNull(TEXT("A chest has no inventory of its own to carry"), UContainerComponent::FindOwnInventory(Chest.Actor));

	FText WhyNot;
	TestTrue(TEXT("In reach with a bag: it can be opened"), Chest.Container->CanOpen(A.Pawn, WhyNot));
	TestTrue(TEXT("No reason is given for a yes"), WhyNot.IsEmpty());
	TestFalse(TEXT("Asking opens nothing"), Chest.Container->IsOpenTo(A.Pawn));

	TestTrue(TEXT("TryOpen"), Chest.Container->TryOpen(A.Pawn));
	TestTrue(TEXT("It is open to the pawn"), Chest.Container->IsOpenTo(A.Pawn));
	TestEqual(TEXT("One player has it open"), Chest.Container->GetOpenCount(), 1);
	TestTrue(TEXT("Its inventory is reachable by the pawn"), Chest.Inventory->IsReachableBy(A.Pawn));
	TestTrue(TEXT("The bag knows the container it has open"), A.Bag->GetOpenContainer() == Chest.Container);
	TestEqual(TEXT("OnOpened fired once"), Heard->Opened, 1);
	TestEqual(TEXT("The player's machine was told once"), Joined(Heard->Shown), FString(TEXT("+Chest")));

	// Opening what is open: still open, and nobody is told again.
	TestTrue(TEXT("TryOpen again"), Chest.Container->TryOpen(A.Pawn));
	TestEqual(TEXT("Still one"), Chest.Container->GetOpenCount(), 1);
	TestEqual(TEXT("OnOpened did not fire again"), Heard->Opened, 1);
	TestEqual(TEXT("The player's machine was not told again"), Heard->Shown.Num(), 1);
	return true;
}

CONTAINER_TEST(FContainerRefusesTest, "Refuses")
bool FContainerRefusesTest::RunTest(const FString& Parameters)
{
	using namespace ContainerTestHelpers;
	CGFTesting::FTestGameInstance Game;
	FChest Chest(Game, Origin, TEXT("Chest"));
	FListener Heard;
	Heard.Hear(Chest.Container);

	auto Refused = [&](const TCHAR* What, UContainerComponent* Container, AActor* Pawn)
	{
		FText WhyNot;
		TestFalse(FString::Printf(TEXT("%s: it cannot be opened"), What), Container->CanOpen(Pawn, WhyNot));
		TestFalse(FString::Printf(TEXT("%s: the player is told why"), What), WhyNot.IsEmpty());
		TestFalse(FString::Printf(TEXT("%s: TryOpen is refused"), What), Container->TryOpen(Pawn));
		TestEqual(FString::Printf(TEXT("%s: nobody has it open"), What), Container->GetOpenCount(), 0);
		TestFalse(FString::Printf(TEXT("%s: its inventory is not reachable"), What), Container->GetInventory() && Container->GetInventory()->IsReachableBy(Pawn));
	};

	FPlayer Far(Game, FVector(350.0, 0.0, 0.0));
	Refused(TEXT("At 3.5 m"), Chest.Container, Far.Pawn);

	AActor* NoBag = SpawnAt(Game, Near);
	Refused(TEXT("A pawn with no inventory"), Chest.Container, NoBag);

	// A pawn whose only inventory is a container's has none of its own.
	FChest Carried(Game, Near, TEXT("Carried"));
	Refused(TEXT("A pawn that carries only a container"), Chest.Container, Carried.Actor);

	FPlayer A(Game, Near);
	FChest NoSlots(Game, Origin, TEXT("NoSlots"), 0);
	Refused(TEXT("A container with no slots"), NoSlots.Container, A.Pawn);

	FChest NoInventory(Game, Origin, TEXT("NoInventory"));
	NoInventory.Container->SetInventory(nullptr);
	Refused(TEXT("A container with no inventory"), NoInventory.Container, A.Pawn);

	Chest.Container->UseRule = [](const AActor*) { return false; };
	Refused(TEXT("A rule that says no"), Chest.Container, A.Pawn);
	Chest.Container->UseRule = nullptr;

	Refused(TEXT("No pawn"), Chest.Container, nullptr);

	// Only the server opens.
	AActor* RemoteActor = Game.SpawnRemoteOwner();
	UContainerComponent* RemoteContainer = NewObject<UContainerComponent>(RemoteActor, TEXT("Remote"));
	RemoteContainer->SetInventory(MakeInventory(RemoteActor, 4));
	TestFalse(TEXT("A client's TryOpen is refused"), RemoteContainer->TryOpen(A.Pawn));
	TestEqual(TEXT("A client's TryOpen: nobody has it open"), RemoteContainer->GetOpenCount(), 0);

	TestEqual(TEXT("No OnOpened in all of this"), Heard->Opened, 0);
	TestNull(TEXT("The bag has nothing open"), A.Bag->GetOpenContainer());

	// And with nothing in the way it opens.
	TestTrue(TEXT("The same pawn and chest, nothing in the way"), Chest.Container->TryOpen(A.Pawn));
	return true;
}

CONTAINER_TEST(FContainerOneAtATimeTest, "OneAtATime")
bool FContainerOneAtATimeTest::RunTest(const FString& Parameters)
{
	using namespace ContainerTestHelpers;
	CGFTesting::FTestGameInstance Game;
	FChest First(Game, Origin, TEXT("First"));
	FChest Second(Game, FVector(0.0, 100.0, 0.0), TEXT("Second"));
	FPlayer A(Game, Near);
	FPlayer B(Game, Near);
	FListener Heard;
	Heard.Hear(A.Bag);

	TestTrue(TEXT("A opens the first"), First.Container->TryOpen(A.Pawn));
	TestTrue(TEXT("B opens the first"), First.Container->TryOpen(B.Pawn));
	TestTrue(TEXT("A opens the second"), Second.Container->TryOpen(A.Pawn));

	TestFalse(TEXT("The first is closed to A"), First.Container->IsOpenTo(A.Pawn));
	TestFalse(TEXT("The first's inventory is not reachable by A"), First.Inventory->IsReachableBy(A.Pawn));
	TestTrue(TEXT("The first is still open to B"), First.Container->IsOpenTo(B.Pawn));
	TestTrue(TEXT("The first's inventory is still reachable by B"), First.Inventory->IsReachableBy(B.Pawn));
	TestTrue(TEXT("The second is open to A"), Second.Container->IsOpenTo(A.Pawn));
	TestTrue(TEXT("A's bag has the second open"), A.Bag->GetOpenContainer() == Second.Container);
	TestTrue(TEXT("B's bag has the first open"), B.Bag->GetOpenContainer() == First.Container);
	TestEqual(TEXT("A's machine was told in order"), Joined(Heard->Shown), FString(TEXT("+First -First +Second")));
	return true;
}

CONTAINER_TEST(FContainerClosesTest, "Closes")
bool FContainerClosesTest::RunTest(const FString& Parameters)
{
	using namespace ContainerTestHelpers;
	CGFTesting::FTestGameInstance Game;
	FChest Chest(Game, Origin, TEXT("Chest"));
	FPlayer A(Game, Near);
	FListener Heard;
	Heard.Hear(Chest.Container);
	Heard.Hear(A.Bag);

	int32 Rounds = 0;
	auto Open = [&]()
	{
		A.Pawn->SetActorLocation(Near);
		Chest.Container->UseRule = nullptr;
		Heard->Shown.Reset();
		return Chest.Container->TryOpen(A.Pawn);
	};
	auto IsClosed = [&](const TCHAR* What)
	{
		++Rounds;
		TestFalse(FString::Printf(TEXT("%s: closed to the pawn"), What), Chest.Container->IsOpenTo(A.Pawn));
		TestEqual(FString::Printf(TEXT("%s: nobody has it open"), What), Chest.Container->GetOpenCount(), 0);
		TestFalse(FString::Printf(TEXT("%s: its inventory is not reachable"), What), Chest.Inventory->IsReachableBy(A.Pawn));
		TestNull(FString::Printf(TEXT("%s: the bag has nothing open"), What), A.Bag->GetOpenContainer());
		TestEqual(FString::Printf(TEXT("%s: OnClosed once"), What), Heard->Closed, Rounds);
		TestEqual(FString::Printf(TEXT("%s: the player's machine was told"), What), Joined(Heard->Shown), FString(TEXT("+Chest -Chest")));
	};

	// Not open: closing does nothing.
	Chest.Container->Close(A.Pawn);
	TestEqual(TEXT("Closing what is not open: no event"), Heard->Closed, 0);

	TestTrue(TEXT("Open"), Open());
	Chest.Container->Close(A.Pawn);
	IsClosed(TEXT("Close"));

	TestTrue(TEXT("Open"), Open());
	TestTrue(TEXT("The player's request reached the server"), CGFTesting::FRPCCall(A.Bag, TEXT("ServerRPC_RequestCloseContainer")).Send());
	IsClosed(TEXT("The player's request"));

	TestTrue(TEXT("Open"), Open());
	A.Bag->RequestCloseContainer();
	IsClosed(TEXT("RequestCloseContainer on the server's own machine"));

	// A step back does not close it; walking away does, at the next check.
	TestTrue(TEXT("Open"), Open());
	A.Pawn->SetActorLocation(FVector(350.0, 0.0, 0.0));
	Chest.Container->RefreshOpenUses();
	TestTrue(TEXT("At 3.5 m it stays open"), Chest.Container->IsOpenTo(A.Pawn));
	A.Pawn->SetActorLocation(FVector(450.0, 0.0, 0.0));
	TestTrue(TEXT("At 4.5 m it is open until the next check"), Chest.Container->IsOpenTo(A.Pawn));
	Chest.Container->RefreshOpenUses();
	IsClosed(TEXT("Walked away"));

	TestTrue(TEXT("Open"), Open());
	Chest.Container->UseRule = [](const AActor*) { return false; };
	Chest.Container->RefreshOpenUses();
	IsClosed(TEXT("The rule turned to no"));

	TestTrue(TEXT("Open"), Open());
	Chest.Container->CloseAll();
	IsClosed(TEXT("CloseAll"));

	// The container's inventory is taken away while it is open.
	TestTrue(TEXT("Open"), Open());
	Chest.Container->SetInventory(nullptr);
	IsClosed(TEXT("The inventory was taken away"));
	return true;
}

CONTAINER_TEST(FContainerTicksOnlyWhileOpenTest, "TicksOnlyWhileOpen")
bool FContainerTicksOnlyWhileOpenTest::RunTest(const FString& Parameters)
{
	using namespace ContainerTestHelpers;
	CGFTesting::FTestGameInstance Game;
	FChest Chest(Game, Origin, TEXT("Chest"));
	FPlayer A(Game, Near);
	FPlayer B(Game, Near);

	TestTrue(TEXT("The component can tick"), Chest.Container->PrimaryComponentTick.bCanEverTick);
	TestEqual(TEXT("Four times a second"), Chest.Container->PrimaryComponentTick.TickInterval, 0.25f);
	TestFalse(TEXT("Closed: no tick"), Chest.Container->IsComponentTickEnabled());
	Chest.Container->TryOpen(A.Pawn);
	TestTrue(TEXT("Open to one: ticking"), Chest.Container->IsComponentTickEnabled());
	Chest.Container->TryOpen(B.Pawn);
	Chest.Container->Close(A.Pawn);
	TestTrue(TEXT("Still open to one: ticking"), Chest.Container->IsComponentTickEnabled());
	Chest.Container->Close(B.Pawn);
	TestFalse(TEXT("Closed to all: no tick"), Chest.Container->IsComponentTickEnabled());
	return true;
}

CONTAINER_TEST(FContainerPawnEndsTest, "PawnEnds")
bool FContainerPawnEndsTest::RunTest(const FString& Parameters)
{
	using namespace ContainerTestHelpers;
	CGFTesting::FTestGameInstance Game;
	FChest Chest(Game, Origin, TEXT("Chest"));
	FPlayer A(Game, Near);
	FPlayer B(Game, Near);
	FListener Heard;
	Heard.Hear(Chest.Container);

	Chest.Container->TryOpen(A.Pawn);
	Chest.Container->TryOpen(B.Pawn);
	TestEqual(TEXT("Open to two"), Chest.Container->GetOpenCount(), 2);

	// The pawn is destroyed (the player left, the character died): its bag closes what it had open as it goes.
	A.Pawn->Destroy();
	TestEqual(TEXT("The destroyed pawn's use is gone at once"), Chest.Container->GetOpenCount(), 1);
	TestEqual(TEXT("OnClosed fired for it"), Heard->Closed, 1);
	TestTrue(TEXT("The other player's use is untouched"), Chest.Container->IsOpenTo(B.Pawn) && Chest.Inventory->IsReachableBy(B.Pawn));

	B.Pawn->Destroy();
	TestEqual(TEXT("Nobody has it open"), Chest.Container->GetOpenCount(), 0);
	TestEqual(TEXT("OnClosed fired for each"), Heard->Closed, 2);
	TestFalse(TEXT("The checks stopped"), Chest.Container->IsComponentTickEnabled());
	Chest.Container->RefreshOpenUses();
	TestEqual(TEXT("A check with nobody there changes nothing"), Heard->Closed, 2);
	return true;
}

CONTAINER_TEST(FContainerPawnReplacedTest, "PawnReplaced")
bool FContainerPawnReplacedTest::RunTest(const FString& Parameters)
{
	using namespace ContainerTestHelpers;
	CGFTesting::FTestGameInstance Game;
	FChest Chest(Game, Origin, TEXT("Chest"));
	FPlayer A(Game, Near);
	const FItemInstance Stored = PlaceNew(Chest.Inventory, 0, TEXT("ReplacedOre"));
	Chest.Container->TryOpen(A.Pawn);

	// The player's controller lets go of its pawn and takes a new one, standing in the same place.
	A.Pawn->SetOwner(nullptr);
	FPlayer Next(Game, Near, A.Controller);

	// The new pawn did not open the container: its request is refused before any check ran.
	AddExpectedMessage(TEXT("named an inventory it cannot reach"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	Request(Next.Bag, Chest.Inventory, Stored.InstanceId, Next.Bag, 0);
	TestEqual(TEXT("The new pawn took nothing"), Next.Bag->GetFilledSlotCount(), 0);
	TestEqual(TEXT("The item is in the chest"), Chest.Inventory->GetFilledSlotCount(), 1);
	TestFalse(TEXT("The chest is not reachable by the new pawn"), Chest.Inventory->IsReachableBy(Next.Pawn));

	// The next check closes the use of the pawn that changed hands.
	Chest.Container->RefreshOpenUses();
	TestEqual(TEXT("Nobody has it open"), Chest.Container->GetOpenCount(), 0);
	TestFalse(TEXT("The chest is not reachable by the old pawn"), Chest.Inventory->IsReachableBy(A.Pawn));
	TestNull(TEXT("The old pawn's bag has nothing open"), A.Bag->GetOpenContainer());

	// The new pawn opens it as anybody does.
	TestTrue(TEXT("The new pawn opens it"), Chest.Container->TryOpen(Next.Pawn));
	Request(Next.Bag, Chest.Inventory, Stored.InstanceId, Next.Bag, 0);
	TestEqual(TEXT("And takes the item"), Next.Bag->GetFilledSlotCount(), 1);
	return true;
}

CONTAINER_TEST(FContainerContainerEndsTest, "ContainerEnds")
bool FContainerContainerEndsTest::RunTest(const FString& Parameters)
{
	using namespace ContainerTestHelpers;
	CGFTesting::FTestGameInstance Game;
	FChest Chest(Game, Origin, TEXT("Chest"));
	FPlayer A(Game, Near);
	FListener Heard;
	Heard.Hear(A.Bag);
	Chest.Container->TryOpen(A.Pawn);

	Chest.Actor->Destroy();
	TestNull(TEXT("The bag has nothing open"), A.Bag->GetOpenContainer());
	TestEqual(TEXT("The player's machine was told it closed"), Joined(Heard->Shown), FString(TEXT("+Chest -Chest")));
	TestFalse(TEXT("The chest's inventory is not reachable"), Chest.Inventory->IsReachableBy(A.Pawn));

	// The player opens another afterwards.
	FChest Other(Game, Origin, TEXT("Other"));
	TestTrue(TEXT("Another container opens"), Other.Container->TryOpen(A.Pawn));
	TestTrue(TEXT("The bag has the other open"), A.Bag->GetOpenContainer() == Other.Container);
	return true;
}

CONTAINER_TEST(FContainerNoticeOrderTest, "NoticeOrder")
bool FContainerNoticeOrderTest::RunTest(const FString& Parameters)
{
	using namespace ContainerTestHelpers;
	CGFTesting::FTestGameInstance Game;
	FChest First(Game, Origin, TEXT("First"));
	FChest Second(Game, Origin, TEXT("Second"));

	// The player's machine: a bag on an actor this machine does not have authority over. The server's notices are
	// delivered to it as the net driver would.
	AActor* RemotePawn = Game.SpawnRemoteOwner();
	UInventoryComponent* Bag = MakeInventory(RemotePawn, 4);
	FListener Heard;
	Heard.Hear(Bag);
	auto Opened = [Bag](UContainerComponent* Container)
	{
		return CGFTesting::FRPCCall(Bag, TEXT("ClientRPC_ContainerOpened")).Set(TEXT("Container"), Container).Send();
	};
	auto Closed = [Bag](UContainerComponent* Container)
	{
		return CGFTesting::FRPCCall(Bag, TEXT("ClientRPC_ContainerClosed")).Set(TEXT("Container"), Container).Send();
	};

	TestNull(TEXT("Nothing open to start"), Bag->GetOpenContainer());
	TestTrue(TEXT("The notice arrived"), Opened(First.Container));
	TestTrue(TEXT("Told the first opened: it is the open one"), Bag->GetOpenContainer() == First.Container);

	// A closed notice for a container that is not the open one changes nothing.
	Closed(Second.Container);
	TestTrue(TEXT("Told another closed: the first is still the open one"), Bag->GetOpenContainer() == First.Container);
	TestEqual(TEXT("And no event"), Joined(Heard->Shown), FString(TEXT("+First")));

	Closed(First.Container);
	TestNull(TEXT("Told the first closed: nothing open"), Bag->GetOpenContainer());
	Closed(First.Container);
	TestEqual(TEXT("Told so twice: one event"), Joined(Heard->Shown), FString(TEXT("+First -First")));

	// Told a second opened while the first is shown: the first is closed for the screen, then the second opened.
	Heard->Shown.Reset();
	Opened(First.Container);
	Opened(Second.Container);
	TestTrue(TEXT("The second is the open one"), Bag->GetOpenContainer() == Second.Container);
	TestEqual(TEXT("The screen heard both"), Joined(Heard->Shown), FString(TEXT("+First -First +Second")));

	// A closed notice that names nothing (the container is gone on this machine) closes what is shown.
	Closed(nullptr);
	TestNull(TEXT("Told nothing-in-particular closed: nothing open"), Bag->GetOpenContainer());
	TestEqual(TEXT("The screen heard it"), Joined(Heard->Shown), FString(TEXT("+First -First +Second -Second")));

	// An opened notice this machine cannot name: nothing to show, and the server is asked to close it.
	Heard->Shown.Reset();
	AddExpectedMessage(TEXT("was told a container opened that this machine cannot name"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	Opened(nullptr);
	TestNull(TEXT("Nothing open"), Bag->GetOpenContainer());
	TestEqual(TEXT("No event"), Heard->Shown.Num(), 0);
	return true;
}

CONTAINER_TEST(FContainerListenHostTest, "ListenHost")
bool FContainerListenHostTest::RunTest(const FString& Parameters)
{
	using namespace ContainerTestHelpers;
	CGFTesting::FTestGameInstance Game;
	FChest Chest(Game, Origin, TEXT("Chest"));

	// A player whose controller is on the server's own machine: nothing is sent, and the screen still hears it.
	// With no net driver the engine reads a controller as local by its local player.
	APlayerController* Host = Game.World->SpawnActor<APlayerController>();
	if (!TestNotNull(TEXT("The host's controller"), Host))
	{
		return true;
	}
	Host->Player = NewObject<ULocalPlayer>(GEngine);
	FPlayer A(Game, Near, Host);
	TestTrue(TEXT("The pawn's owner is on this machine"), A.Pawn->HasLocalNetOwner());
	FListener Heard;
	Heard.Hear(A.Bag);

	TestTrue(TEXT("The host opens"), Chest.Container->TryOpen(A.Pawn));
	TestTrue(TEXT("The host's bag has it open"), A.Bag->GetOpenContainer() == Chest.Container);
	TestEqual(TEXT("Opened, once"), Joined(Heard->Shown), FString(TEXT("+Chest")));
	A.Bag->RequestCloseContainer();
	TestNull(TEXT("The host's bag has nothing open"), A.Bag->GetOpenContainer());
	TestEqual(TEXT("Closed, once"), Joined(Heard->Shown), FString(TEXT("+Chest -Chest")));
	TestEqual(TEXT("Nobody has it open"), Chest.Container->GetOpenCount(), 0);
	return true;
}

CONTAINER_TEST(FContainerTwoPlayersTest, "TwoPlayers")
bool FContainerTwoPlayersTest::RunTest(const FString& Parameters)
{
	using namespace ContainerTestHelpers;
	CGFTesting::FTestGameInstance Game;
	FChest Chest(Game, Origin, TEXT("Chest"));
	FPlayer A(Game, Near);
	FPlayer B(Game, FVector(0.0, 200.0, 0.0));
	const FItemInstance Mine = PlaceNew(A.Bag, 0, TEXT("TwoPlayersOre"));

	TestTrue(TEXT("A opens"), Chest.Container->TryOpen(A.Pawn));
	TestTrue(TEXT("B opens"), Chest.Container->TryOpen(B.Pawn));
	TestEqual(TEXT("Open to two"), Chest.Container->GetOpenCount(), 2);

	Request(A.Bag, A.Bag, Mine.InstanceId, Chest.Inventory, 2);
	TestTrue(TEXT("A put its item in"), Chest.Inventory->GetItemInSlot(2).InstanceId == Mine.InstanceId);
	Request(B.Bag, Chest.Inventory, Mine.InstanceId, B.Bag, 1);
	TestTrue(TEXT("B took it out"), B.Bag->GetItemInSlot(1).InstanceId == Mine.InstanceId);
	TestEqual(TEXT("The chest is empty"), Chest.Inventory->GetFilledSlotCount(), 0);

	// A closes: B's use is untouched, and A's requests are refused.
	Chest.Container->Close(A.Pawn);
	TestTrue(TEXT("Still open to B"), Chest.Container->IsOpenTo(B.Pawn) && Chest.Inventory->IsReachableBy(B.Pawn));
	Request(B.Bag, B.Bag, Mine.InstanceId, Chest.Inventory, 0);
	TestTrue(TEXT("B put it back"), Chest.Inventory->GetItemInSlot(0).InstanceId == Mine.InstanceId);
	AddExpectedMessage(TEXT("named an inventory it cannot reach"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	Request(A.Bag, Chest.Inventory, Mine.InstanceId, A.Bag, 0);
	TestEqual(TEXT("A, closed out, took nothing"), A.Bag->GetFilledSlotCount(), 0);
	return true;
}

CONTAINER_TEST(FContainerRefusedByTheScreenTest, "RefusedByTheScreen")
bool FContainerRefusedByTheScreenTest::RunTest(const FString& Parameters)
{
	using namespace ContainerTestHelpers;
	CGFTesting::FTestGameInstance Game;
	FChest Chest(Game, Origin, TEXT("Chest"));

	// The server's own player, whose screen answers the opened notice by asking to close (a driver's screen does).
	APlayerController* Host = Game.World->SpawnActor<APlayerController>();
	if (!TestNotNull(TEXT("The host's controller"), Host))
	{
		return true;
	}
	Host->Player = NewObject<ULocalPlayer>(GEngine);
	FPlayer A(Game, Near, Host);
	FListener Heard;
	Heard.Hear(Chest.Container);
	Heard.Hear(A.Bag);
	Heard->CloseWhenShown = A.Bag;

	TestFalse(TEXT("TryOpen says it is not open"), Chest.Container->TryOpen(A.Pawn));
	TestEqual(TEXT("Nobody has it open"), Chest.Container->GetOpenCount(), 0);
	TestFalse(TEXT("Its inventory is not reachable"), Chest.Inventory->IsReachableBy(A.Pawn));
	TestNull(TEXT("The bag has nothing open"), A.Bag->GetOpenContainer());
	TestEqual(TEXT("The owner heard the opening, then the closing"), Joined(Heard->Uses), FString(TEXT("+Chest -Chest")));
	TestEqual(TEXT("The screen heard the opening, then the closing"), Joined(Heard->Shown), FString(TEXT("+Chest -Chest")));
	return true;
}

#undef CONTAINER_TEST

#endif // WITH_AUTOMATION_TESTS
