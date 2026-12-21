// Copyright Daniel Raquel. All Rights Reserved.

#include "Components/ContainerComponent.h"
#include "Components/InventoryComponent.h"
#include "Components/SceneComponent.h"
#include "GameFramework/Actor.h"
#include "ItemInventoryPlugin.h"

#define LOCTEXT_NAMESPACE "Container"

namespace
{
	/** The actor at the top of an owner chain: a player's controller for its pawn. */
	const AActor* TopOwner(const AActor* Actor)
	{
		while (Actor && Actor->GetOwner())
		{
			Actor = Actor->GetOwner();
		}
		return Actor;
	}
}

UContainerComponent::UContainerComponent()
{
	// The checks run four times a second, and only while somebody has the container open (UpdateTick).
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	PrimaryComponentTick.TickInterval = 0.25f;
}

void UContainerComponent::BeginPlay()
{
	Super::BeginPlay();
	if (!Inventory)
	{
		if (const AActor* Owner = GetOwner())
		{
			SetInventory(Owner->FindComponentByClass<UInventoryComponent>());
		}
	}
}

void UContainerComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	CloseAll();
	Super::EndPlay(EndPlayReason);
}

void UContainerComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	// An actor destroyed before play began ends no play: the players who have the container open are told from here.
	CloseAll();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}

bool UContainerComponent::HasOpenAuthority() const
{
	const AActor* Owner = GetOwner();
	return Owner && Owner->HasAuthority();
}

void UContainerComponent::SetInventory(UInventoryComponent* InInventory)
{
	if (InInventory != Inventory)
	{
		// Whoever has it open has the old inventory open.
		CloseAll();
		Inventory = InInventory;
	}
	if (Inventory)
	{
		Inventory->SetReachedOnlyWhenOpened(true);
	}
}

void UContainerComponent::SetPlace(USceneComponent* Parent, FVector LocalCm)
{
	PlaceParent = Parent;
	PlaceLocalCm = LocalCm;
}

FVector UContainerComponent::GetPlaceWorld() const
{
	if (PlaceParent)
	{
		return PlaceParent->GetComponentTransform().TransformPosition(PlaceLocalCm);
	}
	const AActor* Owner = GetOwner();
	return Owner ? Owner->GetActorLocation() : FVector::ZeroVector;
}

UInventoryComponent* UContainerComponent::FindOwnInventory(const AActor* PlayerPawn)
{
	if (!PlayerPawn)
	{
		return nullptr;
	}
	TInlineComponentArray<UInventoryComponent*> Inventories(PlayerPawn);
	for (UInventoryComponent* Candidate : Inventories)
	{
		if (Candidate && !Candidate->bReachedOnlyWhenOpened)
		{
			return Candidate;
		}
	}
	return nullptr;
}

bool UContainerComponent::PassesReachAndRule(const AActor* PlayerPawn, float ReachCm, FText& OutWhyNot) const
{
	if (FVector::DistSquared(PlayerPawn->GetActorLocation(), GetPlaceWorld()) > FMath::Square(ReachCm))
	{
		OutWhyNot = LOCTEXT("TooFar", "Too far away");
		return false;
	}
	if (UseRule && !UseRule(PlayerPawn))
	{
		OutWhyNot = LOCTEXT("NotNow", "It cannot be opened now");
		return false;
	}
	return true;
}

bool UContainerComponent::CanOpen(const AActor* PlayerPawn, FText& OutWhyNot) const
{
	OutWhyNot = FText::GetEmpty();
	if (!PlayerPawn)
	{
		OutWhyNot = LOCTEXT("NoPawn", "Nobody to open it");
		return false;
	}
	if (!Inventory || Inventory->GetSlotCount() <= 0)
	{
		OutWhyNot = LOCTEXT("NothingToOpen", "There is nothing to open");
		return false;
	}
	if (!FindOwnInventory(PlayerPawn))
	{
		OutWhyNot = LOCTEXT("NoInventory", "You have nowhere to put things");
		return false;
	}
	return PassesReachAndRule(PlayerPawn, OpenReachCm, OutWhyNot);
}

bool UContainerComponent::IsOpenTo(const AActor* PlayerPawn) const
{
	return PlayerPawn && OpenUses.ContainsByPredicate([PlayerPawn](const FOpenUse& Use) { return Use.Pawn == PlayerPawn; });
}

bool UContainerComponent::TryOpen(AActor* PlayerPawn)
{
	if (!HasOpenAuthority())
	{
		return false;
	}
	if (IsOpenTo(PlayerPawn))
	{
		return true;
	}
	FText WhyNot;
	if (!CanOpen(PlayerPawn, WhyNot))
	{
		return false;
	}

	// One at a time: what this player has open elsewhere is closed first, and its machine hears that first.
	UInventoryComponent* Bag = FindOwnInventory(PlayerPawn);
	Bag->ServerCloseOpenContainer();

	if (!Inventory->SetOpenTo(PlayerPawn, true))
	{
		return false;
	}
	FOpenUse Use;
	Use.Pawn = PlayerPawn;
	Use.Player = TopOwner(PlayerPawn);
	Use.Bag = Bag;
	OpenUses.Add(Use);
	UpdateTick();

	// The owner's listeners first: a screen on the server's own machine can refuse and ask to close in answer to the
	// notice, and the closing must follow the opening for every listener.
	OnOpened.Broadcast(this, PlayerPawn);
	if (IsOpenTo(PlayerPawn))
	{
		Bag->ServerContainerOpened(this);
	}
	return IsOpenTo(PlayerPawn);
}

void UContainerComponent::Close(AActor* PlayerPawn)
{
	if (!HasOpenAuthority() || !PlayerPawn)
	{
		return;
	}
	const int32 Index = OpenUses.IndexOfByPredicate([PlayerPawn](const FOpenUse& Use) { return Use.Pawn == PlayerPawn; });
	if (Index != INDEX_NONE)
	{
		EndUse(Index);
	}
}

void UContainerComponent::CloseAll()
{
	if (!HasOpenAuthority())
	{
		return;
	}
	while (OpenUses.Num() > 0)
	{
		EndUse(OpenUses.Num() - 1);
	}
}

void UContainerComponent::EndUse(int32 Index)
{
	if (!OpenUses.IsValidIndex(Index))
	{
		return;
	}
	const FOpenUse Use = OpenUses[Index];
	OpenUses.RemoveAt(Index);

	// A pawn that no longer exists has no mark to take off: the inventory's reach rule skips it, and drops it at the next
	// mark it sets or clears.
	AActor* Pawn = Use.Pawn.Get();
	if (Pawn && Inventory)
	{
		Inventory->SetOpenTo(Pawn, false);
	}
	if (UInventoryComponent* Bag = Use.Bag.Get())
	{
		Bag->ServerContainerClosed(this);
	}
	OnClosed.Broadcast(this, Pawn);
	UpdateTick();
}

void UContainerComponent::RefreshOpenUses()
{
	if (!HasOpenAuthority())
	{
		return;
	}
	for (int32 Index = OpenUses.Num() - 1; Index >= 0; --Index)
	{
		// A listener of OnClosed can close others: the list is read afresh each time.
		if (!OpenUses.IsValidIndex(Index))
		{
			continue;
		}
		const FOpenUse& Use = OpenUses[Index];
		const AActor* Pawn = Use.Pawn.Get();
		FText Unused;
		const bool bStays = Pawn
			&& Use.Bag.IsValid()
			// The pawn changed hands (its player took another pawn): the player who opened it is no longer this pawn's.
			&& TopOwner(Pawn) == Use.Player.Get()
			&& Inventory && Inventory->GetSlotCount() > 0
			&& PassesReachAndRule(Pawn, CloseReachCm, Unused);
		if (!bStays)
		{
			EndUse(Index);
		}
	}
}

void UContainerComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	RefreshOpenUses();
}

void UContainerComponent::UpdateTick()
{
	const bool bOpen = OpenUses.Num() > 0;
	if (IsComponentTickEnabled() != bOpen)
	{
		SetComponentTickEnabled(bOpen);
	}
}

#undef LOCTEXT_NAMESPACE
