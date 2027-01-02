#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Engine/DataTable.h"
#include "GameplayTagContainer.h"
#include "Camera/CameraShakeBase.h" 
#include "Engine/NetSerialization.h"
#include "BaseWeapon.generated.h"

#define ECC_Bullet ECC_GameTraceChannel1

class AHama;
class UHamaComponent;
class USkeletalMeshComponent;
class UAnimMontage;
class UAnimSequence;
class UForceFeedbackEffect;
class UCurveFloat;
class ALastStandLegacyGameState;
class URecoilComponent;
class UAimOffsetBlendSpace1D;
class UGobbleGumComponent;
class AWeaponProjectile;

DECLARE_DELEGATE_ThreeParams(FOnAmmoChanged, int32 /*CurrentAmmo*/, int32 /*LeftCurrentAmmo*/, int32 /*ReserveAmmo*/);
DECLARE_MULTICAST_DELEGATE(FOnWeaponDataInitializedSignature);

UENUM(BlueprintType)
enum class EWeaponFireMode : uint8
{
    Single    UMETA(DisplayName = "Single Shot"),
    Burst     UMETA(DisplayName = "Burst"),
    Automatic UMETA(DisplayName = "Full Automatic")
};

USTRUCT(BlueprintType)
struct FWeaponData : public FTableRowBase
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|Core")
    EWeaponFireMode FireMode = EWeaponFireMode::Automatic;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|Core")
    float Damage = 25.f;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|Core")
    float HeadshotMultiplier = 2.5f;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|Core")
    float LegDamageMultiplier = 0.5f;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|Core")
    float FireRate = 0.1f;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|Core")
    float MaxRange = 5000.f;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|Core")
    int32 MaxZombiePenetration = 1;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Weapon|Damage Falloff", meta = (ClampMin = "0.0"))
    float FalloffStartRange = 2000.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Weapon|Damage Falloff", meta = (ClampMin = "0.0"))
    float FalloffEndRange = 4500.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Weapon|Damage Falloff", meta = (ClampMin = "0.1", ClampMax = "1.0"))
    float MinDamageMultiplier = 0.45f;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|Core")
    int32 BurstShotCount = 3;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|Akimbo")
    bool bIsAkimbo = false;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Weapon|BoltAction")
    bool bIsBoltAction = false;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Weapon|BoltAction", meta = (EditCondition = "bIsBoltAction"))
    bool bUnscopeDuringBolt = true;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Weapon|BoltAction", meta = (EditCondition = "bIsBoltAction", ClampMin = "0.01"))
    float BoltStartDelay = 0.12f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Weapon|BoltAction", meta = (EditCondition = "bIsBoltAction"))
    TSoftObjectPtr<UAnimMontage> BoltCycleMontage;

    // --- Recoil ---
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|AAA_Recoil")
    TSubclassOf<UCameraShakeBase> FireCameraShake;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|AAA_Recoil")
    TObjectPtr<UCurveFloat> RecoilPitchCurve = nullptr;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|AAA_Recoil")
    float RecoilRandomness = 0.2f;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|AAA_Recoil")
    float AimRecoilMultiplier = 0.55f;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|AAA_Recoil")
    float RecoilRecoverySpeed = 15.0f;

    // --- Spread ---
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|Spread")
    float BulletSpread = 2.0f;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|Spread")
    float CrouchSpreadMultiplier = 0.5f;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|Spread")
    float AirSpreadMultiplier = 2.0f;

    // --- Ammo ---
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|Ammo")
    int32 MaxAmmoInClip = 30;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|Ammo")
    int32 MaxReserveAmmo = 220;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Weapon|Ammo")
    int32 InitialReserveAmmo = -1;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|Ammo")
    float DefaultReloadTime = 2.0f;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|PackAPunch")
    TSubclassOf<ABaseWeapon> UpgradedWeaponClass;

    // --- Visuals & Animations ---
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|Visuals")
    TSoftObjectPtr<USkeletalMesh> WeaponMeshAsset;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|Visuals")
    TSoftObjectPtr<UAnimMontage> ReloadMontage;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|Visuals")
    FName MuzzleLocationName = FName("Muzzle");

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|Akimbo", meta = (EditCondition = "bIsAkimbo"))
    FName LeftHandSocketName = FName("WeaponSocket_L");

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|Animations")
    TSoftObjectPtr<UAnimSequence> AimSequence;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|Animations")
    TSoftObjectPtr<UAnimSequence> WeaponIdle;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|Animations")
    TSoftObjectPtr<UAnimSequence> WeaponSprint;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|Animations")
    TSoftObjectPtr<UAimOffsetBlendSpace1D> AimOffsetAsset;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|Tags")
    FGameplayTagContainer WeaponTags;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|Projectile")
    bool bIsProjectileWeapon = false;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|Projectile", meta = (EditCondition = "bIsProjectileWeapon"))
    TSubclassOf<class AWeaponProjectile> ProjectileClass;

    // RPG: 4200 / 5800 | Wrecker-6: 2800 / 3800
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|Projectile", meta = (EditCondition = "bIsProjectileWeapon"))
    float ProjectileSpeed = 4200.f;

    // RPG: 0.0f (ڕاست دەفڕێت) | Wrecker-6: 1.0f (کەوانە/Gravity)
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|Projectile", meta = (EditCondition = "bIsProjectileWeapon"))
    float ProjectileGravityScale = 0.0f;

    // RPG: 450 / 600 cm | Wrecker-6: 350 / 480 cm
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|Projectile", meta = (EditCondition = "bIsProjectileWeapon"))
    float ExplosionRadius = 450.f;

    // RPG: 1100 / 3400 | Wrecker-6: 650 / 2050 (Damage خۆی بۆ Direct Hitـە: 1500/4600 و 900/2800)
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|Projectile", meta = (EditCondition = "bIsProjectileWeapon"))
    float SplashDamage = 1100.f;

    // RPG: 40 / 25 | Wrecker-6: 25 / 15
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|Projectile", meta = (EditCondition = "bIsProjectileWeapon"))
    float SelfDamage = 40.f;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|Ammo")
    bool bInfiniteAmmo = false;
};

UCLASS()
class LASTSTANDLEGACY_API ABaseWeapon : public AActor
{
    GENERATED_BODY()

public:
    ABaseWeapon();

    FOnAmmoChanged OnAmmoChanged;
    FOnWeaponDataInitializedSignature OnWeaponDataInitialized;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Weapon|Mesh")
    TObjectPtr<USkeletalMeshComponent> WeaponMesh;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Weapon|Mesh")
    TObjectPtr<USkeletalMeshComponent> LeftWeaponMesh;

    void EquipWeapon(AHama* NewOwnerCharacter);

    UFUNCTION(BlueprintCallable, Category = "Weapon")
    void RefillAmmo();

protected:
    virtual void BeginPlay() override;
    virtual void OnRep_Owner() override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
    float CalculateDamageBySurface(const FHitResult& Hit);

public:
    void UpdateCachedReferences();

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Weapon|Data")
    UDataTable* WeaponDataTable;

    UPROPERTY(ReplicatedUsing = OnRep_WeaponRowName, EditDefaultsOnly, BlueprintReadOnly, Category = "Weapon|Data")
    FName WeaponRowName;

    void InitializeWeaponData();

    UFUNCTION()
    void OnRep_WeaponRowName();

protected:
    FWeaponData CurrentWeaponData;

    UPROPERTY(Replicated, BlueprintReadOnly, Category = "Weapon|Ammo")
    int32 CurrentAmmo;

    UPROPERTY(Replicated, BlueprintReadOnly, Category = "Weapon|Ammo")
    int32 LeftCurrentAmmo = 0;

    UPROPERTY(Replicated, BlueprintReadOnly, Category = "Weapon|LiveStats")
    int32 MaxAmmoInClip;

    UPROPERTY(Replicated, BlueprintReadOnly, Category = "Weapon|LiveStats")
    float Damage;

    bool bInfiniteAmmo = false;

    UPROPERTY(Transient, ReplicatedUsing = OnRep_BurstCounter)
    uint8 BurstCounter = 0;

    FTimerHandle FireTimerHandle; 
    FTimerHandle ReloadTimerHandle;

    int32 CurrentBurstShotsLeft = 0;

    double NextAllowedFireTime;
    double ServerNextAllowedFireTime;

public:
    UPROPERTY(ReplicatedUsing = OnRep_Reload, BlueprintReadOnly, Category = "Weapon|LiveStats")
    bool bIsReloading = false;

    UPROPERTY(Replicated, BlueprintReadOnly, Category = "Weapon|Ammo")
    int32 ReserveAmmo;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|Effects")
    UForceFeedbackEffect* ShootForceFeedback;

public:
    void StartFire();
    void StopFire();
    void ForceStopFire();
    float CalculateBulletSpread();
    bool IsInfiniteAmmoActive() const;
    float GetEffectiveFireRate() const;

    UFUNCTION(Server, Reliable)
    void Server_ProcessShot(FVector_NetQuantize CameraLocation, const TArray<FVector_NetQuantizeNormal>& ShotDirections, bool bIsLeftHand);
    void ProcessShotLogic(const FVector& TraceStart, const FVector& ShootDir);

    UFUNCTION(Client, Reliable)
    void Client_ForceSyncAmmo(int32 CurrentAmmoSync, int32 LeftCurrentAmmoSync, int32 ReserveAmmoSync);
    
    UFUNCTION()
    void OnRep_BurstCounter();

    void Reload();
    float GetCalculatedReloadTime() const;

    UFUNCTION(Server, Reliable)
    void ServerReload();

    UFUNCTION(Client, Reliable)
    void Client_OnAmmoRefilled(bool bWasEmpty, bool bIsCurrentWeapon , int32 NewReserveAmmo);

    void CancelReload();

    UFUNCTION(Server, Reliable)
    void Server_CancelReload();

    UFUNCTION(Client, Reliable)
    void Client_CancelReload();

    UFUNCTION()
    void OnRep_Reload();

protected:
    void Local_ReloadComplete();
    void Server_ReloadComplete();
    void PlayWeaponEffects();
    void PlayLocalHitEffects(const FHitResult& LocalHit);

    void ApplyRecoilAndCameraShake();
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Weapon|Recoil")
    TObjectPtr<URecoilComponent> RecoilComponent;

    int32 ShotsFiredInBurst = 0;

    URecoilComponent* CacheRecoil();

    FRotator TargetRecoilOffset = FRotator::ZeroRotator;
    FRotator CurrentRecoilOffset = FRotator::ZeroRotator;

    UPROPERTY()
    TObjectPtr<AHama> OwnerCharacter;

    UPROPERTY()
    UHamaComponent* HamaComponent;

    UPROPERTY()
    TObjectPtr<APlayerController> OwnerController;

    mutable TWeakObjectPtr<ALastStandLegacyGameState> GSCache;
    mutable TWeakObjectPtr<UGobbleGumComponent> CachedGobbleGumComp;
    mutable TWeakObjectPtr<const AHama> CachedGobbleOwner;
    ALastStandLegacyGameState* GetGameStateCache() const;

    mutable bool bGobbleGumSearchCompleted = false;
public:
    // --- Safe Fast-Path & Fallback Getters ---
    FORCEINLINE float GetWeaponMaxRange() const { return CurrentWeaponData.MaxRange; }
    UAnimSequence* GetAimSequence() const;
    UAnimSequence* GetWeaponIdle() const;
    UAnimSequence* GetWeaponSprint() const;
    UAimOffsetBlendSpace1D* GetAimOffsetAsset() const;
    UAnimMontage* GetReloadMontage() const;
    TSubclassOf<ABaseWeapon> GetUpgradedWeaponClass() const { return CurrentWeaponData.UpgradedWeaponClass; }

    bool CanReload() const { return CurrentAmmo <= 0 && (!IsAkimbo() || LeftCurrentAmmo <= 0) && ReserveAmmo > 0; }
    bool ShouldReload() const { return CurrentAmmo < MaxAmmoInClip || (IsAkimbo() && LeftCurrentAmmo < MaxAmmoInClip); }
    bool IsReloading() const { return bIsReloading; }
    bool HasAmmo() const;
    void RestoreAmmoFromRewind(int32 TargetClipAmmo, int32 TargetReserveAmmo, int32 TargetLeftClipAmmo = 0);
    int32 GetCurrentAmmo() const { return CurrentAmmo; }
    int32 GetLeftCurrentAmmo() const { return LeftCurrentAmmo; }
    int32 GetReserveAmmo() const { return ReserveAmmo; }
    int32 GetMaxClipAmmo() const { return MaxAmmoInClip; }
    FName GetWeaponRowName() const { return WeaponRowName; }
    bool IsEquipped() const;
    bool NeedsAmmo() const;

    void AddReserveAmmo(int32 MaxClipAmmo);

    UFUNCTION(Client, Reliable)
    void Client_SyncReserveAmmo(int32 AmmoToReserve);

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Weapon")
    TSubclassOf<ABaseWeapon> CachedUpgradedClass;

    void StopReloadLocal();

private:
    bool bInitilize = false;
   
public:
    bool IsDataInitialized() const { return bInitilize; }

    void ResetDownedAmmo(bool bIsFallbackWeapon = false);

   const FGameplayTagContainer& GetWeaponTags() const { return CurrentWeaponData.WeaponTags; }

protected:
    UFUNCTION(Client, Reliable)
    void Client_SyncDownedAmmo(int32 NewCurrentAmmo, int32 NewReserveAmmo);

    UGobbleGumComponent* GetCachedGobbleComponents() const ;

    bool CanFireFromReserve();

public:
    FORCEINLINE bool IsAkimbo() const { return CurrentWeaponData.bIsAkimbo; }
    FORCEINLINE FName GetLeftHandSocketName() const { return CurrentWeaponData.LeftHandSocketName; }
    FORCEINLINE bool IsAutomatic() const { return CurrentWeaponData.FireMode == EWeaponFireMode::Automatic; }

    void StartLeftFire();
    void StopLeftFire();
    void HandleFireRight();
    void HandleFireLeft();
    void HandleFireLocal(bool bIsLeftHand = false);
    void SetWeaponNetActive(bool bActive);

protected:
    FTimerHandle LeftFireTimerHandle;
    int32 LeftCurrentBurstShotsLeft = 0;
    double LeftNextAllowedFireTime = 0.f;
    double LeftServerNextAllowedFireTime = 0.f;

public:
    void NotifyProjectileExploded(
        int32 ProjectileId,
        const FVector& ImpactLocation,
        const FVector& ImpactNormal,
        TSubclassOf<AWeaponProjectile> ProjectileClass
    );

    void UnregisterVisualProjectile(
        int32 ProjectileId,
        const AWeaponProjectile* Projectile
    );

    UFUNCTION(NetMulticast, Reliable)
    void Multicast_OnProjectileExplode(
        TSubclassOf<AWeaponProjectile> ProjectileClass,
        int32 ProjectileId,
        FVector_NetQuantize ImpactLocation,
        FVector_NetQuantizeNormal ImpactNormal
    );

private:
    UFUNCTION(NetMulticast, Unreliable)
    void Multicast_SpawnVisualProjectile(
        TSubclassOf<AWeaponProjectile> ProjectileClass,
        FVector_NetQuantize SpawnLocation,
        FVector_NetQuantizeNormal LaunchDirection,
        float ProjectileSpeed,
        float GravityScale,
        float MaxRange,
        int32 ProjectileId
    );

    bool BuildServerProjectileLaunch(
        const FVector& CameraLocation,
        const FVector& CameraDirection,
        float MaxRange,
        FVector& OutSpawnLocation,
        FVector& OutLaunchDirection,
        bool bIsLeftHand = false) const;

    TMap<int32, TWeakObjectPtr<AWeaponProjectile>> LocalVisualProjectiles;
    int32 NextVisualProjectileId = 1;

    UPROPERTY(Transient)
    FName LastInitializedRowName = NAME_None;

public:
    void CancelBoltCycle(bool bStopMontage = true);
    bool IsBoltCycling() const { return bIsBoltCycling; }

protected:
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

    void StartBoltCycle();
    void PlayBoltCycleMontage();
    void FinishBoltCycle();

private:
    bool bIsBoltCycling = false;
    FTimerHandle BoltCycleTimerHandle;
    FTimerHandle BoltEndTimerHandle;
    TWeakObjectPtr<UAnimMontage> ActiveBoltMontage;
};