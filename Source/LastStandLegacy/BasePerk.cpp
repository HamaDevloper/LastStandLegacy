#include "BasePerk.h"
#include "Components/BoxComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Hama.h"
#include "HamaPlayerState.h"
#include "LastStandLegacyGameState.h"
#include "Kismet/GameplayStatics.h"
#include "Net/UnrealNetwork.h"
#include "Net/Core/PushModel/PushModel.h"
#include "GobbleGumComponent.h"

ABasePerk::ABasePerk()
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

    PerkMachineMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("PerkMachineMesh"));
    PerkMachineMesh->SetupAttachment(RootComponent);
    PerkMachineMesh->SetMobility(EComponentMobility::Static);
    PerkMachineMesh->SetCollisionProfileName(TEXT("BlockAllDynamic"));
    PerkMachineMesh->SetCollisionResponseToChannel(ECC_Intract, ECR_Ignore);
    PerkMachineMesh->PrimaryComponentTick.bCanEverTick = false;

    MachineLight = CreateDefaultSubobject<UPointLightComponent>(TEXT("MachineLight"));
    MachineLight->SetupAttachment(PerkMachineMesh);
    MachineLight->SetIntensity(2500.f);
    MachineLight->SetLightColor(FLinearColor(0.2f, 0.7f, 1.0f));
    MachineLight->PrimaryComponentTick.bCanEverTick = false;

    PerkID = FName(TEXT("FastHands"));
    PerkCost = 3000;
    BottleMesh = nullptr;
}

void ABasePerk::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);

    FDoRepLifetimeParams PushParams;
    PushParams.bIsPushBased = true;
    PushParams.RepNotifyCondition = REPNOTIFY_OnChanged;

    DOREPLIFETIME_WITH_PARAMS_FAST(ABasePerk, bIsDepleted, PushParams);
}

int32 ABasePerk::GetCurrentCost(const AHama* Player) const
{
    if (Player && Player->IsShoppingFreeActive())
    {
        return 0;
    }
    return PerkCost;
}

bool ABasePerk::CanInteract(AHama* InteractingPlayer)
{
    if (bIsDepleted) return false;
    if (!IsValid(InteractingPlayer)) return false;
    if (!InteractingPlayer->SetCanInteract()) return false;
    if (InteractingPlayer->HasPerkID(PerkID)) return false;

    ALastStandLegacyGameState* GS = GetWorld()->GetGameState<ALastStandLegacyGameState>();
    if (!GS) return false;

    const bool bIsSoloQuickRevive = (PerkID == FName("QuickRevive") && GS->bIsSoloMatch);
    if (bIsSoloQuickRevive && SoloUsesLeftForQuickRevive <= 0)
    {
        return false;
    }

    return true;
}

bool ABasePerk::Client_PreInteract(AHama* InteractingPlayer)
{
    if (!InteractingPlayer || !CanInteract(InteractingPlayer)) return false;

    const float DistSq = FVector::DistSquared(GetActorLocation(), InteractingPlayer->GetActorLocation());
    if (DistSq > MaxInteractDistanceSq) return false;

    ALastStandLegacyGameState* GS = GetWorld()->GetGameState<ALastStandLegacyGameState>();
    if (!GS) return false;

    const bool bIsSoloQuickRevive = (PerkID == FName("QuickRevive") && GS->bIsSoloMatch);
    if (!bIsSoloQuickRevive && !GS->bIsPowerOn)
    {
        if (RejectSound && InteractingPlayer->IsLocallyControlled())
        {
            UGameplayStatics::PlaySound2D(this, RejectSound);
        }
        return false;
    }

    int32 Cost = GetCurrentCost(InteractingPlayer);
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

void ABasePerk::Interact(AHama* InteractingPlayer)
{
    if (!HasAuthority() || !IsValid(InteractingPlayer) || !CanInteract(InteractingPlayer)) return;

    ALastStandLegacyGameState* GS = GetWorld()->GetGameState<ALastStandLegacyGameState>();
    if (!GS) return;

    const float DistSq = FVector::DistSquared(GetActorLocation(), InteractingPlayer->GetActorLocation());
    if (DistSq > MaxInteractDistanceSq) return;

    const bool bIsSoloQuickRevive = (PerkID == FName("QuickRevive") && GS->bIsSoloMatch);
    if (!bIsSoloQuickRevive && !GS->bIsPowerOn) return;

    AHamaPlayerState* PS = InteractingPlayer->GetPlayerState<AHamaPlayerState>();
    const int32 Cost = GetCurrentCost(InteractingPlayer);
    if (!PS || PS->GetPoints() < Cost) return;

    PS->RemovePoints(Cost);
    InteractingPlayer->Server_StartPerkDrink(this);

    if (bIsSoloQuickRevive)
    {
        SoloUsesLeftForQuickRevive--;
        if (SoloUsesLeftForQuickRevive <= 0)
        {
            bIsDepleted = true;
            MARK_PROPERTY_DIRTY_FROM_NAME(ABasePerk, bIsDepleted, this);

            OnRep_IsDepleted();
            FlushNetDormancy();
        }
    }
}

void ABasePerk::OnRep_IsDepleted()
{
    if (TriggerBox)
    {
        TriggerBox->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    }

    if (MachineLight)
    {
        MachineLight->SetVisibility(false);
    }

    if (PerkMachineMesh)
    {
        PerkMachineMesh->SetScalarParameterValueOnMaterials(TEXT("EmissiveIntensity"), 0.0f);
    }

    if (PowerDownSound)
    {
        UGameplayStatics::PlaySoundAtLocation(this, PowerDownSound, GetActorLocation());
    }
}

#define LOCTEXT_NAMESPACE "PerkSystem"

FText ABasePerk::GetInteractMessage(AHama* InteractingPlayer)
{
    if (bIsDepleted || !IsValid(InteractingPlayer))
    {
        return FText::GetEmpty();
    }

    if (!CachedGS.IsValid())
    {
        if (UWorld* World = GetWorld())
        {
            CachedGS = World->GetGameState<ALastStandLegacyGameState>();
        }
    }

    ALastStandLegacyGameState* GS = CachedGS.Get();
    if (!GS)
    {
        return FText::GetEmpty();
    }

    const bool bIsSoloQuickRevive = (PerkID == FName("QuickRevive") && GS->bIsSoloMatch);
    if (bIsSoloQuickRevive && SoloUsesLeftForQuickRevive <= 0)
    {
        return FText::GetEmpty();
    }

    if (!CachedPC.IsValid())
    {
        CachedPC = Cast<AHamaPlayerController>(InteractingPlayer->GetController());
    }

    AHamaPlayerController* PC = CachedPC.Get();
    const EInputDeviceBrand CurrentBrand = PC ? PC->CurrentInputBrand : EInputDeviceBrand::KeyboardMouse;
    const bool bPowerOn = GS->bIsPowerOn;
    const int32 Cost = GetCurrentCost(InteractingPlayer);

    // پشکنینی Cache: ئەگەر کارەبا و نرخ و ئامێرەکە نەگۆڕابن، ڕاستەوخۆ پەیامە کۆنەکە دەگەڕێنێتەوە
    if (bHasCachedMessage &&
        bCachedPowerOn == bPowerOn &&
        CachedCost == Cost &&
        CachedInputBrand == CurrentBrand)
    {
        return CachedInteractMessage;
    }

    bCachedPowerOn = bPowerOn;
    CachedCost = Cost;
    CachedInputBrand = CurrentBrand;
    bHasCachedMessage = true;

    if (!bIsSoloQuickRevive && !bPowerOn)
    {
        CachedInteractMessage = LOCTEXT("PerkNeedPower", "You must turn on the power first!");
        return CachedInteractMessage;
    }

    FFormatNamedArguments Args;
    Args.Add(TEXT("Key"), PC ? PC->GetInteractKeyText() : FText::FromString(TEXT("F")));
    Args.Add(TEXT("PerkName"), FText::FromName(PerkID));

    if (Cost <= 0)
    {
        CachedInteractMessage = FText::Format(LOCTEXT("PerkBuyFree", "Press [{Key}] to buy {PerkName} [FREE]"), Args);
    }
    else
    {
        Args.Add(TEXT("Cost"), FText::FromString(FString::FromInt(Cost)));
        CachedInteractMessage = FText::Format(LOCTEXT("PerkBuyWithCost", "Press [{Key}] to buy {PerkName} [Cost: {Cost}]"), Args);
    }

    return CachedInteractMessage;
}

#undef LOCTEXT_NAMESPACE