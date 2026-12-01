#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameState.h"
#include "LastStandLegacyTypes.h"
#include "LastStandLegacyGameState.generated.h"

DECLARE_MULTICAST_DELEGATE_OneParam(FOnRoundChanged, int32);
DECLARE_MULTICAST_DELEGATE_OneParam(FOnPowerUpAnnounced, EPowerUpType);
DECLARE_MULTICAST_DELEGATE_OneParam(FOnPowerStateChangedDelegate, bool);

class UTaskComponent;

UCLASS()
class LASTSTANDLEGACY_API ALastStandLegacyGameState : public AGameState
{
    GENERATED_BODY()

public:
    ALastStandLegacyGameState();

    FOnRoundChanged OnRoundChangedDelegate;
    FOnPowerUpAnnounced OnPowerUpAnnouncedDelegate;
    FOnPowerStateChangedDelegate OnPowerStateChangedDelegate;

    UFUNCTION(NetMulticast, Reliable)
    void Multicast_AnnouncePowerUp(EPowerUpType PowerUpType);

protected:
    virtual void BeginPlay() override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

public:
    void SetCurrentRound(int32 NewRound);
    int32 GetCurrentRound() const { return CurrentRound; }

protected:
    UPROPERTY(ReplicatedUsing = OnRep_CurrentRound, BlueprintReadOnly, Category = "Zombie|Round")
    int32 CurrentRound = 1;

    UFUNCTION()
    void OnRep_CurrentRound();

public:
    UPROPERTY(ReplicatedUsing = OnRep_GlobalBulletStorm, BlueprintReadOnly, Category = "Abilities")
    bool bIsGlobalBulletStormActive = false;

    UPROPERTY(ReplicatedUsing = OnRep_DoublePoints, BlueprintReadOnly, Category = "Abilities")
    bool bIsDoublePointsActive = false;

    UPROPERTY(ReplicatedUsing = OnRep_InstaKill, BlueprintReadOnly, Category = "Abilities")
    bool bHasInstaKill = false;

    UPROPERTY(ReplicatedUsing = OnRep_PowerOn, BlueprintReadOnly, Category = "GameState|Power")
    bool bIsPowerOn = false;

    UPROPERTY(Replicated, BlueprintReadOnly, Category = "GameState|Match")
    bool bIsSoloMatch = false;

    int32 ActivePowerVacuumCount = 0;

    void SetPowerState(bool bState);
    bool IsPowerOn() const { return bIsPowerOn; }

    bool GetInstaKill() const { return bHasInstaKill; }

    void StartGlobalBulletStorm(float Duration);
    void StartDoublePoints(float Duration);
    void StartinstaKill(float Duration);

    UPROPERTY()
    TArray<APawn*> ValidTargets;

    void RegisterTarget(APawn* NewTarget);
    void UnregisterTarget(APawn* TargetToRemove);

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components")
    TObjectPtr<UTaskComponent> TaskComponent;

    UFUNCTION(BlueprintPure, Category = "Task System")
    UTaskComponent* GetTaskComponent() const { return TaskComponent; }

protected:
    void EndDoublePoints();
    void EndGlobalBulletStorm();
    void EndInstaKill();


    UFUNCTION()
    void OnRep_PowerOn();

    UFUNCTION()
    void OnRep_GlobalBulletStorm();

    UFUNCTION()
    void OnRep_DoublePoints();

    UFUNCTION()
    void OnRep_InstaKill();

private:
    FTimerHandle BulletStormTimer;
    FTimerHandle DoublePointTimer;
    FTimerHandle InstaKillTimer;
    FTimerHandle AdrenalineTimerHandle;
};