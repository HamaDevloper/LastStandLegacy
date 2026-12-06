#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "InteractInterface.h"
#include "HamaPlayerController.h"
#include "WallWeaponBuy.generated.h"

class ABaseWeapon;
class UBoxComponent;
class UStaticMeshComponent;
class AHama;

UCLASS()
class LASTSTANDLEGACY_API AWallWeaponBuy : public AActor, public IInteractInterface
{
    GENERATED_BODY()

public:
    AWallWeaponBuy();

protected:
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components")
    TObjectPtr<UBoxComponent> InteractBox;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components")
    TObjectPtr<UStaticMeshComponent> WeaponMesh;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Wall Buy")
    TSubclassOf<ABaseWeapon> WeaponClass;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Wall Buy")
    FString WeaponName = "Weapon";

    // نرخی چەکەکە
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Wall Buy")
    int32 WeaponCost = 500;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Wall Buy")
    int32 AmmoCost = 250;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Wall Buy")
    int32 UpgradedAmmoCost = 4500;

    UPROPERTY(EditDefaultsOnly, Category = "Door|Audio")
    TObjectPtr<USoundBase> PurchaseSound;

    UPROPERTY(EditDefaultsOnly, Category = "Door|Audio")
    TObjectPtr<USoundBase> RejectSound;

    int32 GetCurrentPrice(const AHama* Player = nullptr) const;

public:
    virtual void Interact(AHama* HamaChar) override;
    virtual FText GetInteractMessage(AHama* InteractingPlayer) override;
    virtual bool CanInteract(AHama* InteractingPlayer) override;
    virtual bool Client_PreInteract(AHama* Player) override;
    virtual bool ShouldCancelReloadOnInteract() const override { return true; }
    TSubclassOf<ABaseWeapon> GetUpgradedWeaponClass() const;

private:
    FText CachedInteractMessage;
    bool bCachedIsUpgrading = false;
    bool bCachedOwnsWeapon = false;
    int32 CachedCost = -1;
    EInputDeviceBrand CachedInputBrand = EInputDeviceBrand::KeyboardMouse;
    bool bHasCachedMessage = false;

    TWeakObjectPtr<AHamaPlayerController> CachedPC;
};