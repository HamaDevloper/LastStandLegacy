#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "DamageableInterface.h"
#include "Barrel.generated.h"

class UStaticMeshComponent;
class UDamageType;
class UNiagaraSystem;
class UNiagaraComponent;
class USoundBase;
class UAudioComponent;
class AHamaPlayerController;

UENUM(BlueprintType)
enum class EBarrelState : uint8
{
    Idle,
    Burning,
    Exploded
};

UCLASS()
class LASTSTANDLEGACY_API ABarrel : public AActor, public IDamageableInterface
{
    GENERATED_BODY()

public:
    ABarrel();

    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

    virtual float TakeDamage(float DamageAmount, struct FDamageEvent const& DamageEvent,
        class AController* EventInstigator, AActor* DamageCauser) override;

    virtual bool CanReceiveWeaponDamage() const override { return BarrelState != EBarrelState::Exploded; }

protected:
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Barrel|Setting")
    TObjectPtr<UStaticMeshComponent> BarrelMesh;

    // چەند گوللە پێویستە بۆ تەقینەوەی یەکسەر
    UPROPERTY(EditDefaultsOnly, Category = "Barrel|Setting", meta = (ClampMin = "1"))
    int32 HitsToExplode = 2;

    // دوای گوللەی یەکەم، چەند چرکە دەسووتێت پێش ئەوەی بتەقێتەوە
    UPROPERTY(EditDefaultsOnly, Category = "Barrel|Setting", meta = (ClampMin = "0.1"))
    float BurnTime = 5.f;

    // کاتی چاوەڕوانی بۆ تەقینەوەی زنجیرەیی کاتێک بەرمیلێکی تر دەیتەقێنێتەوە
    UPROPERTY(EditDefaultsOnly, Category = "Barrel|Setting", meta = (ClampMin = "0.0"))
    float ChainReactionDelay = 0.2f;

    UPROPERTY(EditDefaultsOnly, Category = "Barrel|Setting", meta = (ClampMin = "0"))
    float DamageRadius = 400.f;

    UPROPERTY(EditDefaultsOnly, Category = "Barrel|Setting", meta = (ClampMin = "0"))
    float BaseDamage = 50.f;

    // کەمترین ڕێژەی Damage لە قەراغی تەقینەوەکەدا (0.2 = %20 ی BaseDamage)
    UPROPERTY(EditDefaultsOnly, Category = "Barrel|Setting", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float MinDamageFactor = 0.2f;

    UPROPERTY(EditDefaultsOnly, Category = "Barrel|Setting")
    TSubclassOf<UDamageType> ExplosionDamageType;

    UPROPERTY(EditDefaultsOnly, Category = "Barrel|Setting")
    TArray<TSubclassOf<UDamageType>> InstantExplodeDamageTypes;

    UPROPERTY(EditDefaultsOnly, Category = "Barrel|Points", meta = (ClampMin = "0"))
    int32 PointsPerZombieHit = 10;

    // --- VFX & Audio ---
    UPROPERTY(EditDefaultsOnly, Category = "Barrel|Effects")
    TObjectPtr<UNiagaraSystem> BurnVFX;

    UPROPERTY(EditDefaultsOnly, Category = "Barrel|Effects")
    TObjectPtr<USoundBase> BurnSound;

    UPROPERTY(EditDefaultsOnly, Category = "Barrel|Effects")
    TObjectPtr<UNiagaraSystem> ExplosionVFX;

    UPROPERTY(EditDefaultsOnly, Category = "Barrel|Effects")
    TObjectPtr<USoundBase> ExplosionSound;

    // بۆ هەر کارێکی زیادە لە Blueprint (وەک Camera Shake یان Decal)
    UFUNCTION(BlueprintImplementableEvent, Category = "Barrel|Events")
    void OnBarrelStartBurn();

    UFUNCTION(BlueprintImplementableEvent, Category = "Barrel|Events")
    void OnBarrelExplode();

    // --- Replication & State ---
    UPROPERTY(ReplicatedUsing = OnRep_BarrelState, BlueprintReadOnly, Category = "Barrel|State")
    EBarrelState BarrelState = EBarrelState::Idle;

    UFUNCTION()
    void OnRep_BarrelState();

    UFUNCTION(NetMulticast, Unreliable)
    void Multicast_PlayExplosionEffects();

    void SetBarrelState(EBarrelState NewState);
    void HandleBarrelStateChanged();

    void StartBurn(float CustomBurnTime);
    void Explode();
    void StopBurnEffects();

private:
    FTimerHandle BarrelTimer;

    int32 HitsTaken = 0;

    TWeakObjectPtr<AHamaPlayerController> CachedPC;

    UPROPERTY(Transient)
    TObjectPtr<UNiagaraComponent> ActiveBurnVFX;

    UPROPERTY(Transient)
    TObjectPtr<UAudioComponent> ActiveBurnAudio;
};