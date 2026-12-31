#include "HamaPlayerState.h"
#include "Net/UnrealNetwork.h"
#include "Net/Core/PushModel/PushModel.h"
#include "Hama.h"
#include "HamaAbilityComponent.h"
#include "GobbleGumComponent.h"

AHamaPlayerState::AHamaPlayerState()
{
    SetNetUpdateFrequency(10.f);
    SetMinNetUpdateFrequency(2.f);

    Kills = 0;
}

void AHamaPlayerState::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);

    FDoRepLifetimeParams SharedParams;
    SharedParams.bIsPushBased = true;

    SharedParams.Condition = COND_None;
    DOREPLIFETIME_WITH_PARAMS_FAST(AHamaPlayerState, Points, SharedParams);
    DOREPLIFETIME_WITH_PARAMS_FAST(AHamaPlayerState, Kills, SharedParams);
    DOREPLIFETIME_WITH_PARAMS_FAST(AHamaPlayerState, AssignedRole, SharedParams);
    DOREPLIFETIME_WITH_PARAMS_FAST(AHamaPlayerState, Downes, SharedParams);
    DOREPLIFETIME_WITH_PARAMS_FAST(AHamaPlayerState, Revives, SharedParams);
}

void AHamaPlayerState::SetAssignedRole(EHamaAbilityType NewRole)
{
    if (HasAuthority())
    {
        AssignedRole = NewRole;
        MARK_PROPERTY_DIRTY_FROM_NAME(AHamaPlayerState, AssignedRole, this);

        if (AHama* HamaChar = Cast<AHama>(GetPawn()))
        {
            HamaChar->ApplyRoleVisuals(AssignedRole);
            if (UHamaAbilityComponent* AbilityComp = HamaChar->FindComponentByClass<UHamaAbilityComponent>())
            {
                AbilityComp->SetAssignedAbility(AssignedRole);
            }
        }
    }
}

void AHamaPlayerState::OnRep_AssignedRole()
{
    if (AHama* HamaChar = Cast<AHama>(GetPawn()))
    {
        HamaChar->ApplyRoleVisuals(AssignedRole);

        if (UHamaAbilityComponent* AbilityComp = HamaChar->FindComponentByClass<UHamaAbilityComponent>())
        {
            AbilityComp->SetAssignedAbility(AssignedRole);
        }
    }
}

void AHamaPlayerState::SetPoints(int32 NewPoints)
{
    if (!HasAuthority()) return;

    const int32 ClampedPoints = FMath::Clamp(NewPoints, 0, MaxPointToEarn);
    if (Points == ClampedPoints) return;

    Points = ClampedPoints;
    MARK_PROPERTY_DIRTY_FROM_NAME(AHamaPlayerState, Points, this);

    if (GetNetMode() != NM_DedicatedServer)
    {
        OnRep_Points();
    }
}

void AHamaPlayerState::AddPoints(int32 Amount, bool bAffectedByMultiplier, bool bCanSharePoints)
{
    if (!HasAuthority() || Amount <= 0) return;

    int32 FinalAmount = Amount;
    const UGobbleGumComponent* GumComp = nullptr;

    if (const AHama* PlayerChar = GetPawn<AHama>())
    {
        GumComp = PlayerChar->GetGobbleGumComponent();
        if (bAffectedByMultiplier && GumComp)
        {
            FinalAmount = FMath::RoundToInt(static_cast<float>(Amount) * GumComp->GetPointsMultiplier());
        }
    }

    Points = FMath::Clamp(Points + FinalAmount, 0, MaxPointToEarn);
    MARK_PROPERTY_DIRTY_FROM_NAME(AHamaPlayerState, Points, this);
    
    if (GetNetMode() != NM_DedicatedServer)
    {
        OnRep_Points();
    }
       
    if (bCanSharePoints && GumComp && GumComp->IsWealthSharinActive())
    {
        if (const AGameStateBase* GS = GetWorld() ? GetWorld()->GetGameState() : nullptr)
        {
            for (APlayerState* PS : GS->PlayerArray)
            {
                if (AHamaPlayerState* OtherPS = Cast<AHamaPlayerState>(PS))
                {
                    if (OtherPS == this) continue;

                    OtherPS->AddPoints(FinalAmount, false, false);
                }
            }
        }
    }
}

void AHamaPlayerState::RemovePoints(int32 Amount)
{
    if (HasAuthority() && Amount > 0)
    {
        Points = FMath::Max(0, Points - Amount);
        MARK_PROPERTY_DIRTY_FROM_NAME(AHamaPlayerState, Points, this);
        
        if (GetNetMode() != NM_DedicatedServer)
        {
            OnRep_Points();
        }
    }
}

void AHamaPlayerState::AddKills(int32 Amount)
{
    if (HasAuthority() && Amount > 0)
    {
        Kills += Amount;
        MARK_PROPERTY_DIRTY_FROM_NAME(AHamaPlayerState, Kills, this);
        
        if (GetNetMode() != NM_DedicatedServer)
        {
            OnRep_Kills();
        }
      
    }
}

void AHamaPlayerState::AddDowns(int32 Amount)
{
    if (HasAuthority() && Amount > 0)
    {
        Downes += Amount;
        MARK_PROPERTY_DIRTY_FROM_NAME(AHamaPlayerState, Downes, this);

        if (GetNetMode() != NM_DedicatedServer)
        {
            OnRep_Downed();
        }
       
    }
}

void AHamaPlayerState::AddRevives(int32 Amount)
{
    if (HasAuthority() && Amount > 0)
    {
        Revives += Amount;
        MARK_PROPERTY_DIRTY_FROM_NAME(AHamaPlayerState, Revives, this);

        if (GetNetMode() != NM_DedicatedServer)
        {
            OnRep_Revived();
        }
    }
}

void AHamaPlayerState::OnRep_Points()
{
    OnPointsChanged.ExecuteIfBound(Points);
}

void AHamaPlayerState::OnRep_Kills()
{
    OnKillsChanged.ExecuteIfBound(Kills);
}

void AHamaPlayerState::OnRep_Downed()
{
    OnDownsChanged.ExecuteIfBound(Downes);
}

void AHamaPlayerState::OnRep_Revived()
{
    OnRevivesChanged.ExecuteIfBound(Revives);
}

void AHamaPlayerState::SetLegacyKeeperArmed(bool bArmed)
{
    if (!HasAuthority()) return;
    bIsLegacyKeeperArmed = bArmed;
}

void AHamaPlayerState::SaveLoadoutForLegacyKeeper(const TArray<TSubclassOf<ABaseWeapon>>& WeaponsToSave)
{
    if (!HasAuthority() || !bIsLegacyKeeperArmed || WeaponsToSave.Num() == 0) return;

    SavedLegacyLoadout = WeaponsToSave;
    bHasPendingLegacyLoadout = true;
    bIsLegacyKeeperArmed = false;

#if !UE_BUILD_SHIPPING
    UE_LOG(LogTemp, Warning, TEXT("[LegacyKeeper] Saved %d weapons for %s"), SavedLegacyLoadout.Num(), *GetPlayerName());
#endif
}

TArray<TSubclassOf<ABaseWeapon>> AHamaPlayerState::ConsumePendingLegacyLoadout()
{
    if (!HasAuthority()) return {};
    TArray<TSubclassOf<ABaseWeapon>> Result = MoveTemp(SavedLegacyLoadout);
    SavedLegacyLoadout.Empty();
    bHasPendingLegacyLoadout = false;
    return Result;
}