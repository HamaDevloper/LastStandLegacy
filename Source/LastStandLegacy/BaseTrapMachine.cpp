#include "BaseTrapMachine.h"
#include "Components/StaticMeshComponent.h"
#include "Components/SphereComponent.h"
#include "Net/UnrealNetwork.h"
#include "TimerManager.h"
#include "Hama.h"
#include "HamaPlayerState.h"
#include "Kismet/GameplayStatics.h"
#include "GobbleGumComponent.h"

ABaseTrapMachine::ABaseTrapMachine()
{
    PrimaryActorTick.bCanEverTick = false;
    PrimaryActorTick.bStartWithTickEnabled = false;

    bReplicates = true;
    SetReplicateMovement(false);
    SetNetUpdateFrequency(10.0f);
    SetMinNetUpdateFrequency(2.0f);

    SetNetDormancy(DORM_DormantAll);

    RootComp = CreateDefaultSubobject<USceneComponent>(TEXT("RootComp"));
    SetRootComponent(RootComp);

    MachineMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("MachineMesh"));
    MachineMesh->SetupAttachment(RootComp);
    MachineMesh->SetCollisionProfileName(TEXT("BlockAllDynamic"));

    InteractCollision = CreateDefaultSubobject<USphereComponent>(TEXT("InteractCollision"));
    InteractCollision->SetupAttachment(RootComp);
    InteractCollision->SetSphereRadius(150.0f);
    InteractCollision->SetCollisionProfileName(TEXT("Trigger"));

    TrapState = ETrapMachineState::Ready;
    ActivationCost = 1000;
    ActiveDuration = 25.0f;
    CooldownDuration = 30.0f;
}

void ABaseTrapMachine::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);

    FDoRepLifetimeParams SharedParams;
    SharedParams.bIsPushBased = true;
    DOREPLIFETIME_WITH_PARAMS_FAST(ABaseTrapMachine, TrapState, SharedParams);
}

bool ABaseTrapMachine::HasOverclockedCircuit(const AHama* Player) const
{
    if (!Player) return false;

    if (const UGobbleGumComponent* GumComp = Player->GetGobbleGumComponent())
    {
        return GumComp->IsOverclockedCircuitActive();
    }

    return false;
}

int32 ABaseTrapMachine::GetCurrentCost(const AHama* Player) const
{
    if (Player && (Player->IsShoppingFreeActive() || HasOverclockedCircuit(Player)))
    {
        return 0;
    }
    return ActivationCost;
}

bool ABaseTrapMachine::CanInteract(AHama* InteractingPlayer)
{
    if (!IsValid(InteractingPlayer)) return false;
    if (!InteractingPlayer->SetCanInteract()) return false;
    return (TrapState == ETrapMachineState::Ready);
}

bool ABaseTrapMachine::Client_PreInteract(AHama* InteractingPlayer)
{
    if (!IsValid(InteractingPlayer) || !InteractingPlayer->SetCanInteract())
    {
        return false;
    }

    const float DistSq = FVector::DistSquared(GetActorLocation(), InteractingPlayer->GetActorLocation());
    if (DistSq > FMath::Square(250.0f)) return false;

    const int32 Cost = GetCurrentCost(InteractingPlayer);
    if (AHamaPlayerState* PS = InteractingPlayer->GetPlayerState<AHamaPlayerState>())
    {
        if (PS->GetPoints() < Cost)
        {
            if (RejectSound && InteractingPlayer->IsLocallyControlled())
            {
                UGameplayStatics::PlaySound2D(this, RejectSound);
            }
            return false;
        }
    }

    return true;
}

void ABaseTrapMachine::Interact(AHama* InteractingPlayer)
{
    if (!InteractingPlayer || !HasAuthority() || !CanInteract(InteractingPlayer))
    {
        return;
    }

    const float DistSq = FVector::DistSquared(GetActorLocation(), InteractingPlayer->GetActorLocation());
    if (DistSq > FMath::Square(250.0f)) return;

    const int32 Cost = GetCurrentCost(InteractingPlayer);
    AHamaPlayerState* PS = InteractingPlayer->GetPlayerState<AHamaPlayerState>();
    if (!PS || PS->GetPoints() < Cost) return;

    if (Cost > 0)
    {
        PS->RemovePoints(Cost);
    }

    if (UGobbleGumComponent* GumComp = InteractingPlayer->FindComponentByClass<UGobbleGumComponent>())
    {
        if (GumComp->IsOverclockedCircuitActive())
        {
            bIsOverclockedActivation = true;
            ActivatingPlayer = InteractingPlayer;
            GumComp->ConsumeEventTriggeredGum();
        }
    }

    ActivateTrap_Server();
}

void ABaseTrapMachine::SetTrapState_Server(ETrapMachineState NewState)
{
    if (!HasAuthority() || TrapState == NewState) return;

    // ١. سەرەتا بەخەبەرهێنانەوە پێش گۆڕینی گۆڕاوەکە
    if (NewState == ETrapMachineState::Ready || NewState == ETrapMachineState::Off)
    {
        FlushNetDormancy();
    }
    else
    {
        SetNetDormancy(DORM_Awake);
        FlushNetDormancy();
    }

    // ٢. ئێستا گۆڕینی نرخەکە و نیشانەکردنی Dirty
    TrapState = NewState;
    MARK_PROPERTY_DIRTY_FROM_NAME(ABaseTrapMachine, TrapState, this);
    ForceNetUpdate();

    // ٣. ئەگەر گەڕایەوە سەر Ready یان Off، بیخەوە سەر DormantAll
    if (TrapState == ETrapMachineState::Ready || TrapState == ETrapMachineState::Off)
    {
        SetNetDormancy(DORM_DormantAll);
    }

    OnRep_TrapState();
}

#define LOCTEXT_NAMESPACE "TrapMachine"

FText ABaseTrapMachine::GetInteractMessage(AHama* InteractingPlayer)
{
    if (!IsValid(InteractingPlayer))
    {
        return FText::GetEmpty();
    }

    if (!CachedPC.IsValid())
    {
        CachedPC = Cast<AHamaPlayerController>(InteractingPlayer->GetController());
    }

    AHamaPlayerController* PC = CachedPC.Get();
    const EInputDeviceBrand CurrentBrand = PC ? PC->CurrentInputBrand : EInputDeviceBrand::KeyboardMouse;
    const int32 Cost = (TrapState == ETrapMachineState::Ready) ? GetCurrentCost(InteractingPlayer) : 0;

    // پشکنینی Cache: ئەگەر دۆخی تەڵەکە و نرخ و ئامێرەکە نەگۆڕابن، ڕاستەوخۆ پەیامە کۆنەکە دەگەڕێنێتەوە
    if (bHasCachedMessage &&
        CachedTrapState == TrapState &&
        CachedCost == Cost &&
        CachedInputBrand == CurrentBrand)
    {
        return CachedInteractMessage;
    }

    CachedTrapState = TrapState;
    CachedCost = Cost;
    CachedInputBrand = CurrentBrand;
    bHasCachedMessage = true;

    switch (TrapState)
    {
    case ETrapMachineState::Ready:
    {
        FFormatNamedArguments Args;
        Args.Add(TEXT("Key"), PC ? PC->GetInteractKeyText() : FText::FromString(TEXT("F")));

        if (Cost <= 0)
        {
            CachedInteractMessage = FText::Format(LOCTEXT("ActivateTrapFree", "Hold [{Key}] to activate trap [FREE]"), Args);
        }
        else
        {
            Args.Add(TEXT("Cost"), FText::FromString(FString::FromInt(Cost)));
            CachedInteractMessage = FText::Format(LOCTEXT("ActivateTrap", "Hold [{Key}] to activate trap [Cost: {Cost}]"), Args);
        }
        break;
    }

    case ETrapMachineState::Active:
        CachedInteractMessage = LOCTEXT("ActiveTrap", "Trap is currently active...");
        break;

    case ETrapMachineState::CoolDown:
        CachedInteractMessage = LOCTEXT("CoolDownTrap", "Trap is cooling down...");
        break;

    default:
        CachedInteractMessage = LOCTEXT("DefaultTrap", "Unknown trap state...");
        break;
    }

    return CachedInteractMessage;
}

#undef LOCTEXT_NAMESPACE

void ABaseTrapMachine::ActivateTrap_Server()
{
    if (!HasAuthority()) return;

    SetTrapState_Server(ETrapMachineState::Active);

    GetWorldTimerManager().SetTimer(
        TimerHandle_ActiveDuration,
        this,
        &ABaseTrapMachine::CooldownTrap_Server,
        ActiveDuration,
        false
    );

    OnTrapActivated_Server();
}

void ABaseTrapMachine::CooldownTrap_Server()
{
    if (!HasAuthority()) return;

    if (bIsOverclockedActivation)
    {
        ResetTrap_Server();
        return;
    }

    SetTrapState_Server(ETrapMachineState::CoolDown);

    GetWorldTimerManager().SetTimer(
        TimerHandle_CooldownDuration,
        this,
        &ABaseTrapMachine::ResetTrap_Server,
        CooldownDuration,
        false
    );

    OnTrapCooldown_Server();
}

void ABaseTrapMachine::ResetTrap_Server()
{
    if (!HasAuthority()) return;

    bIsOverclockedActivation = false;
    ActivatingPlayer.Reset();

    SetTrapState_Server(ETrapMachineState::Ready);
    OnTrapReset_Server();
}

void ABaseTrapMachine::AwardTrapKillPoints(int32 BaseKillPoints)
{
    if (!HasAuthority() || !bIsOverclockedActivation || BaseKillPoints <= 0) return;

    if (AHama* Player = ActivatingPlayer.Get())
    {
        if (AHamaPlayerState* PS = Player->GetPlayerState<AHamaPlayerState>())
        {
            const int32 BonusPoints = FMath::Max(1, BaseKillPoints / 2);
            PS->AddPoints(BonusPoints);
        }
    }
}

void ABaseTrapMachine::OnRep_TrapState()
{
    HandleStateVisuals_Client(TrapState);
}

void ABaseTrapMachine::HandleStateVisuals_Client(ETrapMachineState NewState)
{
    // ئەمە بە بەتاڵی دەمێنێتەوە بۆ ئەوەی منداڵەکان لە خوارەوە ئۆڤەرڕایدی بکەن
}