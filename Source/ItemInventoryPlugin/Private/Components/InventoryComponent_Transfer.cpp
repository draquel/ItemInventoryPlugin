// Copyright Daniel Raquel. All Rights Reserved.

// The transfer: one stack moved between the inventories a player can reach (its own and a container's opened to it),
// requested through the player's own inventory. The rest of UInventoryComponent is in InventoryComponent.cpp.

#include "Components/InventoryComponent.h"
#include "ItemInventoryPlugin.h"

namespace
{
	/** An item with a state of its own (durability, a fluid level): it never joins a stack, which would lose that state. */
	bool HasInstanceState(const FItemInstance& Item)
	{
		return Item.InstanceFragments.Num() > 0;
	}
}

EInventoryOperationResult UInventoryComponent::TryTransferItem(UInventoryComponent* Source, const FGuid& InstanceId,
	UInventoryComponent* Target, int32 TargetSlot)
{
	FTransferPlan Plan;
	const EInventoryOperationResult Result = ValidateTransfer(Source, InstanceId, Target, TargetSlot, Plan);
	if (Result != EInventoryOperationResult::Success || Plan.Step == FTransferPlan::EStep::Nothing)
	{
		return Result;
	}

	if (!HasMutationAuthority())
	{
		ServerRPC_RequestTransferItem(Source, InstanceId, Target, TargetSlot);
		return EInventoryOperationResult::Pending;
	}

	ExecuteTransfer(Source, InstanceId, Target, Plan);
	return EInventoryOperationResult::Success;
}

void UInventoryComponent::ServerRPC_RequestTransferItem_Implementation(UInventoryComponent* Source, const FGuid& InstanceId,
	UInventoryComponent* Target, int32 TargetSlot)
{
	if (RefusesItsOwnRequests(TEXT("ServerRPC_RequestTransferItem")))
	{
		return;
	}
	if (!Source || !Target)
	{
		ClientRPC_OperationFailed(EInventoryOperationResult::ItemNotFound);
		return;
	}

	// The client may name only inventories its player can reach: its own, or a container's opened to it. The source is
	// checked as the target is: a transfer takes from the inventory it names.
	const AActor* Requester = GetOwner();
	if (!Source->IsReachableBy(Requester) || !Target->IsReachableBy(Requester))
	{
		UE_LOG(LogIIP, Warning, TEXT("ServerRPC_RequestTransferItem: %s named an inventory it cannot reach (from %s to %s)."),
			*GetNameSafe(Requester), *GetNameSafe(Source->GetOwner()), *GetNameSafe(Target->GetOwner()));
		ClientRPC_OperationFailed(EInventoryOperationResult::NotAuthorized);
		return;
	}

	FTransferPlan Plan;
	const EInventoryOperationResult Result = ValidateTransfer(Source, InstanceId, Target, TargetSlot, Plan);
	if (Result != EInventoryOperationResult::Success)
	{
		// The usual cause is another player's request arriving first (the stack is gone, the slot is taken).
		ClientRPC_OperationFailed(Result);
		return;
	}
	ExecuteTransfer(Source, InstanceId, Target, Plan);
}

EInventoryOperationResult UInventoryComponent::ValidateTransfer(const UInventoryComponent* Source, const FGuid& InstanceId,
	const UInventoryComponent* Target, int32 TargetSlot, FTransferPlan& OutPlan)
{
	OutPlan = FTransferPlan();
	if (!Source || !Target || !InstanceId.IsValid())
	{
		return EInventoryOperationResult::ItemNotFound;
	}
	const FInventorySlot* From = Source->FindSlotByInstanceId(InstanceId);
	if (!From)
	{
		return EInventoryOperationResult::ItemNotFound;
	}
	const FItemInstance& Item = From->Item;
	OutPlan.SourceSlot = From->SlotIndex;

	FInventoryOperationData Data;
	if (TargetSlot < 0)
	{
		// No slot named. Inside one inventory the stack is already there.
		if (Target == Source)
		{
			return EInventoryOperationResult::Success;
		}
		if (!HasInstanceState(Item))
		{
			if (!Target->ValidateAddItem(Item, INDEX_NONE, Data))
			{
				return Data.Result;
			}
			OutPlan.Step = FTransferPlan::EStep::Move;
			return EInventoryOperationResult::Success;
		}
		// An item with a state of its own takes an empty slot: the stacked add would pour it into a stack of its kind.
		TargetSlot = Target->FindFirstEmptySlot();
		if (TargetSlot == INDEX_NONE)
		{
			return EInventoryOperationResult::InsufficientSpace;
		}
	}

	if (TargetSlot >= Target->InventorySlots.Items.Num())
	{
		return EInventoryOperationResult::InvalidSlot;
	}
	OutPlan.TargetSlot = TargetSlot;
	if (Target == Source && TargetSlot == OutPlan.SourceSlot)
	{
		return EInventoryOperationResult::Success;
	}

	const FInventorySlot& To = Target->InventorySlots.Items[TargetSlot];
	const bool bJoinsTheStack = To.bIsOccupied
		&& To.Item.ItemDefinitionId == Item.ItemDefinitionId
		&& !HasInstanceState(Item) && !HasInstanceState(To.Item)
		&& To.Item.StackCount + Item.StackCount <= Target->GetMaxStackSize(Item);
	if (!To.bIsOccupied || bJoinsTheStack)
	{
		// Within one inventory the weight does not change.
		if (!Target->ValidateAddItemAtSlot(Item, TargetSlot, /*bCountWeight=*/Target != Source, Data))
		{
			return Data.Result;
		}
		OutPlan.Step = FTransferPlan::EStep::Move;
		return EInventoryOperationResult::Success;
	}

	// Another item, or the same item that cannot join whole or would lose its state: the two exchange slots. Inside one
	// inventory nothing enters or leaves; between two, each must be able to hold the other's item.
	if (Target != Source)
	{
		EInventoryOperationResult Why = EInventoryOperationResult::Failed;
		if (!Target->CanTakeInExchange(Item, To.Item, Why) || !Source->CanTakeInExchange(To.Item, Item, Why))
		{
			return Why;
		}
	}
	OutPlan.Step = FTransferPlan::EStep::Exchange;
	return EInventoryOperationResult::Success;
}

bool UInventoryComponent::CanTakeInExchange(const FItemInstance& Incoming, const FItemInstance& Outgoing,
	EInventoryOperationResult& OutResult) const
{
	if (!Incoming.IsValid())
	{
		OutResult = EInventoryOperationResult::InvalidItem;
		return false;
	}
	if (!PassesTagFilter(Incoming))
	{
		OutResult = EInventoryOperationResult::FilterRejected;
		return false;
	}
	if (Incoming.StackCount > GetMaxStackSize(Incoming))
	{
		OutResult = EInventoryOperationResult::StackFull;
		return false;
	}
	if (MaxWeight > 0.0f)
	{
		// An exchange that makes the inventory no heavier is never refused for weight, whatever it carries already.
		const float In = GetItemWeight(Incoming) * Incoming.StackCount;
		const float Out = GetItemWeight(Outgoing) * Outgoing.StackCount;
		if (In > Out && GetCurrentWeight() - Out + In > MaxWeight)
		{
			OutResult = EInventoryOperationResult::WeightExceeded;
			return false;
		}
	}
	OutResult = EInventoryOperationResult::Success;
	return true;
}

void UInventoryComponent::ExecuteTransfer(UInventoryComponent* Source, const FGuid& InstanceId, UInventoryComponent* Target,
	const FTransferPlan& Plan)
{
	if (!Source || !Target)
	{
		return;
	}
	switch (Plan.Step)
	{
	case FTransferPlan::EStep::Nothing:
		return;

	case FTransferPlan::EStep::Move:
		Source->Internal_MoveItem(InstanceId, Target, Plan.TargetSlot);
		return;

	case FTransferPlan::EStep::Exchange:
	{
		if (!Source->InventorySlots.Items.IsValidIndex(Plan.SourceSlot) || !Target->InventorySlots.Items.IsValidIndex(Plan.TargetSlot))
		{
			return;
		}
		FInventorySlot& A = Source->InventorySlots.Items[Plan.SourceSlot];
		FInventorySlot& B = Target->InventorySlots.Items[Plan.TargetSlot];
		// Each item goes whole, with its instance id and its fragments; both slots stay occupied.
		Swap(A.Item, B.Item);
		Source->InventorySlots.MarkItemDirty(A);
		Target->InventorySlots.MarkItemDirty(B);

		if (Source == Target)
		{
			Source->OnItemMoved.Broadcast(A.Item, Plan.TargetSlot, Plan.SourceSlot);
			Source->OnItemMoved.Broadcast(B.Item, Plan.SourceSlot, Plan.TargetSlot);
			Source->MarkDirty();
			Source->BroadcastChanged();
			return;
		}
		Source->OnItemRemoved.Broadcast(B.Item, Plan.SourceSlot);
		Source->OnItemAdded.Broadcast(A.Item, Plan.SourceSlot);
		Target->OnItemRemoved.Broadcast(A.Item, Plan.TargetSlot);
		Target->OnItemAdded.Broadcast(B.Item, Plan.TargetSlot);
		Source->MarkDirty();
		Source->BroadcastChanged();
		Target->MarkDirty();
		Target->BroadcastChanged();
		return;
	}
	}
}
