#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "WeaponProjectile.generated.h"

class ABaseWeapon;
class APawn;
class USphereComponent;
class UStaticMeshComponent;
class UProjectileMovementComponent;

UCLASS()
class LASTSTANDLEGACY_API AWeaponProjectile : public AActor
{
    GENERATED_BODY()

public:
    AWeaponProjectile();

    void InitAuthoritativeProjectile(
        const FVector& LaunchDirection,
        float InSpeed,
        float InGravityScale,
        float InDirectDamage,
        float InSplashDamage,
        float InExplosionRadius,
        float InSelfDamage,
        float InMaxRange,
        ABaseWeapon* InSourceWeapon,
        AActor* InOwnerCharacter,
        APawn* InInstigatorPawn,
        int32 InVisualProjectileId
    );

    void InitVisualProjectile(
        const FVector& LaunchDirection,
        float InSpeed,
        float InGravityScale,
        float InMaxRange,
        ABaseWeapon* InSourceWeapon,
        int32 InVisualProjectileId
    );

    void PlayImpactVisual(
        const FVector& ImpactLocation,
        const FVector& ImpactNormal
    );

    float GetProjectileCollisionRadius() const;

protected:
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

    UPROPERTY(VisibleDefaultsOnly, Category = "Projectile")
    TObjectPtr<USphereComponent> CollisionComp;

    UPROPERTY(VisibleDefaultsOnly, Category = "Projectile")
    TObjectPtr<UStaticMeshComponent> ProjectileMesh;

    UPROPERTY(VisibleAnywhere, Category = "Projectile")
    TObjectPtr<UProjectileMovementComponent> ProjectileMovement;

    UFUNCTION()
    void OnProjectileHit(
        UPrimitiveComponent* HitComp,
        AActor* OtherActor,
        UPrimitiveComponent* OtherComp,
        FVector NormalImpulse,
        const FHitResult& Hit
    );

    // Only spawn detached Niagara/Sound here (do NOT attach to this actor).
    UFUNCTION(BlueprintImplementableEvent, Category = "Projectile|Visuals")
    void BP_OnExplode(
        const FVector& ImpactLocation,
        const FVector& ImpactNormal
    );

private:
    void ConfigureMovement(
        const FVector& LaunchDirection,
        float InSpeed,
        float InGravityScale,
        float InMaxRange
    );

    bool bVisualOnly = false;
    bool bHasExploded = false;

    float DirectDamage = 0.f;
    float SplashDamage = 0.f;
    float ExplosionRadius = 0.f;
    float SelfDamage = 0.f;

    int32 VisualProjectileId = INDEX_NONE;

    TWeakObjectPtr<ABaseWeapon> SourceWeapon;
    TWeakObjectPtr<AActor> DamageOwner;
};