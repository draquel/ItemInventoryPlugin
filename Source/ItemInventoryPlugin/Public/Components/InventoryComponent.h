#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GameplayTagContainer.h"
#include "Types/CGFCommonEnums.h"
#include "Types/CGFItemTypes.h"
#include "Types/InventoryOperationTypes.h"
#include "InventoryComponent.generated.h"

class UItemDefinition;
class UItemDatabaseSubsystem;
class UItemStorageSubsystem;
class UContainerComponent;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnInventoryOperationFailed, EInventoryOperationResult, Result);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnInventoryContainerChanged, UContainerComponent*, Container);

/**
 * Manages an inventory of item instances using pre-allocated slots.
 * Supports stacking, weight limits, tag filtering, and cross-inventory transfers.
 * Multiplayer: operations on items the inventory already holds (remove, move, split, merge, swap) route through
 * ServerRPCs when called on clients; operations that take a whole item (add, replace) run on the authority only, so a
 * client can never hand the server an item (G91). FFastArraySerializer replicates slot changes and fires delegates on
 * clients.
 */
UCLASS(BlueprintType, ClassGroup = "Inventory", meta = (BlueprintSpawnableComponent))
class ITEMINVENTORYPLUGIN_API UInventoryComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UInventoryComponent();

	// -----------------------------------------------------------------------
	// Configuration
	// -----------------------------------------------------------------------

	/**
	 * How many slots the inventory has. The server makes them when play begins and SetMaxSlots changes them after; a
	 * client is sent the slots and not this number, so on a client read GetSlotCount.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Inventory|Config")
	int32 MaxSlots = 20;

	/**
	 * Change the number of slots. Server only. A larger size adds empty slots at the end and moves nothing; a smaller
	 * size removes slots from the end: an item in a slot that goes takes the first empty slot that stays, in slot order,
	 * and what has no slot left is taken out and handed back whole (instance id, count, fragments) for the caller to
	 * place. Clients are sent the change; OnInventoryChanged fires once when the size changed. Before play began it can
	 * size an inventory too: BeginPlay then makes the slots it finds asked for.
	 * @param NewMaxSlots  The new size, 0 or more
	 * @param OutOverflow  The items that no longer fit are appended, in slot order
	 * @return False on a client or for a size under 0 (nothing changes)
	 */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Inventory|Config")
	bool SetMaxSlots(int32 NewMaxSlots, TArray<FItemInstance>& OutOverflow);

	/** @return The number of slots this machine has: MaxSlots on the server once play began, the slots received on a client */
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Inventory|Queries")
	int32 GetSlotCount() const;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Inventory|Config")
	float MaxWeight = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Inventory|Config")
	FGameplayTagContainer AllowedItemTags;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Inventory|Config")
	FGameplayTagContainer DeniedItemTags;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Inventory|Config")
	FGameplayTag InventoryTypeTag;

	// -----------------------------------------------------------------------
	// Storage / Persistence
	// -----------------------------------------------------------------------

	/** Unique identifier for this inventory in the storage system (e.g. "Player_0", "Chest_42"). Empty = no auto-persistence. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Inventory|Storage")
	FString StorageOwnerId;

	/** If true, automatically registers with ItemStorageSubsystem on BeginPlay */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Inventory|Storage")
	bool bAutoRegisterStorage = true;

	// -----------------------------------------------------------------------
	// State
	// -----------------------------------------------------------------------

	UPROPERTY(ReplicatedUsing = OnRep_InventorySlots)
	FInventorySlotArray InventorySlots;

	// -----------------------------------------------------------------------
	// Operations
	// -----------------------------------------------------------------------

	/**
	 * Add an item, stacking onto existing stacks first, then filling empty slots (PreferredSlot first). Authority only:
	 * items enter an inventory from server code (loot, crafting, pickups, gathering, saves); a client has no request
	 * that carries an item (G91). The listen-server host has authority and adds directly.
	 * @param Item          The item to add, made by UItemDatabaseSubsystem::CreateItemInstance on the server
	 * @param PreferredSlot The empty slot tried first for what does not stack (-1 = none)
	 * @return Success; NotAuthorized on a client; the validation failure otherwise (nothing changes)
	 */
	UFUNCTION(BlueprintCallable, Category = "Inventory|Operations")
	EInventoryOperationResult TryAddItem(const FItemInstance& Item, int32 PreferredSlot = -1);

	UFUNCTION(BlueprintCallable, Category = "Inventory|Operations")
	EInventoryOperationResult TryRemoveItem(const FGuid& InstanceId, int32 Count = -1);

	/**
	 * Move a whole stack to another inventory (or another slot of this one). Both sides are validated before either
	 * changes. A client sends the request to the server, which also requires the target to be reachable by this
	 * inventory's owner (IsReachableBy: the same player's, or opened to it with SetOpenTo; G96) and answers NotAuthorized
	 * through OnOperationFailed otherwise. The authority's own call is game code and moves between any inventories.
	 * @param InstanceId      The stack to move
	 * @param TargetInventory Where it goes
	 * @param TargetSlot      -1: stack onto the target's stacks, then its first empty slots. A slot: exactly there, into
	 *                        the empty slot or merged whole into the same item's stack in it (G94)
	 * @return Success (Pending on a client); InvalidSlot, SlotOccupied (another item there), StackFull (the stack there
	 *         cannot take the whole count) or the add / remove validation failure otherwise (nothing changes)
	 */
	UFUNCTION(BlueprintCallable, Category = "Inventory|Operations")
	EInventoryOperationResult TryMoveItem(const FGuid& InstanceId, UInventoryComponent* TargetInventory, int32 TargetSlot = -1);

	/**
	 * Move a whole stack between two inventories this inventory's player can reach: its own and a container's opened to
	 * it, in either direction, or two slots of one of them. Call it on the player's own inventory: a client's request
	 * travels through this component, which that client owns, so the source can be an inventory the client does not own
	 * (a container's). Everything is validated before anything changes.
	 *
	 * What the target slot holds decides the step:
	 * - no slot named (under 0): as TryMoveItem, onto the target's stacks and then its empty slots; an item with
	 *   instance fragments takes the first empty slot and never joins a stack; within one inventory there is nothing to do
	 * - the stack's own slot: nothing to do
	 * - an empty slot: the stack goes there
	 * - the same item, where the whole count fits one stack and neither item has instance fragments: the two merge
	 * - anything else: the two exchange slots, each keeping its instance id and fragments, when each inventory can take
	 *   the other's item (tag filter, weight, stack size)
	 *
	 * A client sends the request to the server, which also requires both inventories to be reachable by this inventory's
	 * owner (IsReachableBy) and answers NotAuthorized through OnOperationFailed otherwise. The authority's own call is
	 * game code and moves between any inventories.
	 * @param Source     The inventory that holds the stack
	 * @param InstanceId The stack to move
	 * @param Target     Where it goes (may be Source)
	 * @param TargetSlot A slot of Target, or under 0 for none named
	 * @return Success (Pending on a client); ItemNotFound (no inventory, or Source does not hold the id), InvalidSlot,
	 *         InsufficientSpace, FilterRejected, WeightExceeded or StackFull otherwise (nothing changes)
	 */
	UFUNCTION(BlueprintCallable, Category = "Inventory|Operations")
	EInventoryOperationResult TryTransferItem(UInventoryComponent* Source, const FGuid& InstanceId, UInventoryComponent* Target, int32 TargetSlot = -1);

	/**
	 * Put NewItem where the stack InstanceId is, in one step: the stack leaves and NewItem takes its slot. Validated
	 * whole first (NewItem passes the filters, fits one stack, and the weight after the exchange is allowed), so nothing
	 * changes on a refusal. Authority only, like TryAddItem: equipping from the inventory uses it to put the item it
	 * replaces into the slot the new one came from (G90).
	 * @param InstanceId The stack to take out
	 * @param NewItem    The item to put in its slot
	 * @return Success; NotAuthorized on a client; ItemNotFound, InvalidItem, FilterRejected, StackFull or WeightExceeded
	 */
	UFUNCTION(BlueprintCallable, Category = "Inventory|Operations")
	EInventoryOperationResult TryReplaceItem(const FGuid& InstanceId, const FItemInstance& NewItem);

	/**
	 * Say that a held item's instance fragment was changed in place: the slot is sent to the clients, the inventory is
	 * due its next save, and OnItemUpdated and OnInventoryChanged fire. Authority only. The change itself is made on
	 * the slot's own item through FItemInstance::EditFragment (FindSlotByInstanceId gives the slot), which is what lets
	 * replication see it (G136); this call is the rest of what an operation of the inventory's own does.
	 * @param InstanceId The held item that changed
	 * @return True when the item is held here and was marked; false on a client or for an item this inventory does not hold
	 */
	UFUNCTION(BlueprintCallable, Category = "Inventory|Operations")
	bool MarkItemChanged(const FGuid& InstanceId);

	UFUNCTION(BlueprintCallable, Category = "Inventory|Operations")
	EInventoryOperationResult TrySplitStack(const FGuid& InstanceId, int32 SplitCount);

	UFUNCTION(BlueprintCallable, Category = "Inventory|Operations")
	EInventoryOperationResult TryMergeStacks(const FGuid& SourceId, const FGuid& TargetId);

	UFUNCTION(BlueprintCallable, Category = "Inventory|Operations")
	EInventoryOperationResult TrySwapSlots(int32 SlotA, int32 SlotB);

	// -----------------------------------------------------------------------
	// Access: which requesters may name this inventory as a move's target (G96)
	// -----------------------------------------------------------------------

	/**
	 * Open this inventory to a requester, or close it again: while open, the requester's move requests may name it as their
	 * target (a chest or a station the player has opened). Server only and not replicated: the game layer opens on the
	 * interaction that shows the container and closes when it is closed or out of reach.
	 * @param Requester The player's actor (its pawn, its player state or its controller: the same player either way)
	 * @param bOpen     True to open, false to close
	 * @return False on a client or for no requester (nothing changes)
	 */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Inventory|Access")
	bool SetOpenTo(AActor* Requester, bool bOpen);

	/**
	 * The reach rule for a move's target, which the server checks on every client move request (G96): the requester's own
	 * inventory (this inventory's owner and the requester have the same owner at the top of their owner chains: the same
	 * player, whether the inventory sits on its pawn, its player state or its controller), or one opened to that player
	 * with SetOpenTo. An inventory with no owner is reachable by no one, and one that is reached only when opened
	 * (bReachedOnlyWhenOpened) is nobody's own: only SetOpenTo lets a player in.
	 * @param Requester The actor whose inventory the stack leaves (the move request's source owner)
	 * @return True if the requester may move items into this inventory
	 */
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Inventory|Access")
	bool IsReachableBy(const AActor* Requester) const;

	/**
	 * True for an inventory that is reached only when opened (a container's): owning its actor does not make it a
	 * player's own, so IsReachableBy answers yes only for a player it was opened to with SetOpenTo, and the server refuses
	 * every request a client sends through this inventory itself (remove, move, split, merge, swap). A vehicle's trunk is
	 * one: the vehicle's owner is its driver, who must not reach the trunk by driving. The server reads it; it is not
	 * replicated.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Inventory|Access")
	bool bReachedOnlyWhenOpened = false;

	/**
	 * Set or clear bReachedOnlyWhenOpened. Server only: a call on a client changes nothing.
	 * @param bOnly True when only SetOpenTo lets a player in
	 */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Inventory|Access")
	void SetReachedOnlyWhenOpened(bool bOnly);

	// -----------------------------------------------------------------------
	// Queries
	// -----------------------------------------------------------------------

	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Inventory|Query")
	bool HasItem(FPrimaryAssetId ItemDefId, int32 RequiredCount = 1) const;

	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Inventory|Query")
	int32 GetItemCount(FPrimaryAssetId ItemDefId) const;

	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Inventory|Query")
	TArray<FItemInstance> FindItemsByTag(const FGameplayTagContainer& Tags) const;

	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Inventory|Query")
	FItemInstance GetItemInSlot(int32 SlotIndex) const;

	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Inventory|Query")
	float GetCurrentWeight() const;

	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Inventory|Query")
	int32 GetFilledSlotCount() const;

	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Inventory|Query")
	bool CanAcceptItem(const FItemInstance& Item) const;

	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Inventory|Query")
	int32 FindFirstEmptySlot() const;

	/** Find a slot by instance GUID. C++ only — returns nullptr if not found. */
	FInventorySlot* FindSlotByInstanceId(const FGuid& InstanceId);
	const FInventorySlot* FindSlotByInstanceId(const FGuid& InstanceId) const;

	/** Blueprint-friendly: returns the slot index containing the given instance, or -1 */
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Inventory|Query")
	int32 FindSlotIndexByInstanceId(const FGuid& InstanceId) const;

	// -----------------------------------------------------------------------
	// Events
	// -----------------------------------------------------------------------

	UPROPERTY(BlueprintAssignable, Category = "Inventory|Events")
	FOnInventoryItemAdded OnItemAdded;

	UPROPERTY(BlueprintAssignable, Category = "Inventory|Events")
	FOnInventoryItemRemoved OnItemRemoved;

	UPROPERTY(BlueprintAssignable, Category = "Inventory|Events")
	FOnInventoryItemMoved OnItemMoved;

	UPROPERTY(BlueprintAssignable, Category = "Inventory|Events")
	FOnInventoryItemUpdated OnItemUpdated;

	UPROPERTY(BlueprintAssignable, Category = "Inventory|Events")
	FOnInventoryChanged OnInventoryChanged;

	/** Fired on clients when a server RPC rejects an operation */
	UPROPERTY(BlueprintAssignable, Category = "Inventory|Events")
	FOnInventoryOperationFailed OnOperationFailed;

	// -----------------------------------------------------------------------
	// Storage Operations
	// -----------------------------------------------------------------------

	/**
	 * Start saving this inventory through UItemStorageSubsystem and return at once (OnInventorySaved reports).
	 * @return False when nothing started: no subsystem, or the inventory is not registered (no StorageOwnerId)
	 */
	UFUNCTION(BlueprintCallable, Category = "Inventory|Storage")
	bool ManualSave();

	/**
	 * Start loading this inventory from storage (server only) and return at once; the items replace the inventory when
	 * the read lands (OnInventoryLoaded reports).
	 * @return False when nothing started: no StorageOwnerId, no subsystem, or a client's component
	 */
	UFUNCTION(BlueprintCallable, Category = "Inventory|Storage")
	bool ManualLoad();

	// -----------------------------------------------------------------------
	// Dirty Tracking (for persistence)
	// -----------------------------------------------------------------------

	bool IsDirty() const { return bIsDirty; }
	void ClearDirty() { bIsDirty = false; }
	/** Flag the inventory for the next storage save (every mutation does; the storage subsystem does after a failed save). */
	void MarkDirty();

	/** Binds the slot array to this component and its replication callbacks, before any replication can arrive (G102). */
	virtual void PostInitProperties() override;

	// -----------------------------------------------------------------------
	// The container this inventory's player has open (a player's own inventory only)
	// -----------------------------------------------------------------------

	/**
	 * The container this inventory's player has open, or null: one at a time. On the server it is what the server opened
	 * (UContainerComponent::TryOpen); on the player's machine it is what that machine was told. While it is open,
	 * TryTransferItem moves items between this inventory and the container's.
	 */
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Inventory|Container")
	UContainerComponent* GetOpenContainer() const;

	/**
	 * Close the container this inventory's player has open, from the player's machine (the screen was closed). A client
	 * asks the server; OnContainerClosed follows. Nothing happens with none open.
	 */
	UFUNCTION(BlueprintCallable, Category = "Inventory|Container")
	void RequestCloseContainer();

	/** On the player's machine: the server opened a container to this inventory's player. */
	UPROPERTY(BlueprintAssignable, Category = "Inventory|Events")
	FOnInventoryContainerChanged OnContainerOpened;

	/**
	 * On the player's machine: the container is closed to this inventory's player (asked for, walked away, the owner's
	 * rule, either side gone). The container is null when it no longer exists on this machine.
	 */
	UPROPERTY(BlueprintAssignable, Category = "Inventory|Events")
	FOnInventoryContainerChanged OnContainerClosed;

	virtual void OnComponentDestroyed(bool bDestroyingHierarchy) override;

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

private:
	// -----------------------------------------------------------------------
	// Server RPCs — received and executed on the server
	// -----------------------------------------------------------------------

	UFUNCTION(Server, Reliable)
	void ServerRPC_RequestRemoveItem(const FGuid& InstanceId, int32 Count);

	UFUNCTION(Server, Reliable)
	void ServerRPC_RequestMoveItem(const FGuid& InstanceId, UInventoryComponent* Target, int32 TargetSlot);

	UFUNCTION(Server, Reliable)
	void ServerRPC_RequestSplitStack(const FGuid& InstanceId, int32 SplitCount);

	UFUNCTION(Server, Reliable)
	void ServerRPC_RequestMergeStacks(const FGuid& SourceId, const FGuid& TargetId);

	UFUNCTION(Server, Reliable)
	void ServerRPC_RequestSwapSlots(int32 SlotA, int32 SlotB);

	UFUNCTION(Server, Reliable)
	void ServerRPC_RequestTransferItem(UInventoryComponent* Source, const FGuid& InstanceId, UInventoryComponent* Target, int32 TargetSlot);

	UFUNCTION(Server, Reliable)
	void ServerRPC_RequestCloseContainer();

	// -----------------------------------------------------------------------
	// Client RPC — notify client of server-side rejection
	// -----------------------------------------------------------------------

	UFUNCTION(Client, Reliable)
	void ClientRPC_OperationFailed(EInventoryOperationResult Result);

	/** The server opened a container to this inventory's player. Null when this machine cannot name it: it asks the server to close. */
	UFUNCTION(Client, Reliable)
	void ClientRPC_ContainerOpened(UContainerComponent* Container);

	/** The server closed a container to this inventory's player. A notice for a container that is not the one shown changes nothing. */
	UFUNCTION(Client, Reliable)
	void ClientRPC_ContainerClosed(UContainerComponent* Container);

	// -----------------------------------------------------------------------
	// Validation (const, side-effect-free, reusable for client + server)
	// -----------------------------------------------------------------------

	bool ValidateAddItem(const FItemInstance& Item, int32 PreferredSlot, FInventoryOperationData& OutData) const;
	bool ValidateRemoveItem(const FGuid& InstanceId, int32 Count, FInventoryOperationData& OutData) const;

	/**
	 * The item fits exactly at Slot: the slot is empty, or holds the same item with room for the whole count.
	 * @param bCountWeight False when the item is already counted in this inventory's weight (a move between its own slots)
	 */
	bool ValidateAddItemAtSlot(const FItemInstance& Item, int32 Slot, bool bCountWeight, FInventoryOperationData& OutData) const;

	/** TryMoveItem's predicate, run by the caller and again by the RPC: the source can release, the target can take. */
	bool ValidateMoveItem(const FGuid& InstanceId, const UInventoryComponent* Target, int32 TargetSlot, FInventoryOperationData& OutData) const;

	/** TryReplaceItem's predicate: the stack exists and NewItem can take its slot. */
	bool ValidateReplaceItem(const FGuid& InstanceId, const FItemInstance& NewItem, FInventoryOperationData& OutData) const;

	/** True where the inventory's state may change: the owner has authority, or there is no owner (a bare component). */
	bool HasMutationAuthority() const;

	/**
	 * The first check of every request a client sends through this inventory itself: an inventory that is reached only
	 * when opened refuses it (NotAuthorized to the sender, a server log), because only the owner of its actor can send
	 * one and owning the actor gives no reach.
	 * @param Request The request's name, for the log
	 * @return True when the request was refused
	 */
	bool RefusesItsOwnRequests(const TCHAR* Request);

	/** Check if item passes tag filters */
	bool PassesTagFilter(const FItemInstance& Item) const;

	/** Get the effective max stack size for an item */
	int32 GetMaxStackSize(const FItemInstance& Item) const;

	/** Get item weight from definition */
	float GetItemWeight(const FItemInstance& Item) const;

	// -----------------------------------------------------------------------
	// Internal Mutation (execute after validation passes)
	// -----------------------------------------------------------------------

	void Internal_AddItem(const FItemInstance& Item, int32 TargetSlot);
	void Internal_AddItemStacked(const FItemInstance& Item, int32 PreferredSlot = -1);
	/** Place the item in Slot, or merge its count into the stack there (after ValidateAddItemAtSlot). */
	void Internal_AddItemAtSlot(const FItemInstance& Item, int32 Slot);
	/** Remove the stack here and add it to Target (at TargetSlot when one is given), after ValidateMoveItem. */
	void Internal_MoveItem(const FGuid& InstanceId, UInventoryComponent* Target, int32 TargetSlot);

	/** What a validated transfer does: ValidateTransfer decides it, ExecuteTransfer does it. */
	struct FTransferPlan
	{
		enum class EStep : uint8
		{
			/** The stack is where it was asked to go. */
			Nothing,
			/** The stack leaves its slot for the target: an empty slot, a stack it joins whole, or no slot named. */
			Move,
			/** The stack and the item in the target slot take each other's slot. */
			Exchange
		};

		EStep Step = EStep::Nothing;
		int32 SourceSlot = INDEX_NONE;
		/** The slot of the target, or INDEX_NONE for a move with no slot named. */
		int32 TargetSlot = INDEX_NONE;
	};

	/**
	 * TryTransferItem's predicate, run by the caller and again by the request on the server: what the transfer would do,
	 * or why it cannot be done. Reads both inventories and changes neither.
	 * @return Success with OutPlan filled, or the refusal
	 */
	static EInventoryOperationResult ValidateTransfer(const UInventoryComponent* Source, const FGuid& InstanceId,
		const UInventoryComponent* Target, int32 TargetSlot, FTransferPlan& OutPlan);

	/** Do what ValidateTransfer decided, in one step on the authority. */
	static void ExecuteTransfer(UInventoryComponent* Source, const FGuid& InstanceId, UInventoryComponent* Target,
		const FTransferPlan& Plan);

	/**
	 * One side of an exchange between two inventories: this inventory can hold Incoming in the slot Outgoing leaves
	 * (tag filter, stack size, and the weight once Outgoing is gone).
	 * @param OutResult The refusal, when the answer is no
	 */
	bool CanTakeInExchange(const FItemInstance& Incoming, const FItemInstance& Outgoing, EInventoryOperationResult& OutResult) const;
	void Internal_RemoveItem(const FGuid& InstanceId, int32 Count);
	void Internal_ClearSlot(int32 SlotIndex);

	void BroadcastChanged();

	/** Set up FFastArraySerializer replication callbacks */
	void SetupReplicationCallbacks();

	/** On a client, after a change to the slots was applied: reports a size the per-slot callbacks could not (a removal). */
	UFUNCTION()
	void OnRep_InventorySlots();

	/** The number of slots a client's listeners were last told of with the array as the server has it. */
	int32 NotifiedSlotCount = 0;

	// -----------------------------------------------------------------------
	// Helpers
	// -----------------------------------------------------------------------

	UItemDatabaseSubsystem* GetItemDatabase() const;

	bool bIsDirty = false;

	// The container's side of opening and closing: UContainerComponent keeps who has it open and tells the player's
	// inventory, which tells the player's machine.
	friend class UContainerComponent;

	/** On the server, from the container: it is now open to this inventory's player. The player's machine is told. */
	void ServerContainerOpened(UContainerComponent* Container);

	/** On the server, from the container: it is now closed to this inventory's player. The player's machine is told. */
	void ServerContainerClosed(UContainerComponent* Container);

	/** On the server: close the container this inventory's player has open, if any. */
	void ServerCloseOpenContainer();

	/** On the player's machine: what it was told is open changes, and the events fire. */
	void ShowContainerOpened(UContainerComponent* Container);
	void ShowContainerClosed(UContainerComponent* Container);

	/** The container the server has open to this inventory's player; server only. */
	TWeakObjectPtr<UContainerComponent> ServerOpenContainer;

	/** The container the player's machine was told is open. */
	TWeakObjectPtr<UContainerComponent> ShownContainer;

	/** Whether a notice to the player's machine has somewhere to go (see the body). */
	bool HasPlayerMachineToTell() const;

	/** True from an opened notice to its closed notice, also when the container itself is gone from this machine since. */
	bool bContainerShown = false;

	/** The players this inventory is open to (SetOpenTo), by any of their actors; server only. */
	TArray<TWeakObjectPtr<const AActor>> OpenToRequesters;

	UPROPERTY()
	mutable TObjectPtr<UItemDatabaseSubsystem> CachedItemDatabase;
};
