#include "BaseWeapon.h"
#include "Hama.h"
#include "HamaComponent.h"
#include "Net/UnrealNetwork.h"
#include "Net/Core/PushModel/PushModel.h"
#include "TimerManager.h"
#include "Kismet/GameplayStatics.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Animation/AnimInstance.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "Chaos/ChaosEngineInterface.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "Engine/Engine.h"
#include "Curves/CurveVector.h"
#include "LastStandLegacyGameState.h"
#include "RecoilComponent.h"
#include "DamageableInterface.h"
#include "Animation/AimOffsetBlendSpace1D.h"
#include "GobbleGumComponent.h"
#include "WeaponProjectile.h"
#include "CollisionShape.h"
#include "DrawDebugHelpers.h"

ABaseWeapon::ABaseWeapon()
{
    PrimaryActorTick.bCanEverTick = false;
    PrimaryActorTick.bStartWithTickEnabled = false;

    bReplicates = true;

    SetNetDormancy(ENetDormancy::DORM_Awake);
    SetNetUpdateFrequency(20.0f);
    SetMinNetUpdateFrequency(5.f);

    WeaponMesh = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("Mesh"));
    RootComponent = WeaponMesh;

    LeftWeaponMesh = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("LeftWeaponMesh"));
    LeftWeaponMesh->SetupAttachment(RootComponent);
    LeftWeaponMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    LeftWeaponMesh->SetHiddenInGame(true);
    LeftWeaponMesh->SetComponentTickEnabled(false);

    NextAllowedFireTime = 0.f;
}

void ABaseWeapon::BeginPlay()
{
    Super::BeginPlay();
    InitializeWeaponData();
    UpdateCachedReferences();
}

void ABaseWeapon::OnRep_Owner()
{
    Super::OnRep_Owner();
    UpdateCachedReferences();
}

void ABaseWeapon::UpdateCachedReferences()
{
    OwnerCharacter = Cast<AHama>(GetOwner());
    if (!OwnerCharacter) return;

    HamaComponent = OwnerCharacter->FindComponentByClass<UHamaComponent>();
    OwnerController = Cast<APlayerController>(OwnerCharacter->GetController());
    if (OwnerController)
    {
        CacheRecoil();
    }
}

void ABaseWeapon::InitializeWeaponData()
{
    if (!WeaponDataTable || WeaponRowName.IsNone()) return;
    if (bInitilize && LastInitializedRowName == WeaponRowName) return;

    const FWeaponData* Row = WeaponDataTable->FindRow<FWeaponData>(WeaponRowName, TEXT("Weapon Context"));
    if (!Row) return;

    bInitilize = true;
    LastInitializedRowName = WeaponRowName;
    CurrentWeaponData = *Row;

    if (HasAuthority())
    {
        MaxAmmoInClip = FMath::Max(0, CurrentWeaponData.MaxAmmoInClip);
        CurrentAmmo = MaxAmmoInClip;
        LeftCurrentAmmo = CurrentWeaponData.bIsAkimbo ? MaxAmmoInClip : 0;

        const int32 MaxReserve = FMath::Max(0, CurrentWeaponData.MaxReserveAmmo);
        ReserveAmmo = (CurrentWeaponData.InitialReserveAmmo >= 0)
            ? FMath::Clamp(CurrentWeaponData.InitialReserveAmmo, 0, MaxReserve)
            : MaxReserve;

        Damage = FMath::Max(0.f, CurrentWeaponData.Damage);

        MARK_PROPERTY_DIRTY_FROM_NAME(ABaseWeapon, MaxAmmoInClip, this);
        MARK_PROPERTY_DIRTY_FROM_NAME(ABaseWeapon, CurrentAmmo, this);
        MARK_PROPERTY_DIRTY_FROM_NAME(ABaseWeapon, LeftCurrentAmmo, this);
        MARK_PROPERTY_DIRTY_FROM_NAME(ABaseWeapon, ReserveAmmo, this);
        MARK_PROPERTY_DIRTY_FROM_NAME(ABaseWeapon, Damage, this);
        FlushNetDormancy();
    }

    const bool bIsDedicatedServer = (GetNetMode() == NM_DedicatedServer);
    const bool bNeedMeshOnThisMachine = (!bIsDedicatedServer || CurrentWeaponData.bIsProjectileWeapon);

    if (bNeedMeshOnThisMachine && WeaponMesh)
    {
        USkeletalMesh* Mesh = nullptr;
        if (!CurrentWeaponData.WeaponMeshAsset.IsNull())
        {
            Mesh = CurrentWeaponData.WeaponMeshAsset.Get();
            if (!Mesh)
            {
#if !UE_BUILD_SHIPPING
                UE_LOG(LogTemp, Warning, TEXT("[BaseWeapon] Mesh '%s' was NOT preloaded! Synchronous load fallback triggered."), *CurrentWeaponData.WeaponMeshAsset.ToString());
#endif
                Mesh = CurrentWeaponData.WeaponMeshAsset.LoadSynchronous();
            }
        }

        if (WeaponMesh->GetSkeletalMeshAsset() != Mesh)
        {
            WeaponMesh->SetSkeletalMeshAsset(Mesh);
        }

        if (bIsDedicatedServer)
        {
            WeaponMesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered;
        }

        if (!bIsDedicatedServer && LeftWeaponMesh)
        {
            if (CurrentWeaponData.bIsAkimbo && Mesh)
            {
                if (LeftWeaponMesh->GetSkeletalMeshAsset() != Mesh)
                {
                    LeftWeaponMesh->SetSkeletalMeshAsset(Mesh);
                }
                LeftWeaponMesh->SetHiddenInGame(IsHidden());
            }
            else
            {
                LeftWeaponMesh->SetSkeletalMeshAsset(nullptr);
                LeftWeaponMesh->SetHiddenInGame(true);
            }
        }
    }

    OnWeaponDataInitialized.Broadcast();

    if (!bIsDedicatedServer)
    {
        OnAmmoChanged.ExecuteIfBound(CurrentAmmo, LeftCurrentAmmo, ReserveAmmo);
    }
}

void ABaseWeapon::OnRep_WeaponRowName()
{
    InitializeWeaponData();
}

void ABaseWeapon::EquipWeapon(AHama* NewOwnerCharacter)
{
    if (!NewOwnerCharacter) return;

    SetOwner(NewOwnerCharacter);
    UpdateCachedReferences();
    SetWeaponNetActive(true);

    if (HasAuthority() && !NewOwnerCharacter->IsLocallyControlled())
    {
        Client_ForceSyncAmmo(CurrentAmmo, LeftCurrentAmmo, ReserveAmmo);
    }
}

void ABaseWeapon::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);

    FDoRepLifetimeParams Params;
    Params.bIsPushBased = true;

    Params.Condition = COND_None;
    DOREPLIFETIME_WITH_PARAMS_FAST(ABaseWeapon, WeaponRowName, Params);

    Params.Condition = COND_SkipOwner;
    DOREPLIFETIME_WITH_PARAMS_FAST(ABaseWeapon, bIsReloading, Params);
    DOREPLIFETIME_WITH_PARAMS_FAST(ABaseWeapon, BurstCounter, Params);
    DOREPLIFETIME_WITH_PARAMS_FAST(ABaseWeapon, CurrentAmmo, Params);
    DOREPLIFETIME_WITH_PARAMS_FAST(ABaseWeapon, LeftCurrentAmmo, Params);

    Params.Condition = COND_OwnerOnly;
    DOREPLIFETIME_WITH_PARAMS_FAST(ABaseWeapon, ReserveAmmo, Params);
    DOREPLIFETIME_WITH_PARAMS_FAST(ABaseWeapon, Damage, Params);
    DOREPLIFETIME_WITH_PARAMS_FAST(ABaseWeapon, MaxAmmoInClip, Params);
}

float ABaseWeapon::GetEffectiveFireRate() const
{
    constexpr float MinFireInterval = 0.03f;

    float Interval = FMath::Max(CurrentWeaponData.FireRate, MinFireInterval);
    if (OwnerCharacter && OwnerCharacter->HasDoubleTap())
    {
        Interval = FMath::Max(Interval / 1.33f, MinFireInterval);
    }

    return Interval;
}

void ABaseWeapon::HandleFireRight()
{
    HandleFireLocal(false);
}

void ABaseWeapon::HandleFireLeft()
{
    HandleFireLocal(true);
}

void ABaseWeapon::StartFire()
{
    if (!OwnerCharacter) return;
    if (GetWorldTimerManager().IsTimerActive(FireTimerHandle)) return;

    const bool bBothEmpty = (CurrentAmmo <= 0 && (!IsAkimbo() || LeftCurrentAmmo <= 0));
    if (bBothEmpty && ReserveAmmo <= 0 && !IsInfiniteAmmoActive())
    {
        OwnerCharacter->AutoSwapToAvailableWeapon();
        return;
    }

    if (bIsReloading)
    {
        if (CurrentAmmo > 0) CancelReload();
        else return;
    }

    const float CurrentTime = GetWorld()->GetTimeSeconds();
    const float Delay = NextAllowedFireTime - CurrentTime;

    if (CurrentWeaponData.FireMode == EWeaponFireMode::Burst)
    {
        CurrentBurstShotsLeft = CurrentWeaponData.BurstShotCount;
    }

    if (Delay <= 0.f)
    {
        HandleFireLocal(false);
    }

    const bool bRepeats = (CurrentWeaponData.FireMode == EWeaponFireMode::Automatic ||
        (CurrentWeaponData.FireMode == EWeaponFireMode::Burst && CurrentBurstShotsLeft > 0));
    if (bRepeats && !bIsReloading)
    {
        GetWorldTimerManager().SetTimer(
            FireTimerHandle, this, &ABaseWeapon::HandleFireRight,
            GetEffectiveFireRate(), true, Delay > 0.f ? Delay : -1.f
        );
    }
}

void ABaseWeapon::StartLeftFire()
{
#if !UE_BUILD_SHIPPING
    if (GEngine)
    {
        GEngine->AddOnScreenDebugMessage(-1, 4.0f, FColor::Yellow,
            FString::Printf(TEXT("[StartFire] %s | Owner:%d | Clip:%d | Res:%d | Inf:%d | Reload:%d"),
                *GetName(), OwnerCharacter != nullptr, CurrentAmmo, ReserveAmmo, IsInfiniteAmmoActive(), bIsReloading));
    }
#endif

    if (!IsAkimbo() || !OwnerCharacter) return;
    if (GetWorldTimerManager().IsTimerActive(LeftFireTimerHandle)) return;

    const bool bBothEmpty = (CurrentAmmo <= 0 && (!IsAkimbo() || LeftCurrentAmmo <= 0));
    if (bBothEmpty && ReserveAmmo <= 0 && !IsInfiniteAmmoActive())
    {
        OwnerCharacter->AutoSwapToAvailableWeapon();
        return;
    }

    if (bIsReloading)
    {
        if (LeftCurrentAmmo > 0) CancelReload();
        else return;
    }

    const float CurrentTime = GetWorld()->GetTimeSeconds();
    const float Delay = LeftNextAllowedFireTime - CurrentTime;

    if (CurrentWeaponData.FireMode == EWeaponFireMode::Burst)
    {
        LeftCurrentBurstShotsLeft = CurrentWeaponData.BurstShotCount;
    }

    if (Delay <= 0.f)
    {
        HandleFireLocal(true);
    }

    const bool bRepeats = (CurrentWeaponData.FireMode == EWeaponFireMode::Automatic ||
        (CurrentWeaponData.FireMode == EWeaponFireMode::Burst && LeftCurrentBurstShotsLeft > 0));
    if (bRepeats && !bIsReloading)
    {
        GetWorldTimerManager().SetTimer(
            LeftFireTimerHandle, this, &ABaseWeapon::HandleFireLeft,
            GetEffectiveFireRate(), true, Delay > 0.f ? Delay : -1.f
        );
    }
}

void ABaseWeapon::StopFire()
{
    if (CurrentWeaponData.FireMode == EWeaponFireMode::Burst && CurrentBurstShotsLeft > 0)
    {
        return;
    }

    CurrentBurstShotsLeft = 0;
    ShotsFiredInBurst = 0;
    GetWorldTimerManager().ClearTimer(FireTimerHandle);
}

void ABaseWeapon::StopLeftFire()
{
    if (CurrentWeaponData.FireMode == EWeaponFireMode::Burst && LeftCurrentBurstShotsLeft > 0)
    {
        return;
    }

    LeftCurrentBurstShotsLeft = 0;
    GetWorldTimerManager().ClearTimer(LeftFireTimerHandle);
}

void ABaseWeapon::ForceStopFire()
{
    CurrentBurstShotsLeft = 0;
    LeftCurrentBurstShotsLeft = 0;
    ShotsFiredInBurst = 0;
    GetWorldTimerManager().ClearTimer(FireTimerHandle);
    GetWorldTimerManager().ClearTimer(LeftFireTimerHandle);
}

float ABaseWeapon::CalculateBulletSpread()
{
    if (HamaComponent && HamaComponent->IsAiming()) return 0.f;

    if (UGobbleGumComponent* GumComp = GetCachedGobbleComponents())
    {
        if (GumComp->HasDeadEye())
        {
            return 0.f;
        }
    }

    float CurrentSpread = CurrentWeaponData.BulletSpread;

    if (OwnerCharacter && OwnerCharacter->GetCharacterMovement())
    {
        UCharacterMovementComponent* MoveComp = OwnerCharacter->GetCharacterMovement();
        if (MoveComp->IsCrouching()) CurrentSpread *= CurrentWeaponData.CrouchSpreadMultiplier;
        else if (MoveComp->IsFalling()) CurrentSpread *= CurrentWeaponData.AirSpreadMultiplier;
    }

    if (OwnerCharacter && OwnerCharacter->HasSteadyHand()) CurrentSpread *= 0.5f;

    return CurrentSpread;
}

float ABaseWeapon::CalculateDamageBySurface(const FHitResult& Hit)
{
    float DamageFalloffMult = 1.0f;
    if (CurrentWeaponData.FalloffEndRange > CurrentWeaponData.FalloffStartRange)
    {
        DamageFalloffMult = FMath::GetMappedRangeValueClamped(
            FVector2D(CurrentWeaponData.FalloffStartRange, CurrentWeaponData.FalloffEndRange),
            FVector2D(1.0f, CurrentWeaponData.MinDamageMultiplier),
            Hit.Distance
        );
    }

    const float DroppedDamage = Damage * DamageFalloffMult;
    float ActualDamage = DroppedDamage;
    FString SurfaceStr = TEXT("BODY / DEFAULT");
    FColor PrintColor = FColor::White;

    if (Hit.PhysMaterial.IsValid())
    {
        UPhysicalMaterial* PhysMat = Hit.PhysMaterial.Get();
        EPhysicalSurface SurfaceType = UPhysicalMaterial::DetermineSurfaceType(PhysMat);

        if (SurfaceType == EPhysicalSurface::SurfaceType1) // Headshot
        {
            ActualDamage *= CurrentWeaponData.HeadshotMultiplier;
            SurfaceStr = TEXT("HEADSHOT");
            PrintColor = FColor::Green;
        }
        else if (SurfaceType == EPhysicalSurface::SurfaceType2) // Leg
        {
            ActualDamage *= CurrentWeaponData.LegDamageMultiplier;
            SurfaceStr = TEXT("LEGSHOT");
            PrintColor = FColor::Yellow;
        }

#if !UE_BUILD_SHIPPING
        if (GEngine)
        {
            FString Msg = FString::Printf(
                TEXT("[%s] Dist: %.1fm | Dmg: %.1f -> %.1f (%.0f%%) | %s | Final: %.1f"),
                HasAuthority() ? TEXT("SERVER") : TEXT("CLIENT"),
                Hit.Distance / 100.0f,
                Damage,
                DroppedDamage,
                DamageFalloffMult * 100.0f,
                *SurfaceStr,
                ActualDamage);

            GEngine->AddOnScreenDebugMessage(1, 5.0f, PrintColor, Msg);
        }
#endif
    }

    return ActualDamage;
}

bool ABaseWeapon::IsInfiniteAmmoActive() const
{
    if (CurrentWeaponData.bInfiniteAmmo) return true;

    if (ALastStandLegacyGameState* GS = GetGameStateCache())
    {
        return GS->bIsGlobalBulletStormActive;
    }

    return false;
}

bool ABaseWeapon::CanFireFromReserve()
{
    UGobbleGumComponent* Gum = GetCachedGobbleComponents();
    return Gum && Gum->IsStockOptionActive() && ReserveAmmo > 0;
}

void ABaseWeapon::HandleFireLocal(bool bIsLeftHand)
{
    if (!OwnerCharacter || !OwnerCharacter->IsLocallyControlled()) return;
    if (bIsLeftHand && !IsAkimbo()) return;

    if (!OwnerController)
    {
        OwnerController = Cast<APlayerController>(OwnerCharacter->GetController());
        if (!OwnerController) return;
    }

    int32& ActiveClipAmmo = (bIsLeftHand && IsAkimbo()) ? LeftCurrentAmmo : CurrentAmmo;
    int32& ActiveBurstLeft = bIsLeftHand ? LeftCurrentBurstShotsLeft : CurrentBurstShotsLeft;
    float& ActiveNextFireTime = bIsLeftHand ? LeftNextAllowedFireTime : NextAllowedFireTime;

    const bool bIsInfiniteNow = IsInfiniteAmmoActive();
    const bool bCanUseReserveStart = (!bIsInfiniteNow && CanFireFromReserve());

    if (ActiveClipAmmo <= 0 && !bIsInfiniteNow && !bCanUseReserveStart)
    {
        const bool bBothEmpty = (CurrentAmmo <= 0 && (!IsAkimbo() || LeftCurrentAmmo <= 0));
        if (bBothEmpty)
        {
            ForceStopFire();
            Reload();
        }
        else
        {
            ActiveBurstLeft = 0;
            bIsLeftHand ? StopLeftFire() : StopFire();
        }
        return;
    }

    if (CurrentWeaponData.FireMode == EWeaponFireMode::Burst)
    {
        if (ActiveBurstLeft <= 0)
        {
            bIsLeftHand ? StopLeftFire() : StopFire();
            return;
        }
        ActiveBurstLeft--;
    }

    if (!bIsInfiniteNow)
    {
        if (bCanUseReserveStart)
        {
            ReserveAmmo = FMath::Max(0, ReserveAmmo - 1);
        }
        else
        {
            ActiveClipAmmo = FMath::Max(0, ActiveClipAmmo - 1);
        }

        OnAmmoChanged.ExecuteIfBound(CurrentAmmo, LeftCurrentAmmo, ReserveAmmo);
    }

    BurstCounter = (BurstCounter >= 255) ? 1 : (BurstCounter + 1);

    if (HasAuthority())
    {
        if (!bIsInfiniteNow)
        {
            if (bCanUseReserveStart)
            {
                MARK_PROPERTY_DIRTY_FROM_NAME(ABaseWeapon, ReserveAmmo, this);
            }
            else if (bIsLeftHand && IsAkimbo())
            {
                MARK_PROPERTY_DIRTY_FROM_NAME(ABaseWeapon, LeftCurrentAmmo, this);
            }
            else
            {
                MARK_PROPERTY_DIRTY_FROM_NAME(ABaseWeapon, CurrentAmmo, this);
            }
        }
        MARK_PROPERTY_DIRTY_FROM_NAME(ABaseWeapon, BurstCounter, this);
    }

    if (ShootForceFeedback)
    {
        FForceFeedbackParameters FeedbackParams;
        FeedbackParams.bLooping = false;
        FeedbackParams.Tag = TEXT("WeaponFire");
        OwnerController->ClientPlayForceFeedback(ShootForceFeedback, FeedbackParams);
    }

    const int32 RequestedShots = (OwnerCharacter->HasDoubleTap()) ? 2 : 1;

    const float CurrentTime = GetWorld()->GetTimeSeconds();
    ActiveNextFireTime = CurrentTime + GetEffectiveFireRate();

    if (HamaComponent && HamaComponent->IsSprinting()) HamaComponent->StopSprinting();

    ApplyRecoilAndCameraShake();
    PlayWeaponEffects();

    FVector CameraLoc;
    FRotator CameraRot;
    OwnerController->GetPlayerViewPoint(CameraLoc, CameraRot);

    const FVector AimDir = CameraRot.Vector();
    const bool bIsAiming = (HamaComponent && HamaComponent->IsAiming());
    const float SpreadDegrees = CalculateBulletSpread();
    const float SpreadRadians = FMath::DegreesToRadians(SpreadDegrees);
    const float MinDoubleTapDivergenceRad = bIsAiming ? 0.f : FMath::DegreesToRadians(0.75f);

    TArray<FVector_NetQuantizeNormal> ShotDirections;
    ShotDirections.Reserve(RequestedShots);

#if !UE_BUILD_SHIPPING
    USkeletalMeshComponent* ActiveMesh = (bIsLeftHand && IsAkimbo() && LeftWeaponMesh)
        ? LeftWeaponMesh.Get()
        : WeaponMesh.Get();

    const FVector MuzzleLoc = (ActiveMesh && ActiveMesh->DoesSocketExist(CurrentWeaponData.MuzzleLocationName))
        ? ActiveMesh->GetSocketLocation(CurrentWeaponData.MuzzleLocationName)
        : CameraLoc;

    FCollisionQueryParams VisualParams;
    VisualParams.AddIgnoredActor(this);
    VisualParams.AddIgnoredActor(OwnerCharacter);
    VisualParams.bTraceComplex = false;
#endif

    for (int32 i = 0; i < RequestedShots; ++i)
    {
        float CurrentSpreadRad = SpreadRadians;
        if (i == 1 && CurrentSpreadRad < MinDoubleTapDivergenceRad)
        {
            CurrentSpreadRad = MinDoubleTapDivergenceRad;
        }

        FVector ShootDir = AimDir;
        if (CurrentSpreadRad > 0.f)
        {
            ShootDir = FMath::VRandCone(AimDir, CurrentSpreadRad);
        }

        ShotDirections.Add(ShootDir);

#if !UE_BUILD_SHIPPING
        const FVector TraceEnd = CameraLoc + (ShootDir * CurrentWeaponData.MaxRange);
        FHitResult VisualHit;
        const bool bHit = GetWorld()->LineTraceSingleByChannel(
            VisualHit,
            CameraLoc,
            TraceEnd,
            ECollisionChannel::ECC_Bullet,
            VisualParams
        );

        const FVector ImpactPoint = bHit ? VisualHit.ImpactPoint : TraceEnd;
        DrawDebugLine(GetWorld(), MuzzleLoc, ImpactPoint, bIsLeftHand ? FColor::Cyan : FColor::Green, false, 1.5f, 0, 1.0f);
#endif
    }

    Server_ProcessShot(CameraLoc, ShotDirections, bIsLeftHand);

    const bool bCanUseReserveEnd = (!bIsInfiniteNow && CanFireFromReserve());
    const bool bThisHandEmpty = (ActiveClipAmmo <= 0 && !bIsInfiniteNow && !bCanUseReserveEnd);
    const bool bBothEmpty = (CurrentAmmo <= 0 && (!IsAkimbo() || LeftCurrentAmmo <= 0) && !bIsInfiniteNow && !bCanUseReserveEnd);
    const bool bBurstFinished = (CurrentWeaponData.FireMode == EWeaponFireMode::Burst && ActiveBurstLeft <= 0);

    if (bBothEmpty)
    {
        ForceStopFire();
        Reload();
    }
    else if (bThisHandEmpty || bBurstFinished || CurrentWeaponData.FireMode == EWeaponFireMode::Single)
    {
        ActiveBurstLeft = 0;
        bIsLeftHand ? StopLeftFire() : StopFire();
    }
}

void ABaseWeapon::Server_ProcessShot_Implementation(
    FVector_NetQuantize CameraLocation,
    const TArray<FVector_NetQuantizeNormal>& ShotDirections,
    bool bIsLeftHand)
{
    if (!OwnerCharacter) return;
    if (bIsLeftHand && !IsAkimbo()) return;

    // Agar server hata esta la reload-da bet, teq reject bka
    if (bIsReloading)
    {
        Client_ForceSyncAmmo(CurrentAmmo, LeftCurrentAmmo, ReserveAmmo);
        return;
    }

    int32& ActiveClipAmmo = (bIsLeftHand && IsAkimbo()) ? LeftCurrentAmmo : CurrentAmmo;
    float& ActiveServerNextTime = bIsLeftHand ? LeftServerNextAllowedFireTime : ServerNextAllowedFireTime;

    const float CurrentTime = GetWorld()->GetTimeSeconds();
    const float EffectiveFireRate = GetEffectiveFireRate();
    const int32 MaxAllowedShots = OwnerCharacter->HasDoubleTap() ? 2 : 1;

    if (ShotDirections.Num() == 0 || ShotDirections.Num() > MaxAllowedShots)
    {
        Client_ForceSyncAmmo(CurrentAmmo, LeftCurrentAmmo, ReserveAmmo);
        return;
    }

    const bool bIsInfiniteAmmoNow = IsInfiniteAmmoActive();
    const bool bUseReserve = (!bIsInfiniteAmmoNow && CanFireFromReserve());
    if (!OwnerCharacter->IsLocallyControlled() && !bIsInfiniteAmmoNow && !bUseReserve && ActiveClipAmmo <= 0)
    {
        Client_ForceSyncAmmo(CurrentAmmo, LeftCurrentAmmo, ReserveAmmo);
        return;
    }

    const float Tolerance = FMath::Max(0.08f, EffectiveFireRate * 0.25f);
    if (CurrentTime < (ActiveServerNextTime - Tolerance))
    {
        Client_ForceSyncAmmo(CurrentAmmo, LeftCurrentAmmo, ReserveAmmo);
        return;
    }

    FVector ProjSpawnLocation = FVector::ZeroVector;
    FVector ProjLaunchDirection = FVector::ZeroVector;
    if (CurrentWeaponData.bIsProjectileWeapon)
    {
        if (!CurrentWeaponData.ProjectileClass ||
            !BuildServerProjectileLaunch(
                CameraLocation,
                ShotDirections[0].GetSafeNormal(),
                CurrentWeaponData.MaxRange,
                ProjSpawnLocation,
                ProjLaunchDirection))
        {
            Client_ForceSyncAmmo(CurrentAmmo, LeftCurrentAmmo, ReserveAmmo);
            return;
        }
    }

    if (!OwnerCharacter->IsLocallyControlled())
    {
        if (!bIsInfiniteAmmoNow)
        {
            if (bUseReserve)
            {
                ReserveAmmo = FMath::Max(0, ReserveAmmo - 1);
                MARK_PROPERTY_DIRTY_FROM_NAME(ABaseWeapon, ReserveAmmo, this);
            }
            else
            {
                ActiveClipAmmo = FMath::Max(0, ActiveClipAmmo - 1);
                if (bIsLeftHand && IsAkimbo())
                {
                    MARK_PROPERTY_DIRTY_FROM_NAME(ABaseWeapon, LeftCurrentAmmo, this);
                }
                else
                {
                    MARK_PROPERTY_DIRTY_FROM_NAME(ABaseWeapon, CurrentAmmo, this);
                }
            }
        }

        BurstCounter = (BurstCounter >= 255) ? 1 : (BurstCounter + 1);
        MARK_PROPERTY_DIRTY_FROM_NAME(ABaseWeapon, BurstCounter, this);

        if (GetNetMode() != NM_DedicatedServer)
        {
            OnRep_BurstCounter();
        }
    }

    ActiveServerNextTime = FMath::Max(ActiveServerNextTime, CurrentTime) + EffectiveFireRate;

    if (CurrentWeaponData.bIsProjectileWeapon)
    {
        const int32 ProjectileId = NextVisualProjectileId++;
        if (NextVisualProjectileId <= 0)
        {
            NextVisualProjectileId = 1;
        }

        const FTransform SpawnTransform(ProjLaunchDirection.Rotation(), ProjSpawnLocation);
        APawn* InstigatorPawn = OwnerCharacter;

        AWeaponProjectile* ServerProjectile = GetWorld()->SpawnActorDeferred<AWeaponProjectile>(
            CurrentWeaponData.ProjectileClass,
            SpawnTransform,
            this,
            InstigatorPawn,
            ESpawnActorCollisionHandlingMethod::AlwaysSpawn
        );

        if (!ServerProjectile)
        {
            return;
        }

        ServerProjectile->InitAuthoritativeProjectile(
            ProjLaunchDirection,
            CurrentWeaponData.ProjectileSpeed,
            CurrentWeaponData.ProjectileGravityScale,
            Damage,
            CurrentWeaponData.SplashDamage,
            CurrentWeaponData.ExplosionRadius,
            CurrentWeaponData.SelfDamage,
            CurrentWeaponData.MaxRange,
            this,
            OwnerCharacter,
            InstigatorPawn,
            ProjectileId
        );

        Multicast_SpawnVisualProjectile(
            CurrentWeaponData.ProjectileClass,
            ProjSpawnLocation,
            ProjLaunchDirection,
            CurrentWeaponData.ProjectileSpeed,
            CurrentWeaponData.ProjectileGravityScale,
            CurrentWeaponData.MaxRange,
            ProjectileId
        );

        ServerProjectile->FinishSpawning(SpawnTransform);
        return;
    }

    for (const FVector_NetQuantizeNormal& Dir : ShotDirections)
    {
        ProcessShotLogic(CameraLocation, Dir);
    }
}

void ABaseWeapon::ProcessShotLogic(const FVector& TraceStart, const FVector& ShootDir)
{
    UWorld* World = GetWorld();
    if (!HasAuthority() || !OwnerCharacter || !World) return;

    const FVector TraceEnd = TraceStart + (ShootDir * CurrentWeaponData.MaxRange);

    FCollisionQueryParams Params;
    Params.AddIgnoredActor(this);
    Params.AddIgnoredActor(OwnerCharacter);
    Params.bReturnPhysicalMaterial = true;
    Params.bTraceComplex = false;

    AController* InstigatorController = OwnerCharacter->GetController();
    TSubclassOf<UDamageType> DamageTypeClass = UDamageType::StaticClass();

    TArray<FHitResult> HitResults;
    World->LineTraceMultiByChannel(HitResults, TraceStart, TraceEnd, ECollisionChannel::ECC_Bullet, Params);

    TArray<AActor*, TInlineAllocator<8>> AlreadyHitActors;
    int32 PenCount = 0;
    const int32 MaxPen = FMath::Max(1, CurrentWeaponData.MaxZombiePenetration);

    for (const FHitResult& Hit : HitResults)
    {
        AActor* HitActor = Hit.GetActor();
        if (!HitActor) continue;

        IDamageableInterface* Damageable = Cast<IDamageableInterface>(HitActor);
        if (!Damageable)
        {
            if (Hit.bBlockingHit) break;
            continue;
        }

        if (!Damageable->CanReceiveWeaponDamage())
        {
            continue;
        }

        if (AlreadyHitActors.Contains(HitActor)) continue;
        AlreadyHitActors.Add(HitActor);

        const float FinalDamage = CalculateDamageBySurface(Hit);

        UGameplayStatics::ApplyPointDamage(
            HitActor,
            FinalDamage,
            ShootDir,
            Hit,
            InstigatorController,
            this,
            DamageTypeClass
        );

        PenCount++;
        if (PenCount >= MaxPen) break;
    }
}

void ABaseWeapon::Client_ForceSyncAmmo_Implementation(int32 CurrentAmmoSync, int32 LeftCurrentAmmoSync, int32 ReserveAmmoSync)
{
    CurrentAmmo = CurrentAmmoSync;
    LeftCurrentAmmo = LeftCurrentAmmoSync;
    ReserveAmmo = ReserveAmmoSync;
    OnAmmoChanged.ExecuteIfBound(CurrentAmmo, LeftCurrentAmmo, ReserveAmmo);
}

void ABaseWeapon::PlayLocalHitEffects(const FHitResult& LocalHit)
{
    // UGameplayStatics::SpawnEmitterAtLocation(GetWorld(), BloodEffect, LocalHit.ImpactPoint);
}

void ABaseWeapon::OnRep_BurstCounter()
{
    PlayWeaponEffects();
}

void ABaseWeapon::PlayWeaponEffects()
{
    // VFX & SFX
}

// -----------------------------------------------------

void ABaseWeapon::ApplyRecoilAndCameraShake()
{
    if (!OwnerController || !OwnerCharacter || !OwnerCharacter->IsLocallyControlled()) return;

    if (UGobbleGumComponent* GumComp = GetCachedGobbleComponents())
    {
        if (GumComp->HasDeadEye())
        {
            return;
        }
    }

    const bool bHasSteadyHand = OwnerCharacter->HasSteadyHand();

    if (CurrentWeaponData.FireCameraShake)
    {
        const float ShakeScale = bHasSteadyHand ? 0.5f : 1.0f;
        OwnerController->ClientStartCameraShake(CurrentWeaponData.FireCameraShake, ShakeScale);
    }

    if (!RecoilComponent)
    {
        CacheRecoil();
    }

    if (RecoilComponent)
    {
        float Multiplier = (HamaComponent && HamaComponent->IsAiming()) ? CurrentWeaponData.AimRecoilMultiplier : 1.0f;

        if (bHasSteadyHand)
        {
            Multiplier *= 0.5f;
        }

        RecoilComponent->AddRecoil(
            CurrentWeaponData.RecoilPitchCurve,
            ShotsFiredInBurst,
            Multiplier,
            CurrentWeaponData.RecoilRandomness,
            CurrentWeaponData.RecoilRecoverySpeed
        );

        ShotsFiredInBurst++;
    }
}

URecoilComponent* ABaseWeapon::CacheRecoil()
{
    if (RecoilComponent) return RecoilComponent;

    if (OwnerController)
    {
        RecoilComponent = OwnerController->FindComponentByClass<URecoilComponent>();
    }

    return RecoilComponent;
}

ALastStandLegacyGameState* ABaseWeapon::GetGameStateCache() const
{
    if (ALastStandLegacyGameState* CachedGS = GSCache.Get())
    {
        return CachedGS;
    }

    if (UWorld* World = GetWorld())
    {
        ALastStandLegacyGameState* GS = World->GetGameState<ALastStandLegacyGameState>();
        GSCache = GS;
        return GS;
    }

    return nullptr;
}

UGobbleGumComponent* ABaseWeapon::GetCachedGobbleComponents() const
{
    if (!CachedGobbleGumComp)
    {
        UWorld* World = GetWorld();
        if (World && OwnerCharacter)
        {
            CachedGobbleGumComp = OwnerCharacter->FindComponentByClass<UGobbleGumComponent>();
        }
    }

    return CachedGobbleGumComp;
}

bool ABaseWeapon::HasAmmo() const
{
    return CurrentAmmo > 0 || (IsAkimbo() && LeftCurrentAmmo > 0) || ReserveAmmo > 0;
}

bool ABaseWeapon::NeedsAmmo() const
{
    return  (ReserveAmmo < CurrentWeaponData.MaxReserveAmmo);
}

void ABaseWeapon::AddReserveAmmo(int32 MaxClipAmmo)
{
    if (!HasAuthority() || MaxClipAmmo <= 0 || ReserveAmmo >= CurrentWeaponData.MaxReserveAmmo) return;

    ReserveAmmo = FMath::Clamp(ReserveAmmo + MaxClipAmmo, 0, CurrentWeaponData.MaxReserveAmmo);
    MARK_PROPERTY_DIRTY_FROM_NAME(ABaseWeapon, ReserveAmmo, this);

    FlushNetDormancy();

    const bool bEquipped = IsEquipped();

    if (bEquipped && OwnerCharacter && OwnerCharacter->IsLocallyControlled())
    {
        OnAmmoChanged.ExecuteIfBound(CurrentAmmo, LeftCurrentAmmo, ReserveAmmo);

        if (CurrentAmmo <= 0 && (!IsAkimbo() || LeftCurrentAmmo <= 0))
        {
            if (OwnerCharacter->IsSprinting()) OwnerCharacter->StopSprint();
            Reload();
        }
    }

    if (bEquipped && OwnerCharacter && !OwnerCharacter->IsLocallyControlled())
    {
        Client_SyncReserveAmmo(ReserveAmmo);
    }
}

void ABaseWeapon::Client_SyncReserveAmmo_Implementation(int32 AmmoToReserve)
{
    ReserveAmmo = AmmoToReserve;
    OnAmmoChanged.ExecuteIfBound(CurrentAmmo, LeftCurrentAmmo, ReserveAmmo);

    if (CurrentAmmo <= 0 && (!IsAkimbo() || LeftCurrentAmmo <= 0))
    {
        if (OwnerCharacter && OwnerCharacter->IsSprinting()) OwnerCharacter->StopSprint();
        Reload();
    }
}

void ABaseWeapon::ResetDownedAmmo(bool bIsFallbackWeapon)
{
    if (!HasAuthority()) return;

    const int32 DefaultStart = (CurrentWeaponData.InitialReserveAmmo >= 0)
        ? CurrentWeaponData.InitialReserveAmmo
        : CurrentWeaponData.MaxReserveAmmo;
    const int32 ClipCap = FMath::Max(0, MaxAmmoInClip);
    const int32 MaxReserve = FMath::Max(0, CurrentWeaponData.MaxReserveAmmo);
    const bool bWeaponIsAkimbo = IsAkimbo();
    const bool bBothClipsEmpty = (CurrentAmmo <= 0 && (!bWeaponIsAkimbo || LeftCurrentAmmo <= 0));

    const int32 OldCurrent = CurrentAmmo;
    const int32 OldLeft = LeftCurrentAmmo;
    const int32 OldReserve = ReserveAmmo;

    if (bIsFallbackWeapon || (bBothClipsEmpty && ReserveAmmo <= 0))
    {
        CurrentAmmo = FMath::Clamp(DefaultStart, 0, ClipCap);
        int32 Remaining = FMath::Max(0, DefaultStart - CurrentAmmo);

        LeftCurrentAmmo = bWeaponIsAkimbo ? FMath::Clamp(Remaining, 0, ClipCap) : 0;
        Remaining = FMath::Max(0, Remaining - LeftCurrentAmmo);

        ReserveAmmo = FMath::Clamp(Remaining, 0, MaxReserve);
    }
    else if (bBothClipsEmpty && ReserveAmmo > 0)
    {
        const int32 RightToChamber = FMath::Min(ClipCap, ReserveAmmo);
        CurrentAmmo = RightToChamber;
        ReserveAmmo -= RightToChamber;

        if (bWeaponIsAkimbo && ReserveAmmo > 0)
        {
            const int32 LeftToChamber = FMath::Min(ClipCap, ReserveAmmo);
            LeftCurrentAmmo = LeftToChamber;
            ReserveAmmo -= LeftToChamber;
        }
    }

    bool bChanged = false;
    if (CurrentAmmo != OldCurrent)
    {
        MARK_PROPERTY_DIRTY_FROM_NAME(ABaseWeapon, CurrentAmmo, this);
        bChanged = true;
    }
    if (LeftCurrentAmmo != OldLeft)
    {
        MARK_PROPERTY_DIRTY_FROM_NAME(ABaseWeapon, LeftCurrentAmmo, this);
        bChanged = true;
    }
    if (ReserveAmmo != OldReserve)
    {
        MARK_PROPERTY_DIRTY_FROM_NAME(ABaseWeapon, ReserveAmmo, this);
        bChanged = true;
    }

    if (!bChanged) return;

    FlushNetDormancy();

    if (OwnerCharacter)
    {
        if (OwnerCharacter->IsLocallyControlled())
        {
            OnAmmoChanged.ExecuteIfBound(CurrentAmmo, LeftCurrentAmmo, ReserveAmmo);
        }
        else
        {
            Client_ForceSyncAmmo(CurrentAmmo, LeftCurrentAmmo, ReserveAmmo);
        }
    }
}

void ABaseWeapon::Client_SyncDownedAmmo_Implementation(int32 NewCurrentAmmo, int32 NewReserveAmmo)
{
    CurrentAmmo = NewCurrentAmmo;
    ReserveAmmo = NewReserveAmmo;
    OnAmmoChanged.ExecuteIfBound(CurrentAmmo, LeftCurrentAmmo, ReserveAmmo);
}

UAnimSequence* ABaseWeapon::GetAimSequence() const
{
    if (UAnimSequence* Anim = CurrentWeaponData.AimSequence.Get())
    {
        return Anim;
    }

    if (!CurrentWeaponData.AimSequence.IsNull())
    {
        FString DebugMsg = FString::Printf(TEXT("[%s] AimSequence missing from Preload! Synchronous load triggered."), *GetName());
        if (GEngine)
        {
            GEngine->AddOnScreenDebugMessage(-1, 5.0f, FColor::Yellow, DebugMsg);
        }

        return CurrentWeaponData.AimSequence.LoadSynchronous();
    }
    return nullptr;
}

UAnimSequence* ABaseWeapon::GetWeaponIdle() const
{
    if (UAnimSequence* Anim = CurrentWeaponData.WeaponIdle.Get())
    {
        return Anim;
    }

    if (!CurrentWeaponData.WeaponIdle.IsNull())
    {
        FString DebugMsg = FString::Printf(TEXT("[%s] WeaponIdle missing from Preload! Synchronous load triggered."), *GetName());

        if (GEngine)
        {
            GEngine->AddOnScreenDebugMessage(-1, 5.0f, FColor::Yellow, DebugMsg);
        }

        return CurrentWeaponData.WeaponIdle.LoadSynchronous();
    }
    return nullptr;
}

UAnimSequence* ABaseWeapon::GetWeaponSprint() const
{
    if (UAnimSequence* Anim = CurrentWeaponData.WeaponSprint.Get())
    {
        return Anim;
    }

    if (!CurrentWeaponData.WeaponSprint.IsNull())
    {
        FString DebugMsg = FString::Printf(TEXT("[%s] WeaponSprint missing from Preload! Synchronous load triggered."), *GetName());

        if (GEngine)
        {
            GEngine->AddOnScreenDebugMessage(-1, 5.0f, FColor::Yellow, DebugMsg);
        }

        return CurrentWeaponData.WeaponSprint.LoadSynchronous();
    }
    return nullptr;
}

UAimOffsetBlendSpace1D* ABaseWeapon::GetAimOffsetAsset() const
{
    if (UAimOffsetBlendSpace1D* AO = CurrentWeaponData.AimOffsetAsset.Get())
    {
        return AO;
    }

    if (!CurrentWeaponData.AimOffsetAsset.IsNull())
    {
        FString DebugMsg = FString::Printf(TEXT("[%s] AimOffsetAsset missing from Preload! Synchronous load triggered."), *GetName());

        if (GEngine)
        {
            GEngine->AddOnScreenDebugMessage(-1, 5.0f, FColor::Yellow, DebugMsg);
        }

        return CurrentWeaponData.AimOffsetAsset.LoadSynchronous();
    }
    return nullptr;
}

UAnimMontage* ABaseWeapon::GetReloadMontage() const
{
    if (UAnimMontage* Montage = CurrentWeaponData.ReloadMontage.Get())
    {
        return Montage;
    }

    if (!CurrentWeaponData.ReloadMontage.IsNull())
    {
#if !UE_BUILD_SHIPPING
        if (GEngine)
        {
            GEngine->AddOnScreenDebugMessage(-1, 5.0f, FColor::Yellow,
                FString::Printf(TEXT("[%s] ReloadMontage missing from Preload! Synchronous load triggered."), *GetName()));
        }
#endif
        return CurrentWeaponData.ReloadMontage.LoadSynchronous();
    }
    return nullptr;
}

// ------------------- RELOAD REFACTOR -------------------

void ABaseWeapon::SetWeaponNetActive(bool bActive)
{
    if (!HasAuthority()) return;

    if (bActive)
    {
        SetNetDormancy(DORM_Awake);
        SetNetUpdateFrequency(20.0f); // یان 30.0f بۆ چەکی زۆر خێرا
        SetMinNetUpdateFrequency(5.0f);
        FlushNetDormancy();
    }
    else
    {
        SetNetUpdateFrequency(2.0f);
        SetMinNetUpdateFrequency(1.0f);
        SetNetDormancy(DORM_DormantAll);
    }
}

bool ABaseWeapon::IsEquipped() const
{
    if (!OwnerCharacter) return false;
    return OwnerCharacter->GetCurrentWeapon() == this;
}

void ABaseWeapon::RefillAmmo()
{
    if (!HasAuthority()) return;

    const bool bBothClipsEmpty = (CurrentAmmo <= 0 && (!IsAkimbo() || LeftCurrentAmmo <= 0));
    const bool bWasEmpty = (bBothClipsEmpty && ReserveAmmo <= 0);

    FlushNetDormancy();

    ReserveAmmo = CurrentWeaponData.MaxReserveAmmo;
    MARK_PROPERTY_DIRTY_FROM_NAME(ABaseWeapon, ReserveAmmo, this);

    const bool bEquipped = IsEquipped();

    if (bEquipped && OwnerCharacter && OwnerCharacter->IsLocallyControlled())
    {
        OnAmmoChanged.ExecuteIfBound(CurrentAmmo, LeftCurrentAmmo, ReserveAmmo);

        if (bWasEmpty || bBothClipsEmpty)
        {
            if (OwnerCharacter->IsSprinting()) OwnerCharacter->StopSprint();
            Reload();
        }
    }

    if (OwnerCharacter && !OwnerCharacter->IsLocallyControlled())
    {
        Client_OnAmmoRefilled(bWasEmpty, bEquipped, ReserveAmmo);
    }
}

void ABaseWeapon::Client_OnAmmoRefilled_Implementation(bool bWasEmpty, bool bIsCurrentWeapon, int32 NewReserveAmmo)
{
    if (!OwnerCharacter || !OwnerCharacter->IsLocallyControlled()) return;
   
    ReserveAmmo = NewReserveAmmo;

    if (!bIsCurrentWeapon || !IsEquipped()) return;
  
    OnAmmoChanged.ExecuteIfBound(CurrentAmmo, LeftCurrentAmmo, ReserveAmmo);

    if (bWasEmpty || (CurrentAmmo <= 0 && (!IsAkimbo() || LeftCurrentAmmo <= 0)))
    {
        if (OwnerCharacter->IsSprinting()) OwnerCharacter->StopSprint();
        Reload();
    }
}

float ABaseWeapon::GetCalculatedReloadTime() const
{
    UAnimMontage* ReloadMontage = GetReloadMontage();
    float BaseTime = ReloadMontage ? ReloadMontage->GetPlayLength() : CurrentWeaponData.DefaultReloadTime;

    bool bHasFastReload = OwnerCharacter && OwnerCharacter->HasFastHands();

    return bHasFastReload ? (BaseTime / 2.0f) : BaseTime;
}

void ABaseWeapon::Reload()
{
    const bool bBothClipsEmpty = (CurrentAmmo <= 0 && (!IsAkimbo() || LeftCurrentAmmo <= 0));
    const bool bBothClipsFull = (CurrentAmmo >= MaxAmmoInClip && (!IsAkimbo() || LeftCurrentAmmo >= MaxAmmoInClip));

    if (ReserveAmmo <= 0)
    {
        if (bBothClipsEmpty && OwnerCharacter && OwnerCharacter->IsLocallyControlled())
        {
            OwnerCharacter->AutoSwapToAvailableWeapon();
        }
        return;
    }

    if (bBothClipsFull || !IsEquipped() || bIsReloading || !OwnerCharacter || !OwnerCharacter->IsLocallyControlled())
    {
        return;
    }

    // لەسەر Host پێشتر bIsReloading ناکەینە true تا مەرجەکانی سێرڤەر دەربچن
    if (HasAuthority())
    {
        ServerReload_Implementation();
        return;
    }

    GetWorldTimerManager().ClearTimer(ReloadTimerHandle);
    bIsReloading = true;
    ForceStopFire();

    const float FinalReloadTime = GetCalculatedReloadTime();
    if (UAnimMontage* ReloadMontage = GetReloadMontage())
    {
        const float PlayRate = (FinalReloadTime < ReloadMontage->GetPlayLength()) ? 2.0f : 1.0f;
        OwnerCharacter->PlayAnimMontage(ReloadMontage, PlayRate);
    }

    ServerReload();
    GetWorldTimerManager().SetTimer(ReloadTimerHandle, this, &ABaseWeapon::Local_ReloadComplete, FinalReloadTime, false);
}

void ABaseWeapon::ServerReload_Implementation()
{
    if (!OwnerCharacter || bIsReloading) return;

    const bool bBothClipsFull = (CurrentAmmo >= MaxAmmoInClip && (!IsAkimbo() || LeftCurrentAmmo >= MaxAmmoInClip));
    if (!OwnerCharacter->SetCanInteract() || !IsEquipped() || ReserveAmmo <= 0 || bBothClipsFull)
    {
        if (!OwnerCharacter->IsLocallyControlled())
        {
            Client_CancelReload();
            Client_ForceSyncAmmo(CurrentAmmo, LeftCurrentAmmo, ReserveAmmo);
        }
        return;
    }

    bIsReloading = true;
    MARK_PROPERTY_DIRTY_FROM_NAME(ABaseWeapon, bIsReloading, this);
    ForceStopFire();

    const float FinalReloadTime = GetCalculatedReloadTime();
    if (OwnerCharacter->IsLocallyControlled())
    {
        if (UAnimMontage* ReloadMontage = GetReloadMontage())
        {
            const float PlayRate = (FinalReloadTime < ReloadMontage->GetPlayLength()) ? 2.0f : 1.0f;
            OwnerCharacter->PlayAnimMontage(ReloadMontage, PlayRate);
        }
    }
    else if (GetNetMode() != NM_DedicatedServer)
    {
        OnRep_Reload();
    }

    if (OwnerCharacter->HasElectricCherry())
    {
        OwnerCharacter->TriggerElectricCherry();
    }

    GetWorldTimerManager().ClearTimer(ReloadTimerHandle);
    GetWorldTimerManager().SetTimer(ReloadTimerHandle, this, &ABaseWeapon::Server_ReloadComplete, FinalReloadTime, false);
}

void ABaseWeapon::Local_ReloadComplete()
{
    if (!OwnerCharacter || !OwnerCharacter->IsLocallyControlled()) return;

    const int32 RightToMove = FMath::Min(MaxAmmoInClip - CurrentAmmo, ReserveAmmo);
    CurrentAmmo += RightToMove;
    ReserveAmmo -= RightToMove;

    if (IsAkimbo() && ReserveAmmo > 0)
    {
        const int32 LeftToMove = FMath::Min(MaxAmmoInClip - LeftCurrentAmmo, ReserveAmmo);
        LeftCurrentAmmo += LeftToMove;
        ReserveAmmo -= LeftToMove;
    }

    bIsReloading = false;
    OnAmmoChanged.ExecuteIfBound(CurrentAmmo, LeftCurrentAmmo, ReserveAmmo);

    if (IsAutomatic())
    {
        if (OwnerCharacter->bIsFireButtonHold) StartFire();
        if (IsAkimbo() && OwnerCharacter->bIsAimButtonHold) StartLeftFire();
    }
}

void ABaseWeapon::Server_ReloadComplete()
{
    if (!HasAuthority() || !bIsReloading || !OwnerCharacter) return;

    const int32 RightToMove = FMath::Min(MaxAmmoInClip - CurrentAmmo, ReserveAmmo);
    CurrentAmmo += RightToMove;
    ReserveAmmo -= RightToMove;

    FlushNetDormancy();

    if (IsAkimbo() && ReserveAmmo > 0)
    {
        const int32 LeftToMove = FMath::Min(MaxAmmoInClip - LeftCurrentAmmo, ReserveAmmo);
        LeftCurrentAmmo += LeftToMove;
        ReserveAmmo -= LeftToMove;
    }

    bIsReloading = false;

    MARK_PROPERTY_DIRTY_FROM_NAME(ABaseWeapon, CurrentAmmo, this);
    MARK_PROPERTY_DIRTY_FROM_NAME(ABaseWeapon, LeftCurrentAmmo, this);
    MARK_PROPERTY_DIRTY_FROM_NAME(ABaseWeapon, ReserveAmmo, this);
    MARK_PROPERTY_DIRTY_FROM_NAME(ABaseWeapon, bIsReloading, this);

    if (OwnerCharacter)
    {
        if (OwnerCharacter->IsLocallyControlled())
        {
            OnAmmoChanged.ExecuteIfBound(CurrentAmmo, LeftCurrentAmmo, ReserveAmmo);
            if (IsAutomatic())
            {
                if (OwnerCharacter->bIsFireButtonHold) StartFire();
                if (IsAkimbo() && OwnerCharacter->bIsAimButtonHold) StartLeftFire();
            }
        }
        else
        {
            Client_ForceSyncAmmo(CurrentAmmo, LeftCurrentAmmo, ReserveAmmo);
            OnRep_Reload();
        }
    }
}

void ABaseWeapon::StopReloadLocal()
{
    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(ReloadTimerHandle);
    }

    bIsReloading = false;

    if (GetNetMode() != NM_DedicatedServer && OwnerCharacter)
    {
        if (USkeletalMeshComponent* MeshComp = OwnerCharacter->GetMesh())
        {
            if (UAnimInstance* AnimInst = MeshComp->GetAnimInstance())
            {
                if (UAnimMontage* ReloadMontage = GetReloadMontage())
                {
                    AnimInst->Montage_Stop(0.2f, ReloadMontage);
                }
            }
        }
    }
}

void ABaseWeapon::CancelReload()
{
    UWorld* World = GetWorld();
    const bool bTimerActive = World && World->GetTimerManager().IsTimerActive(ReloadTimerHandle);
    if (!bIsReloading && !bTimerActive)
    {
        return;
    }

    StopReloadLocal();

    if (HasAuthority())
    {
        FlushNetDormancy();
        MARK_PROPERTY_DIRTY_FROM_NAME(ABaseWeapon, bIsReloading, this);
    }

    if (!OwnerCharacter) return;

    if (OwnerCharacter->IsLocallyControlled() && !HasAuthority())
    {
        Server_CancelReload();
    }
    else if (HasAuthority() && !OwnerCharacter->IsLocallyControlled())
    {
        Client_CancelReload();

        if (GetNetMode() != NM_DedicatedServer)
        {
            OnRep_Reload();
        }
    }
}

void ABaseWeapon::Client_CancelReload_Implementation()
{
    StopReloadLocal();
}

void ABaseWeapon::Server_CancelReload_Implementation()
{
    UWorld* World = GetWorld();
    const bool bTimerActive = World && World->GetTimerManager().IsTimerActive(ReloadTimerHandle);
    if (!bIsReloading && !bTimerActive)
    {
        return;
    }

    StopReloadLocal();
    FlushNetDormancy();
    MARK_PROPERTY_DIRTY_FROM_NAME(ABaseWeapon, bIsReloading, this);
  
    if (OwnerCharacter && !OwnerCharacter->IsLocallyControlled() && GetNetMode() != NM_DedicatedServer)
    {
        OnRep_Reload();
    }
}

void ABaseWeapon::RestoreAmmoFromRewind(int32 TargetClipAmmo, int32 TargetReserveAmmo, int32 TargetLeftClipAmmo)
{
    if (!HasAuthority()) return;

    const int32 NewClipAmmo = FMath::Clamp(FMath::Max(CurrentAmmo, TargetClipAmmo), 0, MaxAmmoInClip);
    const int32 NewReserveAmmo = FMath::Clamp(FMath::Max(ReserveAmmo, TargetReserveAmmo), 0, CurrentWeaponData.MaxReserveAmmo);

    const bool bWeaponIsAkimbo = IsAkimbo();
    const int32 NewLeftClipAmmo = bWeaponIsAkimbo
        ? FMath::Clamp(FMath::Max(LeftCurrentAmmo, TargetLeftClipAmmo), 0, MaxAmmoInClip)
        : LeftCurrentAmmo;

    const bool bClipIncreased = (NewClipAmmo > CurrentAmmo) || (bWeaponIsAkimbo && NewLeftClipAmmo > LeftCurrentAmmo);
    if (bIsReloading && (NewClipAmmo >= MaxAmmoInClip || bClipIncreased))
    {
        CancelReload();
    }

    bool bChanged = false;

    if (CurrentAmmo != NewClipAmmo)
    {
        CurrentAmmo = NewClipAmmo;
        MARK_PROPERTY_DIRTY_FROM_NAME(ABaseWeapon, CurrentAmmo, this);
        bChanged = true;
    }

    if (bWeaponIsAkimbo && LeftCurrentAmmo != NewLeftClipAmmo)
    {
        LeftCurrentAmmo = NewLeftClipAmmo;
        MARK_PROPERTY_DIRTY_FROM_NAME(ABaseWeapon, LeftCurrentAmmo, this);
        bChanged = true;
    }

    if (ReserveAmmo != NewReserveAmmo)
    {
        ReserveAmmo = NewReserveAmmo;
        MARK_PROPERTY_DIRTY_FROM_NAME(ABaseWeapon, ReserveAmmo, this);
        bChanged = true;
    }

    if (bChanged)
    {
        FlushNetDormancy();

        if (OwnerCharacter)
        {
            if (OwnerCharacter->IsLocallyControlled())
            {
                OnAmmoChanged.ExecuteIfBound(CurrentAmmo, LeftCurrentAmmo, ReserveAmmo);
            }
            else
            {
                Client_ForceSyncAmmo(CurrentAmmo, LeftCurrentAmmo, ReserveAmmo);
            }
        }
    }
}

void ABaseWeapon::OnRep_Reload()
{
    if (!OwnerCharacter || OwnerCharacter->IsLocallyControlled()) return;

    USkeletalMeshComponent* MeshComp = OwnerCharacter->GetMesh();
    if (!MeshComp) return;

    UAnimInstance* AnimInstance = MeshComp->GetAnimInstance();
    if (!AnimInstance) return;

    UAnimMontage* ReloadMontage = GetReloadMontage();
    if (!ReloadMontage) return;

    if (bIsReloading)
    {
        float PlayRate = (GetCalculatedReloadTime() < ReloadMontage->GetPlayLength()) ? 2.0f : 1.0f;
        AnimInstance->Montage_Play(ReloadMontage, PlayRate);
    }
    else
    {
        AnimInstance->Montage_Stop(0.2f, ReloadMontage);
    }
}

bool ABaseWeapon::BuildServerProjectileLaunch(
    const FVector& CameraLocation,
    const FVector& CameraDirection,
    float MaxRange,
    FVector& OutSpawnLocation,
    FVector& OutLaunchDirection) const
{
    UWorld* World = GetWorld();
    if (!World || !OwnerCharacter || !WeaponMesh)
    {
        return false;
    }

    const FVector SafeCameraDirection = CameraDirection.GetSafeNormal();
    if (SafeCameraDirection.IsNearlyZero() || MaxRange <= 0.f)
    {
        return false;
    }

    const FName MuzzleSocketName = CurrentWeaponData.MuzzleLocationName;
    if (MuzzleSocketName.IsNone() || !WeaponMesh->DoesSocketExist(MuzzleSocketName))
    {
        UE_LOG(LogTemp, Error, TEXT("Launcher: Muzzle socket '%s' not found on WeaponMesh!"), *MuzzleSocketName.ToString());
        return false;
    }

    const FVector MuzzleLocation = WeaponMesh->GetSocketLocation(MuzzleSocketName);

    FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(LauncherAimTrace), true);
    QueryParams.AddIgnoredActor(this);
    QueryParams.AddIgnoredActor(OwnerCharacter);

    // 1. Camera aim trace.
    const FVector TraceEnd = CameraLocation + SafeCameraDirection * MaxRange;
    FHitResult AimHit;
    const bool bAimHit = World->LineTraceSingleByChannel(
        AimHit,
        CameraLocation,
        TraceEnd,
        ECC_Visibility,
        QueryParams
    );

    const FVector AimPoint = bAimHit ? AimHit.ImpactPoint : TraceEnd;

    // 2. Aim from Muzzle to AimPoint.
    OutLaunchDirection = (AimPoint - MuzzleLocation).GetSafeNormal();
    if (OutLaunchDirection.IsNearlyZero())
    {
        OutLaunchDirection = SafeCameraDirection;
    }

    // 3. Check obstruction between Camera and Muzzle.
    const FVector CameraToMuzzle = (MuzzleLocation - CameraLocation).GetSafeNormal();
    if (CameraToMuzzle.IsNearlyZero())
    {
        OutSpawnLocation = MuzzleLocation;
        return true;
    }

    FHitResult ObstructionHit;
    const FCollisionShape ProjectileShape = FCollisionShape::MakeSphere(8.f);
    const bool bMuzzleBlocked = World->SweepSingleByChannel(
        ObstructionHit,
        CameraLocation,
        MuzzleLocation,
        FQuat::Identity,
        ECC_Visibility,
        ProjectileShape,
        QueryParams
    );

    OutSpawnLocation = bMuzzleBlocked
        ? (ObstructionHit.Location - CameraToMuzzle * 2.f)
        : MuzzleLocation;

    return true;
}

void ABaseWeapon::UnregisterVisualProjectile(
    int32 ProjectileId,
    const AWeaponProjectile* Projectile)
{
    if (TWeakObjectPtr<AWeaponProjectile>* Found = LocalVisualProjectiles.Find(ProjectileId))
    {
        if (!Found->IsValid() || Found->Get() == Projectile)
        {
            LocalVisualProjectiles.Remove(ProjectileId);
        }
    }
}

void ABaseWeapon::Multicast_SpawnVisualProjectile_Implementation(
    TSubclassOf<AWeaponProjectile> ProjectileClass,
    FVector_NetQuantize SpawnLocation,
    FVector_NetQuantizeNormal LaunchDirection,
    float ProjectileSpeed,
    float GravityScale,
    float MaxRange,
    int32 ProjectileId)
{
    if (GetNetMode() == NM_DedicatedServer || !GetWorld() || !ProjectileClass)
    {
        return;
    }

    FActorSpawnParameters Params;
    Params.Owner = this;
    Params.Instigator = Cast<APawn>(OwnerCharacter);
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

    const FVector Direction = LaunchDirection;
    AWeaponProjectile* VisualProjectile = GetWorld()->SpawnActor<AWeaponProjectile>(
        ProjectileClass,
        FVector(SpawnLocation),
        Direction.Rotation(),
        Params
    );

    if (!VisualProjectile)
    {
        return;
    }

    VisualProjectile->InitVisualProjectile(
        Direction,
        ProjectileSpeed,
        GravityScale,
        MaxRange,
        this,
        ProjectileId
    );

    LocalVisualProjectiles.Add(ProjectileId, VisualProjectile);
}

void ABaseWeapon::NotifyProjectileExploded(
    int32 ProjectileId,
    const FVector& ImpactLocation,
    const FVector& ImpactNormal,
    TSubclassOf<AWeaponProjectile> ProjectileClass)
{
    if (!HasAuthority())
    {
        return;
    }

    Multicast_OnProjectileExplode(
        ProjectileClass,
        ProjectileId,
        ImpactLocation,
        ImpactNormal
    );
}

void ABaseWeapon::Multicast_OnProjectileExplode_Implementation(
    TSubclassOf<AWeaponProjectile> ProjectileClass,
    int32 ProjectileId,
    FVector_NetQuantize ImpactLocation,
    FVector_NetQuantizeNormal ImpactNormal)
{
    if (GetNetMode() == NM_DedicatedServer || !GetWorld())
    {
        return;
    }

    if (TWeakObjectPtr<AWeaponProjectile>* Found = LocalVisualProjectiles.Find(ProjectileId))
    {
        AWeaponProjectile* Visual = Found->Get();
        LocalVisualProjectiles.Remove(ProjectileId);

        if (Visual)
        {
            Visual->PlayImpactVisual(ImpactLocation, ImpactNormal);
            return;
        }
    }

    // Fallback if the unreliable visual spawn RPC was dropped.
    if (!ProjectileClass)
    {
        return;
    }

    FActorSpawnParameters Params;
    Params.Owner = this;
    Params.Instigator = Cast<APawn>(OwnerCharacter);
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

    const FVector Normal = ImpactNormal;
    const FRotator ImpactRotation = Normal.IsNearlyZero() ? FRotator::ZeroRotator : Normal.Rotation();

    AWeaponProjectile* ImpactVisual = GetWorld()->SpawnActor<AWeaponProjectile>(
        ProjectileClass,
        FVector(ImpactLocation),
        ImpactRotation,
        Params
    );

    if (ImpactVisual)
    {
        ImpactVisual->PlayImpactVisual(ImpactLocation, Normal);
    }
}