// Copyright Daniel Raquel. All Rights Reserved.

// A player's own inventory and the container that player has open: the server's record of it, and what the player's
// machine was told. UContainerComponent keeps who has a container open and calls in here; the rest of
// UInventoryComponent is in InventoryComponent.cpp.

#include "Components/InventoryComponent.h"
#include "Components/ContainerComponent.h"
#include "GameFramework/Actor.h"
#include "ItemInventoryPlugin.h"

UContainerComponent* UInventoryComponent::GetOpenContainer() const
{
	return HasMutationAuthority() ? ServerOpenContainer.Get() : ShownContainer.Get();
}

void UInventoryComponent::RequestCloseContainer()
{
	if (HasMutationAuthority())
	{
		ServerCloseOpenContainer();
		return;
	}
	// Sent whatever this machine shows: the server closes what it has open to this player, which is what counts.
	ServerRPC_RequestCloseContainer();
}

void UInventoryComponent::ServerRPC_RequestCloseContainer_Implementation()
{
	ServerCloseOpenContainer();
}

void UInventoryComponent::ServerCloseOpenContainer()
{
	UContainerComponent* Container = ServerOpenContainer.Get();
	if (!Container)
	{
		return;
	}
	Container->Close(GetOwner());
	// The container tells this inventory as it closes. If it did not know this player, the record here is still cleared.
	if (ServerOpenContainer.Get() == Container)
	{
		ServerContainerClosed(Container);
	}
}

void UInventoryComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	// The player's pawn goes (the player left, the character died): what it had open is closed with it.
	if (HasMutationAuthority())
	{
		ServerCloseOpenContainer();
	}
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}

bool UInventoryComponent::HasPlayerMachineToTell() const
{
	// On a server a pawn its player just let go of has no connection: a notice sent to it reaches nobody and the
	// engine warns. With no server at all the notice runs on this machine.
	const AActor* Owner = GetOwner();
	return Owner && (Owner->GetNetMode() == NM_Standalone || Owner->GetNetConnection() != nullptr);
}

void UInventoryComponent::ServerContainerOpened(UContainerComponent* Container)
{
	ServerOpenContainer = Container;
	// The player's machine is this one for the host of a listen server and in a game with no server.
	const AActor* Owner = GetOwner();
	if (Owner && Owner->HasLocalNetOwner())
	{
		ShowContainerOpened(Container);
	}
	else if (HasPlayerMachineToTell())
	{
		ClientRPC_ContainerOpened(Container);
	}
}

void UInventoryComponent::ServerContainerClosed(UContainerComponent* Container)
{
	if (ServerOpenContainer.Get() == Container)
	{
		ServerOpenContainer = nullptr;
	}
	const AActor* Owner = GetOwner();
	if (Owner && Owner->HasLocalNetOwner())
	{
		ShowContainerClosed(Container);
	}
	else if (HasPlayerMachineToTell())
	{
		ClientRPC_ContainerClosed(Container);
	}
}

void UInventoryComponent::ClientRPC_ContainerOpened_Implementation(UContainerComponent* Container)
{
	if (!Container)
	{
		// The container's actor has not reached this machine (or has left it): nothing can be shown, and the server
		// must not keep open what the player cannot see.
		UE_LOG(LogIIP, Warning, TEXT("%s was told a container opened that this machine cannot name. Asking the server to close it."),
			*GetNameSafe(GetOwner()));
		ServerRPC_RequestCloseContainer();
		return;
	}
	ShowContainerOpened(Container);
}

void UInventoryComponent::ClientRPC_ContainerClosed_Implementation(UContainerComponent* Container)
{
	ShowContainerClosed(Container);
}

void UInventoryComponent::ShowContainerOpened(UContainerComponent* Container)
{
	UContainerComponent* Was = ShownContainer.Get();
	if (bContainerShown && Was == Container)
	{
		return;
	}
	if (bContainerShown)
	{
		// Told of a second without the first's closing: the screen hears the first close.
		bContainerShown = false;
		ShownContainer = nullptr;
		OnContainerClosed.Broadcast(Was);
	}
	bContainerShown = true;
	ShownContainer = Container;
	OnContainerOpened.Broadcast(Container);
}

void UInventoryComponent::ShowContainerClosed(UContainerComponent* Container)
{
	if (!bContainerShown)
	{
		return;
	}
	// A notice for another container than the one shown is an old one. A notice that names nothing, or one that comes
	// when the one shown is gone from this machine, closes what is shown.
	UContainerComponent* Was = ShownContainer.Get();
	if (Was && Container && Container != Was)
	{
		return;
	}
	bContainerShown = false;
	ShownContainer = nullptr;
	OnContainerClosed.Broadcast(Was);
}
