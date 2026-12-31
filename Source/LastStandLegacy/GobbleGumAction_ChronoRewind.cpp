#include "GobbleGumAction_ChronoRewind.h"
#include "GameFramework/Character.h"
#include "GameFramework/Controller.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Engine/World.h"
#include "HealthComponent.h"
#include "GobbleGumComponent.h"
#include "BaseWeapon.h"
#include "Zombie.h"
#include "ZombieDirectorSubsystem.h"
#include "Hama.h"

UGobbleGumAction_ChronoRewind::UGobbleGumAction_ChronoRewind()
{
}

void UGobbleGumAction_ChronoRewind::ActivateAction_Implementation(ACharacter* CharacterOwner)
{
    AHama* HamaChar = Cast<AHama>(CharacterOwner);
    if (!HamaChar || !HamaChar->HasAuthority() || bIsActive) return;

    UHealthComponent* HealthComp = HamaChar->FindComponentByClass<UHealthComponent>();
    UGobbleGumComponent* GumComp = HamaChar->FindComponentByClass<UGobbleGumComponent>();
    if (!HealthComp || !GumComp) return;

    Super::ActivateAction_Implementation(CharacterOwner);

    CachedOwner = CharacterOwner;
    CachedHama = HamaChar;
    CachedHealthComponent = HealthComp;
    CachedGumComponent = GumComp;

    Snapshots.Empty(MaxSnapshots);
    RecordSnapshot();

    if (UWorld* World = HamaChar->GetWorld())
    {
        World->GetTimerManager().ClearTimer(TimerHandle_Record);
        World->GetTimerManager().SetTimer(
            TimerHandle_Record,
            this,
            &UGobbleGumAction_ChronoRewind::RecordSnapshot,
            RecordInterval,
            true
        );
    }
}

void UGobbleGumAction_ChronoRewind::TriggerManualAction()
{
    TriggerRewind();
}

void UGobbleGumAction_ChronoRewind::RecordSnapshot()
{
    if (!bIsActive) return;

    AHama* HamaChar = CachedHama.Get();
    UHealthComponent* HealthComp = CachedHealthComponent.Get();
    if (!HamaChar || !HealthComp) return;

    if (HealthComp->bIsDowned || HamaChar->bIsDead) return;

    FChronoSnapshot Snap;
    Snap.Location = HamaChar->GetActorLocation();
    Snap.ControlRotation = HamaChar->GetControlRotation();
    Snap.Health = HealthComp->CurrentHealth;

    if (IsValid(HamaChar->CurrentWeapon))
    {
        Snap.WeaponActor = HamaChar->CurrentWeapon;
        Snap.ClipAmmo = HamaChar->CurrentWeapon->GetCurrentAmmo();
        Snap.ReserveAmmo = HamaChar->CurrentWeapon->GetReserveAmmo();
    }

    Snapshots.Add(Snap);
    if (Snapshots.Num() > MaxSnapshots)
    {
        Snapshots.RemoveAt(0);
    }
}

void UGobbleGumAction_ChronoRewind::TriggerRewind()
{
    if (!bIsActive || Snapshots.Num() == 0) return;

    AHama* HamaChar = CachedHama.Get();
    UHealthComponent* HealthComp = CachedHealthComponent.Get();
    UGobbleGumComponent* GumComp = CachedGumComponent.Get();
    if (!HamaChar || !HamaChar->HasAuthority() || !HealthComp || !GumComp) return;

    if (HealthComp->bIsDowned || HamaChar->bIsDead) return;

    UWorld* World = HamaChar->GetWorld();
    if (!World) return;

    const FChronoSnapshot TargetSnap = Snapshots[0];
    const FVector CurrentLocation = HamaChar->GetActorLocation();

    // ١. Stunکردنی زۆمبییەکان لە شوێنی دەرچوون
    StunNearbyZombies(World, CurrentLocation);

    // ٢. سفرکردنەوەی ڕاکردن و خێرایی پێش Teleport تا کاراکتەر لە شوێنە نوێیەکەدا نەخلیسکێت
    if (HamaChar->IsSprinting())
    {
        HamaChar->StopSprint();
    }

    UCharacterMovementComponent* MoveComp = HamaChar->GetCharacterMovement();
    if (MoveComp)
    {
        MoveComp->StopMovementImmediately();
    }

    // ٣. دۆزینەوەی شوێنێکی سەلامەت و Teleport
    const FRotator YawOnlyRot(0.0f, TargetSnap.ControlRotation.Yaw, 0.0f);
    FVector SafeTargetLocation = TargetSnap.Location;
    World->FindTeleportSpot(HamaChar, SafeTargetLocation, YawOnlyRot);

    if (HamaChar->TeleportTo(SafeTargetLocation, YawOnlyRot, false, false))
    {
        if (MoveComp)
        {
            MoveComp->bJustTeleported = true;
        }

        if (AController* PC = HamaChar->GetController())
        {
            PC->SetControlRotation(TargetSnap.ControlRotation);
            PC->ClientSetRotation(TargetSnap.ControlRotation);
        }
    }

    // ٤. Stunکردنی زۆمبییەکان لە شوێنی گەڕانەوە
    StunNearbyZombies(World, SafeTargetLocation);

    // ٥. گەڕاندنەوەی خوێن و پاراستنی کاتی لە دامیج
    HealthComp->RestoreHealthFromRewind(TargetSnap.Health);
    if (PostRewindInvulnerabilityDuration > 0.0f)
    {
        HealthComp->GrantInvulnerability(PostRewindInvulnerabilityDuration);
    }

    // ٦. گەڕاندنەوەی فیشەک ئەگەر هێشتا هەمان چەکی بەدەستەوە بێت
    if (IsValid(HamaChar->CurrentWeapon) && TargetSnap.WeaponActor.Get() == HamaChar->CurrentWeapon)
    {
        HamaChar->CurrentWeapon->RestoreAmmoFromRewind(TargetSnap.ClipAmmo, TargetSnap.ReserveAmmo);
    }

    // ٧. پاککردنەوەی تۆمارە کۆنەکان و خەرجکردنی شەحنی گەمەکە
    Snapshots.Empty();
    GumComp->ConsumeEventTriggeredGum();
}

void UGobbleGumAction_ChronoRewind::StunNearbyZombies(UWorld* World, const FVector& Origin)
{
    if (!World || StunRadius <= 0.0f || StunDuration <= 0.0f) return;

    UZombieDirectorSubsystem* Director = World->GetSubsystem<UZombieDirectorSubsystem>();
    if (!Director) return;

    const float StunRadiusSq = FMath::Square(StunRadius);

    // تێبینی: ئەگەر ناوی لیستی زۆمبییە زیندووەکان لە UZombieDirectorSubsystem جیاوازە، تەنیا ناوی GetActiveZombies() بگۆڕە
    for (AZombie* Zombie : Director->GetActiveZombies())
    {
        if (!IsValid(Zombie)) continue;

        if (FVector::DistSquared(Zombie->GetActorLocation(), Origin) <= StunRadiusSq)
        {
            Zombie->ApplyStun(StunDuration);
        }
    }
}

void UGobbleGumAction_ChronoRewind::DeactivateAction_Implementation(ACharacter* CharacterOwner)
{
    UWorld* World = CharacterOwner
        ? CharacterOwner->GetWorld()
        : (CachedOwner.IsValid() ? CachedOwner->GetWorld() : nullptr);

    if (World)
    {
        World->GetTimerManager().ClearTimer(TimerHandle_Record);
    }

    Snapshots.Empty();
    CachedOwner.Reset();
    CachedHealthComponent.Reset();
    CachedGumComponent.Reset();
    CachedHama.Reset();

    Super::DeactivateAction_Implementation(CharacterOwner);
}