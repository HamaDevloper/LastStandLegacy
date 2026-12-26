#include "WeaponProjectile.h"
#include "BaseWeapon.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "GameFramework/ProjectileMovementComponent.h"
#include "GameFramework/DamageType.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "Kismet/GameplayStatics.h"

AWeaponProjectile::AWeaponProjectile()
{
    PrimaryActorTick.bCanEverTick = false;

    bReplicates = false;
    SetReplicateMovement(false);

    CollisionComp = CreateDefaultSubobject<USphereComponent>(TEXT("CollisionComp"));
    CollisionComp->InitSphereRadius(8.f);
    CollisionComp->SetCollisionProfileName(TEXT("Projectile"));
    CollisionComp->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    CollisionComp->SetGenerateOverlapEvents(false);
    CollisionComp->OnComponentHit.AddDynamic(this, &AWeaponProjectile::OnProjectileHit);
    RootComponent = CollisionComp;

    ProjectileMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("ProjectileMesh"));
    ProjectileMesh->SetupAttachment(RootComponent);
    ProjectileMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    ProjectileMesh->SetCastShadow(false);

    ProjectileMovement = CreateDefaultSubobject<UProjectileMovementComponent>(TEXT("ProjectileMovement"));
    ProjectileMovement->SetUpdatedComponent(CollisionComp);
    ProjectileMovement->bRotationFollowsVelocity = true;
    ProjectileMovement->bShouldBounce = false;
    ProjectileMovement->bForceSubStepping = true;
    ProjectileMovement->MaxSimulationTimeStep = 0.05f;
    ProjectileMovement->MaxSimulationIterations = 8;
}

float AWeaponProjectile::GetProjectileCollisionRadius() const
{
    return CollisionComp ? CollisionComp->GetScaledSphereRadius() : 8.f;
}

void AWeaponProjectile::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    if (bVisualOnly && VisualProjectileId != INDEX_NONE)
    {
        if (ABaseWeapon* Weapon = SourceWeapon.Get())
        {
            Weapon->UnregisterVisualProjectile(VisualProjectileId, this);
        }
    }

    Super::EndPlay(EndPlayReason);
}

void AWeaponProjectile::ConfigureMovement(
    const FVector& LaunchDirection,
    float InSpeed,
    float InGravityScale,
    float InMaxRange)
{
    if (!ProjectileMovement || InSpeed <= 0.f)
    {
        return;
    }

    const FVector SafeDirection = LaunchDirection.GetSafeNormal();
    if (SafeDirection.IsNearlyZero())
    {
        return;
    }

    ProjectileMovement->InitialSpeed = InSpeed;
    ProjectileMovement->MaxSpeed = InSpeed;
    ProjectileMovement->ProjectileGravityScale = InGravityScale;
    ProjectileMovement->Velocity = SafeDirection * InSpeed;
    ProjectileMovement->Activate(true);

    const float LifeTime = (InMaxRange > 0.f) ? FMath::Max(0.1f, InMaxRange / InSpeed) : 5.f;
    SetLifeSpan(LifeTime);
}

void AWeaponProjectile::InitAuthoritativeProjectile(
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
    int32 InVisualProjectileId)
{
    bVisualOnly = false;
    bHasExploded = false;

    DirectDamage = InDirectDamage;
    SplashDamage = InSplashDamage;
    ExplosionRadius = InExplosionRadius;
    SelfDamage = InSelfDamage;
    VisualProjectileId = InVisualProjectileId;

    SourceWeapon = InSourceWeapon;
    DamageOwner = InOwnerCharacter;

    SetOwner(InSourceWeapon);
    SetInstigator(InInstigatorPawn);

    SetActorHiddenInGame(true);
    if (ProjectileMesh)
    {
        ProjectileMesh->SetVisibility(false, true);
    }

    if (CollisionComp)
    {
        CollisionComp->SetCollisionProfileName(TEXT("Projectile"));
        CollisionComp->SetCollisionEnabled(ECollisionEnabled::QueryOnly);

        if (InSourceWeapon)
        {
            CollisionComp->IgnoreActorWhenMoving(InSourceWeapon, true);
        }
        if (InOwnerCharacter)
        {
            CollisionComp->IgnoreActorWhenMoving(InOwnerCharacter, true);
        }
    }

    ConfigureMovement(LaunchDirection, InSpeed, InGravityScale, InMaxRange);
}

void AWeaponProjectile::InitVisualProjectile(
    const FVector& LaunchDirection,
    float InSpeed,
    float InGravityScale,
    float InMaxRange,
    ABaseWeapon* InSourceWeapon,
    int32 InVisualProjectileId)
{
    bVisualOnly = true;
    bHasExploded = false;

    SourceWeapon = InSourceWeapon;
    VisualProjectileId = InVisualProjectileId;

    SetActorHiddenInGame(false);

    if (CollisionComp)
    {
        CollisionComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    }
    if (ProjectileMovement)
    {
        ProjectileMovement->bForceSubStepping = false;
        ProjectileMovement->MaxSimulationIterations = 1;
    }
    if (ProjectileMesh)
    {
        ProjectileMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        ProjectileMesh->SetVisibility(true, true);
    }

    ConfigureMovement(LaunchDirection, InSpeed, InGravityScale, InMaxRange);
}

void AWeaponProjectile::OnProjectileHit(
    UPrimitiveComponent* HitComp,
    AActor* OtherActor,
    UPrimitiveComponent* OtherComp,
    FVector NormalImpulse,
    const FHitResult& Hit)
{
    if (bVisualOnly || !HasAuthority() || bHasExploded)
    {
        return;
    }

    bHasExploded = true;

    const FVector ImpactLocation = Hit.ImpactPoint;
    const FVector ImpactNormal = Hit.ImpactNormal.GetSafeNormal();

    // Save incoming direction BEFORE stopping movement.
    const FVector IncomingDirection = ProjectileMovement
        ? ProjectileMovement->Velocity.GetSafeNormal()
        : GetActorForwardVector();

    AActor* OwnerActor = DamageOwner.Get();
    AController* InstigatorController = GetInstigatorController();
    if (!InstigatorController && GetInstigator())
    {
        InstigatorController = GetInstigator()->GetController();
    }

    if (ProjectileMovement)
    {
        ProjectileMovement->StopMovementImmediately();
        ProjectileMovement->Deactivate();
    }
    if (CollisionComp)
    {
        CollisionComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    }

    TArray<AActor*> IgnoreActors;
    IgnoreActors.Add(this);
    if (OwnerActor)
    {
        IgnoreActors.Add(OwnerActor);
    }

    // Note for Co-op: If you want to prevent Friendly Fire on other players,
    // also filter them out here or inside your Zombie/Character TakeDamage.

    // 1. Direct hit damage.
    if (OtherActor && OtherActor != OwnerActor)
    {
        UGameplayStatics::ApplyPointDamage(
            OtherActor,
            DirectDamage,
            IncomingDirection,
            Hit,
            InstigatorController,
            this,
            UDamageType::StaticClass()
        );

        // Prevent the direct-hit target from taking splash damage as well.
        IgnoreActors.AddUnique(OtherActor);
    }

    // 2. Radial splash damage.
    if (SplashDamage > 0.f && ExplosionRadius > 0.f)
    {
        UGameplayStatics::ApplyRadialDamageWithFalloff(
            this,
            SplashDamage,
            SplashDamage * 0.25f,
            ImpactLocation,
            ExplosionRadius * 0.35f,
            ExplosionRadius,
            1.f,
            UDamageType::StaticClass(),
            IgnoreActors,
            this,
            InstigatorController,
            ECC_Visibility
        );
    }

    // 3. Controlled self-damage.
    if (OwnerActor && SelfDamage > 0.f && ExplosionRadius > 0.f)
    {
        const float Distance = FVector::Dist(OwnerActor->GetActorLocation(), ImpactLocation);
        if (Distance < ExplosionRadius)
        {
            const float Alpha = FMath::Clamp(1.f - (Distance / ExplosionRadius), 0.f, 1.f);
            UGameplayStatics::ApplyDamage(
                OwnerActor,
                SelfDamage * Alpha,
                InstigatorController,
                this,
                UDamageType::StaticClass()
            );
        }
    }

    // Notify replicated weapon to multicast the exact explosion location.
    if (ABaseWeapon* Weapon = SourceWeapon.Get())
    {
        Weapon->NotifyProjectileExploded(
            VisualProjectileId,
            ImpactLocation,
            ImpactNormal,
            GetClass()
        );
    }

    Destroy();
}

void AWeaponProjectile::PlayImpactVisual(
    const FVector& ImpactLocation,
    const FVector& ImpactNormal)
{
    if (bHasExploded)
    {
        return;
    }

    bHasExploded = true;
    bVisualOnly = true;

    SetActorLocation(ImpactLocation, false, nullptr, ETeleportType::TeleportPhysics);
    if (!ImpactNormal.IsNearlyZero())
    {
        SetActorRotation(ImpactNormal.Rotation());
    }

    if (ProjectileMovement)
    {
        ProjectileMovement->StopMovementImmediately();
        ProjectileMovement->Deactivate();
    }
    if (CollisionComp)
    {
        CollisionComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    }
    if (ProjectileMesh)
    {
        ProjectileMesh->SetVisibility(false, true);
    }

    SetActorHiddenInGame(true);

    BP_OnExplode(ImpactLocation, ImpactNormal);

    SetLifeSpan(0.1f);
}