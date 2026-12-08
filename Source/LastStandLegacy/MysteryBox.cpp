#include "MysteryBox.h"
#include "Net/UnrealNetwork.h"
#include "Net/Core/PushModel/PushModel.h"
#include "Hama.h"
#include "BaseWeapon.h"
#include "Components/StaticMeshComponent.h"
#include "Components/BoxComponent.h"
#include "Components/TimelineComponent.h"
#include "NiagaraComponent.h"
#include "Kismet/GameplayStatics.h"
#include "HamaPlayerState.h"
#include "MysteryBoxSpawnPoint.h"
#include "ZombieDirectorSubsystem.h"
#include "ThrowableComponent.h"
#include "GobbleGumComponent.h"
#include "Components/SkeletalMeshComponent.h"

AMysteryBox::AMysteryBox()
{
    PrimaryActorTick.bCanEverTick = false;
    bReplicates = true;

    SetReplicatingMovement(false);
    NetDormancy = DORM_DormantAll;

    SetNetUpdateFrequency(10.f);
    SetMinNetUpdateFrequency(2.f);

    BoxBaseMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("BaseMesh"));
    RootComponent = BoxBaseMesh;
    BoxBaseMesh->SetMobility(EComponentMobility::Movable);
    BoxBaseMesh->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    BoxBaseMesh->PrimaryComponentTick.bCanEverTick = false;

    TriggerBox = CreateDefaultSubobject<UBoxComponent>(TEXT("BaseMeshBox"));
    TriggerBox->SetupAttachment(BoxBaseMesh);
    TriggerBox->SetCollisionProfileName(TEXT("Trigger"));
    TriggerBox->SetCollisionResponseToChannel(ECC_WorldStatic, ECR_Block);
    TriggerBox->PrimaryComponentTick.bCanEverTick = false;

    OfferedWeaponMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("OfferedWeaponMesh"));
    OfferedWeaponMesh->SetupAttachment(BoxBaseMesh);
    OfferedWeaponMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    OfferedWeaponMesh->SetVisibility(false);
    OfferedWeaponMesh->PrimaryComponentTick.bCanEverTick = false;

    OfferedWeaponSkeletalMesh = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("OfferedWeaponSkeletalMesh"));
    OfferedWeaponSkeletalMesh->SetupAttachment(OfferedWeaponMesh);
    OfferedWeaponSkeletalMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    OfferedWeaponSkeletalMesh->SetVisibility(false);
    OfferedWeaponSkeletalMesh->PrimaryComponentTick.bCanEverTick = false;

    RiseTimelineComponent = CreateDefaultSubobject<UTimelineComponent>(TEXT("RiseTimelineComponent"));

    LightBeamVFX = CreateDefaultSubobject<UNiagaraComponent>(TEXT("LightBeamVFX"));
    LightBeamVFX->SetupAttachment(BoxBaseMesh);
    LightBeamVFX->SetAutoActivate(false);
}

void AMysteryBox::BeginPlay()
{
    Super::BeginPlay();

    if (OfferedWeaponMesh)
    {
        InitialOfferedMeshRelativeLocation = OfferedWeaponMesh->GetRelativeTransform().GetLocation();
    }

    if (RiseCurve && RiseTimelineComponent)
    {
        FOnTimelineFloat ProgressUpdate;
        ProgressUpdate.BindUFunction(this, FName("HandleRiseTimelineProgress"));
        RiseTimelineComponent->AddInterpFloat(RiseCurve, ProgressUpdate);
        
        if (RiseTimelineComponent && SpinDuration > 0.f)
        {
            RiseTimelineComponent->SetPlayRate(1.0f / SpinDuration);
        }
    }

    CacheWeaponMeshes();

    if (HasAuthority())
    {
        if (UZombieDirectorSubsystem* Director = GetWorld()->GetSubsystem<UZombieDirectorSubsystem>())
        {
            Director->RegisterMysteryBox(this);
        }

        GetWorldTimerManager().SetTimer(TimerHandle_InitialSetup, this, &AMysteryBox::TryInitialSpawnSetup, 0.2f, true);
    }
}

void AMysteryBox::TryInitialSpawnSetup()
{
    if (CurrentSpawnPoint != nullptr)
    {
        GetWorldTimerManager().ClearTimer(TimerHandle_InitialSetup);
        return;
    }

    if (UZombieDirectorSubsystem* Director = GetWorld()->GetSubsystem<UZombieDirectorSubsystem>())
    {
        AMysteryBoxSpawnPoint* InitialPoint = Director->GetRandomFreeMysteryBoxPoint(nullptr);
        if (InitialPoint)
        {
            CurrentSpawnPoint = InitialPoint;
            CurrentSpawnPoint->SetOccupied(true);
            SetActorTransform(CurrentSpawnPoint->GetActorTransform());

            FlushNetDormancy();
            ForceNetUpdate();

            GetWorldTimerManager().ClearTimer(TimerHandle_InitialSetup);
        }
    }
}

void AMysteryBox::CacheWeaponMeshes()
{
    CachedWeaponMeshes.Reset();
    CachedWeaponSkeletalMeshes.Reset();

    for (const TSubclassOf<ABaseWeapon>& WeaponClass : AvailableWeapons)
    {
        if (!WeaponClass) continue;

        if (const ABaseWeapon* DefaultWeapon = WeaponClass->GetDefaultObject<ABaseWeapon>())
        {
            if (DefaultWeapon->WeaponDataTable && !DefaultWeapon->WeaponRowName.IsNone())
            {
                if (const FWeaponData* RowData = DefaultWeapon->WeaponDataTable->FindRow<FWeaponData>(DefaultWeapon->WeaponRowName, TEXT("BoxCacheMesh")))
                {
                    if (USkeletalMesh* SkelMesh = RowData->WeaponMeshAsset.LoadSynchronous())
                    {
                        CachedWeaponSkeletalMeshes.Add(SkelMesh);
                        continue;
                    }
                }
            }

            if (const UStaticMeshComponent* MeshComp = DefaultWeapon->FindComponentByClass<UStaticMeshComponent>())
            {
                if (UStaticMesh* Mesh = MeshComp->GetStaticMesh())
                {
                    CachedWeaponMeshes.Add(Mesh);
                }
            }
        }
    }

    if (MonkeyBombMesh)
    {
        CachedWeaponMeshes.Add(MonkeyBombMesh);
    }
}

void AMysteryBox::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    GetWorldTimerManager().ClearAllTimersForObject(this);

    if (HasAuthority())
    {
        if (UZombieDirectorSubsystem* Director = GetWorld()->GetSubsystem<UZombieDirectorSubsystem>())
        {
            Director->UnregisterMysteryBox(this);
        }
    }

    Super::EndPlay(EndPlayReason);
}

void AMysteryBox::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);

    FDoRepLifetimeParams Param;
    Param.bIsPushBased = true;

    DOREPLIFETIME_WITH_PARAMS_FAST(AMysteryBox, BoxState, Param);
    DOREPLIFETIME_WITH_PARAMS_FAST(AMysteryBox, OfferedWeaponClass, Param);
    DOREPLIFETIME_WITH_PARAMS_FAST(AMysteryBox, OfferedThrowableClass, Param);
    DOREPLIFETIME_WITH_PARAMS_FAST(AMysteryBox, CurrentBuyer, Param);
    DOREPLIFETIME_WITH_PARAMS_FAST(AMysteryBox, bIsFireSaleActive, Param);
}

#define LOCTEXT_NAMESPACE "MysteryBox"

int32 AMysteryBox::GetCurrentPrice(const AHama* Player) const
{
    if (Player && Player->IsShoppingFreeActive())
    {
        return 0;
    }

    return bIsFireSaleActive ? FireSalePrice : MysteryBoxPrice;
}

bool AMysteryBox::CanInteract(AHama* InteractingPlayer)
{
    if (!IsValid(InteractingPlayer)) return false;

    if (!InteractingPlayer->SetCanInteract())
    {
        return false;
    }

    if (BoxState == EMysteryBoxState::Idle)
    {
        return true;
    }
    else if (BoxState == EMysteryBoxState::WeaponOffered)
    {
        return IsValid(CurrentBuyer) && InteractingPlayer == CurrentBuyer;
    }

    return false;
}

bool AMysteryBox::Client_PreInteract(AHama* InteractingPlayer)
{
    if (!IsValid(InteractingPlayer) || !CanInteract(InteractingPlayer)) return false;

    constexpr float MaxInteractDistSq = 250.0f * 250.0f;
    const float DistSq = FVector::DistSquared(GetActorLocation(), InteractingPlayer->GetActorLocation());
    if (DistSq > MaxInteractDistSq) return false;

    if (BoxState == EMysteryBoxState::Idle)
    {
        AHamaPlayerState* PS = InteractingPlayer->GetPlayerState<AHamaPlayerState>();
        const int32 Cost = GetCurrentPrice(InteractingPlayer);

        if (!PS || PS->GetPoints() < Cost)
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

void AMysteryBox::Interact(AHama* InteractingPlayer)
{
    if (!HasAuthority() || !IsValid(InteractingPlayer) || !CanInteract(InteractingPlayer)) return;

    constexpr float MaxInteractDistSq = 250.0f * 250.0f;
    const float DistSq = FVector::DistSquared(GetActorLocation(), InteractingPlayer->GetActorLocation());
    if (DistSq > MaxInteractDistSq) return;

    if (BoxState == EMysteryBoxState::Idle)
    {
        const int32 Cost = GetCurrentPrice(InteractingPlayer);
        AHamaPlayerState* PS = InteractingPlayer->GetPlayerState<AHamaPlayerState>();

        if (PS && PS->GetPoints() >= Cost)
        {
            LastPaidPrice = Cost;

            if (Cost > 0)
            {
                PS->RemovePoints(Cost);
            }

            OpenMysteryBox(InteractingPlayer);
        }
    }
    else if (BoxState == EMysteryBoxState::WeaponOffered)
    {
        if (InteractingPlayer != CurrentBuyer) return;

        if (OfferedThrowableClass)
        {
            if (UThrowableComponent* ThrowableComp = InteractingPlayer->FindComponentByClass<UThrowableComponent>())
            {
                ThrowableComp->UnlockAndRefillMonkeyBomb(OfferedThrowableClass, 3);
            }
        }
        else if (OfferedWeaponClass)
        {
            TSubclassOf<ABaseWeapon> ClassToGive = OfferedWeaponClass;
            bool bConsumedCratePower = false;

            if (UGobbleGumComponent* GumComp = InteractingPlayer->GetGobbleGumComponent())
            {
                if (GumComp->ShouldAutoUpgradeBoxWeapon())
                {
                    if (const ABaseWeapon* CDO = OfferedWeaponClass.GetDefaultObject())
                    {
                        if (CDO->WeaponDataTable && !CDO->WeaponRowName.IsNone())
                        {
                            if (const FWeaponData* RowData = CDO->WeaponDataTable->FindRow<FWeaponData>(CDO->WeaponRowName, TEXT("CratePowerLookup")))
                            {
                                if (RowData->UpgradedWeaponClass)
                                {
                                    ClassToGive = RowData->UpgradedWeaponClass;
                                    bConsumedCratePower = true;
                                }
                            }
                        }
                    }
                }
            }

            InteractingPlayer->GiveWeapon(ClassToGive);

            if (bConsumedCratePower)
            {
                if (UGobbleGumComponent* GumComp = InteractingPlayer->GetGobbleGumComponent())
                {
                    GumComp->ConsumeEventTriggeredGum();
                }
            }
        }

        GetWorldTimerManager().ClearTimer(TimerHandle_OfferTimeout);
        ResetBox();
    }
}

FText AMysteryBox::GetInteractMessage(AHama* InteractingPlayer)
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
    const int32 Cost = (BoxState == EMysteryBoxState::Idle) ? GetCurrentPrice(InteractingPlayer) : 0;
    const bool bIsBuyer = (BoxState == EMysteryBoxState::WeaponOffered) && (InteractingPlayer == CurrentBuyer);

    if (bHasCachedMessage &&
        CachedBoxState == BoxState &&
        CachedCost == Cost &&
        bCachedIsBuyer == bIsBuyer &&
        CachedInputBrand == CurrentBrand)
    {
        return CachedInteractMessage;
    }

    CachedBoxState = BoxState;
    CachedCost = Cost;
    bCachedIsBuyer = bIsBuyer;
    CachedInputBrand = CurrentBrand;
    bHasCachedMessage = true;

    const FText KeyText = PC ? PC->GetInteractKeyText() : FText::FromString(TEXT("F"));

    if (BoxState == EMysteryBoxState::Idle)
    {
        FFormatNamedArguments Args;
        Args.Add(TEXT("Key"), KeyText);

        if (Cost <= 0)
        {
            CachedInteractMessage = FText::Format(LOCTEXT("MysteryBoxOpenFree", "Press [{Key}] to Open Mystery Box [FREE]"), Args);
        }
        else
        {
            Args.Add(TEXT("Cost"), FText::FromString(FString::FromInt(Cost)));
            CachedInteractMessage = FText::Format(LOCTEXT("MysteryBoxOpenWithCost", "Press [{Key}] to Open Mystery Box [Cost: {Cost}]"), Args);
        }
        return CachedInteractMessage;
    }
    else if (BoxState == EMysteryBoxState::WeaponOffered && bIsBuyer)
    {
        FFormatNamedArguments Args;
        Args.Add(TEXT("Key"), KeyText);
        CachedInteractMessage = FText::Format(LOCTEXT("MysteryBoxTakeWeapon", "Press [{Key}] to Take Weapon"), Args);
        return CachedInteractMessage;
    }

    CachedInteractMessage = FText::GetEmpty();
    return CachedInteractMessage;
}

#undef LOCTEXT_NAMESPACE

void AMysteryBox::OpenMysteryBox(AHama* Player)
{
    CurrentBuyer = Player;
    CurrentSpinCount++;

    MARK_PROPERTY_DIRTY_FROM_NAME(AMysteryBox, CurrentBuyer, this);

    BoxState = EMysteryBoxState::Spinning;
    MARK_PROPERTY_DIRTY_FROM_NAME(AMysteryBox, BoxState, this);
    HandleBoxStateChanged();

    FlushNetDormancy();
    ForceNetUpdate();

    GetWorldTimerManager().SetTimer(TimerHandle_Spin, this, &AMysteryBox::FinishSpin, SpinDuration, false);
}

TArray<TSubclassOf<ABaseWeapon>> AMysteryBox::GetFilteredWeaponsForPlayer(AHama* Player) const
{
    TArray<TSubclassOf<ABaseWeapon>> ValidWeapons = AvailableWeapons;

    if (!IsValid(Player)) return ValidWeapons;

    const TArray<TSubclassOf<ABaseWeapon>> PlayerCurrentWeapons = Player->GetOwnedWeaponClasses();

    for (int32 i = ValidWeapons.Num() - 1; i >= 0; --i)
    {
        const TSubclassOf<ABaseWeapon>& CandidateClass = ValidWeapons[i];
        if (!CandidateClass) continue;

        if (PlayerCurrentWeapons.Contains(CandidateClass))
        {
            ValidWeapons.RemoveAtSwap(i);
            continue;
        }

        if (const ABaseWeapon* CDO = CandidateClass.GetDefaultObject())
        {
            if (CDO->WeaponDataTable && !CDO->WeaponRowName.IsNone())
            {
                if (const FWeaponData* RowData = CDO->WeaponDataTable->FindRow<FWeaponData>(CDO->WeaponRowName, TEXT("BoxFilterLookup")))
                {
                    if (RowData->UpgradedWeaponClass && PlayerCurrentWeapons.Contains(RowData->UpgradedWeaponClass))
                    {
                        ValidWeapons.RemoveAtSwap(i);
                    }
                }
            }
        }
    }

    return ValidWeapons;
}

void AMysteryBox::FinishSpin()
{
    bool bShouldSpawnTeddy = !bIsFireSaleActive && (CurrentSpinCount >= MinSpinsBeforeTeddy) && (FMath::FRand() <= TeddyBearChance);

    if (bShouldSpawnTeddy)
    {
        UZombieDirectorSubsystem* Director = GetWorld()->GetSubsystem<UZombieDirectorSubsystem>();
        if (Director && Director->GetRandomFreeMysteryBoxPoint(CurrentSpawnPoint) != nullptr)
        {
            HandleTeddyBear();
            return;
        }
    }

    bool bShouldOfferMonkey = false;
    if (MonkeyBombClass && IsValid(CurrentBuyer))
    {
        bool bPlayerAlreadyHasMonkey = false;
        if (UThrowableComponent* ThrowableComp = CurrentBuyer->FindComponentByClass<UThrowableComponent>())
        {
            if (ThrowableComp->GetMonkeyClass() == MonkeyBombClass)
            {
                bPlayerAlreadyHasMonkey = true;
            }
        }

        if (!bPlayerAlreadyHasMonkey && (FMath::FRand() <= MonkeyBombChance))
        {
            bShouldOfferMonkey = true;
        }
    }

    if (bShouldOfferMonkey)
    {
        OfferedThrowableClass = MonkeyBombClass;
        OfferedWeaponClass = nullptr;

        MARK_PROPERTY_DIRTY_FROM_NAME(AMysteryBox, OfferedThrowableClass, this);
        MARK_PROPERTY_DIRTY_FROM_NAME(AMysteryBox, OfferedWeaponClass, this);

        BoxState = EMysteryBoxState::WeaponOffered;
        MARK_PROPERTY_DIRTY_FROM_NAME(AMysteryBox, BoxState, this);
        HandleBoxStateChanged();

        FlushNetDormancy();
        ForceNetUpdate();

        GetWorldTimerManager().SetTimer(TimerHandle_OfferTimeout, this, &AMysteryBox::ResetBox, OfferDuration, false);
        return;
    }

    TArray<TSubclassOf<ABaseWeapon>> FilteredWeapons = GetFilteredWeaponsForPlayer(CurrentBuyer);

    if (FilteredWeapons.Num() == 0)
    {
        FilteredWeapons = AvailableWeapons;
    }

    if (FilteredWeapons.Num() == 0)
    {
        ResetBox();
        return;
    }

    int32 RandomIndex = FMath::RandRange(0, FilteredWeapons.Num() - 1);
    OfferedWeaponClass = FilteredWeapons[RandomIndex];
    OfferedThrowableClass = nullptr;

    MARK_PROPERTY_DIRTY_FROM_NAME(AMysteryBox, OfferedWeaponClass, this);
    MARK_PROPERTY_DIRTY_FROM_NAME(AMysteryBox, OfferedThrowableClass, this);

    BoxState = EMysteryBoxState::WeaponOffered;
    MARK_PROPERTY_DIRTY_FROM_NAME(AMysteryBox, BoxState, this);
    HandleBoxStateChanged();

    FlushNetDormancy();
    ForceNetUpdate();

    GetWorldTimerManager().SetTimer(TimerHandle_OfferTimeout, this, &AMysteryBox::ResetBox, OfferDuration, false);
}

void AMysteryBox::HandleTeddyBear()
{
    if (IsValid(CurrentBuyer) && LastPaidPrice > 0)
    {
        if (AHamaPlayerState* PS = CurrentBuyer->GetPlayerState<AHamaPlayerState>())
        {
            PS->AddPoints(LastPaidPrice);
        }
    }

    LastPaidPrice = 0;
    CurrentSpinCount = 0;
    OfferedWeaponClass = nullptr;

    BoxState = EMysteryBoxState::TeddyBear;

    MARK_PROPERTY_DIRTY_FROM_NAME(AMysteryBox, BoxState, this);
    MARK_PROPERTY_DIRTY_FROM_NAME(AMysteryBox, OfferedWeaponClass, this);

    HandleBoxStateChanged();

    FlushNetDormancy();
    ForceNetUpdate();

    GetWorldTimerManager().SetTimer(TimerHandle_TeddyBear, this, &AMysteryBox::RelocateBox, 4.0f, false);
}

void AMysteryBox::RelocateBox()
{
    if (!HasAuthority()) return;

    UZombieDirectorSubsystem* Director = GetWorld()->GetSubsystem<UZombieDirectorSubsystem>();
    AMysteryBoxSpawnPoint* NewPoint = Director ? Director->GetRandomFreeMysteryBoxPoint(CurrentSpawnPoint) : nullptr;

    if (NewPoint)
    {
        if (CurrentSpawnPoint)
        {
            CurrentSpawnPoint->SetOccupied(false);
        }

        CurrentSpawnPoint = NewPoint;
        CurrentSpawnPoint->SetOccupied(true);
        SetActorTransform(CurrentSpawnPoint->GetActorTransform());

        FlushNetDormancy();
        ForceNetUpdate();
    }

    ResetBox();
}

void AMysteryBox::AssignSpawnPoint(AMysteryBoxSpawnPoint* NewSpawnPoint)
{
    CurrentSpawnPoint = NewSpawnPoint;

    if (CurrentSpawnPoint)
    {
        SetActorTransform(CurrentSpawnPoint->GetActorTransform());
    }

    if (HasAuthority())
    {
        FlushNetDormancy();
        ForceNetUpdate();
    }
}

void AMysteryBox::ResetBox()
{
    BoxState = EMysteryBoxState::Cooldown;
    OfferedWeaponClass = nullptr;
    OfferedThrowableClass = nullptr;
    CurrentBuyer = nullptr;

    MARK_PROPERTY_DIRTY_FROM_NAME(AMysteryBox, BoxState, this);
    MARK_PROPERTY_DIRTY_FROM_NAME(AMysteryBox, OfferedWeaponClass, this);
    MARK_PROPERTY_DIRTY_FROM_NAME(AMysteryBox, OfferedThrowableClass, this);
    MARK_PROPERTY_DIRTY_FROM_NAME(AMysteryBox, CurrentBuyer, this);

    HandleBoxStateChanged();

    FlushNetDormancy();
    ForceNetUpdate();

    GetWorldTimerManager().SetTimer(TimerHandle_ResetToIdle, this, &AMysteryBox::ResetToIdle, 1.5f, false);
}

void AMysteryBox::ResetToIdle()
{
    if (bPendingFireSaleDestroy)
    {
        if (CurrentSpawnPoint)
        {
            CurrentSpawnPoint->SetOccupied(false);
        }
        Destroy();
        return;
    }

    BoxState = EMysteryBoxState::Idle;
    MARK_PROPERTY_DIRTY_FROM_NAME(AMysteryBox, BoxState, this);
    HandleBoxStateChanged();

    FlushNetDormancy();
    ForceNetUpdate();
    SetNetDormancy(DORM_DormantAll); 
}

void AMysteryBox::SetFireSaleActive(bool bActive)
{
    if (!HasAuthority()) return;

    bIsFireSaleActive = bActive;
    MARK_PROPERTY_DIRTY_FROM_NAME(AMysteryBox, bIsFireSaleActive, this);

    FlushNetDormancy();
    ForceNetUpdate();
}

void AMysteryBox::HandleFireSaleEnd()
{
    if (BoxState == EMysteryBoxState::Idle || BoxState == EMysteryBoxState::Cooldown)
    {
        if (CurrentSpawnPoint)
        {
            CurrentSpawnPoint->SetOccupied(false);
        }

        Destroy();
    }
    else
    {
        bPendingFireSaleDestroy = true;
    }
}

void AMysteryBox::OnRep_IsFireSaleActive()
{
}

void AMysteryBox::HandleBoxStateChanged()
{
    if (GetNetMode() == NM_DedicatedServer) return;

    UpdateVisuals();

    switch (BoxState)
    {
    case EMysteryBoxState::Spinning:
    {
        if (OfferedWeaponMesh) OfferedWeaponMesh->SetVisibility(true);
        if (LightBeamVFX) LightBeamVFX->Activate();

        if (SpinSound) UGameplayStatics::PlaySoundAtLocation(this, SpinSound, GetActorLocation());

        if (RiseTimelineComponent)
        {
            RiseTimelineComponent->SetPlayRate(1.0f / FMath::Max(SpinDuration, 0.1f));
            RiseTimelineComponent->PlayFromStart();
        }

        // یەکەمجار دەست پێ دەکات و خۆی کاتی داهاتوو دیاری دەکات
        CycleRandomWeaponMesh();
        break;
    }

    case EMysteryBoxState::WeaponOffered:
    {
        GetWorldTimerManager().ClearTimer(TimerHandle_VisualSpinCycle);

        if (RiseCurve && RiseTimelineComponent)
        {
            HandleRiseTimelineProgress(1.0f);
            RiseTimelineComponent->SetPlayRate(1.0f / FMath::Max(OfferDuration, 0.1f));
            RiseTimelineComponent->ReverseFromEnd();
        }
        break;
    }

    case EMysteryBoxState::TeddyBear:
    {
        GetWorldTimerManager().ClearTimer(TimerHandle_VisualSpinCycle);

        if (TeddyBearSound)
        {
            UGameplayStatics::PlaySoundAtLocation(this, TeddyBearSound, GetActorLocation());
        }

        if (RiseTimelineComponent)
        {
            RiseTimelineComponent->SetPlayRate(1.0f / 1.5f);
            RiseTimelineComponent->PlayFromStart();
        }
        break;
    }

    case EMysteryBoxState::Cooldown:
    case EMysteryBoxState::Idle:
    {
        GetWorldTimerManager().ClearTimer(TimerHandle_VisualSpinCycle);
        if (RiseTimelineComponent) RiseTimelineComponent->Stop();
        if (LightBeamVFX) LightBeamVFX->Deactivate();

        if (OfferedWeaponMesh)
        {
            OfferedWeaponMesh->SetRelativeLocation(InitialOfferedMeshRelativeLocation);
            OfferedWeaponMesh->SetVisibility(false);
        }
        break;
    }
    }
}

void AMysteryBox::OnRep_BoxState()
{
    HandleBoxStateChanged();
}

void AMysteryBox::OnRep_OfferedWeaponClass()
{
    UpdateVisuals();
}

void AMysteryBox::OnRep_OfferedThrowableClass()
{
    UpdateVisuals();
}

void AMysteryBox::CycleRandomWeaponMesh()
{
    const int32 SkelCount = CachedWeaponSkeletalMeshes.Num();
    const int32 StaticCount = CachedWeaponMeshes.Num();
    const int32 TotalCount = SkelCount + StaticCount;

    if (BoxState != EMysteryBoxState::Spinning || TotalCount == 0 || !OfferedWeaponMesh)
    {
        return;
    }

    int32 RandomIndex = FMath::RandRange(0, TotalCount - 1);

    // ڕێگری لە دووبارەبوونەوەی هەمان مێش دوو جار لەسەر یەک
    if (TotalCount > 1)
    {
        if (RandomIndex < SkelCount && OfferedWeaponSkeletalMesh)
        {
            if (CachedWeaponSkeletalMeshes[RandomIndex] == OfferedWeaponSkeletalMesh->GetSkeletalMeshAsset())
            {
                RandomIndex = (RandomIndex + 1) % TotalCount;
            }
        }
        else if (RandomIndex >= SkelCount)
        {
            if (CachedWeaponMeshes[RandomIndex - SkelCount] == OfferedWeaponMesh->GetStaticMesh())
            {
                RandomIndex = (RandomIndex + 1) % TotalCount;
            }
        }
    }

    if (RandomIndex < SkelCount)
    {
        USkeletalMesh* SkelMesh = CachedWeaponSkeletalMeshes[RandomIndex];
        if (IsValid(SkelMesh))
        {
            OfferedWeaponMesh->SetStaticMesh(nullptr);
            OfferedWeaponMesh->SetVisibility(true);

            if (OfferedWeaponSkeletalMesh)
            {
                OfferedWeaponSkeletalMesh->SetSkeletalMesh(SkelMesh);
                OfferedWeaponSkeletalMesh->SetVisibility(true);
            }
        }
    }
    else
    {
        UStaticMesh* StatMesh = CachedWeaponMeshes[RandomIndex - SkelCount];
        if (IsValid(StatMesh))
        {
            if (OfferedWeaponSkeletalMesh)
            {
                OfferedWeaponSkeletalMesh->SetSkeletalMesh(nullptr);
                OfferedWeaponSkeletalMesh->SetVisibility(false);
            }

            OfferedWeaponMesh->SetStaticMesh(StatMesh);
            OfferedWeaponMesh->SetVisibility(true);
        }
    }

    float Alpha = 0.0f;
    if (RiseTimelineComponent)
    {
        Alpha = FMath::Clamp(RiseTimelineComponent->GetPlaybackPosition(), 0.0f, 1.0f);
    }

    const float NextDelay = FMath::Lerp(0.06f, 0.25f, Alpha * Alpha);
    GetWorldTimerManager().SetTimer(TimerHandle_VisualSpinCycle, this, &AMysteryBox::CycleRandomWeaponMesh, NextDelay, false);
}

void AMysteryBox::HandleRiseTimelineProgress(float Value)
{
    if (OfferedWeaponMesh)
    {
        FVector NewLoc = InitialOfferedMeshRelativeLocation;
        NewLoc.Z += (Value * MaxRiseHeight);
        OfferedWeaponMesh->SetRelativeLocation(NewLoc);
    }
}

void AMysteryBox::UpdateVisuals()
{
    if (BoxState == EMysteryBoxState::TeddyBear)
    {
        if (OfferedWeaponSkeletalMesh)
        {
            OfferedWeaponSkeletalMesh->SetSkeletalMesh(nullptr);
            OfferedWeaponSkeletalMesh->SetVisibility(false);
        }

        if (TeddyBearMesh && OfferedWeaponMesh)
        {
            OfferedWeaponMesh->SetStaticMesh(TeddyBearMesh);
            OfferedWeaponMesh->SetVisibility(true);
        }
        return;
    }

    if (BoxState == EMysteryBoxState::WeaponOffered)
    {
        if (OfferedThrowableClass && MonkeyBombMesh)
        {
            if (OfferedWeaponSkeletalMesh)
            {
                OfferedWeaponSkeletalMesh->SetSkeletalMesh(nullptr);
                OfferedWeaponSkeletalMesh->SetVisibility(false);
            }

            if (OfferedWeaponMesh)
            {
                OfferedWeaponMesh->SetStaticMesh(MonkeyBombMesh);
                OfferedWeaponMesh->SetVisibility(true);
            }
            return;
        }

        if (OfferedWeaponClass)
        {
            if (const ABaseWeapon* DefaultWeapon = OfferedWeaponClass->GetDefaultObject<ABaseWeapon>())
            {
                if (DefaultWeapon->WeaponDataTable && !DefaultWeapon->WeaponRowName.IsNone())
                {
                    if (const FWeaponData* RowData = DefaultWeapon->WeaponDataTable->FindRow<FWeaponData>(DefaultWeapon->WeaponRowName, TEXT("BoxUpdateVisuals")))
                    {
                        if (USkeletalMesh* SkelMesh = RowData->WeaponMeshAsset.LoadSynchronous())
                        {
                            if (OfferedWeaponMesh)
                            {
                                OfferedWeaponMesh->SetStaticMesh(nullptr);
                                OfferedWeaponMesh->SetVisibility(true);
                            }
                            if (OfferedWeaponSkeletalMesh)
                            {
                                OfferedWeaponSkeletalMesh->SetSkeletalMesh(SkelMesh);
                                OfferedWeaponSkeletalMesh->SetVisibility(true);
                            }
                            return;
                        }
                    }
                }

                if (const UStaticMeshComponent* MeshComp = DefaultWeapon->FindComponentByClass<UStaticMeshComponent>())
                {
                    if (UStaticMesh* Mesh = MeshComp->GetStaticMesh())
                    {
                        if (OfferedWeaponSkeletalMesh)
                        {
                            OfferedWeaponSkeletalMesh->SetSkeletalMesh(nullptr);
                            OfferedWeaponSkeletalMesh->SetVisibility(false);
                        }
                        if (OfferedWeaponMesh)
                        {
                            OfferedWeaponMesh->SetStaticMesh(Mesh);
                            OfferedWeaponMesh->SetVisibility(true);
                        }
                        return;
                    }
                }
            }
        }
    }

    if (BoxState == EMysteryBoxState::Idle || BoxState == EMysteryBoxState::Cooldown)
    {
        if (OfferedWeaponMesh) OfferedWeaponMesh->SetVisibility(false, true);
        if (OfferedWeaponSkeletalMesh) OfferedWeaponSkeletalMesh->SetVisibility(false);
    }
}