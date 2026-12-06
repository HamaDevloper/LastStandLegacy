#include "BasePowerSwitch.h"
#include "Net/UnrealNetwork.h"
#include "Net/Core/PushModel/PushModel.h"
#include "LastStandLegacyGameState.h"
#include "Kismet/GameplayStatics.h"
#include "Hama.h"

#define LOCTEXT_NAMESPACE "PowerSwitchSystem"

ABasePowerSwitch::ABasePowerSwitch()
{
    PrimaryActorTick.bCanEverTick = false;
    PrimaryActorTick.bStartWithTickEnabled = false;
    bReplicates = true;
    SetReplicatingMovement(false);

    NetDormancy = DORM_DormantAll;

    SetNetUpdateFrequency(1.0f);
    SetMinNetUpdateFrequency(0.5f);

    SwitchFrameMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("SwitchFrameMesh"));
    SwitchFrameMesh->SetMobility(EComponentMobility::Static);
    SwitchFrameMesh->SetCollisionProfileName(TEXT("BlockAll"));
    SwitchFrameMesh->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    SwitchFrameMesh->SetGenerateOverlapEvents(true);
    SwitchFrameMesh->PrimaryComponentTick.bCanEverTick = false;
    RootComponent = SwitchFrameMesh;

    SwitchLeverMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("SwitchLeverMesh"));
    SwitchLeverMesh->SetupAttachment(SwitchFrameMesh);
    SwitchLeverMesh->SetCollisionProfileName(TEXT("NoCollision"));
    SwitchLeverMesh->SetGenerateOverlapEvents(false);
    SwitchLeverMesh->SetMobility(EComponentMobility::Movable);
    SwitchLeverMesh->PrimaryComponentTick.bCanEverTick = false;
}

void ABasePowerSwitch::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);

    FDoRepLifetimeParams Param;
    Param.bIsPushBased = true;
    Param.Condition = COND_None;
    Param.RepNotifyCondition = REPNOTIFY_OnChanged;

    DOREPLIFETIME_WITH_PARAMS_FAST(ABasePowerSwitch, bIsSwitchedOn, Param);
}

bool ABasePowerSwitch::CanInteract(AHama* InteractingPlayer)
{
    if (GEngine)
    {
        GEngine->AddOnScreenDebugMessage(100, 0.2f, FColor::Red,
            FString::Printf(TEXT("[PowerSwitch] CanInteract! SwitchedOn=%d"), bIsSwitchedOn));
    }

    if (!IsValid(InteractingPlayer) || bIsSwitchedOn) return false;
    if (!InteractingPlayer->SetCanInteract()) return false;

    return true;
}

bool ABasePowerSwitch::Client_PreInteract(AHama* InteractingPlayer)
{
    if (!InteractingPlayer || !CanInteract(InteractingPlayer))
    {
        return false;
    }

    constexpr float MaxDistSq = 250.0f * 250.0f;
    const float DistSq = FVector::DistSquared(GetActorLocation(), InteractingPlayer->GetActorLocation());
    if (DistSq > MaxDistSq)
    {
        return false;
    }

    return true;
}

void ABasePowerSwitch::Interact(AHama* InteractingPlayer)
{
    if (!InteractingPlayer || !HasAuthority() || !CanInteract(InteractingPlayer)) return;

    constexpr float MaxDistSq = 250.0f * 250.0f;
    const float DistSq = FVector::DistSquared(GetActorLocation(), InteractingPlayer->GetActorLocation());
    if (DistSq > MaxDistSq) return;

    bIsSwitchedOn = true;
    MARK_PROPERTY_DIRTY_FROM_NAME(ABasePowerSwitch, bIsSwitchedOn, this);

    if (UWorld* World = GetWorld())
    {
        if (ALastStandLegacyGameState* GS = World->GetGameState<ALastStandLegacyGameState>())
        {
            GS->SetPowerState(true);
        }
    }

    FlushNetDormancy();
    ForceNetUpdate();
    SetNetDormancy(DORM_DormantAll);

    if (!IsRunningDedicatedServer())
    {
        OnRep_IsSwitchedOn();
    }
}

FText ABasePowerSwitch::GetInteractMessage(AHama* InteractingPlayer)
{
    if (GEngine)
    {
        GEngine->AddOnScreenDebugMessage(101, 0.2f, FColor::Yellow,
            FString::Printf(TEXT("[PowerSwitch] Called! SwitchedOn=%d | PlayerValid=%d"), bIsSwitchedOn, IsValid(InteractingPlayer)));
    }

    if (bIsSwitchedOn || !IsValid(InteractingPlayer))
    {
        return FText::GetEmpty();
    }

    if (!CachedPC.IsValid())
    {
        CachedPC = Cast<AHamaPlayerController>(InteractingPlayer->GetController());
    }

    AHamaPlayerController* PC = CachedPC.Get();
    const EInputDeviceBrand CurrentBrand = PC ? PC->CurrentInputBrand : EInputDeviceBrand::KeyboardMouse;

    if (bHasCachedMessage && CachedInputBrand == CurrentBrand)
    {
        if (GEngine)
        {
            GEngine->AddOnScreenDebugMessage(102, 0.2f, FColor::Cyan,
                FString::Printf(TEXT("[PowerSwitch] Cache Hit: %s"), *CachedInteractMessage.ToString()));
        }
        return CachedInteractMessage;
    }

    CachedInputBrand = CurrentBrand;
    bHasCachedMessage = true;

    FFormatNamedArguments Args;
    Args.Add(TEXT("Key"), PC ? PC->GetInteractKeyText() : FText::FromString(TEXT("F")));

    CachedInteractMessage = FText::Format(LOCTEXT("PowerSwitchTurnOn", "Press [{Key}] to Turn On Power"), Args);

    if (GEngine)
    {
        GEngine->AddOnScreenDebugMessage(103, 2.0f, FColor::Green,
            FString::Printf(TEXT("[PowerSwitch] Built New: %s | PC=%s"), *CachedInteractMessage.ToString(), *GetNameSafe(PC)));
    }

    return CachedInteractMessage;
}

void ABasePowerSwitch::OnRep_IsSwitchedOn()
{
    if (bIsSwitchedOn)
    {

        CachedInteractMessage = FText::GetEmpty();

        if (SwitchLeverMesh)
        {
            SwitchLeverMesh->SetRelativeRotation(FRotator(-80.0f, 0.0f, 0.0f));
        }

        if (PowerOnSound)
        {
            UGameplayStatics::PlaySoundAtLocation(this, PowerOnSound, GetActorLocation());
        }

        if (SwitchFrameMesh)
        {
            SwitchFrameMesh->SetCollisionResponseToAllChannels(ECR_Ignore);
        }
    }
}

#undef LOCTEXT_NAMESPACE