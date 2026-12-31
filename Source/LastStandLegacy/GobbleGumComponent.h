#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GobbleGumTypes.h"
#include "GobbleGumComponent.generated.h"

class UGobbleGumData;
class ACharacter;
class UGobbleGumAction;
class UAnimMontage;
class USoundBase;
class UGobbleGumAction_HappyHour;
class UGobbleGumAction_BloodTax;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnCurrentGumChanged, const UGobbleGumData*, NewGum);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnUsesRemainingChanged, uint8, UsesLeft);

UCLASS(ClassGroup = (Custom), meta = (BlueprintSpawnableComponent))
class LASTSTANDLEGACY_API UGobbleGumComponent : public UActorComponent
{
    GENERATED_BODY()

public:
    UGobbleGumComponent();

    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

    // --- Events (UI Bindings) ---
    UPROPERTY(BlueprintAssignable, Category = "GobbleGum|Events")
    FOnCurrentGumChanged OnCurrentGumChanged;

    UPROPERTY(BlueprintAssignable, Category = "GobbleGum|Events")
    FOnUsesRemainingChanged OnUsesRemainingChanged;

    // --- Core Gameplay & Activation ---
    UFUNCTION(BlueprintCallable, Category = "GobbleGum")
    void TryActivateCurrentGum();

    UFUNCTION(BlueprintAuthorityOnly, Category = "GobbleGum")
    void Server_SetCurrentGum(UGobbleGumData* NewGum);

    UFUNCTION(BlueprintAuthorityOnly, Category = "GobbleGum")
    void Server_ClearCurrentGum();

    UFUNCTION(BlueprintAuthorityOnly, Category = "GobbleGum")
    void Server_StartEatingGum(UGobbleGumData* GumToEat);

    UFUNCTION(BlueprintAuthorityOnly, Category = "GobbleGum")
    void Server_CancelEatingGum();

    void Server_OnNewRoundStarted();
    void Server_OnActionEffectEnded(UGobbleGumAction* FinishedAction);

    UGobbleGumData* RollNextGumFromPack();
    void IncrementPurchasesThisRound();
    void ConsumeEventTriggeredGum();

    // --- Happy Hour Integration ---
    void SetActiveHappyHourAction(UGobbleGumAction_HappyHour* NewAction);
    void ClearActiveHappyHourAction(UGobbleGumAction_HappyHour* ActionToClear);
    bool TryTriggerHappyHourBonusPerk(FName PurchasedPerkID);

    // --- State Getters ---
    UFUNCTION(BlueprintPure, Category = "GobbleGum")
    UGobbleGumData* GetCurrentGum() const { return CurrentActiveGum; }

    UFUNCTION(BlueprintPure, Category = "GobbleGum")
    uint8 GetRemainingUses() const { return RemainingUses; }

    UFUNCTION(BlueprintPure, Category = "GobbleGum")
    bool IsEatingGum() const { return bIsEatingGum; }

    uint8 GetPurchasesThisRound() const { return PurchasesThisRound; }
    float GetPointsMultiplier() const { return PointsMultiplier; }

    bool ShouldPreservePerksOnDown() const { return PreservePerksCount > 0; }
    bool ShouldAutoUpgradeWallBuy() const { return AutoUpgradeWallBuyCount > 0; }
    bool ShouldAutoUpgradeBoxWeapon() const { return AutoUpgradeBoxWeaponCount > 0; }
    bool IsMeleeInstaKillActive() const { return MeleeInstaKillCount > 0; }
    bool IsOverclockedCircuitActive() const { return bIsOverclockedCircuitActive; }
    bool HasDeadEye() const { return DeadEyeCount > 0; }
    bool IsStockOptionActive() const { return StockOptionCount > 0; }
    bool IsWealthSharinActive() const { return WealthSharinCount > 0; }
    bool IsMoneyShieldActive() const { return MoneyShieldCount > 0; }

    // --- Server-Authoritative Modifiers ---
    void ModifyPreservePerksCount(int32 Delta);
    void ModifyAutoUpgradeWallBuyCount(int32 Delta);
    void ModifyAutoUpgradeBoxWeaponCount(int32 Delta);
    void ModifyMeleeInstaKillCount(int32 Delta);
    void SetPointsMultiplier(float NewMultiplier);
    void ModifyPointsMultiplier(float Factor);
    void SetOverclockedCircuit(bool IsActive);
    void ModifyDeadEyeCount(int32 Delta);
    void ModifyStockOption(int32 Delta);
    void ModifyWealthSharin(int32 Delta);
    void ModifyMoneyShield(int32 Delta);

protected:
    UFUNCTION(Server, Reliable)
    void Server_ActivateCurrentGum();

    UFUNCTION()
    void OnRep_CurrentActiveGum();

    UFUNCTION()
    void OnRep_RemainingUses();

    UFUNCTION()
    void OnRep_IsEatingGum();

    void Server_FinishEatingGum();

    // --- Loadout & Runtime Arrays (16-byte aligned) ---
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "GobbleGum|Loadout")
    TArray<TObjectPtr<UGobbleGumData>> EquippedGums;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UGobbleGumData>> RemainingDeck;

    // --- Objects, Assets & Timers (8-byte aligned) ---
    UPROPERTY(ReplicatedUsing = OnRep_CurrentActiveGum, BlueprintReadOnly, Category = "GobbleGum|State")
    TObjectPtr<UGobbleGumData> CurrentActiveGum = nullptr;

    UPROPERTY(Transient)
    TObjectPtr<UGobbleGumAction> ActiveActionInstance = nullptr;

    UPROPERTY(Transient)
    TObjectPtr<UGobbleGumData> PendingGumToEat = nullptr;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "GobbleGum|Animation")
    TObjectPtr<UAnimMontage> EatGumMontage = nullptr;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "GobbleGum|Animation")
    TObjectPtr<USoundBase> EatGumSound = nullptr;

    FTimerHandle TimerHandle_EatGum;

    // --- Floats (4-byte aligned) ---
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "GobbleGum|Animation", meta = (ClampMin = "0.1"))
    float EatDuration = 1.2f;

    float LastClientRequestTime = -1.0f;
    float LastServerActivationTime = -1.0f;
    static constexpr float ActivationCooldown = 0.4f;

    // --- Compact Replicated Counters & Flags (1-byte aligned) ---
    UPROPERTY(ReplicatedUsing = OnRep_RemainingUses, BlueprintReadOnly, Category = "GobbleGum|State")
    uint8 RemainingUses = 0;

    UPROPERTY(Replicated, BlueprintReadOnly, Category = "GobbleGum|State")
    uint8 PurchasesThisRound = 0;

    UPROPERTY(Replicated)
    uint8 DeadEyeCount = 0;

    UPROPERTY(Replicated)
    uint8 StockOptionCount = 0;

    UPROPERTY(ReplicatedUsing = OnRep_IsEatingGum, BlueprintReadOnly, Category = "GobbleGum|State")
    bool bIsEatingGum = false;

    UPROPERTY(Replicated, BlueprintReadOnly, Category = "GobbleGum|State")
    bool bIsOverclockedCircuitActive = false;

private:
    TWeakObjectPtr<UGobbleGumAction_HappyHour> ActiveHappyHourAction;
    TWeakObjectPtr<UGobbleGumAction_BloodTax> ActiveBloodTaxAction;

    float PointsMultiplier = 1.0f;

    uint8 PreservePerksCount = 0;
    uint8 AutoUpgradeWallBuyCount = 0;
    uint8 AutoUpgradeBoxWeaponCount = 0;
    uint8 MeleeInstaKillCount = 0;
    uint8 WealthSharinCount = 0;
    uint8 MoneyShieldCount = 0;
};