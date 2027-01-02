#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "HealthComponent.generated.h"

class AHama;
class UHamaComponent;

DECLARE_MULTICAST_DELEGATE_OneParam(FOnDownStateChangedSignature, bool /*bIsDowned*/);
DECLARE_MULTICAST_DELEGATE_TwoParams(FOnReviveStateChangedSignature, bool /*bIsBeingRevived*/, bool /*bIsRevivingOthers*/);
DECLARE_MULTICAST_DELEGATE(FOnDeathSignature);
DECLARE_DELEGATE_RetVal(bool, FOnPrePlayerDowned);

UCLASS(ClassGroup = (Custom), meta = (BlueprintSpawnableComponent))
class UHealthComponent : public UActorComponent
{
    GENERATED_BODY()

public:
    UHealthComponent();

    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    FOnDownStateChangedSignature OnDownStateChanged;
    FOnReviveStateChangedSignature OnReviveStateChanged;
    FOnDeathSignature OnDeath;
    FOnPrePlayerDowned OnPrePlayerDowned;

    bool ApplyDamage(float Amount, AActor* DamageCauser);
    void UpgradeHealth(float Amount);
    void DownPlayer();
    void Revive();
    void HandlePlayerDeath();
    void SetMaxHealth(float NewMaxHealth, bool bUpdateCurrentHealth = false);

    void SetBeingRevived(bool bState, AHama* InReviver = nullptr, float InFullReviveDuration = 0.0f, bool bForceResetProgress = false);

    void GrantNoDamage(float Duration);
    void RestoreFullHealth();

    // --- Getters ---
    UFUNCTION(BlueprintPure, Category = "Health")
    bool IsDowned() const { return bIsDowned; }

    UFUNCTION(BlueprintPure, Category = "Health")
    bool IsBeingRevived() const { return bIsBeingRevived; }

    UFUNCTION(BlueprintPure, Category = "Health")
    float GetBleedOutPercent() const;

    UFUNCTION(BlueprintPure, Category = "Health")
    float GetActiveRevivePercent() const;

    AHama* GetCurrentReviver() const { return CurrentReviver.Get(); }

    void SetBleedoutMultiplier(float NewMultiplier);

    float GetEffectiveDeathTime() const { return DeathTime * BleedoutMultiplier; }

    UPROPERTY(ReplicatedUsing = OnRep_CurrentHealth)
    float CurrentHealth = 100.0f;

    UPROPERTY(Replicated)
    float MaxHealth = 100.0f;

    UPROPERTY(ReplicatedUsing = OnRep_IsDowned)
    bool bIsDowned = false;

    UPROPERTY(ReplicatedUsing = OnRep_IsBeingRevived)
    bool bIsBeingRevived = false;

    UPROPERTY(Replicated)
    float BleedOutEndTime = 0.0f;

    UPROPERTY(Replicated)
    float PausedBleedOutRemaining = 0.0f;
    UPROPERTY(ReplicatedUsing = OnRep_IsBeingRevived)
    float SavedReviveProgress = 0.0f;

    UPROPERTY(ReplicatedUsing = OnRep_IsBeingRevived)
    float ReviveStateChangeTime = 0.0f;

    UPROPERTY(ReplicatedUsing = OnRep_IsBeingRevived)
    float ActiveReviveRate = 0.0f;

    UPROPERTY(EditDefaultsOnly, Category = "Health|Config")
    float DeathTime = 45.0f; 

    UPROPERTY(EditDefaultsOnly, Category = "Health|Config")
    float SoloReviveTime = 10.0f;

    UPROPERTY(EditDefaultsOnly, Category = "Health|Config")
    float HealthTickGenerate = 0.2f;

    UPROPERTY(EditDefaultsOnly, Category = "Health|Config")
    float HealthGenerateDelay = 4.0f;

    UPROPERTY(EditDefaultsOnly, Category = "Health|Config")
    float ReviveDecayTime = 4.0f;

protected:
    UFUNCTION()
    void OnRep_CurrentHealth(float OldHealth);

    UFUNCTION()
    void OnRep_IsDowned();

    UFUNCTION()
    void OnRep_IsBeingRevived();

    void RegenerateHealth();
    double GetServerTime() const;

protected:
    UPROPERTY(EditDefaultsOnly, Category = "Health", meta = (ClampMin = "0.01", ClampMax = "1.0"))
    float HealPercentPerTick = 0.05f;

private:
    UPROPERTY()
    TObjectPtr<AHama> OwnerCharacter = nullptr;

    UPROPERTY()
    TObjectPtr<UHamaComponent> OwnerComponent = nullptr;

    TWeakObjectPtr<AHama> CurrentReviver = nullptr;

    FTimerHandle RegenerateHealthTimer;
    FTimerHandle DownTimerHandle;
    FTimerHandle QuickReviveTimerHandle;

protected:

    UPROPERTY(Replicated, BlueprintReadOnly, Category = "Health|Downed")
    float BleedoutMultiplier = 1.0f;

    UFUNCTION(BlueprintCallable)
    float GetCurrentHealth() const { return CurrentHealth; }

    float NoDamageEndTime = 0.0f;

public:
    void RestoreHealthFromRewind(float TargetHealth);

    bool IsInvulnerable() const;

    void SetCurrentHealthInternal(float NewHealth, bool bStopRegenIfFull = true);
};