#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "DamageableInterface.h"
#include "Navigation/PathFollowingComponent.h"
#include "Zombie.generated.h"

class AAIController;
class ALastStandLegacyGameState;
class UZombieDirectorSubsystem;
class UAnimMontage;
class USkeletalMesh;

DECLARE_DELEGATE_TwoParams(FOnZombieDeathSignature, AZombie*, AController*);

UENUM(BlueprintType)
enum class EZombiePoolState : uint8
{
    Pooled UMETA(DisplayName = "In Pool (Inactive)"),
    Alive  UMETA(DisplayName = "Alive (Active)"),
    Dead   UMETA(DisplayName = "Dead (Death Animation)")
};

UCLASS()
class LASTSTANDLEGACY_API AZombie : public ACharacter, public IDamageableInterface
{
    GENERATED_BODY()

public:
    AZombie();

    virtual void PossessedBy(AController* NewController) override;
    virtual float TakeDamage(float DamageAmount, struct FDamageEvent const& DamageEvent, class AController* EventInstigator, AActor* DamageCauser) override;

    void SetStatsForRound(int32 CurrentRound);

    UPROPERTY(BlueprintReadOnly)
    TObjectPtr<AActor> CurrentTarget;

    UPROPERTY(Transient)
    FVector LastTargetLocation = FVector::ZeroVector;

    UFUNCTION(BlueprintCallable, Category = "Zombie|Combat")
    void ExecuteMeleeHit();

    void TryAttack();

    FOnZombieDeathSignature OnZombieDeath;

    void InitializeForPool();
    void ActivateFromPool(const FVector& SpawnLocation, const FRotator& SpawnRotation, int32 CurrentRound);
    void ReturnToPool();

    FORCEINLINE bool IsPoolAvailable() const { return PoolState == EZombiePoolState::Pooled; }
    FORCEINLINE bool IsDead() const { return bIsDead; }
    FORCEINLINE bool IsAttacking() const { return bIsAttacking; }
    FORCEINLINE float GetAttackPlayRate() const { return CurrentAttackPlayRate; }

    UPROPERTY(Transient)
    TObjectPtr<AAIController> CachedAIController = nullptr;

    float NextTargetSearchTime = 0.0f;
    float NextForceRepathTime = 0.f;
    float NextRepathAllowedTime = 0.f;

    void ApplyServerLOD(uint8 Tier);
    void Die(AController* KillerController);
    void FreezeDeathPose();

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Zombie|Combat")
    float AttackTriggerDistance = 110.f; // مەودای دەستپێکردنی مۆنتاژ (کورتتر لە AttackDistance)

    float AttackTriggerDistanceSq = 12100.f;

    float LastSpawnOrRelocateTime = 0.f;
    float NextRecycleCheckTime = 0.f;

    void RelocateTo(const FVector& NewLocation, const FRotator& NewRotation);

protected:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
    virtual void OnRep_ReplicatedMovement() override;

    UFUNCTION()
    void OnRep_PoolState();

    UFUNCTION()
    void OnRep_SelectedIndex();

    UFUNCTION()
    void OnRep_AttackPlayCount();

    UFUNCTION()
    void OnRep_AttackPlayRate();

    void ApplySelectedMesh();
    void ApplyStateVisualsAndPhysics(EZombiePoolState NewState);
    void FinalizePoolActivationVisuals();
    void EnsureCachedMeshDefaults();
    void SetAIControllerTickEnabled(bool bEnabled);

    UFUNCTION()
    void OnAttackMontageEnded(UAnimMontage* Montage, bool bInterrupted);

    virtual bool CanReceiveWeaponDamage() const override { return !bIsDead; }

protected:
    UPROPERTY(ReplicatedUsing = OnRep_PoolState)
    EZombiePoolState PoolState = EZombiePoolState::Alive;

    UPROPERTY(BlueprintReadOnly, Category = "Zombie|State")
    bool bIsDead = false;

    uint8 ServerLODTier = 255;

    // --- ڕێپلیکەیشنی شەڕ و هێرش ---
    UPROPERTY(ReplicatedUsing = OnRep_AttackPlayCount)
    uint8 AttackPlayCount = 0;

    UPROPERTY(Replicated)
    uint8 SelectedAttackMontageIndex = 0;

    // خێرایی لێدان بە ١ بایت بۆ نێتۆرک (PlayRate * 100)
    UPROPERTY(ReplicatedUsing = OnRep_AttackPlayRate)
    uint8 RepAttackPlayRateByte = 100;

    float CurrentAttackPlayRate = 1.0f;
    float CurrentAttackCooldown = 2.0f;
    float NextAllowedAttackTime = 0.f;

    // --- ڕێکخستنی کات و خێرایی هێرش بەپێی ڕاوەند ---
    UPROPERTY(EditDefaultsOnly, Category = "Zombie|Combat")
    TArray<TObjectPtr<UAnimMontage>> AttackMontages;

    UPROPERTY(EditDefaultsOnly, Category = "Zombie|Combat")
    TArray<TObjectPtr<UAnimMontage>> DeathMontages;

    UPROPERTY(Replicated)
    uint8 SelectedDeathMontageIndex = 255;

    UPROPERTY(EditDefaultsOnly, Category = "Zombie|Combat")
    float Round1AttackCooldown = 2.2f;

    UPROPERTY(EditDefaultsOnly, Category = "Zombie|Combat")
    float HighRoundAttackCooldown = 0.9f;

    UPROPERTY(EditDefaultsOnly, Category = "Zombie|Combat")
    float Round1AttackPlayRate = 0.75f;

    UPROPERTY(EditDefaultsOnly, Category = "Zombie|Combat")
    float HighRoundAttackPlayRate = 1.1f;

    // تەنیا وەک مەرجەع یان Default ئەگەر لە ڕاوەند نەخوێندرایەوە
    UPROPERTY(EditDefaultsOnly, Category = "Zombie|Combat")
    float AttackCooldown = 1.2f;

    // --- زانیارییە سەرەکییەکان (Stats) ---
    UPROPERTY(EditDefaultsOnly, Category = "Zombie|Stats")
    float BaseHealth = 100.f;

    UPROPERTY(Replicated, BlueprintReadOnly, Category = "Zombie|Stats")
    float MaxHealth;

    UPROPERTY(BlueprintReadOnly, Category = "Zombie|Stats")
    float Health;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Zombie|Stats")
    float MaxHealthZombieReach = 60000.f;

    UPROPERTY(EditDefaultsOnly, Category = "Zombie|Stats")
    float AttackDamage = 50.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Zombie|Stats")
    float MinWalkSpeed = 200.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Zombie|Stats")
    float MaxBaseWalkSpeed = 500.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Zombie|Stats")
    float AbsoluteMaxSpeed = 650.f;

public:

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Zombie|Visuals")
    TArray<TSoftObjectPtr<USkeletalMesh>> MeshToSelect;

    UPROPERTY(EditDefaultsOnly, Category = "Zombie|Stats")
    float AttackDistance = 150.f;

    float AttackDistanceSq;

    float BlockedSinceTime = -1.f;

private:
    UPROPERTY()
    TObjectPtr<ALastStandLegacyGameState> CachedGS = nullptr;

    UPROPERTY()
    TObjectPtr<UCharacterMovementComponent> CachedMovement = nullptr;

    UPROPERTY()
    TObjectPtr<UZombieDirectorSubsystem> CachedDirector = nullptr;

    bool bRegisteredWithDirector = false;

    FVector CachedMeshRelativeLocation = FVector::ZeroVector;
    FRotator CachedMeshRelativeRotation = FRotator::ZeroRotator;
    FName CachedMeshCollisionProfile = NAME_None;
    TEnumAsByte<ECollisionChannel> CachedMeshObjectType = ECC_Pawn;
    FCollisionResponseContainer CachedMeshCollisionResponses;
    ECollisionEnabled::Type CachedMeshCollisionEnabled = ECollisionEnabled::QueryOnly;
    ECollisionEnabled::Type CachedCapsuleCollisionEnabled = ECollisionEnabled::QueryAndPhysics;

    bool bHasCachedMeshDefaults = false;

    FTimerHandle TimerHandle_ReturnToPool;
    FTimerHandle TimerHandle_RevealMesh;
    FTimerHandle TimerHandle_Dormant;
    FTimerHandle TimerHandle_FreezeDeathPose;

    void GoDormant();

public:
    UPROPERTY(ReplicatedUsing = OnRep_SelectedIndex, BlueprintReadOnly, Category = "Zombie|Stats")
    uint8 MeshIndexSelected = 255;

    bool bIsAttacking = false;

    // پشکنینی ئەوەی ئایا زۆمبییەکە بە کارەبا سڕ بووە؟
    FORCEINLINE bool IsStunned(float CurrentTime) const { return CurrentTime < StunEndTime; }

    // لێدانی کارەبای Electric Cherry لەسەر سێرڤەر
    void ApplyElectricStun();
    void ApplyStun(float Duration);

protected:
    float StunEndTime = 0.f;

    TWeakObjectPtr<UAnimMontage> ActiveAttackMontage;

    // ئەگەر مۆنتێجی تایبەتت هەیە بۆ لەرزینی کارەبا لە بلۆپرینت دایبنێ
    UPROPERTY(EditDefaultsOnly, Category = "Zombie|Combat")
    TObjectPtr<UAnimMontage> ElectrocuteMontage;

    UPROPERTY(ReplicatedUsing = OnRep_StunCount)
    uint8 StunPlayCount = 0;

    UFUNCTION()
    void OnRep_StunCount();
};