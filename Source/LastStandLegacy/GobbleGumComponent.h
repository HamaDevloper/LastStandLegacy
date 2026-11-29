#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Net/Core/PushModel/PushModel.h"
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
public:
    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

    void Server_OnNewRoundStarted();
    void Server_OnActionEffectEnded(UGobbleGumAction* FinishedAction);

    UFUNCTION(BlueprintCallable, Category = "GobbleGum")
    void TryActivateCurrentGum();

    UFUNCTION(BlueprintAuthorityOnly, Category = "GobbleGum")
    void Server_SetCurrentGum(UGobbleGumData* NewGum);

    UFUNCTION(BlueprintAuthorityOnly, Category = "GobbleGum")
    void Server_ClearCurrentGum();

    UFUNCTION(BlueprintPure, Category = "GobbleGum")
    UGobbleGumData* GetCurrentGum() const { return CurrentActiveGum; }

    UFUNCTION(BlueprintPure, Category = "GobbleGum")
    uint8 GetRemainingUses() const { return RemainingUses; }

    UGobbleGumData* RollNextGumFromPack();

    void IncrementPurchasesThisRound();
    uint8 GetPurchasesThisRound() const { return PurchasesThisRound; }

protected:
    UFUNCTION(Server, Reliable)
    void Server_ActivateCurrentGum();

    UFUNCTION()
    void OnRep_CurrentActiveGum();

    UFUNCTION()
    void OnRep_RemainingUses();

protected:
    UPROPERTY(ReplicatedUsing = OnRep_CurrentActiveGum, BlueprintReadOnly, Category = "GobbleGum|State")
    TObjectPtr<UGobbleGumData> CurrentActiveGum = nullptr;

    UPROPERTY(ReplicatedUsing = OnRep_RemainingUses, BlueprintReadOnly, Category = "GobbleGum|State")
    uint8 RemainingUses = 0;

    UPROPERTY(Replicated, BlueprintReadOnly, Category = "GobbleGum|State")
    uint8 PurchasesThisRound = 0;

    UPROPERTY(Replicated, BlueprintReadOnly, Category = "GobbleGum|State")
    bool bIsOverclockedCircuitActive = false;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "GobbleGum|Loadout")
    TArray<TObjectPtr<UGobbleGumData>> EquippedGums;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UGobbleGumData>> RemainingDeck;

    float LastClientRequestTime = -1.0f;
    float LastServerActivationTime = -1.0f;
    const float ActivationCooldown = 0.4f;

    UPROPERTY(Replicated, BlueprintReadOnly, Category = "GobbleGum|State")
    bool bHasBoughtThisRound = false;

    UPROPERTY(Transient)
    TObjectPtr<UGobbleGumAction> ActiveActionInstance = nullptr;

public:
    UPROPERTY(BlueprintAssignable, Category = "GobbleGum|Events")
    FOnCurrentGumChanged OnCurrentGumChanged;

    UPROPERTY(BlueprintAssignable, Category = "GobbleGum|Events")
    FOnUsesRemainingChanged OnUsesRemainingChanged;

    bool ShouldPreservePerksOnDown() const { return PreservePerksCount > 0; }

    void ModifyPreservePerksCount(int32 Delta);

    // لە بەشی public:
    UFUNCTION(BlueprintAuthorityOnly, Category = "GobbleGum")
    void Server_StartEatingGum(UGobbleGumData* GumToEat);

    UFUNCTION(BlueprintAuthorityOnly, Category = "GobbleGum")
    void Server_CancelEatingGum();

    UFUNCTION(BlueprintPure, Category = "GobbleGum")
    bool IsEatingGum() const { return bIsEatingGum; }

    // لە بەشی protected:
    void Server_FinishEatingGum();

    UFUNCTION()
    void OnRep_IsEatingGum();

    UPROPERTY(ReplicatedUsing = OnRep_IsEatingGum, BlueprintReadOnly, Category = "GobbleGum|State")
    bool bIsEatingGum = false;

    // ئەنیمەیشنی خواردنی گۆبڵگەم (ئەگەر بەتاڵیش بێت، سیستەمەکە بەپێی EatDuration هەر کار دەکات)
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "GobbleGum|Animation")
    TObjectPtr<UAnimMontage> EatGumMontage = nullptr;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "GobbleGum|Animation")
    TObjectPtr<USoundBase> EatGumSound = nullptr;

    // ماوەی خواردنی گەمەکە بە چرکە (دەبێت لەگەڵ درێژیی ئەنیمەیشنەکەدا بگونجێت)
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "GobbleGum|Animation", meta = (ClampMin = "0.1"))
    float EatDuration = 1.2f;

    UPROPERTY(Transient)
    TObjectPtr<UGobbleGumData> PendingGumToEat = nullptr;

    FTimerHandle TimerHandle_EatGum;


public:
    bool ShouldAutoUpgradeWallBuy() const { return AutoUpgradeWallBuyCount > 0; }
    void ModifyAutoUpgradeWallBuyCount(int32 Delta);
    bool ShouldAutoUpgradeBoxWeapon() const { return AutoUpgradeBoxWeaponCount > 0; }
    void ModifyAutoUpgradeBoxWeaponCount(int32 Delta);
   
    void ConsumeEventTriggeredGum();

    bool IsMeleeInstaKillActive() const { return MeleeInstaKillCount > 0; }
    void ModifyMeleeInstaKillCount(int32 Delta);

    void SetActiveHappyHourAction(UGobbleGumAction_HappyHour* NewAction);
    void ClearActiveHappyHourAction(UGobbleGumAction_HappyHour* ActionToClear);
    bool TryTriggerHappyHourBonusPerk(FName PurchasedPerkID);

    float GetPointsMultiplier() const { return PointsMultiplier; }
    void SetPointsMultiplier(float NewMultiplier) { PointsMultiplier = FMath::Max(0.1f, NewMultiplier); }

    void ModifyPointsMultiplier(float Factor);

    bool IsOverclockedCircuitActive() const { return bIsOverclockedCircuitActive; }
    void SetOverclockedCircuit(bool IsActive);

    void ModifyDeadEyeCount(int32 Delta);
    bool ShouldActiveDeadEye() const { return DeadEyeCount > 0; }

    void ModifyStockOption(int32 Delta);
    bool IsStockOptionActive() const { return StockOptionCount > 0; }

    void ModifyWealthSharin(int32 Delta);
    bool IsWealthSharinActive() const { return WealthSharinCount > 0; }

private:
    TWeakObjectPtr<UGobbleGumAction_HappyHour> ActiveHappyHourAction;
    TWeakObjectPtr<UGobbleGumAction_BloodTax> ActiveBloodTaxAction;
    uint8 PreservePerksCount = 0;
    uint8 AutoUpgradeWallBuyCount = 0;
    uint8 AutoUpgradeBoxWeaponCount = 0;
    uint8 MeleeInstaKillCount = 0;
    uint8 WealthSharinCount = 0;
   
    float PointsMultiplier = 1.0f;
    
public:
    UPROPERTY(Replicated)
    uint8 DeadEyeCount = 0;

    UPROPERTY(Replicated)
    uint8 StockOptionCount = 0;

    bool HasDeadEye() const { return DeadEyeCount > 0; }
   
};