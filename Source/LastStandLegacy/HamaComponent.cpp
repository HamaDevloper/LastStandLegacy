#include "HamaComponent.h"
#include "Net/UnrealNetwork.h"
#include "Net/Core/PushModel/PushModel.h"
#include "Hama.h"
#include "HamaMovementComponent.h"
#include "Components/CapsuleComponent.h"
#include "BaseWeapon.h"
#include "LastStandLegacyGameState.h"

UHamaComponent::UHamaComponent()
{
    PrimaryComponentTick.bCanEverTick = false;
    SetIsReplicatedByDefault(true);
}

void UHamaComponent::BeginPlay()
{
    Super::BeginPlay();

    Stamina = MaxStamina;
    OwnerCharacter = Cast<AHama>(GetOwner());
    if (!OwnerCharacter) return;

    MoveComp = OwnerCharacter->FindComponentByClass<UHamaMovementComponent>();
    GSCache = GetWorld() ? GetWorld()->GetGameState<ALastStandLegacyGameState>() : nullptr;
}

ALastStandLegacyGameState* UHamaComponent::GetGameStateCached()
{
    if (!GSCache)
    {
        if (UWorld* World = GetWorld())
        {
            GSCache = World->GetGameState<ALastStandLegacyGameState>();
        }
    }
    return GSCache;
}

void UHamaComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);

    FDoRepLifetimeParams Params;
    Params.bIsPushBased = true;

    Params.Condition = COND_None;
    DOREPLIFETIME_WITH_PARAMS_FAST(UHamaComponent, bIsDowned, Params);

    Params.Condition = COND_SkipOwner;
    DOREPLIFETIME_WITH_PARAMS_FAST(UHamaComponent, bIsSprinting, Params);
    DOREPLIFETIME_WITH_PARAMS_FAST(UHamaComponent, bIsAiming, Params);
    DOREPLIFETIME_WITH_PARAMS_FAST(UHamaComponent, bIsSlide, Params);
    DOREPLIFETIME_WITH_PARAMS_FAST(UHamaComponent, bIsDiving, Params);
}

void UHamaComponent::SetAiming(bool bNewAiming)
{
    if (bIsAiming == bNewAiming)
    {
        if (MoveComp && MoveComp->bAiming != bIsAiming)
        {
            MoveComp->bAiming = bIsAiming;
            if (bIsAiming)
            {
                MoveComp->bSprinting = false;
            }
        }
        return;
    }

    bIsAiming = bNewAiming;

    if (GetOwner() && GetOwner()->HasAuthority())
    {
        MARK_PROPERTY_DIRTY_FROM_NAME(UHamaComponent, bIsAiming, this);
    }

    if (MoveComp)
    {
        MoveComp->bAiming = bIsAiming;
        if (bIsAiming)
        {
            MoveComp->bSprinting = false;
        }
    }

    if (bNewAiming)
    {
        SetSprinting(false);
    }
}

void UHamaComponent::SetDowned(bool NewValue)
{
    if (bIsDowned == NewValue) return;

    if (GetOwner() && GetOwner()->HasAuthority())
    {
        bIsDowned = NewValue;
        MARK_PROPERTY_DIRTY_FROM_NAME(UHamaComponent, bIsDowned, this);

        if (bIsDowned && OwnerCharacter)
        {
            OwnerCharacter->CancelReviveInternal();
        }

        if (bIsDowned && IsAiming())
        {
            SetAiming(false); 
        }

        ApplyDownedState();
    }
}

void UHamaComponent::ApplyDownedState()
{
    if (MoveComp)
    {
        MoveComp->bDowned = bIsDowned;
    }

    if (bIsDowned)
    {
        SetSprinting(false);
        SetAiming(false);
        StopSlide();
        StopDive();
    }

    if (bIsDowned && OwnerCharacter)
    {
        if (OwnerCharacter->CurrentWeapon)
        {
            OwnerCharacter->CurrentWeapon->StopFire();
            if (OwnerCharacter->CurrentWeapon->IsReloading())
            {
                OwnerCharacter->CurrentWeapon->CancelReload();
            }
        }

        if (OwnerCharacter->IsLocallyControlled())
        {
            OwnerCharacter->StopSnap();
            OwnerCharacter->OnAim(false);
        }
    }
}

void UHamaComponent::StartSlide()
{
    if (bIsSlide || !OwnerCharacter) return;

    SetSprinting(false);
    bIsSlide = true;

    if (MoveComp)
    {
        MoveComp->bSlide = true;
    }

    if (OwnerCharacter->IsLocallyControlled() && GetNetMode() != NM_DedicatedServer)
    {
        if (USkeletalMeshComponent* Mesh = OwnerCharacter->GetMesh())
        {
            if (UAnimInstance* AnimInstance = Mesh->GetAnimInstance())
            {
                if (OwnerCharacter->SlideMontage)
                {
                    AnimInstance->Montage_Play(OwnerCharacter->SlideMontage);
                }
            }
        }
    }
}

void UHamaComponent::StopSlide()
{
    if (!bIsSlide || !OwnerCharacter) return;

    bIsSlide = false;

    if (MoveComp)
    {
        MoveComp->bSlide = false;
    }

    if (OwnerCharacter->IsLocallyControlled() && GetNetMode() != NM_DedicatedServer)
    {
        if (USkeletalMeshComponent* Mesh = OwnerCharacter->GetMesh())
        {
            if (UAnimInstance* AnimInstance = Mesh->GetAnimInstance())
            {
                if (OwnerCharacter->SlideMontage)
                {
                    AnimInstance->Montage_Stop(0.2f, OwnerCharacter->SlideMontage);
                }
            }
        }
    }
}

bool UHamaComponent::CanDive() const
{
    if (!OwnerCharacter || !MoveComp) return false;
    if (bIsDiving || bIsDowned || bIsSlide || MoveComp->IsFalling()) return false;
    if (Stamina < 20.f) return false;

    return true;
}

void UHamaComponent::StartDive()
{
    bIsDiving = true;
    DecreaseStamina(20.f);

    if (MoveComp)
    {
        MoveComp->bDiving = true;
    }

    SetSprinting(false);
}

void UHamaComponent::StopDive()
{
    if (!bIsDiving) return;

    bIsDiving = false;

    if (MoveComp)
    {
        MoveComp->bDiving = false;
    }
}

void UHamaComponent::DecreaseStamina(float Amount)
{
    Stamina = FMath::Clamp(Stamina - Amount, 0.f, MaxStamina);

    if (Stamina <= 0.f)
    {
        bIsExhausted = true;
    }

    if (!bIsSprinting)
    {
        const float Delay = bIsExhausted ? PenaltyStamina : NormalDelayStamina;
        StartStaminaRegen(Delay);
    }
}

void UHamaComponent::StartStaminaRegen(float Delay)
{
    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().SetTimer(StaminaRegenTimerHandle, this,
            &UHamaComponent::RegenerateStamina, 0.1f, true, Delay);
    }
}

void UHamaComponent::StartSprinting()
{
    SetSprinting(true);
}

void UHamaComponent::StopSprinting()
{
    SetSprinting(false);
}

void UHamaComponent::SetSprinting(bool bNewSprinting)
{
    if (bNewSprinting && (bIsExhausted || Stamina <= 0.f || bIsDowned || bIsSlide || bIsDiving || bIsAiming))
    {
        bNewSprinting = false;
    }

    if (bIsSprinting == bNewSprinting)
    {
        if (MoveComp && MoveComp->bSprinting != bIsSprinting)
        {
            MoveComp->bSprinting = bIsSprinting;
        }
        return;
    }

    bIsSprinting = bNewSprinting;

    if (GetOwner() && GetOwner()->HasAuthority())
    {
        MARK_PROPERTY_DIRTY_FROM_NAME(UHamaComponent, bIsSprinting, this);
    }

    if (MoveComp)
    {
        MoveComp->bSprinting = bIsSprinting;
    }

    UWorld* World = GetWorld();
    if (!World) return;

    World->GetTimerManager().ClearTimer(StaminaDrainTimerHandle);

    if (bIsSprinting)
    {
        World->GetTimerManager().ClearTimer(StaminaRegenTimerHandle);
        World->GetTimerManager().SetTimer(StaminaDrainTimerHandle, this, &UHamaComponent::DrainStamina, 0.1f, true);
    }
    else
    {
        if (OwnerCharacter && !bIsSlide && !bIsDiving)
        {
            OwnerCharacter->ResetValuesAfterSprint();
        }

        const float RegenDelay = bIsExhausted ? PenaltyStamina : NormalDelayStamina;
        World->GetTimerManager().SetTimer(
            StaminaRegenTimerHandle,
            this,
            &UHamaComponent::RegenerateStamina,
            0.1f,
            true,
            RegenDelay
        );
    }
}

void UHamaComponent::DrainStamina()
{
    if (!OwnerCharacter || !MoveComp) return;

    if (bIsDowned || bIsSlide || bIsDiving || bIsAiming || MoveComp->IsFalling())
    {
        SetSprinting(false);
        return;
    }

    // ١. پشکنینی ئینپوتی یاریزان (Acceleration)
    const FVector CurrentAccel = MoveComp->GetCurrentAcceleration();
    const float MinSprintRatio = 0.75f;
    const float MinRequiredAccel = MoveComp->GetMaxAcceleration() * MinSprintRatio;
    const float MinRequiredAccelSq = FMath::Square(MinRequiredAccel);

    if (CurrentAccel.SizeSquared2D() < MinRequiredAccelSq)
    {
        SetSprinting(false);
        return;
    }

    const FVector Forward2D = OwnerCharacter->GetActorForwardVector().GetSafeNormal2D();
    const FVector NormalizedAccel = CurrentAccel.GetSafeNormal2D();
    const float ForwardDot = FVector::DotProduct(Forward2D, NormalizedAccel);

    if (ForwardDot < 0.6f)
    {
        SetSprinting(false);
        return;
    }

    // =========================================================================
    // ٢. چارەسەری بەربەست: پشکنینی خێرایی فیزیایی ڕاستەقینە (Physical Velocity)
    // =========================================================================
    const FVector CurrentVelocity = MoveComp->Velocity;
    const float CurrentSpeedSq = CurrentVelocity.SizeSquared2D();
    const float MinSprintingVelocityThreshold = 400.f;

    if (CurrentSpeedSq < FMath::Square(MinSprintingVelocityThreshold))
    {
        SetSprinting(false);
        return;
    }

    const float VelocityForwardDot = FVector::DotProduct(Forward2D, CurrentVelocity.GetSafeNormal2D());
    if (VelocityForwardDot < 0.5f)
    {
        SetSprinting(false);
        return;
    }

    Stamina = FMath::Clamp(Stamina - StaminaDrainRate * 0.1f, 0.f, MaxStamina);

    if (Stamina <= 0.f)
    {
        bIsExhausted = true;
        SetSprinting(false);
        return;
    }
}

void UHamaComponent::RegenerateStamina()
{
    if (bIsSlide) return;

    bIsExhausted = false;

    Stamina = FMath::Clamp(Stamina + StaminaRegenRate * 0.1f, 0.f, MaxStamina);

    if (Stamina >= MaxStamina)
    {
        if (UWorld* World = GetWorld())
        {
            World->GetTimerManager().ClearTimer(StaminaRegenTimerHandle);
        }
        return;
    }
}

void UHamaComponent::UpgradeMaxStamina(float NewMaxStamina)
{
    const float StaminaRatio = (MaxStamina > 0.f) ? (Stamina / MaxStamina) : 1.0f;
    MaxStamina = NewMaxStamina;
    Stamina = MaxStamina * StaminaRatio;

    if (!bIsSprinting)
    {
        if (UWorld* World = GetWorld())
        {
            if (!World->GetTimerManager().IsTimerActive(StaminaRegenTimerHandle))
            {
                const float Delay = bIsExhausted ? PenaltyStamina : NormalDelayStamina;
                StartStaminaRegen(Delay);
            }
        }
    }
}

void UHamaComponent::ResetStamina()
{
    MaxStamina = 100.f;
    Stamina = 100.f;
    bIsExhausted = false;
}

void UHamaComponent::SyncStatesFromCMC(bool bInSlide, bool bInDiving, bool bInSprinting)
{
    if (!GetOwner() || !GetOwner()->HasAuthority()) return;

    if (bIsSlide != bInSlide)
    {
        bIsSlide = bInSlide;
        MARK_PROPERTY_DIRTY_FROM_NAME(UHamaComponent, bIsSlide, this);
        OnRep_Slide();
    }

    if (bIsDiving != bInDiving)
    {
        bIsDiving = bInDiving;
        MARK_PROPERTY_DIRTY_FROM_NAME(UHamaComponent, bIsDiving, this);
        OnRep_Dive();
    }

    if (bIsSprinting != bInSprinting)
    {
        bIsSprinting = bInSprinting;
        MARK_PROPERTY_DIRTY_FROM_NAME(UHamaComponent, bIsSprinting, this);
        OnRep_Sprinting();
    }
}

void UHamaComponent::OnRep_Sprinting()
{
    if (!OwnerCharacter || OwnerCharacter->IsLocallyControlled()) return;

    if (MoveComp)
    {
        MoveComp->bSprinting = bIsSprinting;
    }
}

void UHamaComponent::OnRep_Aiming()
{
    if (!OwnerCharacter || OwnerCharacter->IsLocallyControlled()) return;

    if (MoveComp)
    {
        MoveComp->bAiming = bIsAiming;
    }
}

void UHamaComponent::OnRep_Slide()
{
    if (!OwnerCharacter || OwnerCharacter->IsLocallyControlled()) return;

    if (MoveComp)
    {
        MoveComp->bSlide = bIsSlide;
    }

    if (GetNetMode() == NM_DedicatedServer) return;

    USkeletalMeshComponent* Mesh = OwnerCharacter->GetMesh();
    if (!Mesh) return;

    UAnimInstance* AnimInstance = Mesh->GetAnimInstance();
    if (!AnimInstance || !OwnerCharacter->SlideMontage) return;

    if (bIsSlide)
    {
        AnimInstance->Montage_Play(OwnerCharacter->SlideMontage);
    }
    else
    {
        AnimInstance->Montage_Stop(0.2f, OwnerCharacter->SlideMontage);
    }
}

void UHamaComponent::OnRep_Down()
{
    if (!OwnerCharacter) return;

    ApplyDownedState();

    if (MoveComp)
    {
        MoveComp->bDowned = bIsDowned;
        if (bIsDowned)
        {
            MoveComp->bSprinting = false;
            MoveComp->bAiming = false;
            MoveComp->bSlide = false;
            MoveComp->bDiving = false;
        }
    }
}

void UHamaComponent::OnRep_Dive()
{
    if (!OwnerCharacter || OwnerCharacter->IsLocallyControlled()) return;

    if (MoveComp)
    {
        MoveComp->bDiving = bIsDiving;
    }

    if (GetNetMode() == NM_DedicatedServer) return;

    USkeletalMeshComponent* Mesh = OwnerCharacter->GetMesh();
    if (!Mesh) return;

    UAnimInstance* AnimInstance = Mesh->GetAnimInstance();
    if (!AnimInstance || !OwnerCharacter->DiveMontage) return;

    if (bIsDiving)
    {
        AnimInstance->Montage_Play(OwnerCharacter->DiveMontage);
    }
    else
    {
        AnimInstance->Montage_Stop(0.2f, OwnerCharacter->DiveMontage);
    }
}