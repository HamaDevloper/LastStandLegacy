#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "InteractInterface.h"
#include "HamaPlayerController.h"
#include "PackAPunchMachine.generated.h"

class ABaseWeapon;
class AHama;
class UBoxComponent;

UENUM(BlueprintType)
enum class EPaPState : uint8
{
    Idle,
    Upgrading,
    ReadyForPickup
};

UCLASS(Abstract)
class LASTSTANDLEGACY_API APackAPunchMachine : public AActor, public IInteractInterface
{
    GENERATED_BODY()

public:
    APackAPunchMachine();

    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    // --- IInteractInterface ---
    virtual bool CanInteract(AHama* InteractingPlayer) override;
    virtual void Interact(AHama* Player) override;
    virtual FText GetInteractMessage(AHama* InteractingPlayer) override;
    virtual bool Client_PreInteract(AHama* Player) override;
    virtual bool ShouldCancelReloadOnInteract() const override { return true; }

    void ExecuteServerInteraction(AHama* InteractingPlayer);

protected:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    int32 GetCurrentPrice(const AHama* Player = nullptr) const;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components")
    TObjectPtr<UStaticMeshComponent> MachineMesh;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components")
    TObjectPtr<USceneComponent> WeaponDisplaySocket;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Audio")
    TObjectPtr<USoundBase> RejectSound;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components")
    TObjectPtr<UBoxComponent> InteractionVolume;

    // --- Replicated State ---
    UPROPERTY(ReplicatedUsing = OnRep_PapMachineState)
    EPaPState MachineState = EPaPState::Idle;

    UPROPERTY(ReplicatedUsing = OnRep_UpgradedWeaponClass)
    TSubclassOf<ABaseWeapon> UpgradedWeaponClass;
    
    UPROPERTY(ReplicatedUsing = OnRep_RawWeaponClass)
    TSubclassOf<ABaseWeapon> RawWeaponClass;

    UPROPERTY(Replicated)
    TObjectPtr<AHama> CurrentOwnerPlayer;

    // --- Visual Weapon Display Mesh (Local/Server Visual) ---
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components")
    TObjectPtr<USkeletalMeshComponent> DisplayWeaponMesh;

    // --- Settings ---
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Pack-A-Punch|Settings")
    float UpgradeDuration = 5.0f;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Pack-A-Punch|Settings")
    float PickupExpirationTime = 15.0f;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Pack-A-Punch|Settings")
    int32 UpgradeCost = 5000;

    // --- Server Logic ---
    void StartUpgradeProcess(AHama* InteractingPlayer);
    void CompleteUpgradeProcess();
    void PickupUpgradedWeapon(AHama* InteractingPlayer);
    void HandlePickupExpired();
    void ResetMachineState();

    UFUNCTION()
    void OnRep_PapMachineState();

    UFUNCTION()
    void OnRep_UpgradedWeaponClass();

    UFUNCTION()
    void OnRep_RawWeaponClass();

    void UpdateVisuals();

    UFUNCTION(BlueprintImplementableEvent, Category = "PackAPunch | Visuals")
    void BP_OnPAPStateChanged(EPaPState NewState);

private:
    FTimerHandle UpgradeTimerHandle;
    FTimerHandle ExpirationTimerHandle;

    FText CachedInteractMessage;
    EPaPState CachedMachineState = EPaPState::Idle;
    bool bCachedCanUpgradeWeapon = false;
    bool bCachedIsOwner = false;
    int32 CachedCost = -1;
    EInputDeviceBrand CachedInputBrand = EInputDeviceBrand::KeyboardMouse;
    bool bHasCachedMessage = false;

    TWeakObjectPtr<AHamaPlayerController> CachedPC;
};