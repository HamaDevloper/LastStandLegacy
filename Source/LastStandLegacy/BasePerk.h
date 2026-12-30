// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "InteractInterface.h"
#include "HamaPlayerController.h"
#include "BasePerk.generated.h"

class AHama;
class UBoxComponent;
class UStaticMeshComponent;
class UPointLightComponent;
class USoundBase;
class ALastStandLegacyGameState;

UCLASS(Abstract, Blueprintable)
class LASTSTANDLEGACY_API ABasePerk : public AActor, public IInteractInterface
{
    GENERATED_BODY()

public:
    ABasePerk();

protected:
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    // --- پێکهاتە فیزیکی و بینراوەکان (Components) ---
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Perk|Components")
    TObjectPtr<UBoxComponent> TriggerBox;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Perk|Components")
    TObjectPtr<UStaticMeshComponent> PerkMachineMesh;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Perk|Components")
    TObjectPtr<UPointLightComponent> MachineLight;

    // --- دۆخی تۆڕ (Push Model State) ---
    UPROPERTY(ReplicatedUsing = OnRep_IsDepleted)
    bool bIsDepleted = false;

    UFUNCTION()
    void OnRep_IsDepleted();

    // --- ڕێکخستنەکانی پێرک (Perk Configuration) ---

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Perk|Settings")
    int32 PerkCost;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Perk|Settings")
    TObjectPtr<UStaticMesh> BottleMesh;

    UPROPERTY(EditDefaultsOnly, Category = "Perk|Audio")
    TObjectPtr<USoundBase> RejectSound;

    UPROPERTY(EditDefaultsOnly, Category = "Perk|Audio")
    TObjectPtr<USoundBase> CrouchPointsSound = nullptr;

    UPROPERTY(EditDefaultsOnly, Category = "Perk|Audio")
    TObjectPtr<USoundBase> PowerDownSound;

    int32 SoloUsesLeftForQuickRevive = 3;
    int32 GetCurrentCost(const AHama* Player) const;


public:

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Perk|Settings")
    FName PerkID;

    virtual void Interact(AHama* HamaChar) override;
    virtual FText GetInteractMessage(AHama* InteractingPlayer) override;
    virtual bool CanInteract(AHama* InteractingPlayer) override;
    virtual bool Client_PreInteract(AHama* InteractingPlayer) override;
    virtual bool ShouldCancelReloadOnInteract() const override { return true; }

    FName GetPerkID() const { return PerkID; }
    int32 GetPerkCost() const { return PerkCost; }
    bool IsPerkDepleted() const { return bIsDepleted; }
    UStaticMesh* GetBottleMesh() const { return BottleMesh; }

    bool TryClaimLooseChange(AHama* InteractingPlayer);
private:
    static constexpr float MaxInteractDistanceSq = 250.0f * 250.0f;

    FText CachedInteractMessage;
    int32 CachedCost = -1;
    bool bCachedPowerOn = false;
    EInputDeviceBrand CachedInputBrand = EInputDeviceBrand::KeyboardMouse;
    bool bHasCachedMessage = false;

    TWeakObjectPtr<AHamaPlayerController> CachedPC;
    TWeakObjectPtr<ALastStandLegacyGameState> CachedGS;

    ALastStandLegacyGameState* GetCachedGameState();
    FText CachedInteractKey;
    bool IsSoloQuickRevive(const ALastStandLegacyGameState* GS) const;

    bool bLooseChangeClaimed = false;
};