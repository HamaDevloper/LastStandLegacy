#include "BaseDoor.h"
#include "Net/UnrealNetwork.h"
#include "Net/Core/PushModel/PushModel.h"
#include "Components/StaticMeshComponent.h"
#include "Components/BoxComponent.h"
#include "HamaPlayerState.h"
#include "Hama.h"
#include "ZombieDirectorSubsystem.h"
#include "Kismet/GameplayStatics.h"
#include "LastStandLegacyGameState.h"

ABaseDoor::ABaseDoor()
{
    PrimaryActorTick.bCanEverTick = false;
    bReplicates = true;
    SetReplicatingMovement(false);

    NetDormancy = DORM_Initial;

    SetNetUpdateFrequency(1.f);
    SetMinNetUpdateFrequency(0.5f);

    DoorMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("DoorMesh"));
    RootComponent = DoorMesh;
    DoorMesh->SetMobility(EComponentMobility::Movable);
    DoorMesh->SetCollisionProfileName(TEXT("BlockAll"));
    DoorMesh->PrimaryComponentTick.bCanEverTick = false;
    DoorMesh->SetCanEverAffectNavigation(false);
}

void ABaseDoor::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);

    FDoRepLifetimeParams Param;
    Param.bIsPushBased = true;
    Param.Condition = COND_None;

    DOREPLIFETIME_WITH_PARAMS_FAST(ABaseDoor, bIsDoorOpen, Param);
}

int32 ABaseDoor::GetCurrentCost(const AHama* Player) const
{
    if (Player && Player->IsShoppingFreeActive())
    {
        return 0;
    }
    return DoorPrice;
}

bool ABaseDoor::CanInteract(AHama* InteractingPlayer)
{
    if (!IsValid(InteractingPlayer) || bIsDoorOpen) return false;

    if (!InteractingPlayer->SetCanInteract())
    {
        return false;
    }

    return true;
}

bool ABaseDoor::HasRequiredPower() const
{
    if (bCanOpenWithOutPower)
    {
        return true;
    }

    if (const UWorld* World = GetWorld())
    {
        if (const ALastStandLegacyGameState* GS = World->GetGameState<ALastStandLegacyGameState>())
        {
            return GS->bIsPowerOn;
        }
    }

    return false;
}

bool ABaseDoor::Client_PreInteract(AHama* InteractingPlayer)
{
    if (!InteractingPlayer || !CanInteract(InteractingPlayer) || bIsDoorOpen) return false;

    const float DistSq = FVector::DistSquared(GetActorLocation(), InteractingPlayer->GetActorLocation());
    if (DistSq > FMath::Square(250.0f)) return false;
    if (!HasRequiredPower())  return false;
 
    const int32 Cost = GetCurrentCost(InteractingPlayer);
    AHamaPlayerState* PS = InteractingPlayer->GetPlayerState<AHamaPlayerState>();
    if (!PS || PS->GetPoints() < Cost)
    {
        if (RejectSound && InteractingPlayer->IsLocallyControlled())
        {
            UGameplayStatics::PlaySound2D(this, RejectSound);
        }
        return false;
    }

    return true;
}

void ABaseDoor::Interact(AHama* InteractingPlayer)
{
    if (!HasAuthority() || !CanInteract(InteractingPlayer) || !HasRequiredPower()) return;

    const float DistSq = FVector::DistSquared(GetActorLocation(), InteractingPlayer->GetActorLocation());
    if (DistSq > FMath::Square(250.0f)) return;

    const int32 Cost = GetCurrentCost(InteractingPlayer);
    AHamaPlayerState* PS = InteractingPlayer->GetPlayerState<AHamaPlayerState>();
    if (PS && PS->GetPoints() >= Cost)
    {
        OpenDoor(InteractingPlayer, PS, Cost);
    }
}

#define LOCTEXT_NAMESPACE "DoorSystem"

FText ABaseDoor::GetInteractMessage(AHama* InteractingPlayer)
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
    const int32 Cost = GetCurrentCost(InteractingPlayer);

    if (bHasCachedMessage &&
        CachedCost == Cost &&
        CachedInputBrand == CurrentBrand)
    {
        return CachedInteractMessage;
    }

    CachedCost = Cost;
    CachedInputBrand = CurrentBrand;
    bHasCachedMessage = true;

    FFormatNamedArguments Args;
    Args.Add(TEXT("Key"), PC ? PC->GetInteractKeyText() : FText::FromString(TEXT("F")));

    if (Cost <= 0)
    {
        CachedInteractMessage = FText::Format(LOCTEXT("DoorOpenFree", "Press [{Key}] to Open Door [FREE]"), Args);
    }
    else
    {
        Args.Add(TEXT("Cost"), FText::FromString(FString::FromInt(Cost)));
        CachedInteractMessage = FText::Format(LOCTEXT("DoorOpenWithCost", "Press [{Key}] to Open Door [Cost: {Cost}]"), Args);
    }

    return CachedInteractMessage;
}

#undef LOCTEXT_NAMESPACE

#undef LOCTEXT_NAMESPACE

void ABaseDoor::OpenDoor(AHama* InteractingPlayer, AHamaPlayerState* PS, int32 Cost) 
{
    if (!HasAuthority() || !PS || bIsDoorOpen) return;

    if (Cost > 0)
    {
        PS->RemovePoints(Cost);
    }

    bIsDoorOpen = true;
    MARK_PROPERTY_DIRTY_FROM_NAME(ABaseDoor, bIsDoorOpen, this);

    // چالاککردنی سپۆن پۆینتەکانی ئەو ژوورەی کە ئەم دەرگایە دەیکاتەوە
    if (UWorld* World = GetWorld())
    {
        if (UZombieDirectorSubsystem* Director = World->GetSubsystem<UZombieDirectorSubsystem>())
        {
            if (UnlockZoneID > 0)
            {
                Director->UnlockZone(UnlockZoneID);
            }
            if (SecondaryZoneID > 0)
            {
                Director->UnlockZone(SecondaryZoneID);
            }
        }
    }

    FlushNetDormancy();
    ForceNetUpdate();
    SetNetDormancy(DORM_DormantAll);

    OnRep_OpenDoor();
}

void ABaseDoor::OnRep_OpenDoor()
{
    if (bIsDoorOpen)
    {
        DoorMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);

        if (DoorOpenSound)
        {
            UGameplayStatics::PlaySoundAtLocation(
                this,
                DoorOpenSound,
                GetActorLocation(),
                1.f,
                1.f
            );
        }
    }

    EventOnDoorOpened(bIsDoorOpen);
}