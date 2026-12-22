// Copyright Daniel Raquel. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "ContainerComponent.generated.h"

class UContainerComponent;
class UInventoryComponent;
class USceneComponent;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnContainerUse, UContainerComponent*, Container, AActor*, PlayerPawn);

/**
 * A container a player opens: an inventory in the world (a vehicle's trunk, a chest) that players near it move items in
 * and out of. The container is the open and closed state, the inventory holds the items.
 *
 * Its inventory is reached only when opened (UInventoryComponent::bReachedOnlyWhenOpened): the server opens it to a
 * player with TryOpen and closes it again on request, when the player walks away (CloseReachCm from the container's
 * place), when the use rule says no, or when either side ends. A player has one container open at a time. While it is
 * open the player's own inventory moves items with UInventoryComponent::TryTransferItem; the player's machine is told
 * through that inventory (OnContainerOpened, OnContainerClosed). Who has a container open is the server's knowledge:
 * nothing here replicates, and the component only has to be addressable by name on both machines (a default subobject
 * is; one made at runtime needs a stable name and SetNetAddressable).
 *
 * The checks that close it run four times a second, and only while somebody has it open.
 */
UCLASS(BlueprintType, ClassGroup = "Inventory", meta = (BlueprintSpawnableComponent))
class ITEMINVENTORYPLUGIN_API UContainerComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UContainerComponent();

	/** What the container is called on its screen ("Trunk"). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Container")
	FText DisplayName;

	/** How far from the container's place a player's pawn can be to open it, in cm. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Container", meta = (ClampMin = "0.0", Units = "cm"))
	float OpenReachCm = 300.0f;

	/** How far from the container's place the pawn can go before the server closes it, in cm. Larger than OpenReachCm, so a step back does not close it. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Container", meta = (ClampMin = "0.0", Units = "cm"))
	float CloseReachCm = 400.0f;

	/**
	 * A rule of the owner's on top of the reach: true while this pawn may have the container open (a trunk: the vehicle
	 * has all but stopped and the pawn is not seated). Read when opening and at each check while open, on the server and,
	 * for the prompt, on a client. Unset means yes.
	 */
	TFunction<bool(const AActor* PlayerPawn)> UseRule;

	/**
	 * Set the inventory the container opens, and mark it reached only when opened (on the server). With none set by
	 * BeginPlay, the owner's first inventory is taken. Changing it closes the container to everybody.
	 * @param InInventory The inventory that holds the container's items
	 */
	UFUNCTION(BlueprintCallable, Category = "Container")
	void SetInventory(UInventoryComponent* InInventory);

	/** @return The inventory the container opens */
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Container")
	UInventoryComponent* GetInventory() const { return Inventory; }

	/**
	 * Set where the container is, for the reach: a point in a component's space (a vehicle's body).
	 * @param Parent  The component the point moves with; null for the owner's location
	 * @param LocalCm The point in the parent's space, in cm
	 */
	UFUNCTION(BlueprintCallable, Category = "Container")
	void SetPlace(USceneComponent* Parent, FVector LocalCm);

	/** @return The container's place in the world: the point set with SetPlace, or the owner's location */
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Container")
	FVector GetPlaceWorld() const;

	/**
	 * Whether this pawn may open the container now: the one check the prompt and the server both run. The pawn carries
	 * an inventory of its own, the container has slots, the pawn is within OpenReachCm of the place and the use rule
	 * agrees.
	 * @param PlayerPawn The player's pawn
	 * @param OutWhyNot  What to tell the player when the answer is no
	 * @return True when TryOpen would open it
	 */
	UFUNCTION(BlueprintCallable, Category = "Container")
	bool CanOpen(const AActor* PlayerPawn, FText& OutWhyNot) const;

	/**
	 * Open the container to a player. Server only. A container this player has open elsewhere is closed first. The
	 * player's machine is told through its inventory (OnContainerOpened).
	 * @param PlayerPawn The player's pawn
	 * @return True when it is open to the pawn (it was already, or it is now)
	 */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Container")
	bool TryOpen(AActor* PlayerPawn);

	/**
	 * Close the container to a player. Server only; nothing happens when it was not open to the pawn.
	 * @param PlayerPawn The player's pawn
	 */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Container")
	void Close(AActor* PlayerPawn);

	/** Close the container to everybody. Server only. */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Container")
	void CloseAll();

	/**
	 * Run now the checks that run four times a second while the container is open: each player who has it open is still
	 * there, still the same player's pawn, within CloseReachCm, and allowed by the use rule; who is not is closed out.
	 * Server only. An owner calls it when its rule has just changed (a vehicle that starts to move).
	 */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Container")
	void RefreshOpenUses();

	/** @return True when the container is open to this pawn (the server's knowledge) */
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Container")
	bool IsOpenTo(const AActor* PlayerPawn) const;

	/** @return How many players have the container open (the server's knowledge) */
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Container")
	int32 GetOpenCount() const { return OpenUses.Num(); }

	/**
	 * The inventory a pawn carries as its own: its first inventory that is not a container's.
	 * @return The pawn's own inventory, or null
	 */
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Container")
	static UInventoryComponent* FindOwnInventory(const AActor* PlayerPawn);

	/** On the server: the container was opened to a player. */
	UPROPERTY(BlueprintAssignable, Category = "Container")
	FOnContainerUse OnOpened;

	/** On the server: the container was closed to a player (the pawn is null when it no longer exists). */
	UPROPERTY(BlueprintAssignable, Category = "Container")
	FOnContainerUse OnClosed;

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	virtual void OnComponentDestroyed(bool bDestroyingHierarchy) override;

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	/** One player who has the container open. */
	struct FOpenUse
	{
		TWeakObjectPtr<AActor> Pawn;
		/** The top of the pawn's owner chain when it opened (the player's controller): a pawn that changes hands is closed out. */
		TWeakObjectPtr<const AActor> Player;
		/** The pawn's own inventory, which tells the player's machine. */
		TWeakObjectPtr<UInventoryComponent> Bag;
	};

	/** True where the open state may change: the owner has authority. */
	bool HasOpenAuthority() const;

	/** The reach and the rule for a pawn, within the given distance of the place. */
	bool PassesReachAndRule(const AActor* PlayerPawn, float ReachCm, FText& OutWhyNot) const;

	/** Take the use at this index out: the inventory is closed to the pawn, its machine is told, OnClosed fires. */
	void EndUse(int32 Index);

	/** The checks run only while somebody has the container open. */
	void UpdateTick();

	UPROPERTY()
	TObjectPtr<UInventoryComponent> Inventory;

	UPROPERTY()
	TObjectPtr<USceneComponent> PlaceParent;

	FVector PlaceLocalCm = FVector::ZeroVector;

	/** Who has the container open; server only. */
	TArray<FOpenUse> OpenUses;
};
