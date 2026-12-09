#include "Barrel.h"
#include "Components/StaticMeshComponent.h"
#include "Components/AudioComponent.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "Sound/SoundBase.h"
#include "MeleeDamageType.h"
#include "Engine/DamageEvents.h"
#include "Engine/OverlapResult.h"
#include "Kismet/GameplayStatics.h"
#include "Net/UnrealNetwork.h"
#include "Net/Core/PushModel/PushModel.h"
#include "Zombie.h"
#include "HamaPlayerController.h"
#include "HamaPlayerState.h"

ABarrel::ABarrel()
{
    PrimaryActorTick.bCanEverTick = false;
    bReplicates = true;

    SetReplicatingMovement(false);
    NetDormancy = DORM_Initial;

    SetNetUpdateFrequency(1.f);
    SetMinNetUpdateFrequency(0.5f);

    BarrelMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("BaseMesh"));
    RootComponent = BarrelMesh;
    BarrelMesh->SetMobility(EComponentMobility::Movable);
    BarrelMesh->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    BarrelMesh->SetCollisionObjectType(ECC_WorldDynamic);
    BarrelMesh->PrimaryComponentTick.bCanEverTick = false;

    ExplosionDamageType = UDamageType::StaticClass();
}

void ABarrel::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);

    FDoRepLifetimeParams Params;
    Params.bIsPushBased = true;
    DOREPLIFETIME_WITH_PARAMS_FAST(ABarrel, BarrelState, Params);
}

void ABarrel::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(BarrelTimer);
    }
    StopBurnEffects();

    Super::EndPlay(EndPlayReason);
}

float ABarrel::TakeDamage(float DamageAmount, FDamageEvent const& DamageEvent, AController* EventInstigator, AActor* DamageCauser)
{
    if (!HasAuthority() || BarrelState == EBarrelState::Exploded)
    {
        return 0.f;
    }

    const bool bIsMelee = DamageEvent.DamageTypeClass &&
        DamageEvent.DamageTypeClass->IsChildOf(UMeleeDamageType::StaticClass());

    if (bIsMelee)
    {
        return 0.f;
    }

    const float ActualDamage = Super::TakeDamage(DamageAmount, DamageEvent, EventInstigator, DamageCauser);

    // ئەو player ەی دوایین گوللەی لێداوە point وەردەگرێت
    if (AHamaPlayerController* PC = Cast<AHamaPlayerController>(EventInstigator))
    {
        CachedPC = PC;
    }

    // ئەگەر بەرمیلێکی تر ئەم بەرمیلەی تەقاندبێتەوە (Chain Reaction)، یەکسەر بتەقێتەوە
    if (DamageCauser && DamageCauser->IsA<ABarrel>())
    {
        Explode();
        return ActualDamage;
    }

    // ئەگەر Grenade یان Monkey (Radial Damage یان DamageType ـی تەقینەوە) لێیدا، یەکسەر بتەقێتەوە
    const bool bIsRadialDamage = DamageEvent.IsOfType(FRadialDamageEvent::ClassID);
    bool bIsInstantExplodeType = false;

    if (DamageEvent.DamageTypeClass)
    {
        for (const TSubclassOf<UDamageType>& Type : InstantExplodeDamageTypes)
        {
            if (Type && DamageEvent.DamageTypeClass->IsChildOf(Type))
            {
                bIsInstantExplodeType = true;
                break;
            }
        }
    }

    if (bIsRadialDamage || bIsInstantExplodeType)
    {
        Explode();
        return ActualDamage;
    }

    ++HitsTaken;

    if (HitsTaken >= HitsToExplode)
    {
        Explode(); // گوللەی دووەم: یەکسەر دەتەقێتەوە
    }
    else if (BarrelState == EBarrelState::Idle)
    {
        StartBurn(); // گوللەی یەکەم: ئاگر دەگرێت
    }

    return ActualDamage;
}

void ABarrel::StartBurn()
{
    UWorld* World = GetWorld();
    if (!World || !HasAuthority()) return;

    World->GetTimerManager().ClearTimer(BarrelTimer);
    World->GetTimerManager().SetTimer(BarrelTimer, this, &ABarrel::Explode, BurnTime, false);

    SetBarrelState(EBarrelState::Burning);
}

void ABarrel::Explode()
{
    UWorld* World = GetWorld();
    if (!World || !HasAuthority() || BarrelState == EBarrelState::Exploded) return;

    World->GetTimerManager().ClearTimer(BarrelTimer);

    SetBarrelState(EBarrelState::Exploded);

    AHamaPlayerController* PC = CachedPC.Get();

    const FVector Origin = GetActorLocation() + FVector(0.f, 0.f, 30.f);

    FCollisionObjectQueryParams ObjParams;
    ObjParams.AddObjectTypesToQuery(ECC_Pawn);
    ObjParams.AddObjectTypesToQuery(ECC_PhysicsBody);
    ObjParams.AddObjectTypesToQuery(ECC_WorldDynamic);

    FCollisionQueryParams Params(SCENE_QUERY_STAT(BarrelExplosion), false, this);

    TArray<FOverlapResult> Overlaps;
    World->OverlapMultiByObjectType(
        Overlaps,
        Origin,
        FQuat::Identity,
        ObjParams,
        FCollisionShape::MakeSphere(DamageRadius),
        Params
    );

    const FCollisionObjectQueryParams WallObjParams(ECC_WorldStatic);

    TSet<AActor*> AlreadyHit;
    AlreadyHit.Reserve(Overlaps.Num());

    for (const FOverlapResult& Overlap : Overlaps)
    {
        AActor* HitActor = Overlap.GetActor();
        if (!IsValid(HitActor) || HitActor == this) continue; // پاراستن لە Pointerـی سڕاوە لە کاتی Chain Reaction

        bool bAlreadyInSet = false;
        AlreadyHit.Add(HitActor, &bAlreadyInSet);
        if (bAlreadyInSet) continue;

        const FVector TargetLoc = HitActor->GetActorLocation() + FVector(0.f, 0.f, 30.f);

        // پشکنینی دیوار بە Object Type تا تەنها WorldStatic بگرێت و زۆمبی نەبێتە قەڵغان
        FHitResult WallHit;
        if (World->LineTraceSingleByObjectType(WallHit, Origin, TargetLoc, WallObjParams, Params))
        {
            if (WallHit.GetActor() && WallHit.GetActor() != HitActor)
            {
                continue; // دیوار لە نێواندایە
            }
        }

        const float Distance = FVector::Dist(Origin, TargetLoc);
        const float Alpha = DamageRadius > 0.f ? FMath::Clamp(1.f - (Distance / DamageRadius), 0.f, 1.f) : 1.f;
        const float FinalDamage = BaseDamage * FMath::Lerp(MinDamageFactor, 1.f, Alpha);

        const FVector HitDir = (TargetLoc - Origin).GetSafeNormal();

        FHitResult HitInfo;
        HitInfo.Location = TargetLoc;
        HitInfo.ImpactPoint = TargetLoc;
        HitInfo.ImpactNormal = -HitDir;
        HitInfo.bBlockingHit = true;

        const bool bIsZombie = HitActor->IsA<AZombie>();
        const bool bIsBarrel = HitActor->IsA<ABarrel>();

        // بۆ زۆمبی و بەرمیلی تریش PC دەنێرین تا پۆینتی Chain Reaction ون نەبێت
        AController* DamageInstigator = (bIsZombie || bIsBarrel) ? PC : nullptr;

        UGameplayStatics::ApplyPointDamage(
            HitActor, FinalDamage, HitDir, HitInfo, DamageInstigator, this, ExplosionDamageType);
    }

    SetLifeSpan(3.f);
}

void ABarrel::SetBarrelState(EBarrelState NewState)
{
    if (BarrelState == NewState) return;

    FlushNetDormancy(); // ١. بەخەبەرهێنانەوە لە DORM_Initial / DormantAll

    BarrelState = NewState;
    MARK_PROPERTY_DIRTY_FROM_NAME(ABarrel, BarrelState, this);

    ForceNetUpdate(); // ٢. ناردنی دەستبەجێ لە فرەیمی داهاتوودا (بێ چاوەڕێکردنی 10Hz)

    HandleBarrelStateChanged();
}

void ABarrel::OnRep_BarrelState()
{
    HandleBarrelStateChanged();
}

void ABarrel::HandleBarrelStateChanged()
{
    switch (BarrelState)
    {
    case EBarrelState::Burning:
        if (GetNetMode() != NM_DedicatedServer)
        {
            if (BurnVFX && !ActiveBurnVFX)
            {
                ActiveBurnVFX = UNiagaraFunctionLibrary::SpawnSystemAttached(
                    BurnVFX,
                    BarrelMesh,
                    NAME_None,
                    FVector(0.f, 0.f, 40.f),
                    FRotator::ZeroRotator,
                    EAttachLocation::SnapToTarget,
                    true
                );
            }
            if (BurnSound && !ActiveBurnAudio)
            {
                ActiveBurnAudio = UGameplayStatics::SpawnSoundAttached(BurnSound, BarrelMesh);
            }
        }
        break;

    case EBarrelState::Exploded:
        StopBurnEffects();
        BarrelMesh->SetVisibility(false);
        BarrelMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        PlayExplosionEffects(); 
        break;

    default:
        break;
    }
}

void ABarrel::PlayExplosionEffects()
{
    if (GetNetMode() == NM_DedicatedServer) return;

    if (ExplosionVFX)
    {
        UNiagaraFunctionLibrary::SpawnSystemAtLocation(
            GetWorld(),
            ExplosionVFX,
            GetActorLocation(),
            GetActorRotation()
        );
    }

    if (ExplosionSound)
    {
        UGameplayStatics::PlaySoundAtLocation(this, ExplosionSound, GetActorLocation());
    }
}

void ABarrel::StopBurnEffects()
{
    if (ActiveBurnVFX)
    {
        ActiveBurnVFX->Deactivate();
        ActiveBurnVFX = nullptr;
    }
    if (ActiveBurnAudio)
    {
        ActiveBurnAudio->Stop();
        ActiveBurnAudio = nullptr;
    }
}