#include "TaskMachine.h"
#include "Components/BoxComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Hama.h"
#include "HamaPlayerState.h"
#include "LastStandLegacyGameState.h"
#include "TaskComponent.h"
#include "Kismet/GameplayStatics.h"

ATaskMachine::ATaskMachine()
{
    PrimaryActorTick.bCanEverTick = false;
    bReplicates = true;
    SetReplicatingMovement(false);

    SetNetDormancy(ENetDormancy::DORM_DormantAll);
    SetNetUpdateFrequency(1.0f);
    SetMinNetUpdateFrequency(0.5f);

    TriggerBox = CreateDefaultSubobject<UBoxComponent>(TEXT("TriggerBox"));
    RootComponent = TriggerBox;
    TriggerBox->SetMobility(EComponentMobility::Static);
    TriggerBox->SetCollisionProfileName(TEXT("Trigger"));
    TriggerBox->SetCollisionResponseToChannel(ECC_Intract, ECR_Block);
    TriggerBox->PrimaryComponentTick.bCanEverTick = false;

    MachineMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("MachineMesh"));
    MachineMesh->SetupAttachment(RootComponent);
    MachineMesh->SetMobility(EComponentMobility::Static);
    MachineMesh->SetCollisionProfileName(TEXT("BlockAllDynamic"));
    MachineMesh->SetCollisionResponseToChannel(ECC_Intract, ECR_Ignore);
    MachineMesh->PrimaryComponentTick.bCanEverTick = false;

    MachineLight = CreateDefaultSubobject<UPointLightComponent>(TEXT("MachineLight"));
    MachineLight->SetupAttachment(MachineMesh);
    MachineLight->SetMobility(EComponentMobility::Stationary);
    MachineLight->SetCastShadows(false);
    MachineLight->SetIntensity(2000.f);
    MachineLight->SetLightColor(FLinearColor(1.0f, 0.7f, 0.1f));
    MachineLight->PrimaryComponentTick.bCanEverTick = false;
}


void ATaskMachine::BeginPlay()
{
    Super::BeginPlay();
    GetCachedTaskComp();
}

UTaskComponent* ATaskMachine::GetCachedTaskComp()
{
    if (!CachedGameState.IsValid())
    {
        if (UWorld* World = GetWorld())
        {
            CachedGameState = World->GetGameState<ALastStandLegacyGameState>();
        }
    }

    if (!CachedTaskComp.IsValid() && CachedGameState.IsValid())
    {
        CachedTaskComp = CachedGameState->GetTaskComponent();
    }

    return CachedTaskComp.Get();
}

bool ATaskMachine::CanInteract(AHama* InteractingPlayer)
{
    if (!IsValid(InteractingPlayer) || !InteractingPlayer->SetCanInteract()) return false;

    UTaskComponent* TaskComp = GetCachedTaskComp();
    return TaskComp && TaskComp->CanStartNewTask();
}

bool ATaskMachine::Client_PreInteract(AHama* InteractingPlayer)
{
    if (!InteractingPlayer || !CanInteract(InteractingPlayer)) return false;

    const float DistSq = FVector::DistSquared(GetActorLocation(), InteractingPlayer->GetActorLocation());
    if (DistSq > MaxInteractDistanceSq) return false;

    ALastStandLegacyGameState* GS = CachedGameState.Get();
    if (!GS) return false;

    if (bRequirePower && !GS->bIsPowerOn)
    {
        if (RejectSound && InteractingPlayer->IsLocallyControlled())
        {
            UGameplayStatics::PlaySound2D(this, RejectSound);
        }
        return false;
    }

    if (!bIsFree)
    {
        AHamaPlayerState* PS = InteractingPlayer->GetPlayerState<AHamaPlayerState>();
        if (!PS || PS->GetPoints() < TaskCost)
        {
            if (RejectSound && InteractingPlayer->IsLocallyControlled())
            {
                UGameplayStatics::PlaySound2D(this, RejectSound);
            }
            return false;
        }
    }

    if (AcceptSound && InteractingPlayer->IsLocallyControlled())
    {
        UGameplayStatics::PlaySound2D(this, AcceptSound);
    }

    return true;
}

void ATaskMachine::Interact(AHama* InteractingPlayer)
{
    if (!HasAuthority() || !IsValid(InteractingPlayer) || !CanInteract(InteractingPlayer)) return;

    const float DistSq = FVector::DistSquared(GetActorLocation(), InteractingPlayer->GetActorLocation());
    if (DistSq > MaxInteractDistanceSq) return; 

    UTaskComponent* TaskComp = GetCachedTaskComp();
    ALastStandLegacyGameState* GS = CachedGameState.Get();
  
    if (!GS || !TaskComp) return;

    if (bRequirePower && !GS->bIsPowerOn) return;

    AHamaPlayerState* PS = nullptr;
    if (!bIsFree)
    {
        PS = InteractingPlayer->GetPlayerState<AHamaPlayerState>();
        if (!PS || PS->GetPoints() < TaskCost) return;
    }

    if (!TaskComp->StartRandomTask()) return;

    if (PS)
    {
        PS->RemovePoints(TaskCost);
    }
}

#define LOCTEXT_NAMESPACE "TaskSystem"

FText ATaskMachine::GetInteractMessage(AHama* InteractingPlayer)
{
    if (!IsValid(InteractingPlayer))
    {
        return FText::GetEmpty();
    }

    UTaskComponent* TaskComp = GetCachedTaskComp();
    ALastStandLegacyGameState* GS = CachedGameState.Get();
    if (!GS || !TaskComp)
    {
        return FText::GetEmpty();
    }

    if (!CachedPC.IsValid())
    {
        CachedPC = Cast<AHamaPlayerController>(InteractingPlayer->GetController());
    }

    AHamaPlayerController* PC = CachedPC.Get();
    const EInputDeviceBrand CurrentBrand = PC ? PC->CurrentInputBrand : EInputDeviceBrand::KeyboardMouse;

    const bool bNeedsPower = (bRequirePower && !GS->bIsPowerOn);
    const bool bTaskActive = TaskComp->IsTaskActive();
    const bool bHasRemaining = TaskComp->HasRemainingTasks();

    if (bHasCachedMessage &&
        bCachedNeedsPower == bNeedsPower &&
        bCachedTaskActive == bTaskActive &&
        bCachedHasRemaining == bHasRemaining &&
        bCachedIsFree == bIsFree &&
        CachedTaskCost == TaskCost &&
        CachedInputBrand == CurrentBrand)
    {
        return CachedInteractMessage;
    }

    bCachedNeedsPower = bNeedsPower;
    bCachedTaskActive = bTaskActive;
    bCachedHasRemaining = bHasRemaining;
    bCachedIsFree = bIsFree;
    CachedTaskCost = TaskCost;
    CachedInputBrand = CurrentBrand;
    bHasCachedMessage = true;

    if (bNeedsPower)
    {
        CachedInteractMessage = LOCTEXT("TaskNeedPower", "You must turn on the power first!");
    }
    else if (bTaskActive)
    {
        CachedInteractMessage = LOCTEXT("TaskInProgress", "A Task is already active!");
    }
    else if (!bHasRemaining)
    {
        CachedInteractMessage = LOCTEXT("TasksAllDone", "All Tasks completed!");
    }
    else
    {
        FFormatNamedArguments Args;
        Args.Add(TEXT("Key"), PC ? PC->GetInteractKeyText() : FText::FromString(TEXT("F")));

        if (bIsFree)
        {
            CachedInteractMessage = FText::Format(LOCTEXT("TaskStartFree", "Press [{Key}] to start a Task [FREE]"), Args);
        }
        else
        {
            Args.Add(TEXT("Cost"), FText::FromString(FString::FromInt(TaskCost)));
            CachedInteractMessage = FText::Format(LOCTEXT("TaskStartCost", "Press [{Key}] to start a Task [Cost: {Cost}]"), Args);
        }
    }

    return CachedInteractMessage;
}

#undef LOCTEXT_NAMESPACE