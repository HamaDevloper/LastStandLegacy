// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "InteractInterface.h"
#include "HamaPlayerController.h"
#include "GrenadeAmmo.generated.h"

class USphereComponent;
class UStaticMeshComponent;
class USoundBase;

UCLASS()
class LASTSTANDLEGACY_API AGrenadeAmmo : public AActor, public IInteractInterface
{
    GENERATED_BODY()

public:
    AGrenadeAmmo();

protected:
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components")
    TObjectPtr<USphereComponent> CollisionComp = nullptr;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components")
    TObjectPtr<UStaticMeshComponent> MeshComp = nullptr;

    UPROPERTY(EditDefaultsOnly, Category = "GrenadeAmmo|Audio")
    TObjectPtr<USoundBase> PurchaseSound = nullptr;

    UPROPERTY(EditDefaultsOnly, Category = "GrenadeAmmo|Audio")
    TObjectPtr<USoundBase> RejectSound = nullptr;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "GrenadeAmmo|Settings")
    int32 GrenadeCost = 500;

    int32 GetCurrentCost(const AHama* Player) const;

public:
    virtual void Interact(AHama* InteractingPlayer) override;
    virtual FText GetInteractMessage(AHama* InteractingPlayer) override;
    virtual bool CanInteract(AHama* InteractingPlayer) override;
    virtual bool Client_PreInteract(AHama* InteractingPlayer) override;

private:
    FText CachedInteractMessage;
    int32 CachedCost = -1;
    EInputDeviceBrand CachedInputBrand = EInputDeviceBrand::KeyboardMouse;
    bool bHasCachedMessage = false;

    TWeakObjectPtr<AHamaPlayerController> CachedPC;
};