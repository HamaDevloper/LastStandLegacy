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
    MachineLight->SetCastShadows(false);
    MachineLight->SetAttenuationRadius(300.0f);

    PerkID = FName(TEXT("FastHands"));
    PerkCost = 3000;
    BottleMesh = nullptr;
}

bool ABasePerk::IsSoloQuickRevive(const ALastStandLegacyGameState* GS) const
{
    static const FName QuickReviveID(TEXT("QuickRevive"));
    return GS && GS->bIsSoloMatch && PerkID == QuickReviveID;
}

ALastStandLegacyGameState* ABasePerk::GetCachedGameState()
{
    if (!CachedGS.IsValid())
    {
        if (UWorld* World = GetWorld())
        {
            CachedGS = World->GetGameState<ALastStandLegacyGameState>();
        }
    }
    return CachedGS.Get();
}

void ABasePerk::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);

    FDoRepLifetimeParams PushParams;
    PushParams.bIsPushBased = true;
    PushParams.RepNotifyCondition = REPNOTIFY_OnChanged;

    DOREPLIFETIME_WITH_PARAMS_FAST(ABasePerk, bIsDepleted, PushParams);
}

bool ABasePerk::TryClaimLooseChange(AHama* InteractingPlayer)
{
    if (!IsValid(InteractingPlayer) || bLooseChangeClaimed || !HasAuthority() || InteractingPlayer->IsDowned() || InteractingPlayer->bIsDead) return false;
    if (!IsWithinRange(InteractingPlayer, this)) return false;

    AHamaPlayerState* PS = InteractingPlayer->GetPlayerState<AHamaPlayerState>();
    if (!PS) return false;

    PS->AddPoints(100);
    bLooseChangeClaimed = true;

    if (CrouchPointsSound)
    {
        if (InteractingPlayer->IsLocallyControlled())
        {
            UGameplayStatics::PlaySound2D(this, CrouchPointsSound);
        }
        else
        {
            InteractingPlayer->Client_PlayLooseChangeSound(CrouchPointsSound);
        }
    }

    return true;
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

    ALastStandLegacyGameState* GS = GetCachedGameState();
    if (!GS) return false;

    const bool bIsSoloQuickRevive = IsSoloQuickRevive(GS);
    if (bIsSoloQuickRevive && SoloUsesLeftForQuickRevive <= 0)
    {
        return false;
    }

    return true;
}

bool ABasePerk::Client_PreInteract(AHama* InteractingPlayer)
{
    if (!InteractingPlayer || !CanInteract(InteractingPlayer)) return false;
    if (!IsWithinRange(InteractingPlayer, this)) return false;

    ALastStandLegacyGameState* GS = GetCachedGameState();
    if (!GS) return false;

    const bool bIsSoloQuickRevive = IsSoloQuickRevive(GS);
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
   
    ALastStandLegacyGameState* GS = GetCachedGameState();
    if (!GS) return;

    if (!IsWithinRange(InteractingPlayer, this)) return;

    const bool bIsSoloQuickRevive = IsSoloQuickRevive(GS);
    if (!bIsSoloQuickRevive && !GS->bIsPowerOn) return;

    AHamaPlayerState* PS = InteractingPlayer->GetPlayerState<AHamaPlayerState>();
    const int32 Cost = GetCurrentCost(InteractingPlayer);
    if (!PS || PS->GetPoints() < Cost) return;

    if (!InteractingPlayer->Server_StartPerkDrink(this)) return;

    PS->RemovePoints(Cost);

    if (bIsSoloQuickRevive)
    {
        SoloUsesLeftForQuickRevive--;
        if (SoloUsesLeftForQuickRevive <= 0)
        {
            FlushNetDormancy();

            bIsDepleted = true;
            MARK_PROPERTY_DIRTY_FROM_NAME(ABasePerk, bIsDepleted, this);

            OnRep_IsDepleted();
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
    if (bIsDepleted || !IsValid(InteractingPlayer) || !InteractingPlayer->IsLocallyControlled())
    {
        return FText::GetEmpty();
    }

    ALastStandLegacyGameState* GS = GetCachedGameState();
    if (!GS)
    {
        return FText::GetEmpty();
    }

    const bool bIsSoloQuickRevive = IsSoloQuickRevive(GS);
    if (bIsSoloQuickRevive && SoloUsesLeftForQuickRevive <= 0)
    {
        return FText::GetEmpty();
    }

    if (!CachedPC.IsValid() || CachedPC->GetPawn() != InteractingPlayer)
    {
        CachedPC = Cast<AHamaPlayerController>(InteractingPlayer->GetController());
    }

    AHamaPlayerController* PC = CachedPC.Get();
    const EInputDeviceBrand CurrentBrand = PC ? PC->CurrentInputBrand : EInputDeviceBrand::KeyboardMouse;
    const FText CurrentKey = PC ? PC->GetInteractKeyText() : FText::FromString(TEXT("F"));
    const bool bPowerOn = GS->bIsPowerOn;
    const int32 Cost = FMath::Max(0, GetCurrentCost(InteractingPlayer));

    if (bHasCachedMessage &&
        bCachedPowerOn == bPowerOn &&
        CachedCost == Cost &&
        CachedInputBrand == CurrentBrand &&
        CachedInteractKey.EqualTo(CurrentKey))
    {
        return CachedInteractMessage;
    }

    bCachedPowerOn = bPowerOn;
    CachedCost = Cost;
    CachedInputBrand = CurrentBrand;
    CachedInteractKey = CurrentKey;
    bHasCachedMessage = true;

    if (!bIsSoloQuickRevive && !bPowerOn)
    {
        CachedInteractMessage = LOCTEXT("PerkNeedPower", "You must turn on the power first!");
        return CachedInteractMessage;
    }

    FFormatNamedArguments Args;
    Args.Add(TEXT("Key"), CurrentKey);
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