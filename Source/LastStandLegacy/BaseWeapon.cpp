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
    UpdateCachedReferences();
    InitializeWeaponData();
}

void ABaseWeapon::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    CancelBoltCycle(false);
    Super::EndPlay(EndPlayReason);
}

void ABaseWeapon::OnRep_Owner()
{
    Super::OnRep_Owner();
    UpdateCachedReferences();
}

void ABaseWeapon::UpdateCachedReferences()
{
    AHama* NewOwnerCharacter = Cast<AHama>(GetOwner());
    if (!IsValid(NewOwnerCharacter))
    {
        OwnerCharacter = nullptr;
        HamaComponent = nullptr;
        OwnerController = nullptr;
        RecoilComponent = nullptr;
        CachedGobbleGumComp.Reset();
        CachedGobbleOwner.Reset();
        bGobbleGumSearchCompleted = false;
        return;
    }

    const bool bCharacterChanged = (OwnerCharacter != NewOwnerCharacter);
    OwnerCharacter = NewOwnerCharacter;

    if (bCharacterChanged || !IsValid(HamaComponent))
    {
        HamaComponent = OwnerCharacter->FindComponentByClass<UHamaComponent>();
    }

    APlayerController* NewController = Cast<APlayerController>(OwnerCharacter->GetController());
    if (OwnerController != NewController)
    {
        OwnerController = NewController;
        RecoilComponent = nullptr;
    }

    if (IsValid(OwnerController))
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

    CancelBoltCycle(true);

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

        if (NetDormancy != DORM_Awake)
        {
            FlushNetDormancy();
        }
        ForceNetUpdate();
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

        if (bIsDedicatedServer && CurrentWeaponData.bIsProjectileWeapon)
        {
            WeaponMesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
            WeaponMesh->SetComponentTickEnabled(true);
        }

        if (LeftWeaponMesh)
        {
            if (CurrentWeaponData.bIsAkimbo && Mesh)
            {
                if (LeftWeaponMesh->GetSkeletalMeshAsset() != Mesh)
                {
                    LeftWeaponMesh->SetSkeletalMeshAsset(Mesh);
                }

                if (bIsDedicatedServer)
                {
                    LeftWeaponMesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
                    LeftWeaponMesh->SetComponentTickEnabled(true);
                    LeftWeaponMesh->SetHiddenInGame(true);
                }
                else
                {
                    LeftWeaponMesh->SetHiddenInGame(IsHidden());
                }
            }
            else
            {
                LeftWeaponMesh->SetSkeletalMeshAsset(nullptr);
                LeftWeaponMesh->SetHiddenInGame(true);
                LeftWeaponMesh->SetComponentTickEnabled(false);
            }
        }
    }

    OnWeaponDataInitialized.Broadcast();

    if (!bIsDedicatedServer && IsValid(OwnerCharacter) && OwnerCharacter->IsLocallyControlled() && IsEquipped())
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
    if (!HasAuthority() || !IsValid(NewOwnerCharacter)) return;

    const bool bOwnerChanged = (GetOwner() != NewOwnerCharacter);
    if (bOwnerChanged)
    {
        SetOwner(NewOwnerCharacter);
        SetInstigator(NewOwnerCharacter);
    }

    const AController* CurrentOwnerCtrl = OwnerController;
    if (bOwnerChanged || OwnerCharacter != NewOwnerCharacter || CurrentOwnerCtrl != NewOwnerCharacter->GetController())
    {
        UpdateCachedReferences();
    }

    SetWeaponNetActive(true);

    if (!NewOwnerCharacter->IsLocallyControlled() && NewOwnerCharacter->GetController())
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
    UWorld* World = GetWorld();
    if (!World || !OwnerCharacter || !IsEquipped()) return;
    if (OwnerCharacter->bIsDead || OwnerCharacter->IsSwappingWeapon()
        || OwnerCharacter->IsDrinkingPerk() || OwnerCharacter->IsBrawlerModeActive())
    {
        return;
    }

    FTimerManager& TimerManager = World->GetTimerManager();
    if (TimerManager.IsTimerActive(FireTimerHandle)) return;

    const bool bIsInfiniteAmmo = IsInfiniteAmmoActive();
    const bool bCanUseReserve = (CanFireFromReserve() && ReserveAmmo > 0);
    const bool bBothEmpty = (CurrentAmmo <= 0 && (!IsAkimbo() || LeftCurrentAmmo <= 0));

    if (bBothEmpty && ReserveAmmo <= 0 && !bIsInfiniteAmmo)
    {
        OwnerCharacter->AutoSwapToAvailableWeapon();
        return;
    }

    // لە Akimboدا ئەگەر دەستی ڕاست بەتاڵ بێت و Reserve نەبێت، هیچ تایمەرێکی بێسوود دەست پێ ناکەین
    if (CurrentAmmo <= 0 && ReserveAmmo <= 0 && !bIsInfiniteAmmo)
    {
        return;
    }

    const bool bCanFireRightNow = (CurrentAmmo > 0 || bIsInfiniteAmmo || bCanUseReserve);

    if (bIsReloading)
    {
        if (bCanFireRightNow)
        {
            CancelReload();
        }
        else
        {
            return;
        }
    }

    const double CurrentTime = World->GetTimeSeconds();
    const double Delay = NextAllowedFireTime - CurrentTime;

    if (CurrentWeaponData.FireMode == EWeaponFireMode::Burst && bCanFireRightNow)
    {
        CurrentBurstShotsLeft = CurrentWeaponData.BurstShotCount;
    }

    if (Delay <= 0.0)
    {
        HandleFireLocal(false);
    }
    else if (!bCanFireRightNow)
    {
        // ئەگەر مەخزەن بەتاڵ بێت و Reserve هەبێت، بە بێ چاوەڕوانی بۆ Delay ڕاستەوخۆ Reload دەست پێ دەکات
        Reload();
        return;
    }

    if (!IsValid(this) || !OwnerCharacter || !IsEquipped() || OwnerCharacter->bIsDead
        || OwnerCharacter->IsSwappingWeapon() || OwnerCharacter->IsDrinkingPerk()
        || OwnerCharacter->IsBrawlerModeActive())
    {
        return;
    }

    const bool bStillCanFire = (CurrentAmmo > 0 || bIsInfiniteAmmo || (CanFireFromReserve() && ReserveAmmo > 0));
    const bool bRepeats = (CurrentWeaponData.FireMode == EWeaponFireMode::Automatic ||
        (CurrentWeaponData.FireMode == EWeaponFireMode::Burst && CurrentBurstShotsLeft > 0));

    if (bRepeats && !bIsReloading && bStillCanFire)
    {
        TimerManager.SetTimer(
            FireTimerHandle,
            this,
            &ABaseWeapon::HandleFireRight,
            GetEffectiveFireRate(),
            true,
            Delay > 0.0 ? static_cast<float>(Delay) : -1.f
        );
    }
}

void ABaseWeapon::StartLeftFire()
{
#if !UE_BUILD_SHIPPING
    if (GEngine)
    {
        GEngine->AddOnScreenDebugMessage(-1, 4.0f, FColor::Yellow,
            FString::Printf(TEXT("[StartLeftFire] %s | Owner:%d | LClip:%d | Res:%d | Inf:%d | Reload:%d"),
                *GetName(), OwnerCharacter != nullptr, LeftCurrentAmmo, ReserveAmmo, IsInfiniteAmmoActive(), bIsReloading));
    }
#endif

    UWorld* World = GetWorld();
    if (!World || !IsAkimbo() || !OwnerCharacter || !IsEquipped()) return;
    if (OwnerCharacter->bIsDead || OwnerCharacter->IsSwappingWeapon()
        || OwnerCharacter->IsDrinkingPerk() || OwnerCharacter->IsBrawlerModeActive())
    {
        return;
    }

    FTimerManager& TimerManager = World->GetTimerManager();
    if (TimerManager.IsTimerActive(LeftFireTimerHandle)) return;

    const bool bIsInfiniteAmmo = IsInfiniteAmmoActive();
    const bool bCanUseReserve = (CanFireFromReserve() && ReserveAmmo > 0);
    const bool bBothEmpty = (CurrentAmmo <= 0 && LeftCurrentAmmo <= 0);

    if (bBothEmpty && ReserveAmmo <= 0 && !bIsInfiniteAmmo)
    {
        OwnerCharacter->AutoSwapToAvailableWeapon();
        return;
    }

    if (LeftCurrentAmmo <= 0 && ReserveAmmo <= 0 && !bIsInfiniteAmmo)
    {
        return;
    }

    const bool bCanFireLeftNow = (LeftCurrentAmmo > 0 || bIsInfiniteAmmo || bCanUseReserve);

    if (bIsReloading)
    {
        if (bCanFireLeftNow)
        {
            CancelReload();
        }
        else
        {
            return;
        }
    }

    const double CurrentTime = World->GetTimeSeconds();
    const double Delay = LeftNextAllowedFireTime - CurrentTime;

    if (CurrentWeaponData.FireMode == EWeaponFireMode::Burst && bCanFireLeftNow)
    {
        LeftCurrentBurstShotsLeft = CurrentWeaponData.BurstShotCount;
    }

    if (Delay <= 0.0)
    {
        HandleFireLocal(true);
    }
    else if (!bCanFireLeftNow)
    {
        Reload();
        return;
    }

    if (!IsValid(this) || !OwnerCharacter || !IsEquipped() || OwnerCharacter->bIsDead
        || OwnerCharacter->IsSwappingWeapon() || OwnerCharacter->IsDrinkingPerk()
        || OwnerCharacter->IsBrawlerModeActive())
    {
        return;
    }

    const bool bStillCanFire = (LeftCurrentAmmo > 0 || bIsInfiniteAmmo || (CanFireFromReserve() && ReserveAmmo > 0));
    const bool bRepeats = (CurrentWeaponData.FireMode == EWeaponFireMode::Automatic ||
        (CurrentWeaponData.FireMode == EWeaponFireMode::Burst && LeftCurrentBurstShotsLeft > 0));

    if (bRepeats && !bIsReloading && bStillCanFire)
    {
        TimerManager.SetTimer(
            LeftFireTimerHandle,
            this,
            &ABaseWeapon::HandleFireLeft,
            GetEffectiveFireRate(),
            true,
            Delay > 0.0 ? static_cast<float>(Delay) : -1.f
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

    if (UWorld* World = GetWorld())
    {
        FTimerManager& TimerManager = World->GetTimerManager();
        TimerManager.ClearTimer(FireTimerHandle);

        if (!TimerManager.IsTimerActive(LeftFireTimerHandle))
        {
            ShotsFiredInBurst = 0;
        }
    }
}

void ABaseWeapon::StopLeftFire()
{
    if (CurrentWeaponData.FireMode == EWeaponFireMode::Burst && LeftCurrentBurstShotsLeft > 0)
    {
        return;
    }

    LeftCurrentBurstShotsLeft = 0;
    GetWorldTimerManager().ClearTimer(LeftFireTimerHandle);

    if (!GetWorldTimerManager().IsTimerActive(FireTimerHandle))
    {
        ShotsFiredInBurst = 0;
    }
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
    UWorld* World = GetWorld();
    if (!World || !OwnerCharacter || !OwnerCharacter->IsLocallyControlled() || !IsEquipped()) return;
    if (bIsReloading || OwnerCharacter->bIsDead
        ||  OwnerCharacter->IsBrawlerModeActive())
    {
        return;
    }
    if (bIsLeftHand && !IsAkimbo()) return;

    if (!OwnerController)
    {
        OwnerController = Cast<APlayerController>(OwnerCharacter->GetController());
        if (!OwnerController) return;
    }

    int32& ActiveClipAmmo = (bIsLeftHand && IsAkimbo()) ? LeftCurrentAmmo : CurrentAmmo;
    int32& ActiveBurstLeft = bIsLeftHand ? LeftCurrentBurstShotsLeft : CurrentBurstShotsLeft;
    double& ActiveNextFireTime = bIsLeftHand ? LeftNextAllowedFireTime : NextAllowedFireTime;

    const bool bIsInfiniteNow = IsInfiniteAmmoActive();
    const bool bCanUseReserveStart = (!bIsInfiniteNow && CanFireFromReserve() && ReserveAmmo > 0);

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

    if (CurrentWeaponData.FireMode == EWeaponFireMode::Burst && ActiveBurstLeft <= 0)
    {
        bIsLeftHand ? StopLeftFire() : StopFire();
        return;
    }

    const int32 RequestedShots = (OwnerCharacter->HasDoubleTap()) ? 2 : 1;
    const double CurrentTime = World->GetTimeSeconds();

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
    }

    // لەسەر Remote Client پیشبینی خۆمان دەکەین؛ بەڵام لەسەر Host دوای پەسەندکردنی Server_ProcessShot کەم دەکەینەوە تا فیشەک نەفەوتێت
    const bool bIsHost = HasAuthority();
    if (!bIsHost)
    {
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
    }

    const auto BurstBefore = BurstCounter;
    Server_ProcessShot(CameraLoc, ShotDirections, bIsLeftHand);

    // ئەگەر Host بێت و تەقەکە لە سێرڤەر ڕەتکرابێتەوە، هیچ فیشەک و ئێفێکت و کاتێک ناگۆڕدرێت
    if (bIsHost && (!IsValid(this) || !OwnerCharacter || !OwnerController || BurstCounter == BurstBefore))
    {
        return;
    }

    if (CurrentWeaponData.FireMode == EWeaponFireMode::Burst)
    {
        ActiveBurstLeft = FMath::Max(0, ActiveBurstLeft - 1);
    }

    ActiveNextFireTime = CurrentTime + GetEffectiveFireRate();

    if (bIsHost && (OwnerCharacter->bIsDead || !IsEquipped()))
    {
        return;
    }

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

    for (const FVector_NetQuantizeNormal& ShootDir : ShotDirections)
    {
        const FVector TraceEnd = CameraLoc + (FVector(ShootDir) * CurrentWeaponData.MaxRange);
        FHitResult VisualHit;
        const bool bHit = World->LineTraceSingleByChannel(
            VisualHit,
            CameraLoc,
            TraceEnd,
            ECollisionChannel::ECC_Bullet,
            VisualParams
        );

        const FVector ImpactPoint = bHit ? VisualHit.ImpactPoint : TraceEnd;
        DrawDebugLine(World, MuzzleLoc, ImpactPoint, bIsLeftHand ? FColor::Cyan : FColor::Green, false, 1.5f, 0, 1.0f);
    }
#endif

    if (HamaComponent && HamaComponent->IsSprinting()) HamaComponent->StopSprinting();

    if (ShootForceFeedback)
    {
        FForceFeedbackParameters FeedbackParams;
        FeedbackParams.bLooping = false;
        FeedbackParams.Tag = TEXT("WeaponFire");
        OwnerController->ClientPlayForceFeedback(ShootForceFeedback, FeedbackParams);
    }

    ApplyRecoilAndCameraShake();
    PlayWeaponEffects();

    const bool bIsInfiniteEnd = bIsHost ? IsInfiniteAmmoActive() : bIsInfiniteNow;
    const bool bCanUseReserveEnd = (!bIsInfiniteEnd && CanFireFromReserve() && ReserveAmmo > 0);
    const bool bThisHandEmpty = (ActiveClipAmmo <= 0 && !bIsInfiniteEnd && !bCanUseReserveEnd);
    const bool bBothEmpty = (CurrentAmmo <= 0 && (!IsAkimbo() || LeftCurrentAmmo <= 0) && !bIsInfiniteEnd && !bCanUseReserveEnd);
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

        if (CurrentWeaponData.bIsBoltAction && !bThisHandEmpty)
        {
            StartBoltCycle();
        }
    }
}

void ABaseWeapon::Server_ProcessShot_Implementation(
    FVector_NetQuantize CameraLocation,
    const TArray<FVector_NetQuantizeNormal>& ShotDirections,
    bool bIsLeftHand)
{
    UWorld* World = GetWorld();
    if (!World || !OwnerCharacter) return;
    if (bIsLeftHand && !IsAkimbo()) return;

    const bool bIsLocalOwner = OwnerCharacter->IsLocallyControlled();

    // پشکنینی دۆخە سەرەکییەکان (IsDowned بلۆک ناکرێت تا دەمانچەی کاتی Downed کار بکات)
    if (bIsReloading || !IsEquipped() || OwnerCharacter->bIsDead
        || OwnerCharacter->IsDrinkingPerk() || OwnerCharacter->IsBrawlerModeActive())
    {
        if (!bIsLocalOwner)
        {
            Client_ForceSyncAmmo(CurrentAmmo, LeftCurrentAmmo, ReserveAmmo);
        }
        return;
    }

    // ڕێگری لە ناردنی CameraLocationی ساختە (550cm تا بۆ Third-Personـیش بگونجێت)
    constexpr double MaxAllowedCamDistSq = 550.0 * 550.0;
    if (!bIsLocalOwner && FVector::DistSquared(FVector(CameraLocation), OwnerCharacter->GetActorLocation()) > MaxAllowedCamDistSq)
    {
        Client_ForceSyncAmmo(CurrentAmmo, LeftCurrentAmmo, ReserveAmmo);
        return;
    }

    const int32 MaxAllowedShots = OwnerCharacter->HasDoubleTap() ? 2 : 1;
    if (ShotDirections.Num() == 0 || ShotDirections.Num() > MaxAllowedShots)
    {
        if (!bIsLocalOwner)
        {
            Client_ForceSyncAmmo(CurrentAmmo, LeftCurrentAmmo, ReserveAmmo);
        }
        return;
    }

    // پشکنینی ZeroVector بۆ هەموو گوللەکان (Hitscan و Projectile)
    TArray<FVector, TInlineAllocator<2>> ValidatedDirs;
    for (const FVector_NetQuantizeNormal& RawDir : ShotDirections)
    {
        const FVector Dir = RawDir.GetSafeNormal();
        if (Dir.IsNearlyZero())
        {
            if (!bIsLocalOwner)
            {
                Client_ForceSyncAmmo(CurrentAmmo, LeftCurrentAmmo, ReserveAmmo);
            }
            return;
        }
        ValidatedDirs.Add(Dir);
    }

    int32& ActiveClipAmmo = (bIsLeftHand && IsAkimbo()) ? LeftCurrentAmmo : CurrentAmmo;
    double& ActiveServerNextTime = bIsLeftHand ? LeftServerNextAllowedFireTime : ServerNextAllowedFireTime;

    const double CurrentTime = World->GetTimeSeconds();
    const float EffectiveFireRate = GetEffectiveFireRate();

    const bool bIsInfiniteAmmoNow = IsInfiniteAmmoActive();
    const bool bUseReserve = (!bIsInfiniteAmmoNow && CanFireFromReserve() && ReserveAmmo > 0);
    if (!bIsInfiniteAmmoNow && !bUseReserve && ActiveClipAmmo <= 0)
    {
        if (!bIsLocalOwner)
        {
            Client_ForceSyncAmmo(CurrentAmmo, LeftCurrentAmmo, ReserveAmmo);
        }
        return;
    }

    const double Tolerance = FMath::Max(0.08, static_cast<double>(EffectiveFireRate) * 0.25);
    if (!bIsLocalOwner && CurrentTime < (ActiveServerNextTime - Tolerance))
    {
        Client_ForceSyncAmmo(CurrentAmmo, LeftCurrentAmmo, ReserveAmmo);
        return;
    }

    // یەکەم جار هەموو ئاراستەکانی Projectile ئامادە دەکەین، پاشان Spawn دەکەین تا هیچ Actor Leakێک ڕوونەدات
    struct FPreparedLaunch
    {
        FVector SpawnLocation = FVector::ZeroVector;
        FVector LaunchDirection = FVector::ZeroVector;
        FTransform SpawnTransform;
    };
    struct FPendingProjectile
    {
        AWeaponProjectile* Actor = nullptr;
        FVector SpawnLocation = FVector::ZeroVector;
        FVector LaunchDirection = FVector::ZeroVector;
        FTransform SpawnTransform;
    };
    TArray<FPendingProjectile, TInlineAllocator<2>> DeferredProjectiles;

    if (CurrentWeaponData.bIsProjectileWeapon)
    {
        if (!CurrentWeaponData.ProjectileClass)
        {
            if (!bIsLocalOwner)
            {
                Client_ForceSyncAmmo(CurrentAmmo, LeftCurrentAmmo, ReserveAmmo);
            }
            return;
        }

        TArray<FPreparedLaunch, TInlineAllocator<2>> PreparedLaunches;
        for (const FVector& Dir : ValidatedDirs)
        {
            FVector ProjSpawnLocation = FVector::ZeroVector;
            FVector ProjLaunchDirection = FVector::ZeroVector;
            if (!BuildServerProjectileLaunch(
                CameraLocation,
                Dir,
                CurrentWeaponData.MaxRange,
                ProjSpawnLocation,
                ProjLaunchDirection,
                bIsLeftHand))
            {
                if (!bIsLocalOwner)
                {
                    Client_ForceSyncAmmo(CurrentAmmo, LeftCurrentAmmo, ReserveAmmo);
                }
                return;
            }

            PreparedLaunches.Add({ ProjSpawnLocation, ProjLaunchDirection, FTransform(ProjLaunchDirection.Rotation(), ProjSpawnLocation) });
        }

        APawn* InstigatorPawn = OwnerCharacter;
        for (const FPreparedLaunch& Launch : PreparedLaunches)
        {
            AWeaponProjectile* ServerProjectile = World->SpawnActorDeferred<AWeaponProjectile>(
                CurrentWeaponData.ProjectileClass,
                Launch.SpawnTransform,
                this,
                InstigatorPawn,
                ESpawnActorCollisionHandlingMethod::AlwaysSpawn
            );

            if (ServerProjectile)
            {
                DeferredProjectiles.Add({ ServerProjectile, Launch.SpawnLocation, Launch.LaunchDirection, Launch.SpawnTransform });
            }
        }

        // ئەگەر هیچ مووشەکێک دروست نەبوو، فیشەک و BurstCounter نافەوتێنین
        if (DeferredProjectiles.Num() == 0)
        {
            if (!bIsLocalOwner)
            {
                Client_ForceSyncAmmo(CurrentAmmo, LeftCurrentAmmo, ReserveAmmo);
            }
            return;
        }
    }

    // بڕینی فیشەک و نوێکردنەوەی BurstCounter (بۆ Hostـیش تەنها دوای پەسەندکردن ڕوودەدات)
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

        if (bIsLocalOwner)
        {
            OnAmmoChanged.ExecuteIfBound(CurrentAmmo, LeftCurrentAmmo, ReserveAmmo);
        }
    }

    BurstCounter = (BurstCounter >= 255) ? 1 : (BurstCounter + 1);
    MARK_PROPERTY_DIRTY_FROM_NAME(ABaseWeapon, BurstCounter, this);

    if (!bIsLocalOwner && GetNetMode() != NM_DedicatedServer)
    {
        OnRep_BurstCounter();
    }

    ActiveServerNextTime = FMath::Max(ActiveServerNextTime, CurrentTime) + EffectiveFireRate;

    if (CurrentWeaponData.bIsProjectileWeapon)
    {
        APawn* InstigatorPawn = OwnerCharacter;
        for (const FPendingProjectile& Pending : DeferredProjectiles)
        {
            const int32 ProjectileId = NextVisualProjectileId++;
            if (NextVisualProjectileId <= 0)
            {
                NextVisualProjectileId = 1;
            }

            Pending.Actor->InitAuthoritativeProjectile(
                Pending.LaunchDirection,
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
                Pending.SpawnLocation,
                Pending.LaunchDirection,
                CurrentWeaponData.ProjectileSpeed,
                CurrentWeaponData.ProjectileGravityScale,
                CurrentWeaponData.MaxRange,
                ProjectileId
            );

            Pending.Actor->FinishSpawning(Pending.SpawnTransform);
        }
        return;
    }

    for (const FVector& Dir : ValidatedDirs)
    {
        if (!IsValid(this) || !OwnerCharacter) break;
        ProcessShotLogic(CameraLocation, Dir);
    }
}

void ABaseWeapon::ProcessShotLogic(const FVector& TraceStart, const FVector& ShootDir)
{
    UWorld* World = GetWorld();
    if (!HasAuthority() || !OwnerCharacter || !World || ShootDir.IsNearlyZero()) return;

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
    if (!HasAuthority())
    {
        CurrentAmmo = FMath::Max(0, CurrentAmmoSync);
        LeftCurrentAmmo = FMath::Max(0, LeftCurrentAmmoSync);
        ReserveAmmo = FMath::Max(0, ReserveAmmoSync);
    }

    if (IsValid(OwnerCharacter) && OwnerCharacter->IsLocallyControlled() && IsEquipped())
    {
        OnAmmoChanged.ExecuteIfBound(CurrentAmmo, LeftCurrentAmmo, ReserveAmmo);
    }
}

void ABaseWeapon::PlayLocalHitEffects(const FHitResult& LocalHit)
{
    // UGameplayStatics::SpawnEmitterAtLocation(GetWorld(), BloodEffect, LocalHit.ImpactPoint);
}

void ABaseWeapon::OnRep_BurstCounter()
{
    PlayWeaponEffects();

    const bool bBothEmptyLocally = (CurrentAmmo <= 0 && (!IsAkimbo() || LeftCurrentAmmo <= 0));
    if (CurrentWeaponData.bIsBoltAction
        && !bBothEmptyLocally
        && !bIsReloading
        && IsValid(OwnerCharacter)
        && !OwnerCharacter->IsLocallyControlled())
    {
        StartBoltCycle();
    }
}

void ABaseWeapon::PlayWeaponEffects()
{
    // VFX & SFX
}

void ABaseWeapon::StartBoltCycle()
{
    if (!CurrentWeaponData.bIsBoltAction || bIsReloading || !IsEquipped())
    {
        return;
    }

    if (GetNetMode() == NM_DedicatedServer)
    {
        return;
    }

    UWorld* World = GetWorld();
    if (!World || !IsValid(OwnerCharacter) || OwnerCharacter->bIsDead || OwnerCharacter->IsDowned())
    {
        return;
    }

    CancelBoltCycle(false);
    bIsBoltCycling = true;

    const float EffectiveFireRate = FMath::Max(0.15f, GetEffectiveFireRate());
    const float SafeStartDelay = FMath::Clamp(CurrentWeaponData.BoltStartDelay, 0.01f, EffectiveFireRate * 0.4f);

    World->GetTimerManager().SetTimer(
        BoltCycleTimerHandle,
        this,
        &ABaseWeapon::PlayBoltCycleMontage,
        SafeStartDelay,
        false
    );
}

void ABaseWeapon::PlayBoltCycleMontage()
{
    if (!bIsBoltCycling
        || bIsReloading
        || !IsEquipped()
        || !IsValid(OwnerCharacter)
        || OwnerCharacter->bIsDead
        || OwnerCharacter->IsDowned()
        || OwnerCharacter->IsSwappingWeapon()
        || OwnerCharacter->IsDrinkingPerk()
        || OwnerCharacter->IsBrawlerModeActive())
    {
        CancelBoltCycle(false);
        return;
    }

    UWorld* World = GetWorld();
    if (!World)
    {
        CancelBoltCycle(false);
        return;
    }

    if (OwnerCharacter->IsLocallyControlled()
        && CurrentWeaponData.bUnscopeDuringBolt
        && IsValid(HamaComponent)
        && HamaComponent->IsAiming())
    {
        OwnerCharacter->StopSnap();
        HamaComponent->SetAiming(false);
        OwnerCharacter->OnAim(false);
    }

    const float EffectiveFireRate = FMath::Max(0.15f, GetEffectiveFireRate());
    const float SafeStartDelay = FMath::Clamp(CurrentWeaponData.BoltStartDelay, 0.01f, EffectiveFireRate * 0.4f);
    const float EffectiveBoltTime = FMath::Max(0.08f, EffectiveFireRate - SafeStartDelay);

    if (UAnimMontage* Montage = CurrentWeaponData.BoltCycleMontage.Get())
    {
        const float MontageLen = Montage->GetPlayLength();
        const float PlayRate = (MontageLen > 0.f) ? FMath::Clamp(MontageLen / EffectiveBoltTime, 0.5f, 4.0f) : 1.0f;
        ActiveBoltMontage = Montage;
        OwnerCharacter->PlayAnimMontage(Montage, PlayRate);
    }
#if !UE_BUILD_SHIPPING
    else if (!CurrentWeaponData.BoltCycleMontage.IsNull())
    {
        UE_LOG(LogTemp, Warning, TEXT("[BaseWeapon] BoltCycleMontage '%s' is NOT preloaded!"),
            *CurrentWeaponData.BoltCycleMontage.ToString());
    }
#endif

    World->GetTimerManager().SetTimer(
        BoltEndTimerHandle,
        this,
        &ABaseWeapon::FinishBoltCycle,
        EffectiveBoltTime,
        false
    );
}

void ABaseWeapon::FinishBoltCycle()
{
    bIsBoltCycling = false;
    ActiveBoltMontage.Reset();

    if (!IsValid(OwnerCharacter) || !OwnerCharacter->IsLocallyControlled() || !IsEquipped())
    {
        return;
    }

    if (bIsReloading
        || IsAkimbo()
        || OwnerCharacter->bIsDead
        || OwnerCharacter->IsDowned()
        || OwnerCharacter->IsSwappingWeapon()
        || OwnerCharacter->IsDrinkingPerk()
        || OwnerCharacter->IsBrawlerModeActive()
        || OwnerCharacter->IsSliding()
        || OwnerCharacter->IsDiving()
        || OwnerCharacter->IsMeleeing()
        || OwnerCharacter->IsRevivingSomeone())
    {
        return;
    }

    const bool bIsSprinting = (IsValid(HamaComponent) && HamaComponent->IsSprinting());
    if (CurrentWeaponData.bUnscopeDuringBolt
        && OwnerCharacter->bIsAimButtonHold
        && !bIsSprinting
        && IsValid(HamaComponent))
    {
        HamaComponent->SetAiming(true);
        OwnerCharacter->OnAim(true);
    }
}

void ABaseWeapon::CancelBoltCycle(bool bStopMontage)
{
    bIsBoltCycling = false;

    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(BoltCycleTimerHandle);
        World->GetTimerManager().ClearTimer(BoltEndTimerHandle);
    }

    if (bStopMontage && ActiveBoltMontage.IsValid() && IsValid(OwnerCharacter))
    {
        if (USkeletalMeshComponent* CharMesh = OwnerCharacter->GetMesh())
        {
            if (UAnimInstance* AnimInstance = CharMesh->GetAnimInstance())
            {
                if (AnimInstance->Montage_IsPlaying(ActiveBoltMontage.Get()))
                {
                    AnimInstance->Montage_Stop(0.1f, ActiveBoltMontage.Get());
                }
            }
        }
    }

    ActiveBoltMontage.Reset();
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
    if (!IsValid(OwnerController))
    {
        RecoilComponent = nullptr;
        return nullptr;
    }

    if (IsValid(RecoilComponent) && RecoilComponent->GetOwner() == OwnerController)
    {
        return RecoilComponent;
    }

    RecoilComponent = OwnerController->FindComponentByClass<URecoilComponent>();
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
    const AHama* CurrentOwner = OwnerCharacter;
    if (!IsValid(CurrentOwner))
    {
        CachedGobbleGumComp.Reset();
        CachedGobbleOwner.Reset();
        bGobbleGumSearchCompleted = false;
        return nullptr;
    }

    if (CachedGobbleOwner.Get() != CurrentOwner || !bGobbleGumSearchCompleted)
    {
        CachedGobbleOwner = CurrentOwner;
        if (GetWorld())
        {
            CachedGobbleGumComp = CurrentOwner->FindComponentByClass<UGobbleGumComponent>();
            bGobbleGumSearchCompleted = true;
        }
        else
        {
            CachedGobbleGumComp.Reset();
            bGobbleGumSearchCompleted = false;
        }
    }

    return CachedGobbleGumComp.Get();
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
    if (!HasAuthority())
    {
        ReserveAmmo = FMath::Max(0, AmmoToReserve);
    }

    if (!IsValid(OwnerCharacter) || !OwnerCharacter->IsLocallyControlled() || !IsEquipped())
    {
        return;
    }

    OnAmmoChanged.ExecuteIfBound(CurrentAmmo, LeftCurrentAmmo, ReserveAmmo);

    const bool bBothClipsEmpty = (CurrentAmmo <= 0 && (!IsAkimbo() || LeftCurrentAmmo <= 0));
    if (bBothClipsEmpty
        && ReserveAmmo > 0
        && !bIsReloading
        && !OwnerCharacter->bIsDead
        && !OwnerCharacter->IsSwappingWeapon()
        && !OwnerCharacter->IsDrinkingPerk()
        && !OwnerCharacter->IsBrawlerModeActive())
    {
        if (OwnerCharacter->IsSprinting())
        {
            OwnerCharacter->StopSprint();
        }
        // خۆی Reload() لە سەرەتاوە SetCanInteract() دەپشکنێت، بۆیە تەنانەت ئەگەر لە کاتی Sprintدا false بووبێت، لێرە ڕێگری ناکات
        Reload();
    }
}

void ABaseWeapon::ResetDownedAmmo(bool bIsFallbackWeapon)
{
    if (!HasAuthority()) return;

    const int32 DefaultStart = FMath::Max(0, (CurrentWeaponData.InitialReserveAmmo >= 0)
        ? CurrentWeaponData.InitialReserveAmmo
        : CurrentWeaponData.MaxReserveAmmo);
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

    // ئەگەر چەکەکە خەوتوو بێت FlushNetDormancy بەخەبەری دەهێنێتەوە، و ForceNetUpdate ئەپدەیتەکە دەستبەجێ دەنێرێت
    if (NetDormancy != DORM_Awake)
    {
        FlushNetDormancy();
    }
    ForceNetUpdate();

    if (IsValid(OwnerCharacter))
    {
        if (OwnerCharacter->IsLocallyControlled())
        {
            OnAmmoChanged.ExecuteIfBound(CurrentAmmo, LeftCurrentAmmo, ReserveAmmo);
        }
        else if (OwnerCharacter->GetController())
        {
            Client_ForceSyncAmmo(CurrentAmmo, LeftCurrentAmmo, ReserveAmmo);
        }
    }
}

// ئەگەر لە هیچ شوێنێکی C++ و Blueprintدا بەکار ناهێنرێت، ئەم RPCـیە بە تەواوی بسڕەوە
void ABaseWeapon::Client_SyncDownedAmmo_Implementation(int32 NewCurrentAmmo, int32 NewReserveAmmo)
{
    if (!HasAuthority())
    {
        CurrentAmmo = FMath::Max(0, NewCurrentAmmo);
        ReserveAmmo = FMath::Max(0, NewReserveAmmo);
    }

    if (IsValid(OwnerCharacter) && OwnerCharacter->IsLocallyControlled() && IsEquipped())
    {
        OnAmmoChanged.ExecuteIfBound(CurrentAmmo, LeftCurrentAmmo, ReserveAmmo);
    }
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
        const float EffectiveFireRate = GetEffectiveFireRate();
        const float TargetUpdateFreq = (EffectiveFireRate > 0.f)
            ? FMath::Clamp(1.0f / EffectiveFireRate, 20.0f, 40.0f)
            : 20.0f;

        if (NetDormancy != DORM_Awake)
        {
            SetNetDormancy(DORM_Awake);
        }

        SetNetUpdateFrequency(TargetUpdateFreq);
        SetMinNetUpdateFrequency(5.0f);
        ForceNetUpdate();
    }
    else
    {
        const bool bShouldFlush = (NetDormancy != DORM_DormantAll);

        SetNetUpdateFrequency(2.0f);
        SetMinNetUpdateFrequency(1.0f);

        if (bShouldFlush)
        {
            SetNetDormancy(DORM_DormantAll);
            FlushNetDormancy();
            ForceNetUpdate();
        }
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
    UWorld* World = GetWorld();
    if (!World || !IsValid(OwnerCharacter) || !OwnerCharacter->IsLocallyControlled() || !IsEquipped())
    {
        return;
    }

    if (bIsReloading || !OwnerCharacter->CanReloadWeapon())
    {
        return;
    }

    const bool bBothClipsEmpty = (CurrentAmmo <= 0 && (!IsAkimbo() || LeftCurrentAmmo <= 0));
    const bool bBothClipsFull = (CurrentAmmo >= MaxAmmoInClip && (!IsAkimbo() || LeftCurrentAmmo >= MaxAmmoInClip));

    if (ReserveAmmo <= 0)
    {
        if (bBothClipsEmpty && !OwnerCharacter->IsDowned())
        {
            OwnerCharacter->AutoSwapToAvailableWeapon();
        }
        return;
    }

    if (bBothClipsFull)
    {
        return;
    }

    // لەسەر Host پێشتر bIsReloading ناکەینە true تا مەرجەکانی سێرڤەر دەربچن
    if (HasAuthority())
    {
        ServerReload_Implementation();
        return;
    }

    World->GetTimerManager().ClearTimer(ReloadTimerHandle);
    bIsReloading = true;
    ForceStopFire();
    CancelBoltCycle(false);

    const float FinalReloadTime = FMath::Max(0.05f, GetCalculatedReloadTime());
    if (UAnimMontage* ReloadMontage = GetReloadMontage())
    {
        const float MontageLen = ReloadMontage->GetPlayLength();
        const float PlayRate = (MontageLen > 0.f) ? FMath::Clamp(MontageLen / FinalReloadTime, 0.5f, 4.0f) : 1.0f;
        OwnerCharacter->PlayAnimMontage(ReloadMontage, PlayRate);
    }

    ServerReload();
    World->GetTimerManager().SetTimer(ReloadTimerHandle, this, &ABaseWeapon::Local_ReloadComplete, FinalReloadTime, false);
}

void ABaseWeapon::ServerReload_Implementation()
{
    UWorld* World = GetWorld();
    if (!World || !IsValid(OwnerCharacter) || bIsReloading)
    {
        return;
    }

    const bool bBothClipsFull = (CurrentAmmo >= MaxAmmoInClip && (!IsAkimbo() || LeftCurrentAmmo >= MaxAmmoInClip));
    if (!OwnerCharacter->CanReloadWeapon() || !IsEquipped() || ReserveAmmo <= 0 || bBothClipsFull)
    {
        if (!OwnerCharacter->IsLocallyControlled())
        {
            Client_CancelReload();
            Client_ForceSyncAmmo(CurrentAmmo, LeftCurrentAmmo, ReserveAmmo);
        }
        return;
    }

    bIsReloading = true;
    ForceStopFire();
    CancelBoltCycle(false);

    MARK_PROPERTY_DIRTY_FROM_NAME(ABaseWeapon, bIsReloading, this);
    if (NetDormancy != DORM_Awake)
    {
        FlushNetDormancy();
    }
    ForceNetUpdate();

    const float FinalReloadTime = FMath::Max(0.05f, GetCalculatedReloadTime());
    if (OwnerCharacter->IsLocallyControlled())
    {
        if (UAnimMontage* ReloadMontage = GetReloadMontage())
        {
            const float MontageLen = ReloadMontage->GetPlayLength();
            const float PlayRate = (MontageLen > 0.f) ? FMath::Clamp(MontageLen / FinalReloadTime, 0.5f, 4.0f) : 1.0f;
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

    // لابردنی نیوەی پینگ (RTT/2) تا سێرڤەر و کڵایەنت نزیک لە هەمان کاتدا تەواو بن و Rubberband کەم ببێتەوە
    float ServerReloadDelay = FinalReloadTime;
    if (!OwnerCharacter->IsLocallyControlled())
    {
        if (const APlayerState* PS = OwnerCharacter->GetPlayerState())
        {
            const float HalfPingSec = FMath::Clamp(PS->GetPingInMilliseconds() * 0.0005f, 0.f, 0.15f);
            ServerReloadDelay = FMath::Max(0.05f, FinalReloadTime - HalfPingSec);
        }
    }

    World->GetTimerManager().ClearTimer(ReloadTimerHandle);
    World->GetTimerManager().SetTimer(ReloadTimerHandle, this, &ABaseWeapon::Server_ReloadComplete, ServerReloadDelay, false);
}

void ABaseWeapon::Local_ReloadComplete()
{
    if (!bIsReloading || !IsValid(OwnerCharacter) || !OwnerCharacter->IsLocallyControlled()
        || !IsEquipped() || OwnerCharacter->bIsDead)
    {
        return;
    }

    const int32 SafeReserve = FMath::Max(0, ReserveAmmo);
    const int32 RightToMove = FMath::Min(FMath::Max(0, MaxAmmoInClip - CurrentAmmo), SafeReserve);
    CurrentAmmo += RightToMove;
    ReserveAmmo = SafeReserve - RightToMove;

    if (IsAkimbo() && ReserveAmmo > 0)
    {
        const int32 LeftToMove = FMath::Min(FMath::Max(0, MaxAmmoInClip - LeftCurrentAmmo), ReserveAmmo);
        LeftCurrentAmmo += LeftToMove;
        ReserveAmmo -= LeftToMove;
    }

    bIsReloading = false;
    OnAmmoChanged.ExecuteIfBound(CurrentAmmo, LeftCurrentAmmo, ReserveAmmo);

    OwnerCharacter->ResumeHeldFire();
}

void ABaseWeapon::Server_ReloadComplete()
{
    if (!HasAuthority() || !bIsReloading)
    {
        return;
    }

    if (!IsValid(OwnerCharacter))
    {
        if (UWorld* World = GetWorld())
        {
            World->GetTimerManager().ClearTimer(ReloadTimerHandle);
        }
        bIsReloading = false;
        MARK_PROPERTY_DIRTY_FROM_NAME(ABaseWeapon, bIsReloading, this);
        return;
    }

    if (OwnerCharacter->bIsDead || !IsEquipped())
    {
        CancelReload();
        return;
    }

    const int32 SafeReserve = FMath::Max(0, ReserveAmmo);
    const int32 RightToMove = FMath::Min(FMath::Max(0, MaxAmmoInClip - CurrentAmmo), SafeReserve);
    CurrentAmmo += RightToMove;
    ReserveAmmo = SafeReserve - RightToMove;

    int32 LeftToMove = 0;
    if (IsAkimbo() && ReserveAmmo > 0)
    {
        LeftToMove = FMath::Min(FMath::Max(0, MaxAmmoInClip - LeftCurrentAmmo), ReserveAmmo);
        LeftCurrentAmmo += LeftToMove;
        ReserveAmmo -= LeftToMove;
    }

    bIsReloading = false;

    if (RightToMove > 0)
    {
        MARK_PROPERTY_DIRTY_FROM_NAME(ABaseWeapon, CurrentAmmo, this);
    }
    if (LeftToMove > 0)
    {
        MARK_PROPERTY_DIRTY_FROM_NAME(ABaseWeapon, LeftCurrentAmmo, this);
    }
    if (RightToMove > 0 || LeftToMove > 0)
    {
        MARK_PROPERTY_DIRTY_FROM_NAME(ABaseWeapon, ReserveAmmo, this);
    }
    MARK_PROPERTY_DIRTY_FROM_NAME(ABaseWeapon, bIsReloading, this);

    ForceNetUpdate();

    if (OwnerCharacter->IsLocallyControlled())
    {
        OnAmmoChanged.ExecuteIfBound(CurrentAmmo, LeftCurrentAmmo, ReserveAmmo);
        OwnerCharacter->ResumeHeldFire();
    }
    else
    {
        Client_ForceSyncAmmo(CurrentAmmo, LeftCurrentAmmo, ReserveAmmo);
        if (GetNetMode() != NM_DedicatedServer)
        {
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

    if (GetNetMode() != NM_DedicatedServer && IsValid(OwnerCharacter))
    {
        if (USkeletalMeshComponent* MeshComp = OwnerCharacter->GetMesh())
        {
            if (UAnimInstance* AnimInst = MeshComp->GetAnimInstance())
            {
                if (UAnimMontage* ReloadMontage = GetReloadMontage())
                {
                    if (AnimInst->Montage_IsPlaying(ReloadMontage))
                    {
                        AnimInst->Montage_Stop(0.2f, ReloadMontage);
                    }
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
    CancelBoltCycle(false);

    if (HasAuthority())
    {
        MARK_PROPERTY_DIRTY_FROM_NAME(ABaseWeapon, bIsReloading, this);
        if (NetDormancy != DORM_Awake)
        {
            FlushNetDormancy();
        }
        ForceNetUpdate();
    }

    if (!IsValid(OwnerCharacter)) return;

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
    CancelBoltCycle(false);

    MARK_PROPERTY_DIRTY_FROM_NAME(ABaseWeapon, bIsReloading, this);
    if (NetDormancy != DORM_Awake)
    {
        FlushNetDormancy();
    }
    ForceNetUpdate();

    if (IsValid(OwnerCharacter) && !OwnerCharacter->IsLocallyControlled() && GetNetMode() != NM_DedicatedServer)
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
    FVector& OutLaunchDirection,
    bool bIsLeftHand) const
{
    UWorld* World = GetWorld();
    if (!World || !IsValid(OwnerCharacter))
    {
        return false;
    }

    USkeletalMeshComponent* ActiveMesh = (bIsLeftHand && IsAkimbo() && IsValid(LeftWeaponMesh))
        ? LeftWeaponMesh.Get()
        : WeaponMesh.Get();

    if (!IsValid(ActiveMesh))
    {
        return false;
    }

    const FVector SafeCameraDirection = CameraDirection.GetSafeNormal();
    if (SafeCameraDirection.IsNearlyZero() || MaxRange <= 0.f)
    {
        return false;
    }

    const FName MuzzleSocketName = CurrentWeaponData.MuzzleLocationName;
    if (MuzzleSocketName.IsNone() || !ActiveMesh->DoesSocketExist(MuzzleSocketName))
    {
#if !UE_BUILD_SHIPPING
        UE_LOG(LogTemp, Error, TEXT("Launcher: Muzzle socket '%s' not found on %s!"),
            *MuzzleSocketName.ToString(), *GetNameSafe(ActiveMesh));
#endif
        return false;
    }

    const FVector MuzzleLocation = ActiveMesh->GetSocketLocation(MuzzleSocketName);

    // bTraceComplex = false بۆ پاراستنی CPUـی سێرڤەر، و ECC_Bullet تا لەگەڵ Hitscan یەک بێتەوە
    FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(LauncherAimTrace), false);
    QueryParams.AddIgnoredActor(this);
    QueryParams.AddIgnoredActor(OwnerCharacter);

    // 1. Camera aim trace.
    const FVector TraceEnd = CameraLocation + (SafeCameraDirection * MaxRange);
    FHitResult AimHit;
    const bool bAimHit = World->LineTraceSingleByChannel(
        AimHit,
        CameraLocation,
        TraceEnd,
        ECollisionChannel::ECC_Bullet,
        QueryParams
    );

    const FVector AimPoint = bAimHit ? AimHit.ImpactPoint : TraceEnd;

    // 2. Aim from Muzzle to AimPoint (ڕێگری لە شکاندنەوە بەرەو دواوە/بە لا کاتێک ئامانج نزیکترە لە دەمی چەک)
    const double MuzzleDepth = FVector::DotProduct(MuzzleLocation - CameraLocation, SafeCameraDirection);
    const double AimDepth = bAimHit
        ? FVector::DotProduct(AimHit.ImpactPoint - CameraLocation, SafeCameraDirection)
        : static_cast<double>(MaxRange);

    if (AimDepth <= (MuzzleDepth + 25.0))
    {
        OutLaunchDirection = SafeCameraDirection;
    }
    else
    {
        OutLaunchDirection = (AimPoint - MuzzleLocation).GetSafeNormal();
        if (OutLaunchDirection.IsNearlyZero() || FVector::DotProduct(OutLaunchDirection, SafeCameraDirection) <= 0.5)
        {
            OutLaunchDirection = SafeCameraDirection;
        }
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
        ECollisionChannel::ECC_Bullet,
        ProjectileShape,
        QueryParams
    );

    if (!bMuzzleBlocked)
    {
        OutSpawnLocation = MuzzleLocation;
    }
    else if (ObstructionHit.bStartPenetrating)
    {
        // ئەگەر هەر لە سەرەتاوە لە ناو دیوار یان ئۆبجێکتدا بێت، لە کامێرا دروست دەبێت نەک بڕواتە پشتەوە
        OutSpawnLocation = CameraLocation;
    }
    else
    {
        const double SafeDistance = FMath::Max(0.0, static_cast<double>(ObstructionHit.Distance) - 2.0);
        OutSpawnLocation = CameraLocation + (CameraToMuzzle * SafeDistance);
    }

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