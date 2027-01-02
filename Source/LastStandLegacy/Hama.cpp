#include "Hama.h"
#include "HamaMovementComponent.h"
#include "HamaPlayerState.h"
#include "HamaAnimInstance.h"
#include "HamaPlayerController.h"
#include "LastStandLegacyGameState.h"
#include "Net/UnrealNetwork.h"
#include "Net/Core/PushModel/PushModel.h"
#include "Camera/CameraComponent.h"
#include "GameFramework/SpringArmComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "Engine/StreamableManager.h"
#include "Engine/AssetManager.h"
#include "Zombie.h"
#include "Components/StaticMeshComponent.h"
#include "BasePerk.h"
#include "InteractInterface.h" 
#include "Engine/DamageEvents.h"
#include "MeleeDamageType.h"
#include "Components/SphereComponent.h"
#include "ZombieDirectorSubsystem.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraComponent.h"
#include "Kismet/GameplayStatics.h"
#include "GobbleGumComponent.h"
#include "TaskComponent.h"
#include "DrawDebugHelpers.h"

// -----------------------------------------------------------------------------
// Constructor
// -----------------------------------------------------------------------------
AHama::AHama(const FObjectInitializer& ObjectInitializer)
    : Super(ObjectInitializer.SetDefaultSubobjectClass<UHamaMovementComponent>(ACharacter::CharacterMovementComponentName))
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = false;

    bReplicates = true;
    SetReplicateMovement(true);
    SetNetUpdateFrequency(66.f);
    SetMinNetUpdateFrequency(20.f);

    if (GetCharacterMovement())
    {
        GetCharacterMovement()->NavAgentProps.bCanCrouch = true;
    }

    HamaComponent = CreateDefaultSubobject<UHamaComponent>(TEXT("HamaComponent"));
    HealthComponent = CreateDefaultSubobject<UHealthComponent>(TEXT("HealthComponent"));
    HamaAbilityComponent = CreateDefaultSubobject<UHamaAbilityComponent>(TEXT("HamaAbilityComponent"));
    ThrowableComponent = CreateDefaultSubobject<UThrowableComponent>(TEXT("ThrowableComponent"));
    HamaMovementComponent = Cast<UHamaMovementComponent>(GetCharacterMovement());

    SpringArm = CreateDefaultSubobject<USpringArmComponent>(TEXT("SpringArm"));
    SpringArm->SetupAttachment(GetMesh());
    SpringArm->TargetArmLength = 300.f;
    SpringArm->bUsePawnControlRotation = true;

    TPCamera = CreateDefaultSubobject<UCameraComponent>(TEXT("TPCamera"));
    TPCamera->SetupAttachment(SpringArm);
    TPCamera->bUsePawnControlRotation = false;

    FPCamera = CreateDefaultSubobject<UCameraComponent>(TEXT("FPCamera"));
    FPCamera->SetupAttachment(GetMesh(), FName("head"));
    FPCamera->bUsePawnControlRotation = true;

    InteractSphere = CreateDefaultSubobject<USphereComponent>(TEXT("InteractSphere"));
    InteractSphere->SetupAttachment(RootComponent);
    InteractSphere->SetSphereRadius(250.f);
    InteractSphere->SetCollisionProfileName(TEXT("Trigger"));
    InteractSphere->SetGenerateOverlapEvents(true);

    PerkBottleMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("PerkBottleMesh"));
    PerkBottleMesh->SetupAttachment(GetMesh(), FName("PerkBottleSocket"));

    GrenadeHandMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("GrenadeHandMesh"));
    GrenadeHandMesh->SetupAttachment(GetMesh(), TEXT("GrenadeHandSocket"));
    GrenadeHandMesh->SetVisibility(false);
    GrenadeHandMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);

    MonkeyHandMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("MonkeyHandMesh"));
    MonkeyHandMesh->SetupAttachment(GetMesh(), TEXT("GrenadeHandSocket"));
    MonkeyHandMesh->SetVisibility(false);
    MonkeyHandMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);

    GobbleGumComponent = CreateDefaultSubobject<UGobbleGumComponent>(TEXT("GobbleGumComponent"));
}

#define LOCTEXT_NAMESPACE "HamaInteract"


const float AHama::CrossHairTimer = 0.05f;

// -----------------------------------------------------------------------------
// Gameplay Lifecycle
// -----------------------------------------------------------------------------
void AHama::BeginPlay()
{
    Super::BeginPlay();

    CrossHairTraceDelegate.BindUObject(this, &AHama::OnCrossHairTraceCompleted);
    InteractTraceDelegate.BindUObject(this, &AHama::OnInteractTraceCompleted);

    if (HasAuthority())
    {
        if (HealthComponent)
        {
            HealthComponent->OnDownStateChanged.AddUObject(this, &AHama::HandleDownStateChanged);
        }

        if (UWorld* World = GetWorld())
        {
            if (UZombieDirectorSubsystem* Director = World->GetSubsystem<UZombieDirectorSubsystem>())
            {
                Director->RegisterPlayer(this);
            }
        }

        InitializeDownedWeapon();
    }
}

void AHama::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    UWorld* World = GetWorld();

    if (World)
    {
        FTimerManager& TimerManager = World->GetTimerManager();
        TimerManager.ClearTimer(SwapFailSafeHandle);
        TimerManager.ClearTimer(DeferredStopSwapTimerHandle);
        TimerManager.ClearAllTimersForObject(this);
    }

    // ٢. کارە سێرڤەر-تایبەتەکان پێش Super تا هێشتا ناونیشان و کۆمپۆنێنتەکان دروستن
    if (HasAuthority())
    {
        if (HealthComponent)
        {
            HealthComponent->OnDownStateChanged.RemoveAll(this);
        }

        if (World)
        {
            if (UZombieDirectorSubsystem* Director = World->GetSubsystem<UZombieDirectorSubsystem>())
            {
                Director->UnregisterPlayer(this);
            }
        }

        // دڵنیابە ناو خودی ClearAllReviveTimers() پشکنینی GetWorld()ی تێدایە
        ClearAllReviveTimers();
    }

    // ٣. لابردنی Delegateی Enhanced Input بە شێوەی سەلامەت (هەم OwnerController و هەم GetController)
    APlayerController* PC = IsValid(OwnerController) ? OwnerController.Get() : Cast<APlayerController>(GetController());
    if (IsValid(PC))
    {
        if (ULocalPlayer* LocalPlayer = PC->GetLocalPlayer())
        {
            if (UEnhancedInputLocalPlayerSubsystem* Subsystem = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(LocalPlayer))
            {
                Subsystem->ControlMappingsRebuiltDelegate.RemoveDynamic(this, &AHama::CacheGamepadAimKeys);
            }
        }
    }

    // ٤. ڕاگرتنی مۆنتاژی گۆڕینی چەک و لابردنی Delegateـەکەی
    if (UAnimInstance* AnimInstance = GetMesh() ? GetMesh()->GetAnimInstance() : nullptr)
    {
        if (SwapWeaponMontage)
        {
            FOnMontageEnded EmptyDelegate;
            AnimInstance->Montage_SetEndDelegate(EmptyDelegate, SwapWeaponMontage);
            if (AnimInstance->Montage_IsPlaying(SwapWeaponMontage))
            {
                AnimInstance->Montage_Stop(0.0f, SwapWeaponMontage);
            }
        }
    }

    // ٥. کۆکردنەوەی هەموو چەکەکان بێ دووبارەبوونەوە تا Delegateەکانیان Unbind و لە کاتی پێویستدا Destroy بکرێن
    TArray<ABaseWeapon*, TInlineAllocator<6>> UniqueWeapons;
    auto AddUniqueWeapon = [&UniqueWeapons](ABaseWeapon* Weapon)
        {
            if (IsValid(Weapon))
            {
                UniqueWeapons.AddUnique(Weapon);
            }
        };

    AddUniqueWeapon(CurrentWeapon);
    AddUniqueWeapon(PrimaryWeapon);
    AddUniqueWeapon(SecondaryWeapon);
    AddUniqueWeapon(ThirdWeapon);
    AddUniqueWeapon(ActiveDeathMachine);
    AddUniqueWeapon(DownedWeaponInstance);

    for (ABaseWeapon* Weapon : UniqueWeapons)
    {
        Weapon->OnAmmoChanged.Unbind();
        Weapon->OnWeaponDataInitialized.RemoveAll(this);
        Weapon->ForceStopFire();
        if (Weapon->IsReloading())
        {
            Weapon->CancelReload();
        }
    }

    if (HasAuthority() &&
        (EndPlayReason == EEndPlayReason::Destroyed || EndPlayReason == EEndPlayReason::RemovedFromWorld))
    {
        for (ABaseWeapon* Weapon : UniqueWeapons)
        {
            if (IsValid(Weapon))
            {
                Weapon->Destroy();
            }
        }
    }

    bIsFireButtonHold = false;
    bIsAimButtonHold = false;
    bPendingPostSwapActions = false;
    ExpectedPostSwapWeapon.Reset();

    CurrentWeapon = nullptr;
    PrimaryWeapon = nullptr;
    SecondaryWeapon = nullptr;
    ThirdWeapon = nullptr;
    ActiveDeathMachine = nullptr;
    DownedWeaponInstance = nullptr;
    PreDownWeapon = nullptr;
    PreDeathMachineWeapon = nullptr;
    PendingWeaponForSwap = nullptr;
    ServerPendingWeapon = nullptr;

    Super::EndPlay(EndPlayReason);
}

void AHama::OnMovementModeChanged(EMovementMode PrevMovementMode, uint8 PrevCustomMode)
{
    Super::OnMovementModeChanged(PrevMovementMode, PrevCustomMode);

    if (!IsLocallyControlled()) return;

    UCharacterMovementComponent* MoveComp = GetCharacterMovement();
    if (!MoveComp) return;

    if (PrevMovementMode == MOVE_Falling && MoveComp->IsMovingOnGround())
    {
        const bool bCanAutoJump =
            bAutoJumpOnHold &&
            bIsJumpButtonHold &&
            (!HamaComponent || (!HamaComponent->IsDowned() && !HamaComponent->IsDiving()));

        if (bCanAutoJump)
        {
            bCanJumpSlide = false;
            if (MoveComp->IsCrouching())
            {
                UnCrouch();
            }
            Jump();
        }
    }
}

void AHama::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);

    FDoRepLifetimeParams Params;
    Params.bIsPushBased = true;

    Params.Condition = COND_None;
    DOREPLIFETIME_WITH_PARAMS_FAST(AHama, CurrentWeapon, Params);
    DOREPLIFETIME_WITH_PARAMS_FAST(AHama, bIsDead, Params);
    DOREPLIFETIME_WITH_PARAMS_FAST(AHama, OwnedPerks, Params);
    DOREPLIFETIME_WITH_PARAMS_FAST(AHama, bIsInFirstPerson, Params);

    Params.Condition = COND_OwnerOnly;
    DOREPLIFETIME_WITH_PARAMS_FAST(AHama, PrimaryWeapon, Params);
    DOREPLIFETIME_WITH_PARAMS_FAST(AHama, SecondaryWeapon, Params);
    DOREPLIFETIME_WITH_PARAMS_FAST(AHama, ThirdWeapon, Params);
    DOREPLIFETIME_WITH_PARAMS_FAST(AHama, PreDeathMachineWeapon, Params);
    DOREPLIFETIME_WITH_PARAMS_FAST(AHama, bIsDeathMachineActive, Params);
    DOREPLIFETIME_WITH_PARAMS_FAST(AHama, CurrentlyUpgradingWeaponClass, Params);
    DOREPLIFETIME_WITH_PARAMS_FAST(AHama, ReviveEndTime, Params);
    DOREPLIFETIME_WITH_PARAMS_FAST(AHama, ReviveTotalDuration, Params);
    DOREPLIFETIME_WITH_PARAMS_FAST(AHama, bIsShoppingFree, Params);

    Params.Condition = COND_SkipOwner;
    DOREPLIFETIME_WITH_PARAMS_FAST(AHama, MeleeCounter, Params);
}

void AHama::Landed(const FHitResult& Hit)
{
    Super::Landed(Hit);

    const bool bBlockingAutoJump = bAutoJumpOnHold && bIsJumpButtonHold;
    if (HamaComponent && !bBlockingAutoJump)
    {
        if (bIsCrouchButtonHold && bCanJumpSlide)
        {
            StartSlideRoutine();
        }
    }

    bCanJumpSlide = false;
}

void AHama::PossessedBy(AController* NewController)
{
    Super::PossessedBy(NewController);

    OwnerController = Cast<AHamaPlayerController>(NewController);

    if (IsLocallyControlled())
    {
        StartCrossHairTimer();
    }

    if (HasAuthority() && !bIsDead)
    {
        ABaseWeapon* WeaponBeforeRestore = CurrentWeapon;

        if (!TryRestoreLegacyKeeperWeapons())
        {
            if (!IsValid(PrimaryWeapon) && !IsValid(SecondaryWeapon) && !IsValid(ThirdWeapon))
            {
                CreateDefaultWeapon();
            }
        }

        if (IsValid(CurrentWeapon) && CurrentWeapon == WeaponBeforeRestore)
        {
            CurrentWeapon->UpdateCachedReferences();
            CurrentWeapon->SetWeaponNetActive(true);
        }
    }
}

void AHama::UnPossessed()
{
    if (HasAuthority())
    {
        ClearAllReviveTimers();
        ForceCancelSwapOnServer(true, true);
        ForceRemoveDeathMachineImmediate();

        if (HamaAbilityComponent)
        {
            HamaAbilityComponent->StopAllAbilities();
        }

        if (UWorld* World = GetWorld())
        {
            FTimerManager& TimerManager = World->GetTimerManager();
            TimerManager.ClearTimer(DeathMachineTimerHandle);
            TimerManager.ClearTimer(SwapFailSafeHandle);
            TimerManager.ClearTimer(PendingSwapCompleteTimerHandle);
            TimerManager.ClearTimer(DeferredStopSwapTimerHandle);
        }
    }

    if (IsValid(CurrentWeapon))
    {
        CurrentWeapon->ForceStopFire();
        CurrentWeapon->CancelReload();
        CurrentWeapon->CancelBoltCycle(true);
        if (HasAuthority())
        {
            CurrentWeapon->SetWeaponNetActive(false);
        }
    }

    if (IsSprinting())
    {
        StopSprint();
    }

    bIsFireButtonHold = false;
    bIsAimButtonHold = false;
    bFireActionUsedLeft = false;
    bAimActionUsedRight = false;
    bIsJumpButtonHold = false;
    bIsCrouchButtonHold = false;
    bCanJumpSlide = false;
    bHasPerformedDive = false;
    bIsxButtonHolded = false;
    bIsHoldedTrigger = false;
    bIsCurrentlyReviving = false;
    bPendingPostSwapActions = false;
    ExpectedPostSwapWeapon.Reset();
    AwaitingConfirmWeapon.Reset();

    StopSnap();
    if (IsValid(HamaComponent))
    {
        HamaComponent->SetAiming(false);
    }

    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(CrossHairTimerHandle);
        World->GetTimerManager().ClearTimer(InteractTimerHandle);
    }

    if (UHamaMovementComponent* MoveComp = HamaMovementComponent)
    {
        MoveComp->StopMovementImmediately();
        MoveComp->ClearAccumulatedForces();
        MoveComp->ResetMovementFlags();
    }

    if (IsLocallyControlled())
    {
        OnAim(false);
        ClearInteractFocus();
    }
    SetActorTickEnabled(false);
    NearbyInteractables.Empty();

    ConsumeMovementInputVector();

    OwnerController = nullptr;

    Super::UnPossessed();
}

void AHama::NotifyControllerChanged()
{
    Super::NotifyControllerChanged();

    if (!GetController())
    {
        if (UHamaMovementComponent* MoveComp = HamaMovementComponent)
        {
            MoveComp->ResetMovementFlags();
        }

        if (UWorld* World = GetWorld())
        {
            World->GetTimerManager().ClearTimer(CrossHairTimerHandle);
            World->GetTimerManager().ClearTimer(InteractTimerHandle);
        }

        bIsFireButtonHold = false;
        bIsAimButtonHold = false;
        bFireActionUsedLeft = false;
        bAimActionUsedRight = false;
        bIsJumpButtonHold = false;
        bIsCrouchButtonHold = false;
        bCanJumpSlide = false;
        bHasPerformedDive = false;
        bIsxButtonHolded = false;
        bIsHoldedTrigger = false;
        bIsCurrentlyReviving = false;
        bPendingPostSwapActions = false;
        ExpectedPostSwapWeapon.Reset();
        AwaitingConfirmWeapon.Reset();

        StopSnap();
        if (IsValid(HamaComponent))
        {
            HamaComponent->SetAiming(false);
        }

        if (IsValid(OwnerController) && OwnerController->IsLocalController())
        {
            OnAim(false);
            ClearInteractFocus();
        }
        SetActorTickEnabled(false);
        NearbyInteractables.Empty();

        if (IsValid(CurrentWeapon))
        {
            CurrentWeapon->OnAmmoChanged.Unbind();
            CurrentWeapon->OnWeaponDataInitialized.RemoveAll(this);
            CurrentWeapon->ForceStopFire();
            CurrentWeapon->CancelReload();
            CurrentWeapon->CancelBoltCycle(true);
        }

        if (IsValid(PendingWeaponForSwap) && PendingWeaponForSwap != CurrentWeapon)
        {
            PendingWeaponForSwap->OnAmmoChanged.Unbind();
            PendingWeaponForSwap->OnWeaponDataInitialized.RemoveAll(this);
            PendingWeaponForSwap->SetActorHiddenInGame(true);

            if (PendingWeaponForSwap->LeftWeaponMesh)
            {
                PendingWeaponForSwap->LeftWeaponMesh->SetHiddenInGame(true);
            }
        }
        PendingWeaponForSwap = nullptr;

        if (UAnimInstance* AnimInstance = GetMesh() ? GetMesh()->GetAnimInstance() : nullptr)
        {
            if (SwapWeaponMontage && AnimInstance->Montage_IsPlaying(SwapWeaponMontage))
            {
                FOnMontageEnded EmptyDelegate;
                AnimInstance->Montage_SetEndDelegate(EmptyDelegate, SwapWeaponMontage);
                AnimInstance->Montage_Stop(0.1f, SwapWeaponMontage);
            }
        }

        OwnerController = nullptr;
    }
    else
    {
        OwnerController = Cast<AHamaPlayerController>(GetController());

        if (IsLocallyControlled() && IsValid(CurrentWeapon))
        {
            CurrentWeapon->UpdateCachedReferences();

            CurrentWeapon->OnWeaponDataInitialized.RemoveAll(this);
            if (!CurrentWeapon->IsDataInitialized())
            {
                CurrentWeapon->OnWeaponDataInitialized.AddUObject(this, &AHama::UpdateAnimInstanceWeapon);
            }
            else
            {
                UpdateAnimInstanceWeapon();
            }

            UpdateWeaponVisibility();

            CurrentWeapon->OnAmmoChanged.BindUObject(this, &AHama::HandleAmmoChanged);
            HandleAmmoChanged(
                CurrentWeapon->GetCurrentAmmo(),
                CurrentWeapon->GetLeftCurrentAmmo(),
                CurrentWeapon->GetReserveAmmo()
            );
        }
    }
}

void AHama::OnRep_Controller()
{
    Super::OnRep_Controller();

    OwnerController = Cast<AHamaPlayerController>(GetController());

    if(OwnerController && OwnerController->IsLocalController())
    {
        OwnerController->InitializeLocalPawn(this);
    }

    StartCrossHairTimer();
}

void AHama::PawnClientRestart()
{
    Super::PawnClientRestart();

    OwnerController = Cast<AHamaPlayerController>(GetController());

    if (IsLocallyControlled() && InteractSphere)
    {
        InteractSphere->OnComponentBeginOverlap.RemoveDynamic(this, &AHama::OnInteractSphereBeginOverlap);
        InteractSphere->OnComponentEndOverlap.RemoveDynamic(this, &AHama::OnInteractSphereEndOverlap);

        InteractSphere->OnComponentBeginOverlap.AddDynamic(this, &AHama::OnInteractSphereBeginOverlap);
        InteractSphere->OnComponentEndOverlap.AddDynamic(this, &AHama::OnInteractSphereEndOverlap);

        NearbyInteractables.Empty();

        TArray<AActor*> InitialOverlaps;
        InteractSphere->GetOverlappingActors(InitialOverlaps);

        for (AActor* Actor : InitialOverlaps)
        {
            if (Actor && Actor != this && Actor->Implements<UInteractInterface>())
            {
                NearbyInteractables.Add(Actor);
            }
        }

        if (!NearbyInteractables.IsEmpty())
        {
            GetWorldTimerManager().SetTimer(InteractTimerHandle, this, &AHama::CheckForInteractables, 0.1f, true);
        }
        else
        {
            GetWorldTimerManager().ClearTimer(InteractTimerHandle);
            ClearInteractFocus();
        }

        StartCrossHairTimer();
    }
}

void AHama::StopSnap()
{
    SnapTarget.Reset();
    SnapElapsed = 0.0f;
    SnapZOffset = 0.0f;
    SetActorTickEnabled(false);
}

void AHama::Tick(float DeltaTime)
{
    Super::Tick(DeltaTime);

    if (SnapTarget.IsValid())
    {
        UpdateAimSnap(DeltaTime);
    }

    if (!SnapTarget.IsValid())
    {
        SetActorTickEnabled(false);
    }
}

void AHama::UpdateAimSnap(float DeltaTime)
{
    AZombie* Target = SnapTarget.Get();
    SnapElapsed += DeltaTime;

    if (!bIsAimButtonHold || SnapElapsed > SnapMaxTime || !IsLocallyControlled()
        || !OwnerController || !IsValid(Target) || Target->IsDead())
    {
        StopSnap();
        return;
    }

    const float LookX = OwnerController->GetInputAnalogKeyState(EKeys::Gamepad_RightX);
    const float LookY = OwnerController->GetInputAnalogKeyState(EKeys::Gamepad_RightY);
    if (LookX * LookX + LookY * LookY > FMath::Square(0.6f))
    {
        StopSnap();
        return;
    }

    FVector CurrentCamLoc;
    FRotator CurrentCamRot;
    OwnerController->GetPlayerViewPoint(CurrentCamLoc, CurrentCamRot);

    FVector SnapLocation = Target->GetActorLocation();
    SnapLocation.Z += SnapZOffset;

    const FRotator TargetRot = (SnapLocation - CurrentCamLoc).Rotation();
    const FRotator CurrentRot = OwnerController->GetControlRotation();
    const FRotator NewRot = FMath::RInterpConstantTo(CurrentRot, TargetRot, DeltaTime, SnapInterpSpeed);

    OwnerController->SetControlRotation(NewRot);

    if (NewRot.Equals(TargetRot, 0.1f))
    {
        StopSnap();
    }
}


void AHama::OnInteractSphereBeginOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor, UPrimitiveComponent* OtherComp, int32 OtherBodyIndex, bool bFromSweep, const FHitResult& SweepResult)
{
    if (!IsLocallyControlled() || !IsValid(OtherActor) || OtherActor == this) return;
    if (!OtherActor->Implements<UInteractInterface>()) return;

    NearbyInteractables.Add(OtherActor);

    if (UWorld* World = GetWorld())
    {
        if (!World->GetTimerManager().IsTimerActive(InteractTimerHandle))
        {
            World->GetTimerManager().SetTimer(InteractTimerHandle, this, &AHama::CheckForInteractables, 0.1f, true);
        }
    }
}

void AHama::OnInteractSphereEndOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor, UPrimitiveComponent* OtherComp, int32 OtherBodyIndex)
{
    if (!IsLocallyControlled()) return;

    if (OtherActor && OtherActor != this && OtherActor->Implements<UInteractInterface>())
    {
        NearbyInteractables.Remove(OtherActor);
        NearbyInteractables.Remove(nullptr);

        if (FocusedInteractable.Get() == OtherActor)
        {
            ClearInteractFocus();
        }

        if (NearbyInteractables.IsEmpty())
        {
            GetWorldTimerManager().ClearTimer(InteractTimerHandle);
            ClearInteractFocus();
        }
    }
}

void AHama::CheckForInteractables()
{
#if !UE_BUILD_SHIPPING
    if (GEngine)
    {
        GEngine->AddOnScreenDebugMessage(10, 0.1f, FColor::Green,
            FString::Printf(TEXT("Nearby Interactables: %d"), NearbyInteractables.Num()));
    }
#endif

    if (!IsLocallyControlled() || !OwnerController) return;

    if (HamaComponent && HamaComponent->IsDowned())
    {
        ClearInteractFocus();
        return;
    }

    UWorld* World = GetWorld();
    if (!World) return;

    FVector CameraLocation;
    FRotator ViewRotation;
    OwnerController->GetPlayerViewPoint(CameraLocation, ViewRotation);

    const FVector StartLocation = GetActorLocation() + FVector(0.f, 0.f, 50.f);
    const FVector EndLocation = StartLocation + (ViewRotation.Vector() * SetIntractDistance);

    FCollisionQueryParams Params;
    Params.AddIgnoredActor(this);
    Params.bReturnPhysicalMaterial = false;

    const FCollisionShape Sphere = FCollisionShape::MakeSphere(45.f);

#if !UE_BUILD_SHIPPING
    DrawDebugLine(World, StartLocation, EndLocation, FColor::Yellow, false, 0.1f, 0, 1.5f);
#endif

    World->AsyncSweepByChannel(
        EAsyncTraceType::Single,
        StartLocation,
        EndLocation,
        FQuat::Identity,
        ECC_Intract,
        Sphere,
        Params,
        FCollisionResponseParams::DefaultResponseParam,
        &InteractTraceDelegate
    );
}

void AHama::OnInteractTraceCompleted(const FTraceHandle& Handle, FTraceDatum& Datum)
{
    if (NearbyInteractables.IsEmpty())
    {
        ClearInteractFocus();
        return;
    }

    if (Datum.OutHits.IsEmpty() || !Datum.OutHits[0].GetActor())
    {
        ClearInteractFocus();
        return;
    }

    AActor* HitActor = Datum.OutHits[0].GetActor();
    IInteractInterface* NewFocus = Cast<IInteractInterface>(HitActor);

    if (!NewFocus)
    {
        ClearInteractFocus();
        return;
    }

    if (HitActor != FocusedInteractable.Get())
    {
        FocusedInteractable = HitActor;
    }

    if (NewFocus->CanInteract(this))
    {
        OnInteractUpdateEvent.ExecuteIfBound(NewFocus->GetInteractMessage(this));
    }
    else
    {
        OnInteractUpdateEvent.ExecuteIfBound(FText::GetEmpty());
    }
}

void AHama::ClearInteractFocus()
{
    if (FocusedInteractable.Get())
    {
        FocusedInteractable = nullptr;
        OnInteractUpdateEvent.ExecuteIfBound(FText::GetEmpty());
    }
}

// -----------------------------------------------------------------------------
// Crosshair & Weapon Logic
// -----------------------------------------------------------------------------
void AHama::StartCrossHairTimer()
{
    if (!IsLocallyControlled()) return;
    if (GetWorldTimerManager().IsTimerActive(CrossHairTimerHandle)) return;
    GetWorldTimerManager().SetTimer(CrossHairTimerHandle, this, &AHama::CrossHairTrace, CrossHairTimer, true);
}

void AHama::CrossHairTrace()
{
    if (!CurrentWeapon || !OwnerController) return;

    UWorld* World = GetWorld();
    if (!World) return;

    FVector TraceStart;
    FRotator TraceRotation;
    OwnerController->GetPlayerViewPoint(TraceStart, TraceRotation);

    const float TraceDistance = CurrentWeapon->GetWeaponMaxRange();
    const FVector TraceEnd = TraceStart + (TraceRotation.Vector() * TraceDistance);

    FCollisionQueryParams Params(SCENE_QUERY_STAT(CrossHairTrace), false);
    Params.AddIgnoredActor(this);
    Params.AddIgnoredActor(CurrentWeapon);

    World->AsyncLineTraceByChannel(
        EAsyncTraceType::Single,
        TraceStart,
        TraceEnd,
        ECC_CrossHair,
        Params,
        FCollisionResponseParams::DefaultResponseParam,
        &CrossHairTraceDelegate
    );
}

void AHama::OnCrossHairTraceCompleted(const FTraceHandle& TraceHandle, FTraceDatum& TraceDatum)
{
    if (!IsLocallyControlled()) return;

    bool bHit = false;

    if (TraceDatum.OutHits.IsValidIndex(0))
    {
        AActor* HitActor = TraceDatum.OutHits[0].GetActor();

        if (IsValid(HitActor))
        {
            if (IDamageableInterface* Damageable = Cast<IDamageableInterface>(HitActor))
            {
                bHit = Damageable->CanReceiveWeaponDamage();
            }
        }
    }

    if (bHit != bLastCrossHairState)
    {
        bLastCrossHairState = bHit;
        OnCrosshairUpdateEvent.ExecuteIfBound(bHit);
    }
}

void AHama::OnPlayerStateChanged(APlayerState* NewPlayerState, APlayerState* OldPlayerState)
{
    Super::OnPlayerStateChanged(NewPlayerState, OldPlayerState);

    if (NewPlayerState)
    {
        if (AHamaPlayerState* HamaPS = Cast<AHamaPlayerState>(NewPlayerState))
        {
            EHamaAbilityType MyRole = HamaPS->GetAssignedRole();

            if (MyRole != EHamaAbilityType::None)
            {
                if (HamaAbilityComponent)
                {
                    HamaAbilityComponent->SetAssignedAbility(MyRole);
                }
            }

            ApplyRoleVisuals(MyRole);
        }
    }
}

TArray<TSubclassOf<ABaseWeapon>> AHama::GetWeaponsForLegacyKeeper() const
{
    TArray<TSubclassOf<ABaseWeapon>> Snapshot;
    Snapshot.Reserve(2);

    // تەنها زۆرترین ٢ چەک دەگرین تا چەکی سێیەمی Mule Kick نەگەڕێتەوە
    const TArray<ABaseWeapon*, TInlineAllocator<3>> Slots = { PrimaryWeapon, SecondaryWeapon, ThirdWeapon };

    for (ABaseWeapon* Wep : Slots)
    {
        if (IsValid(Wep))
        {
            Snapshot.Add(Wep->GetClass());
            if (Snapshot.Num() >= 2)
            {
                break;
            }
        }
    }

    return Snapshot;
}

bool AHama::TryRestoreLegacyKeeperWeapons()
{
    if (!HasAuthority() || bIsDead || IsDowned()) return false;

    AHamaPlayerState* PS = GetPlayerState<AHamaPlayerState>();
    if (!PS || !PS->HasPendingLegacyLoadout())
    {
        return false;
    }

    TArray<TSubclassOf<ABaseWeapon>> RawClasses = PS->ConsumePendingLegacyLoadout();
    TArray<TSubclassOf<ABaseWeapon>, TInlineAllocator<2>> ValidClasses;

    for (TSubclassOf<ABaseWeapon> WeaponClass : RawClasses)
    {
        if (WeaponClass && !ValidClasses.Contains(WeaponClass))
        {
            ValidClasses.Add(WeaponClass);
            if (ValidClasses.Num() >= 2)
            {
                break;
            }
        }
    }

    if (ValidClasses.Num() == 0)
    {
        return false;
    }

    ForceCancelSwapOnServer(true, true);

    ABaseWeapon* OldWeapon = CurrentWeapon;
    TArray<ABaseWeapon*, TInlineAllocator<3>> OldSlots = { PrimaryWeapon, SecondaryWeapon, ThirdWeapon };

    ABaseWeapon* DeathMachineToDestroy = nullptr;
    const bool bHadDeathMachine = bIsDeathMachineActive || bIsEndingDeathMachine || ActiveDeathMachine != nullptr || PreDeathMachineWeapon != nullptr;
    if (bHadDeathMachine)
    {
        if (UWorld* World = GetWorld())
        {
            World->GetTimerManager().ClearTimer(DeathMachineTimerHandle);
        }

        DeathMachineToDestroy = ActiveDeathMachine;
        ActiveDeathMachine = nullptr;
        // ئەگەر ActiveDeathMachine بە Push Model ڕێپلیکەیتکراوە، MARK_PROPERTY_DIRTY_FROM_NAME(AHama, ActiveDeathMachine, this); زیاد بکە

        bIsDeathMachineActive = false;
        bIsEndingDeathMachine = false;
        MARK_PROPERTY_DIRTY_FROM_NAME(AHama, bIsDeathMachineActive, this);

        PreDeathMachineWeapon = nullptr;
        MARK_PROPERTY_DIRTY_FROM_NAME(AHama, PreDeathMachineWeapon, this);
    }

    if (PrimaryWeapon != nullptr)
    {
        PrimaryWeapon = nullptr;
        MARK_PROPERTY_DIRTY_FROM_NAME(AHama, PrimaryWeapon, this);
    }
    if (SecondaryWeapon != nullptr)
    {
        SecondaryWeapon = nullptr;
        MARK_PROPERTY_DIRTY_FROM_NAME(AHama, SecondaryWeapon, this);
    }
    if (ThirdWeapon != nullptr)
    {
        ThirdWeapon = nullptr;
        MARK_PROPERTY_DIRTY_FROM_NAME(AHama, ThirdWeapon, this);
    }

    if (CurrentWeapon != nullptr)
    {
        CurrentWeapon = nullptr;
        MARK_PROPERTY_DIRTY_FROM_NAME(AHama, CurrentWeapon, this);
    }
    OnRep_CurrentWeapon(OldWeapon);

    for (ABaseWeapon* OldSlotWeapon : OldSlots)
    {
        if (IsValid(OldSlotWeapon) && OldSlotWeapon != DownedWeaponInstance)
        {
            OldSlotWeapon->OnAmmoChanged.Unbind();
            OldSlotWeapon->OnWeaponDataInitialized.RemoveAll(this);
            OldSlotWeapon->ForceStopFire();
            OldSlotWeapon->CancelReload();
            OldSlotWeapon->Destroy();
        }
    }

    if (IsValid(DeathMachineToDestroy)
        && DeathMachineToDestroy != DownedWeaponInstance
        && !OldSlots.Contains(DeathMachineToDestroy))
    {
        DeathMachineToDestroy->OnAmmoChanged.Unbind();
        DeathMachineToDestroy->OnWeaponDataInitialized.RemoveAll(this);
        DeathMachineToDestroy->ForceStopFire();
        DeathMachineToDestroy->CancelReload();
        DeathMachineToDestroy->Destroy();
    }

    int32 RestoredCount = 0;
    for (TSubclassOf<ABaseWeapon> WeaponClass : ValidClasses)
    {
        ABaseWeapon* WeaponBeforeGive = CurrentWeapon;
        GiveWeapon(WeaponClass);

        if (IsValid(CurrentWeapon) && CurrentWeapon != WeaponBeforeGive)
        {
            CurrentWeapon->RefillAmmo();
            ++RestoredCount;
        }
    }

#if !UE_BUILD_SHIPPING
    UE_LOG(LogTemp, Warning, TEXT("[LegacyKeeper] Restored %d/%d weapons for %s"), RestoredCount, ValidClasses.Num(), *GetName());
#endif

    // ئەگەر بە هەر هۆکارێک هیچیان دروست نەبوون، false دەگەڕێنێتەوە تا DefaultWeapon بدرێت
    return RestoredCount > 0;
}

void AHama::CreateDefaultWeapon()
{
    if (!HasAuthority()) return;
    if (TryRestoreLegacyKeeperWeapons()) return;
    if (DefaultWeapon)
    {
        GiveWeapon(DefaultWeapon);
    }
}

TArray<TSubclassOf<ABaseWeapon>> AHama::GetOwnedWeaponClasses() const
{
    TArray<TSubclassOf<ABaseWeapon>> OwnedClasses;
    OwnedClasses.Reserve(4);

    if (IsValid(PrimaryWeapon))          OwnedClasses.Add(PrimaryWeapon->GetClass());
    if (IsValid(SecondaryWeapon))        OwnedClasses.Add(SecondaryWeapon->GetClass());
    if (IsValid(ThirdWeapon))            OwnedClasses.Add(ThirdWeapon->GetClass());
    if (CurrentlyUpgradingWeaponClass)   OwnedClasses.Add(CurrentlyUpgradingWeaponClass);

    return OwnedClasses;
}

void AHama::ResumeHeldFire()
{
    if (!IsLocallyControlled() || !IsValid(CurrentWeapon) || !CurrentWeapon->IsEquipped() || !CurrentWeapon->IsAutomatic())
    {
        return;
    }

    if (bIsDead || CurrentWeapon->IsReloading() || IsDrinkingPerk() || IsMeleeing() || IsBrawlerModeActive()
        || bIsCurrentlyReviving || IsRevivingSomeone()
        || (IsValid(ThrowableComponent) && ThrowableComponent->IsThrowingInProcess())
        || (IsValid(GobbleGumComponent) && GobbleGumComponent->IsEatingGum()))
    {
        return;
    }

    const bool bAkimbo = CurrentWeapon->IsAkimbo();

    if (bIsFireButtonHold)
    {
        if (bAkimbo && bFireActionUsedLeft) CurrentWeapon->StartLeftFire();
        else                                CurrentWeapon->StartFire();
    }

    // دووبارە پشکنینی دۆخ، نەوەک تەقەی دەستی یەکەم لەسەر Host چەکەکەی گۆڕیبێت یان خاوەنەکەی خستبێت
    if (bAkimbo && bIsAimButtonHold && IsValid(CurrentWeapon) && CurrentWeapon->IsEquipped()
        && !bIsDead && !CurrentWeapon->IsReloading())
    {
        if (bAimActionUsedRight) CurrentWeapon->StartFire();
        else                     CurrentWeapon->StartLeftFire();
    }
}

bool AHama::ShouldHideCurrentWeapon() const
{
    const bool bIsThrowing = ThrowableComponent && ThrowableComponent->IsThrowingInProcess();
    const bool bIsBrawler = IsBrawlerModeActive();
    const bool bIsMelee = IsMeleeing();
    return bIsThrowing || bIsBrawler || bIsMelee;
}

ABaseWeapon* AHama::GetBestAvailableWeapon() const
{
    if (IsValid(PrimaryWeapon))   return PrimaryWeapon;
    if (IsValid(SecondaryWeapon)) return SecondaryWeapon;
    if (IsValid(ThirdWeapon))     return ThirdWeapon;
    return nullptr;
}

void AHama::ForceCancelSwapOnServer(bool bIncludeOwner, bool bAllowClearDMEndTimers)
{
    if (!HasAuthority()) return;

    const bool bMustProtectDMEnd = !bAllowClearDMEndTimers && bIsEndingDeathMachine && bIsDeathMachineActive;

    ServerPendingWeapon = nullptr;
    ServerPendingSwapStartTime = 0.0;

    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(PendingSwapCompleteTimerHandle);
        World->GetTimerManager().ClearTimer(DeferredStopSwapTimerHandle);

        if (bMustProtectDMEnd)
        {
            // هەرگیز تایمەری کۆتایی DM ڕیست ناکەینەوە؛ ئەگەر هیچ تایمەرێک نەمابوو، ١ جار دای دەنێین
            if (!World->GetTimerManager().IsTimerActive(SwapFailSafeHandle) &&
                !World->GetTimerManager().IsTimerActive(DeathMachineTimerHandle))
            {
                World->GetTimerManager().SetTimer(DeathMachineTimerHandle, this, &AHama::RemoveDeathMachine, 0.1f, false);
            }
        }
        else
        {
            bIsEndingDeathMachine = false;
            World->GetTimerManager().ClearTimer(SwapFailSafeHandle);
        }
    }
    else if (!bMustProtectDMEnd)
    {
        bIsEndingDeathMachine = false;
    }

    if (bIncludeOwner && IsLocallyControlled())
    {
        const bool bHadPendingSwap = (PendingWeaponForSwap != nullptr);

        if (IsValid(PendingWeaponForSwap) && PendingWeaponForSwap != CurrentWeapon)
        {
            PendingWeaponForSwap->SetActorHiddenInGame(true);
            if (PendingWeaponForSwap->LeftWeaponMesh)
            {
                PendingWeaponForSwap->LeftWeaponMesh->SetHiddenInGame(true);
            }
        }

        PendingWeaponForSwap = nullptr;
        bPendingPostSwapActions = false;
        ExpectedPostSwapWeapon.Reset();

        if (bHadPendingSwap && IsValid(CurrentWeapon))
        {
            AttachWeaponToMesh(CurrentWeapon);
            UpdateWeaponVisibility();
        }
    }

    if (UAnimInstance* AnimInstance = GetMesh() ? GetMesh()->GetAnimInstance() : nullptr)
    {
        if (SwapWeaponMontage && AnimInstance->Montage_IsPlaying(SwapWeaponMontage))
        {
            FOnMontageEnded EmptyDelegate;
            AnimInstance->Montage_SetEndDelegate(EmptyDelegate, SwapWeaponMontage);
            AnimInstance->Montage_Stop(0.1f, SwapWeaponMontage);
        }
    }

    Multicast_StopSwapMontage(bIncludeOwner);
}

float AHama::GetMinSwapNotifyDuration() const
{
    if (!SwapWeaponMontage)
    {
        return 0.05f;
    }

    const float PlayRate = FMath::Max(GetSwapPlayRate(), 0.1f);
    const float FullDuration = SwapWeaponMontage->GetPlayLength() / PlayRate;
    const float NormalizedThreshold = FMath::Clamp(MinSwapNotifyNormalizedTime, 0.05f, 0.95f);

    // 0.08 چرکە بوار بۆ جیتەری ئاسایی تۆڕ؛ بەلام هێشتا Instant Swap (0.001s) دەگرێت
    return FMath::Max(0.05f, (FullDuration * NormalizedThreshold) - 0.08f);
}

void AHama::GiveWeapon(TSubclassOf<ABaseWeapon> WeaponClassToGive)
{
    if (!HasAuthority() || !WeaponClassToGive || bIsDead || IsDowned()) return;

    UWorld* World = GetWorld();
    if (!World) return;

    FActorSpawnParameters SpawnParams;
    SpawnParams.Owner = this;
    SpawnParams.Instigator = this;
    SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

    ABaseWeapon* SpawnedWeapon = World->SpawnActor<ABaseWeapon>(WeaponClassToGive, GetActorLocation(), GetActorRotation(), SpawnParams);
    if (!SpawnedWeapon) return;

    ForceCancelSwapOnServer(true, true);

    ABaseWeapon* OldWeapon = CurrentWeapon;
    const bool bWasDeathMachine = bIsDeathMachineActive || (IsValid(ActiveDeathMachine) && OldWeapon == ActiveDeathMachine);

    ABaseWeapon* SlotReferenceWeapon = OldWeapon;
    ABaseWeapon* DeathMachineToDestroy = nullptr;

    if (bWasDeathMachine)
    {
        World->GetTimerManager().ClearTimer(DeathMachineTimerHandle);
        DeathMachineToDestroy = ActiveDeathMachine;
        SlotReferenceWeapon = (IsValid(PreDeathMachineWeapon) && PreDeathMachineWeapon != DeathMachineToDestroy)
            ? PreDeathMachineWeapon.Get()
            : PrimaryWeapon.Get();

        ActiveDeathMachine = nullptr;
        // ئەگەر ActiveDeathMachine بە Push Model ڕێپلیکەیتکراوە، MARK_PROPERTY_DIRTY_FROM_NAME(AHama, ActiveDeathMachine, this); زیاد بکە

        bIsDeathMachineActive = false;
        MARK_PROPERTY_DIRTY_FROM_NAME(AHama, bIsDeathMachineActive, this);

        PreDeathMachineWeapon = nullptr;
        MARK_PROPERTY_DIRTY_FROM_NAME(AHama, PreDeathMachineWeapon, this);
    }

    ABaseWeapon* WeaponToDestroy = nullptr;

    if (!IsValid(PrimaryWeapon))
    {
        PrimaryWeapon = SpawnedWeapon;
        MARK_PROPERTY_DIRTY_FROM_NAME(AHama, PrimaryWeapon, this);
    }
    else if (!IsValid(SecondaryWeapon))
    {
        SecondaryWeapon = SpawnedWeapon;
        MARK_PROPERTY_DIRTY_FROM_NAME(AHama, SecondaryWeapon, this);
    }
    else if (!IsValid(ThirdWeapon) && HasMuleKick())
    {
        ThirdWeapon = SpawnedWeapon;
        MARK_PROPERTY_DIRTY_FROM_NAME(AHama, ThirdWeapon, this);
    }
    else
    {
        if (SlotReferenceWeapon == PrimaryWeapon)
        {
            WeaponToDestroy = PrimaryWeapon;
            PrimaryWeapon = SpawnedWeapon;
            MARK_PROPERTY_DIRTY_FROM_NAME(AHama, PrimaryWeapon, this);
        }
        else if (SlotReferenceWeapon == SecondaryWeapon)
        {
            WeaponToDestroy = SecondaryWeapon;
            SecondaryWeapon = SpawnedWeapon;
            MARK_PROPERTY_DIRTY_FROM_NAME(AHama, SecondaryWeapon, this);
        }
        else if (SlotReferenceWeapon == ThirdWeapon)
        {
            WeaponToDestroy = ThirdWeapon;
            ThirdWeapon = SpawnedWeapon;
            MARK_PROPERTY_DIRTY_FROM_NAME(AHama, ThirdWeapon, this);
        }
        else
        {
            WeaponToDestroy = PrimaryWeapon;
            PrimaryWeapon = SpawnedWeapon;
            MARK_PROPERTY_DIRTY_FROM_NAME(AHama, PrimaryWeapon, this);
        }
    }

    if (IsValid(OldWeapon) && OldWeapon != SpawnedWeapon)
    {
        OldWeapon->ForceStopFire();
        OldWeapon->CancelReload();
        OldWeapon->SetActorHiddenInGame(true);
        OldWeapon->SetActorEnableCollision(false);
    }

    CurrentWeapon = SpawnedWeapon;
    MARK_PROPERTY_DIRTY_FROM_NAME(AHama, CurrentWeapon, this);

    // EquipWeapon خۆی SetWeaponNetActive(true) بانگ دەکات
    CurrentWeapon->EquipWeapon(this);

    OnRep_CurrentWeapon(OldWeapon);

    // تەنها ئەگەر OldWeapon لە سلۆتدا بمێنێتەوە دەیکەینە Dormant
    if (IsValid(OldWeapon) && OldWeapon != SpawnedWeapon && OldWeapon != WeaponToDestroy && OldWeapon != DeathMachineToDestroy)
    {
        OldWeapon->SetWeaponNetActive(false);
        OldWeapon->FlushNetDormancy();
    }

    if (IsValid(WeaponToDestroy) && WeaponToDestroy != SpawnedWeapon)
    {
        WeaponToDestroy->ForceStopFire();
        WeaponToDestroy->CancelReload();
        WeaponToDestroy->Destroy();
    }

    if (IsValid(DeathMachineToDestroy)
        && DeathMachineToDestroy != WeaponToDestroy
        && DeathMachineToDestroy != SpawnedWeapon
        && DeathMachineToDestroy != PrimaryWeapon
        && DeathMachineToDestroy != SecondaryWeapon
        && DeathMachineToDestroy != ThirdWeapon)
    {
        DeathMachineToDestroy->ForceStopFire();
        DeathMachineToDestroy->CancelReload();
        DeathMachineToDestroy->Destroy();
    }
}

void AHama::RemoveCurrentWeapon()
{
    if (!HasAuthority() || !IsValid(CurrentWeapon)) return;
    if (CurrentWeapon == DownedWeaponInstance) return;

    UWorld* World = GetWorld();
    ForceCancelSwapOnServer(true, true);

    ABaseWeapon* WeaponToDestroy = CurrentWeapon;
    const bool bWasDeathMachine = bIsDeathMachineActive || (IsValid(ActiveDeathMachine) && WeaponToDestroy == ActiveDeathMachine);

    ABaseWeapon* DeathMachineToDestroy = nullptr;
    ABaseWeapon* NextWeapon = nullptr;

    if (bWasDeathMachine)
    {
        if (World)
        {
            World->GetTimerManager().ClearTimer(DeathMachineTimerHandle);
        }

        DeathMachineToDestroy = ActiveDeathMachine;
        NextWeapon = (IsValid(PreDeathMachineWeapon) && PreDeathMachineWeapon != DeathMachineToDestroy)
            ? PreDeathMachineWeapon.Get()
            : GetBestAvailableWeapon();

        ActiveDeathMachine = nullptr;
        // ئەگەر ActiveDeathMachine بە Push Model ڕێپلیکەیتکراوە، MARK_PROPERTY_DIRTY_FROM_NAME(AHama, ActiveDeathMachine, this); زیاد بکە

        bIsDeathMachineActive = false;
        MARK_PROPERTY_DIRTY_FROM_NAME(AHama, bIsDeathMachineActive, this);

        PreDeathMachineWeapon = nullptr;
        MARK_PROPERTY_DIRTY_FROM_NAME(AHama, PreDeathMachineWeapon, this);
    }
    else
    {
        ABaseWeapon* NextWithAmmo = GetNextWeaponWithAmmo();

        if (CurrentWeapon == PrimaryWeapon)
        {
            PrimaryWeapon = nullptr;
            MARK_PROPERTY_DIRTY_FROM_NAME(AHama, PrimaryWeapon, this);
        }
        else if (CurrentWeapon == SecondaryWeapon)
        {
            SecondaryWeapon = nullptr;
            MARK_PROPERTY_DIRTY_FROM_NAME(AHama, SecondaryWeapon, this);
        }
        else if (CurrentWeapon == ThirdWeapon)
        {
            ThirdWeapon = nullptr;
            MARK_PROPERTY_DIRTY_FROM_NAME(AHama, ThirdWeapon, this);
        }

        NextWeapon = IsValid(NextWithAmmo) ? NextWithAmmo : GetBestAvailableWeapon();
    }

    CurrentWeapon = NextWeapon;
    MARK_PROPERTY_DIRTY_FROM_NAME(AHama, CurrentWeapon, this);

    if (IsValid(CurrentWeapon))
    {
        CurrentWeapon->EquipWeapon(this);
    }

    OnRep_CurrentWeapon(WeaponToDestroy);

    if (IsValid(WeaponToDestroy) && WeaponToDestroy != CurrentWeapon && WeaponToDestroy != DeathMachineToDestroy)
    {
        if (bWasDeathMachine)
        {
            // ئەگەر لە ڕیس کۆندیشندا WeaponToDestroy جیاواز بوو لە DeathMachine، نایسڕینەوە و تەنها دەیخەوێنین
            WeaponToDestroy->SetActorHiddenInGame(true);
            WeaponToDestroy->SetActorEnableCollision(false);
            WeaponToDestroy->SetWeaponNetActive(false);
            WeaponToDestroy->FlushNetDormancy();
        }
        else
        {
            WeaponToDestroy->ForceStopFire();
            WeaponToDestroy->CancelReload();
            WeaponToDestroy->Destroy();
        }
    }

    if (IsValid(DeathMachineToDestroy)
        && DeathMachineToDestroy != CurrentWeapon
        && DeathMachineToDestroy != PrimaryWeapon
        && DeathMachineToDestroy != SecondaryWeapon
        && DeathMachineToDestroy != ThirdWeapon)
    {
        DeathMachineToDestroy->ForceStopFire();
        DeathMachineToDestroy->CancelReload();
        DeathMachineToDestroy->Destroy();
    }
}

void AHama::UpdateAnimInstanceWeapon()
{
    if (USkeletalMeshComponent* MeshComp = GetMesh())
    {
        if (UHamaAnimInstance* HamaAnim = Cast<UHamaAnimInstance>(MeshComp->GetAnimInstance()))
        {
            HamaAnim->SetEquippedWeapon(CurrentWeapon);
        }
    }

    if (IsValid(CurrentWeapon) && CurrentWeapon->IsAkimbo())
    {
        AttachWeaponToMesh(CurrentWeapon);
    }
}

void AHama::UpdateWeaponVisibility()
{
    if (!IsValid(CurrentWeapon)) return;

    const bool bShouldHide = ShouldHideCurrentWeapon();
    CurrentWeapon->SetActorHiddenInGame(bShouldHide);

    if (CurrentWeapon->LeftWeaponMesh)
    {
        CurrentWeapon->LeftWeaponMesh->SetHiddenInGame(!CurrentWeapon->IsAkimbo() || bShouldHide);
    }
}

void AHama::OnRep_CurrentWeapon(ABaseWeapon* PreviousWeapon)
{
    const bool bConfirmsEarlierSwap = AwaitingConfirmWeapon.IsValid()
        && AwaitingConfirmWeapon.Get() == CurrentWeapon;
    AwaitingConfirmWeapon.Reset();

    if (IsValid(PreviousWeapon) && PreviousWeapon != CurrentWeapon)
    {
        PreviousWeapon->OnAmmoChanged.Unbind();
        PreviousWeapon->OnWeaponDataInitialized.RemoveAll(this);
        PreviousWeapon->ForceStopFire();
        PreviousWeapon->CancelBoltCycle(true);
        if (PreviousWeapon->IsReloading())
        {
            PreviousWeapon->CancelReload();
        }

        PreviousWeapon->SetActorHiddenInGame(true);
        if (PreviousWeapon->LeftWeaponMesh)
        {
            PreviousWeapon->LeftWeaponMesh->SetHiddenInGame(true);
        }
    }

    if (IsLocallyControlled() && (PreviousWeapon != CurrentWeapon || !IsValid(CurrentWeapon)))
    {
        StopSnap();
        if (IsValid(HamaComponent) && HamaComponent->IsAiming())
        {
            HamaComponent->SetAiming(false);
            OnAim(false);
        }
        SetActorTickEnabled(false);
    }

    if (!IsValid(CurrentWeapon))
    {
        if (IsLocallyControlled())
        {
            if (IsValid(PendingWeaponForSwap))
            {
                PendingWeaponForSwap->SetActorHiddenInGame(true);
                if (PendingWeaponForSwap->LeftWeaponMesh)
                {
                    PendingWeaponForSwap->LeftWeaponMesh->SetHiddenInGame(true);
                }
            }

            if (UAnimInstance* AnimInstance = GetMesh() ? GetMesh()->GetAnimInstance() : nullptr)
            {
                if (SwapWeaponMontage && AnimInstance->Montage_IsPlaying(SwapWeaponMontage))
                {
                    FOnMontageEnded EmptyDelegate;
                    AnimInstance->Montage_SetEndDelegate(EmptyDelegate, SwapWeaponMontage);
                    AnimInstance->Montage_Stop(0.1f, SwapWeaponMontage);
                }
            }

            PendingWeaponForSwap = nullptr;
            bPendingPostSwapActions = false;
            ExpectedPostSwapWeapon.Reset();
            HandleAmmoChanged(0, 0, 0);
        }

        UpdateAnimInstanceWeapon();
        return;
    }

    // ئەگەر ئەمە تەنها پەسەندکردنی swap ـی پێشووە، swap ـە نوێیەکە هەڵمەوەشێنەوە
    const bool bKeepNewerSwap = bConfirmsEarlierSwap
        && IsValid(PendingWeaponForSwap)
        && PendingWeaponForSwap != CurrentWeapon;

    if (IsLocallyControlled() && PendingWeaponForSwap != nullptr && !bKeepNewerSwap)
    {
        ABaseWeapon* OldPending = PendingWeaponForSwap;
        const bool bWasForcedOverride = (OldPending != CurrentWeapon);
        PendingWeaponForSwap = nullptr;

        if (bWasForcedOverride)
        {
            bPendingPostSwapActions = false;
            ExpectedPostSwapWeapon.Reset();

            if (IsValid(OldPending))
            {
                OldPending->SetActorHiddenInGame(true);
                if (OldPending->LeftWeaponMesh)
                {
                    OldPending->LeftWeaponMesh->SetHiddenInGame(true);
                }
            }

            if (UAnimInstance* AnimInstance = GetMesh() ? GetMesh()->GetAnimInstance() : nullptr)
            {
                if (SwapWeaponMontage && AnimInstance->Montage_IsPlaying(SwapWeaponMontage))
                {
                    FOnMontageEnded EmptyDelegate;
                    AnimInstance->Montage_SetEndDelegate(EmptyDelegate, SwapWeaponMontage);
                    AnimInstance->Montage_Stop(0.1f, SwapWeaponMontage);
                }
            }

            if (!HasAuthority())
            {
                Server_CancelSwap();
            }
        }
    }

    CurrentWeapon->OnWeaponDataInitialized.RemoveAll(this);

    if (!CurrentWeapon->IsDataInitialized())
    {
        CurrentWeapon->OnWeaponDataInitialized.AddUObject(this, &AHama::UpdateAnimInstanceWeapon);
    }
    else
    {
        UpdateAnimInstanceWeapon();
    }

    AttachWeaponToMesh(CurrentWeapon);
    UpdateWeaponVisibility();

    if (IsLocallyControlled())
    {
        CurrentWeapon->OnAmmoChanged.Unbind();
        CurrentWeapon->OnAmmoChanged.BindUObject(this, &AHama::HandleAmmoChanged);
        HandleAmmoChanged(CurrentWeapon->GetCurrentAmmo(), CurrentWeapon->GetLeftCurrentAmmo(), CurrentWeapon->GetReserveAmmo());

        if (bPendingPostSwapActions && !bKeepNewerSwap)
        {
            const bool bMatchesExpected = ExpectedPostSwapWeapon.IsValid() && ExpectedPostSwapWeapon.Get() == CurrentWeapon;
            bPendingPostSwapActions = false;
            ExpectedPostSwapWeapon.Reset();

            if (bMatchesExpected)
            {
                ExecutePostSwapActions();
            }
        }
    }
}

void AHama::AttachWeaponToMesh(ABaseWeapon* WeaponToAttach)
{
    if (!IsValid(WeaponToAttach) || !GetMesh()) return;

    const FAttachmentTransformRules AttachRules(EAttachmentRule::SnapToTarget, true);
    WeaponToAttach->AttachToComponent(GetMesh(), AttachRules, SocketName);

    if (WeaponToAttach->LeftWeaponMesh)
    {
        if (WeaponToAttach->IsAkimbo())
        {
            WeaponToAttach->LeftWeaponMesh->AttachToComponent(
                GetMesh(),
                AttachRules,
                WeaponToAttach->GetLeftHandSocketName()
            );

            const bool bHideLeft = (WeaponToAttach == CurrentWeapon) ? ShouldHideCurrentWeapon() : WeaponToAttach->IsHidden();
            WeaponToAttach->LeftWeaponMesh->SetHiddenInGame(bHideLeft);
        }
        else
        {
            WeaponToAttach->LeftWeaponMesh->AttachToComponent(
                WeaponToAttach->GetRootComponent(),
                AttachRules
            );
            WeaponToAttach->LeftWeaponMesh->SetHiddenInGame(true);
        }
    }
}

void AHama::HandleAmmoChanged(int32 NewCurrentAmmo, int32 NewLeftCurrentAmmo, int32 NewReserveAmmo)
{
    if (IsLocallyControlled())
    {
        OnAmmoUpdateEvent.ExecuteIfBound(NewCurrentAmmo, NewLeftCurrentAmmo, NewReserveAmmo);
    }
}

void AHama::RefillAllWeapons()
{
    if (!HasAuthority()) return;

    if (PrimaryWeapon) PrimaryWeapon->RefillAmmo();
    if (SecondaryWeapon) SecondaryWeapon->RefillAmmo();
    if (ThirdWeapon) ThirdWeapon->RefillAmmo();

    if (ThrowableComponent)
    {
        ThrowableComponent->RefillMonkeyToMax();
        ThrowableComponent->RefillGrenadesToMax();
    }
}

ABaseWeapon* AHama::GetNextWeaponWithAmmo() const
{
    TArray<ABaseWeapon*, TInlineAllocator<3>> SearchOrder;

    if (CurrentWeapon == PrimaryWeapon)
    {
        if (SecondaryWeapon) SearchOrder.Add(SecondaryWeapon);
        if (ThirdWeapon)     SearchOrder.Add(ThirdWeapon);
    }
    else if (CurrentWeapon == SecondaryWeapon)
    {
        if (ThirdWeapon)   SearchOrder.Add(ThirdWeapon);
        if (PrimaryWeapon) SearchOrder.Add(PrimaryWeapon);
    }
    else if (CurrentWeapon == ThirdWeapon)
    {
        if (PrimaryWeapon)   SearchOrder.Add(PrimaryWeapon);
        if (SecondaryWeapon) SearchOrder.Add(SecondaryWeapon);
    }

    for (ABaseWeapon* Weapon : SearchOrder)
    {
        if (Weapon && Weapon->HasAmmo())
        {
            return Weapon;
        }
    }

    return nullptr;
}

void AHama::AutoSwapToAvailableWeapon()
{
    if (!IsLocallyControlled()) return;

    ABaseWeapon* WeaponWithAmmo = GetNextWeaponWithAmmo();
    if (WeaponWithAmmo)
    {
        SwapWeapon(WeaponWithAmmo);
    }
}

bool AHama::IsSwappingWeapon() const
{
    if (HasAuthority() && !IsLocallyControlled() && IsValid(ServerPendingWeapon))
    {
        return true;
    }

    if (IsValid(PendingWeaponForSwap))
    {
        return true;
    }

    if (UAnimInstance* AnimInstance = GetMesh() ? GetMesh()->GetAnimInstance() : nullptr)
    {
        if (SwapWeaponMontage && AnimInstance->Montage_IsPlaying(SwapWeaponMontage))
        {
            return true;
        }
    }

    return false;
}

float AHama::GetSwapPlayRate() const
{
    return HasFastHands() ? 2.0f : 1.0f;
}

void AHama::Input_SwapWeapon()
{
    SwapWeapon(nullptr);
}

void AHama::SwapWeapon(ABaseWeapon* TargetWeapon)
{
    if (IsBrawlerModeActive()) return;
    if (!SwapWeaponMontage || !IsValid(CurrentWeapon) || bIsDead) return;
    if (ThrowableComponent && ThrowableComponent->IsThrowingInProcess()) return;
    if (IsDrinkingPerk() || IsDowned()) return;

    UWorld* World = GetWorld();
    UAnimInstance* AnimInstance = GetMesh() ? GetMesh()->GetAnimInstance() : nullptr;
    if (!World || !AnimInstance) return;

    ABaseWeapon* NextWeapon = TargetWeapon;
    ABaseWeapon* ReferenceWeapon = IsValid(PendingWeaponForSwap) ? PendingWeaponForSwap : CurrentWeapon;

    if (!NextWeapon)
    {
        if (bIsDeathMachineActive)
        {
            NextWeapon = IsValid(PreDeathMachineWeapon) ? PreDeathMachineWeapon.Get() : GetBestAvailableWeapon();
        }
        else if (ReferenceWeapon == PrimaryWeapon)
        {
            NextWeapon = IsValid(SecondaryWeapon) ? SecondaryWeapon : ThirdWeapon;
        }
        else if (ReferenceWeapon == SecondaryWeapon)
        {
            NextWeapon = IsValid(ThirdWeapon) ? ThirdWeapon : PrimaryWeapon;
        }
        else if (ReferenceWeapon == ThirdWeapon)
        {
            NextWeapon = IsValid(PrimaryWeapon) ? PrimaryWeapon : SecondaryWeapon;
        }
    }

    if (!IsValid(NextWeapon)) return;

    const bool bIsYYCancel = (PendingWeaponForSwap != nullptr && NextWeapon == CurrentWeapon);

    if (!bIsYYCancel && (World->GetTimeSeconds() - PendingSwapStartTime < 0.04))
    {
        return;
    }

    if (bIsYYCancel)
    {
        PendingSwapStartTime = World->GetTimeSeconds();

        FOnMontageEnded EmptyDelegate;
        AnimInstance->Montage_SetEndDelegate(EmptyDelegate, SwapWeaponMontage);

        if (IsValid(PendingWeaponForSwap) && PendingWeaponForSwap != CurrentWeapon)
        {
            PendingWeaponForSwap->SetActorHiddenInGame(true);
            if (PendingWeaponForSwap->LeftWeaponMesh)
            {
                PendingWeaponForSwap->LeftWeaponMesh->SetHiddenInGame(true);
            }
        }

        PendingWeaponForSwap = nullptr;
        bPendingPostSwapActions = false;
        ExpectedPostSwapWeapon.Reset();

        AttachWeaponToMesh(CurrentWeapon);
        UpdateWeaponVisibility();

        AnimInstance->Montage_Stop(0.15f, SwapWeaponMontage);

        // RPCی جیای هەڵوەشاندنەوە بەکاردێت بۆ نەهێشتنی Race Condition
        Server_CancelSwap();
        return;
    }

    if (NextWeapon == ReferenceWeapon) return;

    bPendingPostSwapActions = false;
    ExpectedPostSwapWeapon.Reset();

    const float TargetPlayRate = GetSwapPlayRate();

    FOnMontageEnded EmptyDelegate;
    AnimInstance->Montage_SetEndDelegate(EmptyDelegate, SwapWeaponMontage);

    if (AnimInstance->Montage_Play(SwapWeaponMontage, TargetPlayRate) <= 0.0f)
    {
        return;
    }

    PendingSwapStartTime = World->GetTimeSeconds();

    CurrentWeapon->ForceStopFire();
    CurrentWeapon->CancelReload();
    if (IsSprinting()) StopSprint();

    const bool bWasChainedSwap = (PendingWeaponForSwap != nullptr && PendingWeaponForSwap != CurrentWeapon);

    if (IsValid(PendingWeaponForSwap) && PendingWeaponForSwap != CurrentWeapon)
    {
        PendingWeaponForSwap->SetActorHiddenInGame(true);
        if (PendingWeaponForSwap->LeftWeaponMesh)
        {
            PendingWeaponForSwap->LeftWeaponMesh->SetHiddenInGame(true);
        }
    }

    if (bWasChainedSwap)
    {
        if (CurrentWeapon->IsHidden() && !ShouldHideCurrentWeapon())
        {
            AttachWeaponToMesh(CurrentWeapon);
        }
        UpdateWeaponVisibility();
    }

    PendingWeaponForSwap = NextWeapon;

    Server_SwapWeapon(NextWeapon);

    FOnMontageEnded MontageEndedDelegate;
    MontageEndedDelegate.BindUObject(this, &AHama::OnSwapWeaponMontageEnded);
    AnimInstance->Montage_SetEndDelegate(MontageEndedDelegate, SwapWeaponMontage);
}

void AHama::Server_SwapWeapon_Implementation(ABaseWeapon* NewWeapon)
{
    if (NewWeapon == ServerPendingWeapon && IsValid(ServerPendingWeapon))
    {
        return;
    }

    if (IsBrawlerModeActive() || !SwapWeaponMontage || !IsValid(CurrentWeapon) || bIsDead ||
        IsDrinkingPerk() || IsDowned() || (ThrowableComponent && ThrowableComponent->IsThrowingInProcess()) ||
        !IsValid(NewWeapon))
    {
        RejectSwapRequest(true);
        return;
    }

    UWorld* World = GetWorld();
    if (!World) return;

    const double Now = World->GetTimeSeconds();
    constexpr double BurstWindow = 0.15;
    constexpr int32 MaxBurstRequests = 4;

    if (SwapBurstWindowStart < 0.0 || (Now - SwapBurstWindowStart) >= BurstWindow)
    {
        SwapBurstWindowStart = Now;
        SwapRequestBurstCount = 0;
    }

    if (SwapRequestBurstCount >= MaxBurstRequests)
    {
        RejectSwapRequest(true);
        return;
    }
    ++SwapRequestBurstCount;

    if (NewWeapon == CurrentWeapon)
    {
        RejectSwapRequest(true);
        return;
    }

    if (bIsDeathMachineActive)
    {
        const bool bIsOwnedSlot = (NewWeapon == PrimaryWeapon || NewWeapon == SecondaryWeapon || NewWeapon == ThirdWeapon);
        const bool bIsPreDM = IsValid(PreDeathMachineWeapon) && NewWeapon == PreDeathMachineWeapon;
        if (!bIsOwnedSlot && !bIsPreDM)
        {
            RejectSwapRequest(true);
            return;
        }
    }
    else
    {
        if (NewWeapon != PrimaryWeapon && NewWeapon != SecondaryWeapon && NewWeapon != ThirdWeapon)
        {
            RejectSwapRequest(true);
            return;
        }
    }

    const bool bWasAlreadySwapping = IsValid(ServerPendingWeapon);
    const bool bShouldMulticastMontage = !bWasAlreadySwapping || LastServerSwapRequestTime < 0.0 || (Now - LastServerSwapRequestTime) >= 0.08;

    World->GetTimerManager().ClearTimer(PendingSwapCompleteTimerHandle);
    World->GetTimerManager().ClearTimer(DeferredStopSwapTimerHandle);

    ServerPendingWeapon = NewWeapon;
    ServerPendingSwapStartTime = Now;
    LastServerSwapRequestTime = Now;
    LastServerCancelSwapTime = -1.0;

    if (IsSprinting()) StopSprint();

    if (bShouldMulticastMontage)
    {
        Multicast_PlaySwapMontage(GetSwapPlayRate());
    }
}

void AHama::RejectSwapRequest(bool bCancelActiveServerSwap)
{
    if (!HasAuthority()) return;

    // ئەگەر DM کاتەکەی تەواو بووە، ڕێگە بە هیچ ڕەتکردنەوەیەک مەدە بیکوژێنێتەوە تا SwapFailSafeHandle لایبدات
    if (bIsEndingDeathMachine && bIsDeathMachineActive)
    {
        return;
    }

    UWorld* World = GetWorld();
    const double Now = World ? World->GetTimeSeconds() : 0.0;

    if (bCancelActiveServerSwap && IsValid(ServerPendingWeapon))
    {
        ServerPendingWeapon = nullptr;
        ServerPendingSwapStartTime = 0.0;

        if (World)
        {
            World->GetTimerManager().ClearTimer(PendingSwapCompleteTimerHandle);
        }

        // Throttling بۆ ڕێگری لە هێرشی Multicast DoS + تایمەری دواخراو تا Proxies قفڵ نەمێننەوە
        if (LastMulticastStopTime < 0.0 || (Now - LastMulticastStopTime >= 0.12))
        {
            LastMulticastStopTime = Now;
            if (World)
            {
                World->GetTimerManager().ClearTimer(DeferredStopSwapTimerHandle);
            }
            Multicast_StopSwapMontage(false);
        }
        else if (World && !World->GetTimerManager().IsTimerActive(DeferredStopSwapTimerHandle))
        {
            const float Remaining = FMath::Max(0.01f, static_cast<float>(0.12 - (Now - LastMulticastStopTime)));
            World->GetTimerManager().SetTimer(
                DeferredStopSwapTimerHandle,
                FTimerDelegate::CreateWeakLambda(this, [this]()
                    {
                        if (!HasAuthority() || IsValid(ServerPendingWeapon)) return;
                        if (UWorld* TimerWorld = GetWorld())
                        {
                            LastMulticastStopTime = TimerWorld->GetTimeSeconds();
                        }
                        Multicast_StopSwapMontage(false);
                    }),
                Remaining,
                false
            );
        }
    }

    // Throttling بۆ Reliable Client RPC
    if (LastServerRollbackSentTime < 0.0 || (Now - LastServerRollbackSentTime >= 0.08))
    {
        LastServerRollbackSentTime = Now;
        Client_RollbackSwap(CurrentWeapon);
    }
}

void AHama::Server_CancelSwap_Implementation()
{
    // ئەگەر کاتی DM تەواو بووە، هەرگیز مەهێڵە کلاینت یان هاکەر Swapی کۆتایی هەڵبوەشێنێتەوە
    if (bIsEndingDeathMachine && bIsDeathMachineActive)
    {
        return;
    }

    UWorld* World = GetWorld();
    if (!World) return;

    const double Now = World->GetTimeSeconds();
    if (Now - LastServerCancelSwapTime < 0.03)
    {
        return;
    }
    LastServerCancelSwapTime = Now;

    if (!IsValid(ServerPendingWeapon))
    {
        return;
    }

    ForceCancelSwapOnServer(false, false);
}

void AHama::Server_CompleteWeaponSwap_Implementation()
{
    if (!IsValid(ServerPendingWeapon))
    {
        // ئەگەر بە هەر هۆکارێک Swap لەسەر سێرڤەر نەمابوو، کلاینت بگەڕێنەوە سەر چەکی ڕاستەقینە
        RejectSwapRequest(false);
        return;
    }

    UWorld* World = GetWorld();
    if (!World) return;

    const bool bInvalidState = bIsDead
        || IsDowned()
        || IsBrawlerModeActive()
        || IsDrinkingPerk()
        || (ThrowableComponent && ThrowableComponent->IsThrowingInProcess());

    if (bInvalidState)
    {
        ForceCancelSwapOnServer(false, false);
        Client_RollbackSwap(CurrentWeapon);
        return;
    }

    const double Elapsed = World->GetTimeSeconds() - ServerPendingSwapStartTime;
    const double MinRequired = GetMinSwapNotifyDuration();

    if (Elapsed < MinRequired)
    {
        if (!World->GetTimerManager().IsTimerActive(PendingSwapCompleteTimerHandle))
        {
            const float Remaining = static_cast<float>(MinRequired - Elapsed);
            World->GetTimerManager().SetTimer(
                PendingSwapCompleteTimerHandle,
                this,
                &AHama::CompleteWeaponSwap,
                Remaining,
                false
            );
        }
        return;
    }

    CompleteWeaponSwap();
}

void AHama::HandleWeaponSwapNotify()
{
    if (!IsLocallyControlled() || !IsValid(PendingWeaponForSwap)) return;

    if (IsValid(CurrentWeapon) && CurrentWeapon != PendingWeaponForSwap)
    {
        CurrentWeapon->SetActorHiddenInGame(true);
        if (CurrentWeapon->LeftWeaponMesh)
        {
            CurrentWeapon->LeftWeaponMesh->SetHiddenInGame(true);
        }
    }

    const bool bShouldHide = ShouldHideCurrentWeapon();
    PendingWeaponForSwap->SetActorHiddenInGame(bShouldHide);
    AttachWeaponToMesh(PendingWeaponForSwap);

    AwaitingConfirmWeapon = PendingWeaponForSwap;

    Server_CompleteWeaponSwap();
}

void AHama::CompleteWeaponSwap()
{
    if (!HasAuthority() || !IsValid(ServerPendingWeapon)) return;
    if (bIsDead || IsDowned()) return;

    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(PendingSwapCompleteTimerHandle);
        World->GetTimerManager().ClearTimer(SwapFailSafeHandle);
    }

    ABaseWeapon* NewWeapon = ServerPendingWeapon;
    ServerPendingWeapon = nullptr;
    ServerPendingSwapStartTime = 0.0;

    ABaseWeapon* OldWeapon = CurrentWeapon;
    const bool bWasDeathMachine = bIsDeathMachineActive || (IsValid(OldWeapon) && OldWeapon == ActiveDeathMachine);

    ABaseWeapon* DeathMachineToDestroy = nullptr;
    if (bWasDeathMachine)
    {
        if (UWorld* World = GetWorld())
        {
            World->GetTimerManager().ClearTimer(DeathMachineTimerHandle);
        }

        DeathMachineToDestroy = ActiveDeathMachine;
        ActiveDeathMachine = nullptr;
        // ئەگەر ActiveDeathMachine بە Push Model ڕێپلیکەیتکراوە، MARK_PROPERTY_DIRTY_FROM_NAME(AHama, ActiveDeathMachine, this); زیاد بکە

        bIsDeathMachineActive = false;
        bIsEndingDeathMachine = false;
        MARK_PROPERTY_DIRTY_FROM_NAME(AHama, bIsDeathMachineActive, this);

        PreDeathMachineWeapon = nullptr;
        MARK_PROPERTY_DIRTY_FROM_NAME(AHama, PreDeathMachineWeapon, this);
    }

    if (IsValid(OldWeapon) && OldWeapon != NewWeapon)
    {
        OldWeapon->ForceStopFire();
        OldWeapon->CancelReload();
        if (OldWeapon != DeathMachineToDestroy)
        {
            OldWeapon->SetActorHiddenInGame(true);
            OldWeapon->SetActorEnableCollision(false);
        }
    }

    CurrentWeapon = NewWeapon;
    MARK_PROPERTY_DIRTY_FROM_NAME(AHama, CurrentWeapon, this);

    CurrentWeapon->EquipWeapon(this);

    OnRep_CurrentWeapon(OldWeapon);

    if (IsValid(OldWeapon) && OldWeapon != NewWeapon && OldWeapon != DeathMachineToDestroy)
    {
        OldWeapon->SetWeaponNetActive(false);
        OldWeapon->FlushNetDormancy();
    }

    if (IsValid(DeathMachineToDestroy)
        && DeathMachineToDestroy != CurrentWeapon
        && DeathMachineToDestroy != PrimaryWeapon
        && DeathMachineToDestroy != SecondaryWeapon
        && DeathMachineToDestroy != ThirdWeapon)
    {
        DeathMachineToDestroy->ForceStopFire();
        DeathMachineToDestroy->CancelReload();
        DeathMachineToDestroy->Destroy();
    }
}

void AHama::ExecutePostSwapActions()
{
    if (!IsLocallyControlled() || !IsValid(CurrentWeapon)) return;

    CheckAndAutoReloadWeapon();

    // لە کاتی reload ناگەڕێینەوە: ADS دەگەڕێتەوە و ResumeHeldFire خۆی reload دەپشکنێت
    if (!IsValid(CurrentWeapon)) return;

    if (bIsDead || IsDowned() || IsDrinkingPerk() || IsMeleeing()
        || bIsCurrentlyReviving || IsRevivingSomeone()
        || (IsValid(ThrowableComponent) && ThrowableComponent->IsThrowingInProcess())
        || (IsValid(GobbleGumComponent) && GobbleGumComponent->IsEatingGum()))
    {
        return;
    }

    if (IsBrawlerModeActive())
    {
        if (bIsFireButtonHold) MeleeActionPressed();
        return;
    }

    if (bIsAimButtonHold && !CurrentWeapon->IsAkimbo() && !bIsDeathMachineActive
        && !IsDiving() && !IsSliding() && IsValid(HamaComponent))
    {
        if (HamaComponent->IsSprinting())
        {
            HamaComponent->StopSprinting();
        }

        HamaComponent->SetAiming(true);
        OnAim(true);

        if (IsValid(OwnerController) && !CachedGamepadAimKeys.IsEmpty())
        {
            for (const FKey& Key : CachedGamepadAimKeys)
            {
                if (OwnerController->IsInputKeyDown(Key))
                {
                    AimPressedSitck();
                    break;
                }
            }
        }
    }

    if ((bIsFireButtonHold || (CurrentWeapon->IsAkimbo() && bIsAimButtonHold))
        && CurrentWeapon->IsAutomatic() && CurrentWeapon->HasAmmo())
    {
        ResumeHeldFire();
    }
}

void AHama::OnSwapWeaponMontageEnded(UAnimMontage* Montage, bool bInterrupted)
{
    if (Montage != SwapWeaponMontage) return;

    UAnimInstance* AnimInstance = GetMesh() ? GetMesh()->GetAnimInstance() : nullptr;
    if (AnimInstance && SwapWeaponMontage && AnimInstance->Montage_IsPlaying(SwapWeaponMontage))
    {
        return;
    }

    if (!IsLocallyControlled()) return;

    if (bInterrupted)
    {
        bPendingPostSwapActions = false;
        ExpectedPostSwapWeapon.Reset();

        if (IsValid(PendingWeaponForSwap))
        {
            if (PendingWeaponForSwap != CurrentWeapon)
            {
                PendingWeaponForSwap->SetActorHiddenInGame(true);
                if (PendingWeaponForSwap->LeftWeaponMesh)
                {
                    PendingWeaponForSwap->LeftWeaponMesh->SetHiddenInGame(true);
                }
            }
            PendingWeaponForSwap = nullptr;

            if (IsValid(CurrentWeapon))
            {
                AttachWeaponToMesh(CurrentWeapon);
                UpdateWeaponVisibility();
            }

            Server_CancelSwap();
        }
        return;
    }

    // چارەسەری دروستی Pingی بەرز: ئەگەر OnRep هێشتا نەگەیشتووە، کارەکان دوادەخەین بۆ OnRep_CurrentWeapon
    if (IsValid(PendingWeaponForSwap) && CurrentWeapon != PendingWeaponForSwap)
    {
        bPendingPostSwapActions = true;
        ExpectedPostSwapWeapon = PendingWeaponForSwap;
        return;
    }

    PendingWeaponForSwap = nullptr;
    bPendingPostSwapActions = false;
    ExpectedPostSwapWeapon.Reset();
    ExecutePostSwapActions();
}

void AHama::Multicast_PlaySwapMontage_Implementation(float PlayRate)
{
    if (IsLocallyControlled() || bIsDead || IsDowned()) return;
    if (SwapWeaponMontage) PlayAnimMontage(SwapWeaponMontage, PlayRate);
}

void AHama::Multicast_StopSwapMontage_Implementation(bool bIncludeOwner)
{
    if (!bIncludeOwner && IsLocallyControlled()) return;

    if (bIncludeOwner && IsLocallyControlled())
    {
        const bool bHadPendingSwap = (PendingWeaponForSwap != nullptr);
        bPendingPostSwapActions = false;
        ExpectedPostSwapWeapon.Reset();

        if (IsValid(PendingWeaponForSwap) && PendingWeaponForSwap != CurrentWeapon)
        {
            PendingWeaponForSwap->SetActorHiddenInGame(true);
            if (PendingWeaponForSwap->LeftWeaponMesh)
            {
                PendingWeaponForSwap->LeftWeaponMesh->SetHiddenInGame(true);
            }
        }

        PendingWeaponForSwap = nullptr;

        if (bHadPendingSwap && IsValid(CurrentWeapon))
        {
            AttachWeaponToMesh(CurrentWeapon);
            UpdateWeaponVisibility();
        }
    }

    if (UAnimInstance* AnimInstance = GetMesh() ? GetMesh()->GetAnimInstance() : nullptr)
    {
        if (SwapWeaponMontage && AnimInstance->Montage_IsPlaying(SwapWeaponMontage))
        {
            FOnMontageEnded EmptyDelegate;
            AnimInstance->Montage_SetEndDelegate(EmptyDelegate, SwapWeaponMontage);
            AnimInstance->Montage_Stop(0.1f, SwapWeaponMontage);
        }
    }
}

void AHama::Client_RollbackSwap_Implementation(ABaseWeapon* AuthoritativeWeapon)
{
    if (IsValid(PendingWeaponForSwap) && PendingWeaponForSwap != AuthoritativeWeapon)
    {
        PendingWeaponForSwap->SetActorHiddenInGame(true);
        if (PendingWeaponForSwap->LeftWeaponMesh)
        {
            PendingWeaponForSwap->LeftWeaponMesh->SetHiddenInGame(true);
        }
    }

    PendingWeaponForSwap = nullptr;
    bPendingPostSwapActions = false;
    ExpectedPostSwapWeapon.Reset();

    if (UAnimInstance* AnimInstance = GetMesh() ? GetMesh()->GetAnimInstance() : nullptr)
    {
        if (SwapWeaponMontage && AnimInstance->Montage_IsPlaying(SwapWeaponMontage))
        {
            FOnMontageEnded EmptyDelegate;
            AnimInstance->Montage_SetEndDelegate(EmptyDelegate, SwapWeaponMontage);
            AnimInstance->Montage_Stop(0.15f, SwapWeaponMontage);
        }
    }

    if (IsValid(CurrentWeapon) && CurrentWeapon != AuthoritativeWeapon)
    {
        CurrentWeapon->SetActorHiddenInGame(true);
        if (CurrentWeapon->LeftWeaponMesh)
        {
            CurrentWeapon->LeftWeaponMesh->SetHiddenInGame(true);
        }
    }

    if (IsValid(AuthoritativeWeapon))
    {
        AttachWeaponToMesh(AuthoritativeWeapon);
        if (AuthoritativeWeapon == CurrentWeapon)
        {
            UpdateWeaponVisibility();
        }
        else
        {
            const bool bShouldHide = ShouldHideCurrentWeapon();
            AuthoritativeWeapon->SetActorHiddenInGame(bShouldHide);
            if (AuthoritativeWeapon->LeftWeaponMesh)
            {
                AuthoritativeWeapon->LeftWeaponMesh->SetHiddenInGame(!AuthoritativeWeapon->IsAkimbo() || bShouldHide);
            }
        }
    }
}

void AHama::CheckAndAutoReloadWeapon()
{
    if (!IsLocallyControlled()) return;

    if (!CanReloadWeapon() || !IsValid(CurrentWeapon) || !CurrentWeapon->CanReload())
    {
        return;
    }

    if (IsValid(HamaComponent) && HamaComponent->IsSprinting())
    {
        HamaComponent->StopSprinting();
    }

    CurrentWeapon->Reload();
}

void AHama::GiveDeathMachine(TSubclassOf<ABaseWeapon> WeaponClass, float Duration)
{
    if (!HasAuthority() || !WeaponClass || bIsDead) return;
    if (IsDowned() || (HamaComponent && HamaComponent->IsDowned())) return;

    UWorld* World = GetWorld();
    if (!World) return;

    const float SafeDuration = FMath::Max(Duration, 0.1f);

    ForceCancelSwapOnServer(true, true);

    if (bIsDeathMachineActive && IsValid(ActiveDeathMachine))
    {
        World->GetTimerManager().SetTimer(DeathMachineTimerHandle, this, &AHama::RemoveDeathMachine, SafeDuration, false);
        return;
    }

    FActorSpawnParameters SpawnParams;
    SpawnParams.Owner = this;
    SpawnParams.Instigator = this;
    SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

    ABaseWeapon* NewDeathMachine = World->SpawnActor<ABaseWeapon>(WeaponClass, GetActorLocation(), GetActorRotation(), SpawnParams);
    if (!NewDeathMachine) return;

    ABaseWeapon* OldWeapon = CurrentWeapon;

    if (IsValid(OldWeapon) && OldWeapon != NewDeathMachine)
    {
        OldWeapon->ForceStopFire();
        if (OldWeapon->IsReloading()) OldWeapon->CancelReload();
        OldWeapon->SetActorHiddenInGame(true);
        OldWeapon->SetActorEnableCollision(false);
        OldWeapon->SetWeaponNetActive(false);

        PreDeathMachineWeapon = OldWeapon;
        MARK_PROPERTY_DIRTY_FROM_NAME(AHama, PreDeathMachineWeapon, this);
    }

    ActiveDeathMachine = NewDeathMachine;

    bIsDeathMachineActive = true;
    bIsEndingDeathMachine = false;
    MARK_PROPERTY_DIRTY_FROM_NAME(AHama, bIsDeathMachineActive, this);

    CurrentWeapon = ActiveDeathMachine;
    MARK_PROPERTY_DIRTY_FROM_NAME(AHama, CurrentWeapon, this);

    CurrentWeapon->EquipWeapon(this);

    OnRep_CurrentWeapon(OldWeapon);

    World->GetTimerManager().SetTimer(DeathMachineTimerHandle, this, &AHama::RemoveDeathMachine, SafeDuration, false);
}

void AHama::RemoveDeathMachine()
{
    if (!HasAuthority()) return;

    UWorld* World = GetWorld();
    if (!World) return;

    const bool bPlayerIncapacitated = bIsDead || IsDowned() || (HamaComponent && HamaComponent->IsDowned());
    if (bPlayerIncapacitated)
    {
        ForceCancelSwapOnServer(true, true);
        World->GetTimerManager().ClearTimer(DeathMachineTimerHandle);

        ABaseWeapon* OldDeathMachine = ActiveDeathMachine;
        ActiveDeathMachine = nullptr;
        // ئەگەر ActiveDeathMachine بە Push Model ڕێپلیکەیتکراوە، MARK_PROPERTY_DIRTY_FROM_NAME(AHama, ActiveDeathMachine, this); زیاد بکە

        bIsDeathMachineActive = false;
        bIsEndingDeathMachine = false;
        MARK_PROPERTY_DIRTY_FROM_NAME(AHama, bIsDeathMachineActive, this);

        PreDeathMachineWeapon = nullptr;
        MARK_PROPERTY_DIRTY_FROM_NAME(AHama, PreDeathMachineWeapon, this);

        if (CurrentWeapon == OldDeathMachine)
        {
            CurrentWeapon = nullptr;
            MARK_PROPERTY_DIRTY_FROM_NAME(AHama, CurrentWeapon, this);
            OnRep_CurrentWeapon(OldDeathMachine);
        }

        if (IsValid(OldDeathMachine)
            && OldDeathMachine != CurrentWeapon
            && OldDeathMachine != PrimaryWeapon
            && OldDeathMachine != SecondaryWeapon
            && OldDeathMachine != ThirdWeapon)
        {
            OldDeathMachine->ForceStopFire();
            OldDeathMachine->CancelReload();
            OldDeathMachine->Destroy();
        }
        return;
    }

    ABaseWeapon* WeaponToEquip = (IsValid(PreDeathMachineWeapon) && PreDeathMachineWeapon != ActiveDeathMachine)
        ? PreDeathMachineWeapon.Get()
        : GetBestAvailableWeapon();

    // چارەسەری ئیکسپلۆیتی مانەوەی هەمیشەیی DeathMachine ئەگەر هیچ چەکێکی تر نەمابێت یان لە کاتی فڕێدانی نارنجۆکدا بێت
    if (!IsValid(WeaponToEquip) || (ThrowableComponent && ThrowableComponent->IsThrowingInProcess()))
    {
        ForceCancelSwapOnServer(true, true);
        World->GetTimerManager().ClearTimer(DeathMachineTimerHandle);

        ABaseWeapon* PreviousWeapon = CurrentWeapon;
        ABaseWeapon* OldDeathMachine = ActiveDeathMachine;
        ActiveDeathMachine = nullptr;
        // ئەگەر ActiveDeathMachine بە Push Model ڕێپلیکەیتکراوە، MARK_PROPERTY_DIRTY_FROM_NAME(AHama, ActiveDeathMachine, this); زیاد بکە

        bIsDeathMachineActive = false;
        bIsEndingDeathMachine = false;
        MARK_PROPERTY_DIRTY_FROM_NAME(AHama, bIsDeathMachineActive, this);

        PreDeathMachineWeapon = nullptr;
        MARK_PROPERTY_DIRTY_FROM_NAME(AHama, PreDeathMachineWeapon, this);

        if (IsValid(PreviousWeapon) && PreviousWeapon != WeaponToEquip && PreviousWeapon != OldDeathMachine)
        {
            PreviousWeapon->ForceStopFire();
            PreviousWeapon->CancelReload();
            PreviousWeapon->SetActorHiddenInGame(true);
            PreviousWeapon->SetActorEnableCollision(false);
        }

        CurrentWeapon = WeaponToEquip; // ئەگەر هیچ نەمابوو دەبێتە nullptr
        MARK_PROPERTY_DIRTY_FROM_NAME(AHama, CurrentWeapon, this);

        if (IsValid(CurrentWeapon))
        {
            CurrentWeapon->EquipWeapon(this);
        }

        OnRep_CurrentWeapon(PreviousWeapon);

        if (IsValid(PreviousWeapon) && PreviousWeapon != CurrentWeapon && PreviousWeapon != OldDeathMachine)
        {
            PreviousWeapon->SetWeaponNetActive(false);
            PreviousWeapon->FlushNetDormancy();
        }

        if (IsValid(OldDeathMachine)
            && OldDeathMachine != CurrentWeapon
            && OldDeathMachine != PrimaryWeapon
            && OldDeathMachine != SecondaryWeapon
            && OldDeathMachine != ThirdWeapon)
        {
            OldDeathMachine->ForceStopFire();
            OldDeathMachine->CancelReload();
            OldDeathMachine->Destroy();
        }
        return;
    }

    bIsEndingDeathMachine = true;
    Client_EndDeathMachineAndSwap(WeaponToEquip);

    const float AnimDuration = (SwapWeaponMontage ? SwapWeaponMontage->GetPlayLength() : 1.0f) / FMath::Max(GetSwapPlayRate(), 0.1f);
    TWeakObjectPtr<ABaseWeapon> WeakWeaponToEquip = WeaponToEquip;

    World->GetTimerManager().SetTimer(
        SwapFailSafeHandle,
        FTimerDelegate::CreateWeakLambda(this, [this, WeakWeaponToEquip]()
            {
                if (!bIsDeathMachineActive && !IsValid(ActiveDeathMachine)) return;

                ABaseWeapon* SafeTarget = (WeakWeaponToEquip.IsValid() && WeakWeaponToEquip.Get() != ActiveDeathMachine)
                    ? WeakWeaponToEquip.Get()
                    : GetBestAvailableWeapon();

                if (IsValid(SafeTarget))
                {
                    ServerPendingWeapon = SafeTarget;
                    CompleteWeaponSwap();
                }
                else
                {
                    ForceCancelSwapOnServer(true, true);

                    ABaseWeapon* OldDM = ActiveDeathMachine;
                    ActiveDeathMachine = nullptr;
                    // ئەگەر ActiveDeathMachine بە Push Model ڕێپلیکەیتکراوە، MARK_PROPERTY_DIRTY_FROM_NAME(AHama, ActiveDeathMachine, this); زیاد بکە

                    bIsDeathMachineActive = false;
                    bIsEndingDeathMachine = false;
                    MARK_PROPERTY_DIRTY_FROM_NAME(AHama, bIsDeathMachineActive, this);

                    PreDeathMachineWeapon = nullptr;
                    MARK_PROPERTY_DIRTY_FROM_NAME(AHama, PreDeathMachineWeapon, this);

                    CurrentWeapon = nullptr;
                    MARK_PROPERTY_DIRTY_FROM_NAME(AHama, CurrentWeapon, this);
                    OnRep_CurrentWeapon(OldDM);

                    if (IsValid(OldDM)
                        && OldDM != PrimaryWeapon
                        && OldDM != SecondaryWeapon
                        && OldDM != ThirdWeapon)
                    {
                        OldDM->ForceStopFire();
                        OldDM->CancelReload();
                        OldDM->Destroy();
                    }
                }
            }),
        AnimDuration + 0.5f,
        false
    );
}

void AHama::ForceRemoveDeathMachineImmediate()
{
    if (!HasAuthority()) return;
    if (!bIsDeathMachineActive && !IsValid(ActiveDeathMachine)) return;

    ForceCancelSwapOnServer(true, true);

    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(DeathMachineTimerHandle);
    }

    ABaseWeapon* OldDM = ActiveDeathMachine;
    ABaseWeapon* TargetWeapon = (IsValid(PreDeathMachineWeapon) && PreDeathMachineWeapon != OldDM)
        ? PreDeathMachineWeapon.Get()
        : GetBestAvailableWeapon();

    ActiveDeathMachine = nullptr;
    // ئەگەر ActiveDeathMachine بە Push Model ڕێپلیکەیتکراوە، MARK_PROPERTY_DIRTY_FROM_NAME(AHama, ActiveDeathMachine, this); زیاد بکە

    bIsDeathMachineActive = false;
    bIsEndingDeathMachine = false;
    MARK_PROPERTY_DIRTY_FROM_NAME(AHama, bIsDeathMachineActive, this);

    PreDeathMachineWeapon = nullptr;
    MARK_PROPERTY_DIRTY_FROM_NAME(AHama, PreDeathMachineWeapon, this);

    if (CurrentWeapon == OldDM)
    {
        CurrentWeapon = TargetWeapon;
        MARK_PROPERTY_DIRTY_FROM_NAME(AHama, CurrentWeapon, this);

        if (IsValid(CurrentWeapon))
        {
            CurrentWeapon->EquipWeapon(this);
        }

        OnRep_CurrentWeapon(OldDM);
    }

    if (IsValid(OldDM)
        && OldDM != CurrentWeapon
        && OldDM != PrimaryWeapon
        && OldDM != SecondaryWeapon
        && OldDM != ThirdWeapon)
    {
        OldDM->ForceStopFire();
        OldDM->CancelReload();
        OldDM->Destroy();
    }
}

void AHama::Client_EndDeathMachineAndSwap_Implementation(ABaseWeapon* WeaponToEquip)
{
    if (!IsValid(WeaponToEquip)) return;

    SwapWeapon(WeaponToEquip);
}

ABaseWeapon* AHama::GetWeaponByClass(TSubclassOf<ABaseWeapon> WeaponClassToCheck) const
{
    if (!WeaponClassToCheck) return nullptr;

    if (PrimaryWeapon && PrimaryWeapon->GetClass() == WeaponClassToCheck) return PrimaryWeapon;
    if (SecondaryWeapon && SecondaryWeapon->GetClass() == WeaponClassToCheck) return SecondaryWeapon;
    if (ThirdWeapon && ThirdWeapon->GetClass() == WeaponClassToCheck) return ThirdWeapon;

    return nullptr;
}

void AHama::RefillSpecificWeaponAmmo(TSubclassOf<ABaseWeapon> WeaponClassToRefill)
{
    if (!WeaponClassToRefill || !HasAuthority()) return;

    if (PrimaryWeapon && PrimaryWeapon->GetClass() == WeaponClassToRefill)
    {
        PrimaryWeapon->RefillAmmo();
    }
    else if (SecondaryWeapon && SecondaryWeapon->GetClass() == WeaponClassToRefill)
    {
        SecondaryWeapon->RefillAmmo();
    }
    else if (ThirdWeapon && ThirdWeapon->GetClass() == WeaponClassToRefill)
    {
        ThirdWeapon->RefillAmmo();
    }
}

ABaseWeapon* AHama::GetWeaponOrUpgradedInstance(TSubclassOf<ABaseWeapon> TargetWeaponClass)
{
    if (!TargetWeaponClass) return nullptr;

    TSubclassOf<ABaseWeapon> UpgradedClass = nullptr;

    ABaseWeapon* CDO = TargetWeaponClass.GetDefaultObject();

    if (CDO && CDO->WeaponDataTable && !CDO->WeaponRowName.IsNone())
    {
        FWeaponData* RowData = CDO->WeaponDataTable->FindRow<FWeaponData>(CDO->WeaponRowName, TEXT("WeaponUpgradeCheck"));
        if (RowData)
        {
            UpgradedClass = RowData->UpgradedWeaponClass;
        }
    }

    TArray<ABaseWeapon*, TInlineAllocator<3>> PlayerWeapons;
    if (PrimaryWeapon)   PlayerWeapons.Add(PrimaryWeapon);
    if (SecondaryWeapon) PlayerWeapons.Add(SecondaryWeapon);
    if (ThirdWeapon)     PlayerWeapons.Add(ThirdWeapon);

    for (ABaseWeapon* Wep : PlayerWeapons)
    {
        if (IsValid(Wep))
        {
            if (Wep->IsA(TargetWeaponClass) || (UpgradedClass && Wep->IsA(UpgradedClass)))
            {
                return Wep;
            }
        }
    }

    return nullptr;
}

void AHama::SetCurrentlyUpgradingWeaponClass(TSubclassOf<ABaseWeapon> InWeaponClass)
{
    if (!HasAuthority()) return;

    CurrentlyUpgradingWeaponClass = InWeaponClass;
    MARK_PROPERTY_DIRTY_FROM_NAME(AHama, CurrentlyUpgradingWeaponClass, this);
}

bool AHama::IsWeaponCurrentlyUpgrading(TSubclassOf<ABaseWeapon> WeaponClassToCheck) const
{
    if (!WeaponClassToCheck) return false;

    if (CurrentlyUpgradingWeaponClass == WeaponClassToCheck)
    {
        return true;
    }

    return false;
}

void AHama::InitializeDownedWeapon()
{
    if (!HasAuthority() || !DownedPistolClass || IsValid(DownedWeaponInstance)) return;

    UWorld* World = GetWorld();
    if (!World) return;

    FActorSpawnParameters SpawnParams;
    SpawnParams.Owner = this;
    SpawnParams.Instigator = this;
    SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

    DownedWeaponInstance = World->SpawnActor<ABaseWeapon>(DownedPistolClass, GetActorTransform(), SpawnParams);
    if (DownedWeaponInstance)
    {
        DownedWeaponInstance->AttachToComponent(GetMesh(), FAttachmentTransformRules::SnapToTargetNotIncludingScale, SocketName);
        DownedWeaponInstance->SetActorHiddenInGame(true);
        DownedWeaponInstance->SetActorEnableCollision(false);
        DownedWeaponInstance->SetActorTickEnabled(false);
        DownedWeaponInstance->SetWeaponNetActive(false);
    }
}

void AHama::HandleDownStateChanged(bool bIsDowned)
{
    if (!HasAuthority()) return;

    if (bIsDowned)
    {
        EquipDownedWeapon();
    }
    else
    {
        RestorePreDownWeapon();
    }
}

void AHama::EquipDownedWeapon()
{
    if (!HasAuthority()) return;

    if (HamaAbilityComponent) HamaAbilityComponent->StopAllAbilities();

    ForceCancelSwapOnServer(true, true);

    ABaseWeapon* WeaponBeforeDown = CurrentWeapon;
    ABaseWeapon* DeathMachineToDestroy = nullptr;

    if (IsValid(WeaponBeforeDown))
    {
        WeaponBeforeDown->ForceStopFire();
        if (WeaponBeforeDown->IsReloading()) WeaponBeforeDown->CancelReload();
    }

    if (bIsDeathMachineActive || (IsValid(ActiveDeathMachine) && WeaponBeforeDown == ActiveDeathMachine))
    {
        PreDownWeapon = IsValid(PreDeathMachineWeapon) ? PreDeathMachineWeapon.Get() : GetBestAvailableWeapon();

        if (UWorld* World = GetWorld())
        {
            World->GetTimerManager().ClearTimer(DeathMachineTimerHandle);
        }

        // سڕینەوە دوادەخەین بۆ دوای OnRep_CurrentWeapon
        DeathMachineToDestroy = ActiveDeathMachine;
        ActiveDeathMachine = nullptr;

        bIsDeathMachineActive = false;
        bIsEndingDeathMachine = false;
        MARK_PROPERTY_DIRTY_FROM_NAME(AHama, bIsDeathMachineActive, this);

        PreDeathMachineWeapon = nullptr;
        MARK_PROPERTY_DIRTY_FROM_NAME(AHama, PreDeathMachineWeapon, this);
    }
    else
    {
        PreDownWeapon = WeaponBeforeDown;
    }

    static const FGameplayTag DownedTag = FGameplayTag::RequestGameplayTag(FName("Weapon.Ability.CanBeUsedWhileDowned"));
    ABaseWeapon* TargetDownedWeapon = nullptr;

    TArray<ABaseWeapon*, TInlineAllocator<3>> InventoryWeapons = { PrimaryWeapon, SecondaryWeapon, ThirdWeapon };
    for (ABaseWeapon* Weapon : InventoryWeapons)
    {
        if (IsValid(Weapon) && Weapon->GetWeaponTags().HasTag(DownedTag))
        {
            TargetDownedWeapon = Weapon;
            break;
        }
    }

    const bool bUsingFallbackInstance = (TargetDownedWeapon == nullptr);
    if (bUsingFallbackInstance && IsValid(DownedWeaponInstance))
    {
        TargetDownedWeapon = DownedWeaponInstance;
    }

    if (IsValid(WeaponBeforeDown) && WeaponBeforeDown != TargetDownedWeapon && WeaponBeforeDown != DeathMachineToDestroy)
    {
        WeaponBeforeDown->SetActorHiddenInGame(true);
        WeaponBeforeDown->SetActorEnableCollision(false);
        WeaponBeforeDown->SetWeaponNetActive(false);
    }

    // ئەگەر هیچ چەکی Downed نەدۆزرایەوە، CurrentWeapon دەبێتە nullptr تا چەکی ئاسایی لە کاتی Downدا بەکارنەهێنێت
    CurrentWeapon = TargetDownedWeapon;
    MARK_PROPERTY_DIRTY_FROM_NAME(AHama, CurrentWeapon, this);

    if (IsValid(CurrentWeapon))
    {
        CurrentWeapon->EquipWeapon(this);
        CurrentWeapon->ResetDownedAmmo(bUsingFallbackInstance);
    }

    OnRep_CurrentWeapon(WeaponBeforeDown);

    if (IsValid(DeathMachineToDestroy))
    {
        DeathMachineToDestroy->ForceStopFire();
        DeathMachineToDestroy->Destroy();
    }
}

void AHama::RestorePreDownWeapon()
{
    if (!HasAuthority() || bIsDead) return;

    // بێ مەرج بانگی دەکەین تا هیچ تایمەر یان فڵەگێکی کۆنی Swap بە هەڵپەسێردراوی نەمێنێتەوە
    ForceCancelSwapOnServer(true, true);

    ABaseWeapon* WeaponWhileDowned = CurrentWeapon;
    if (IsValid(WeaponWhileDowned))
    {
        WeaponWhileDowned->ForceStopFire();
        WeaponWhileDowned->CancelBoltCycle(true);
        if (WeaponWhileDowned->IsReloading())
        {
            WeaponWhileDowned->CancelReload();
        }
    }

    // باگی #٤: سڕینەوەی چەکی سێیەمی Mule Kick تەنها لێرەدا تا PerkSaver / Phoenix Up / Aftertaste نەشکێن
    ABaseWeapon* LostThirdWeaponToDestroy = nullptr;
    bool bThirdWeaponCleared = false;

    if (!HasMuleKick() && IsValid(ThirdWeapon))
    {
        ABaseWeapon* OldThird = ThirdWeapon;

        if (PreDownWeapon.Get() == OldThird)
        {
            PreDownWeapon = nullptr;
        }

        const bool bSafeToDestroy = (OldThird != PrimaryWeapon)
            && (OldThird != SecondaryWeapon)
            && (OldThird != DownedWeaponInstance);

        if (bSafeToDestroy)
        {
            // سڕینەوە دوادەخەین بۆ دوای OnRep_CurrentWeapon (لەوانەیە OldThird هەمان WeaponWhileDowned بێت)
            LostThirdWeaponToDestroy = OldThird;
            if (LostThirdWeaponToDestroy != WeaponWhileDowned)
            {
                LostThirdWeaponToDestroy->ForceStopFire();
                LostThirdWeaponToDestroy->CancelBoltCycle(true);
                if (LostThirdWeaponToDestroy->IsReloading())
                {
                    LostThirdWeaponToDestroy->CancelReload();
                }
            }
        }

        ThirdWeapon = nullptr;
        MARK_PROPERTY_DIRTY_FROM_NAME(AHama, ThirdWeapon, this);
        bThirdWeaponCleared = true;
    }

    ABaseWeapon* RestoredWeapon = (IsValid(PreDownWeapon) && PreDownWeapon.Get() != DownedWeaponInstance)
        ? PreDownWeapon.Get()
        : GetBestAvailableWeapon();
    PreDownWeapon = nullptr;

    if (IsValid(WeaponWhileDowned) && WeaponWhileDowned != RestoredWeapon && WeaponWhileDowned != LostThirdWeaponToDestroy)
    {
        WeaponWhileDowned->SetActorHiddenInGame(true);
        WeaponWhileDowned->SetActorEnableCollision(false);
        WeaponWhileDowned->SetWeaponNetActive(false);
        WeaponWhileDowned->FlushNetDormancy();
    }

    CurrentWeapon = RestoredWeapon;
    MARK_PROPERTY_DIRTY_FROM_NAME(AHama, CurrentWeapon, this);

    if (IsValid(CurrentWeapon))
    {
        CurrentWeapon->EquipWeapon(this);
    }

    OnRep_CurrentWeapon(WeaponWhileDowned);

    if (IsValid(LostThirdWeaponToDestroy))
    {
        LostThirdWeaponToDestroy->OnAmmoChanged.Unbind();
        LostThirdWeaponToDestroy->OnWeaponDataInitialized.RemoveAll(this);
        LostThirdWeaponToDestroy->Destroy();
    }

    if (bThirdWeaponCleared && IsLocallyControlled())
    {
        // ئەگەر OnRep_ThirdWeapon()ت هەیە بۆ نوێکردنەوەی ئایکۆنی سێیەمی UI لەسەر Host، لێرە بانگی بکە
    }

    ForceNetUpdate();
}

// -----------------------------------------------------------------------------
// Input Binding
// -----------------------------------------------------------------------------
void AHama::SetupPlayerInputComponent(UInputComponent* PlayerInputComponent)
{
    Super::SetupPlayerInputComponent(PlayerInputComponent);

    if (UEnhancedInputComponent* EnhancedInput = CastChecked<UEnhancedInputComponent>(PlayerInputComponent))
    {
        EnhancedInput->BindAction(MoveAction, ETriggerEvent::Triggered, this, &AHama::Move);
       
        EnhancedInput->BindAction(LookAction, ETriggerEvent::Triggered, this, &AHama::Look);
        
        EnhancedInput->BindAction(JumpAction, ETriggerEvent::Started, this, &AHama::JumpActionPressed);
        EnhancedInput->BindAction(JumpAction, ETriggerEvent::Canceled, this, &AHama::JumpActionReleased);
        EnhancedInput->BindAction(JumpAction, ETriggerEvent::Completed, this, &AHama::JumpActionReleased);

        EnhancedInput->BindAction(SprintAction, ETriggerEvent::Started, this, &AHama::SprintActionPressed);

        EnhancedInput->BindAction(SwitchCameraAction, ETriggerEvent::Triggered, this, &AHama::SwitchCameraPressed);
        EnhancedInput->BindAction(SwitchCameraAction, ETriggerEvent::Completed, this, &AHama::SwitchCameraReleased);

        EnhancedInput->BindAction(CrouchAction, ETriggerEvent::Triggered, this, &AHama::CrouchActionPressed);
        EnhancedInput->BindAction(CrouchAction, ETriggerEvent::Completed, this, &AHama::CrouchActionReleased);
        EnhancedInput->BindAction(CrouchAction, ETriggerEvent::Canceled, this, &AHama::CrouchActionReleased);

        EnhancedInput->BindAction(AimAction, ETriggerEvent::Started, this, &AHama::AimActionPressed);
        EnhancedInput->BindAction(AimAction, ETriggerEvent::Completed, this, &AHama::AimActionReleased);
        EnhancedInput->BindAction(AimAction, ETriggerEvent::Canceled, this, &AHama::AimActionReleased);

        EnhancedInput->BindAction(FireAction, ETriggerEvent::Started, this, &AHama::FireActionPressed);
        EnhancedInput->BindAction(FireAction, ETriggerEvent::Completed, this, &AHama::FireActionReleased);
        EnhancedInput->BindAction(FireAction, ETriggerEvent::Canceled, this, &AHama::FireActionReleased);

        EnhancedInput->BindAction(ReloadAction, ETriggerEvent::Started, this, &AHama::ReloadActionPressed);
        EnhancedInput->BindAction(AbilityAction, ETriggerEvent::Started, this, &AHama::AbilityActionPressed);
        EnhancedInput->BindAction(SwapWeaponAction, ETriggerEvent::Started, this, &AHama::Input_SwapWeapon);

        EnhancedInput->BindAction(InteractAction, ETriggerEvent::Started, this, &AHama::InteractActionPressed);
        EnhancedInput->BindAction(InteractAction, ETriggerEvent::Completed, this, &AHama::InteractActionReleased);
        EnhancedInput->BindAction(InteractAction, ETriggerEvent::Canceled, this, &AHama::InteractActionReleased);

        EnhancedInput->BindAction(GamepadXAction, ETriggerEvent::Triggered, this, &AHama::GamepadXActionPressed);
        EnhancedInput->BindAction(GamepadXAction, ETriggerEvent::Completed, this, &AHama::GamepadXActionReleased);
        EnhancedInput->BindAction(GamepadXAction, ETriggerEvent::Canceled, this, &AHama::GamepadXActionReleased);

        EnhancedInput->BindAction(MeleeAction, ETriggerEvent::Started, this, &AHama::MeleeActionPressed);

        EnhancedInput->BindAction(IA_ThrowGrenade, ETriggerEvent::Started, this, &AHama::Input_ThrowGrenadePressed);
        EnhancedInput->BindAction(IA_ThrowGrenade, ETriggerEvent::Completed, this, &AHama::Input_ThrowGrenadeReleased);
        EnhancedInput->BindAction(IA_ThrowGrenade, ETriggerEvent::Canceled, this, &AHama::Input_ThrowGrenadeReleased);

        EnhancedInput->BindAction(IA_ThrowMonkey, ETriggerEvent::Started, this, &AHama::Input_ThrowMonkeyPressed);
        EnhancedInput->BindAction(IA_ThrowMonkey, ETriggerEvent::Completed, this, &AHama::Input_ThrowMonkeyReleased);
        EnhancedInput->BindAction(IA_ThrowMonkey, ETriggerEvent::Canceled, this, &AHama::Input_ThrowMonkeyReleased);
        
        EnhancedInput->BindAction(IA_UseGobbleGum, ETriggerEvent::Started, this, &AHama::HandleUseGobbleGum);
    }

    CacheGamepadAimKeys();
}

// -----------------------------------------------------------------------------
// Input Callback Functions
// -----------------------------------------------------------------------------
void AHama::FireActionPressed()
{
    bIsFireButtonHold = true;
    // ڕاستەوخۆ تۆماری دەکەین تا لە کاتی returnی زوودا (Melee/Perk/Revive) بەهاکە کۆن نەمێنێتەوە
    bFireActionUsedLeft = (IsValid(OwnerController) && OwnerController->IsInputKeyDown(EKeys::LeftMouseButton));

    if (!IsValid(HamaComponent)) return;
    if (bIsDead) return;
    if (IsValid(ThrowableComponent) && ThrowableComponent->IsThrowingInProcess()) return;
    if (IsValid(GobbleGumComponent) && GobbleGumComponent->IsEatingGum()) return;
    if (IsDrinkingPerk()) return;
    if (bIsCurrentlyReviving || IsRevivingSomeone()) return;

    if (IsBrawlerModeActive())
    {
        MeleeActionPressed();
        return;
    }

    if (IsMeleeing()) return;
    if (!IsValid(CurrentWeapon))
    {
        MeleeActionPressed();
        return;
    }

    if (CurrentWeapon->IsAkimbo())
    {
        if (bFireActionUsedLeft) CurrentWeapon->StartLeftFire(); // Mouse Left -> دەستی چەپ
        else                     CurrentWeapon->StartFire();     // Controller RT -> دەستی ڕاست
        return;
    }

    CurrentWeapon->StartFire();
}

void AHama::FireActionReleased()
{
    bIsFireButtonHold = false;
    const bool bWasLeft = bFireActionUsedLeft;
    bFireActionUsedLeft = false;

    if (!IsValid(CurrentWeapon))
    {
        return;
    }

    if (CurrentWeapon->IsAkimbo())
    {
        if (bWasLeft) CurrentWeapon->StopLeftFire();  // Mouse Left -> دەستی چەپ
        else          CurrentWeapon->StopFire();      // Controller RT -> دەستی ڕاست
        return;
    }

    CurrentWeapon->StopFire();
}

void AHama::AimActionPressed()
{
    bIsAimButtonHold = true;
    bAimActionUsedRight = (IsValid(OwnerController) && OwnerController->IsInputKeyDown(EKeys::RightMouseButton));

    if (bIsDead) return;
    if (IsDrinkingPerk()) return;
    if (IsMeleeing()) return;
    if (CurrentReviveTarget.Get()) return;
    if (bIsCurrentlyReviving || IsRevivingSomeone()) return;
    if (IsValid(ThrowableComponent) && ThrowableComponent->IsThrowingInProcess()) return;
    if (IsValid(GobbleGumComponent) && GobbleGumComponent->IsEatingGum()) return;

    if (IsBrawlerModeActive())
    {
        MeleeActionPressed();
        return;
    }

    if (!IsValid(CurrentWeapon))
    {
        if (!IsDowned()) MeleeActionPressed();
        return;
    }

    if (CurrentWeapon->IsAkimbo())
    {
        if (bAimActionUsedRight) CurrentWeapon->StartFire();     // Mouse Right -> دەستی ڕاست
        else                     CurrentWeapon->StartLeftFire(); // Controller LT -> دەستی چەپ
        return;
    }

    if (!IsValid(HamaComponent)) return;
    if (HamaComponent->IsDowned() || IsDiving() || IsSliding()) return;

    if (HamaComponent->IsSprinting())
    {
        HamaComponent->StopSprinting();
    }

    HamaComponent->SetAiming(true);
    OnAim(true);

    if (IsValid(OwnerController) && !CachedGamepadAimKeys.IsEmpty())
    {
        for (const FKey& Key : CachedGamepadAimKeys)
        {
            if (OwnerController->IsInputKeyDown(Key))
            {
                AimPressedSitck();
                break;
            }
        }
    }
}

void AHama::AimActionReleased()
{
    bIsAimButtonHold = false;

    if (IsValid(CurrentWeapon) && CurrentWeapon->IsAkimbo())
    {
        if (bAimActionUsedRight) CurrentWeapon->StopFire();
        else                     CurrentWeapon->StopLeftFire();
        bAimActionUsedRight = false;

        // ئەگەر لە کاتی ADS بە چەکی ئاسایی، چەک گۆڕابوو بۆ Akimbo، ADS پاک دەکاتەوە
        if (IsValid(HamaComponent) && HamaComponent->IsAiming())
        {
            StopSnap();
            HamaComponent->SetAiming(false);
            OnAim(false);
            SetActorTickEnabled(false);
        }
        return;
    }

    bAimActionUsedRight = false;
    StopSnap();

    if (IsValid(HamaComponent))
    {
        HamaComponent->SetAiming(false);
    }

    OnAim(false);
    SetActorTickEnabled(false);
}

void AHama::CacheGamepadAimKeys()
{
    CachedGamepadAimKeys.Reset();

    APlayerController* PC = Cast<APlayerController>(GetController());
    if (!PC || !PC->IsLocalController() || !AimAction) return;

    if (UEnhancedInputLocalPlayerSubsystem* Subsystem = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(PC->GetLocalPlayer()))
    {
        Subsystem->ControlMappingsRebuiltDelegate.AddUniqueDynamic(this, &AHama::CacheGamepadAimKeys);

        const TArray<FKey> BoundKeys = Subsystem->QueryKeysMappedToAction(AimAction);
        for (const FKey& Key : BoundKeys)
        {
            if (Key.IsGamepadKey())
            {
                CachedGamepadAimKeys.AddUnique(Key);
            }
        }
    }
}

void AHama::AimPressedSitck()
{
    if (!OwnerController || !CurrentWeapon) return;

    UWorld* World = GetWorld();
    if (!World) return;

    UZombieDirectorSubsystem* Director = World->GetSubsystem<UZombieDirectorSubsystem>();
    if (!Director) return;

    const TArray<TWeakObjectPtr<AZombie>>& ActiveZombies = Director->GetActiveZombies();
    if (ActiveZombies.IsEmpty()) return;

    FVector StartLocation;
    FRotator StartRotation;
    OwnerController->GetPlayerViewPoint(StartLocation, StartRotation);
    const FVector CameraForward = StartRotation.Vector();

    const float WeaponRange = CurrentWeapon->GetWeaponMaxRange();
    const float WeaponRangeSq = WeaponRange * WeaponRange;
    const float MinDotSq = AimAssistMinDot * AimAssistMinDot;

    static const FName SpineSocket(TEXT("spine_04"));

    struct FAimCandidate
    {
        AZombie* Zombie;
        FVector TargetLocation;
        float DotSq;
    };
    TArray<FAimCandidate, TInlineAllocator<8>> Candidates;

    for (const TWeakObjectPtr<AZombie>& Entry : ActiveZombies)
    {
        AZombie* PotentialTarget = Entry.Get();
        if (!IsValid(PotentialTarget) || PotentialTarget->IsDead()) continue;

        const FVector ActorLoc = PotentialTarget->GetActorLocation();
        const FVector ToActor = ActorLoc - StartLocation;
        const float ActorDistSq = ToActor.SizeSquared();
        if (ActorDistSq > WeaponRangeSq || ActorDistSq < KINDA_SMALL_NUMBER) continue;

        const float RawActorDot = FVector::DotProduct(CameraForward, ToActor);
        if (RawActorDot <= 0.0f) continue;

        const float ActorDotSq = (RawActorDot * RawActorDot) / ActorDistSq;
        if (ActorDotSq <= MinDotSq) continue;

        USkeletalMeshComponent* PotMesh = PotentialTarget->GetMesh();
        if (!PotMesh) continue;

        const FVector TargetLocation = PotMesh->DoesSocketExist(SpineSocket)
            ? PotMesh->GetSocketLocation(SpineSocket)
            : ActorLoc;

        const FVector ToTarget = TargetLocation - StartLocation;
        const float DistToTargetSq = ToTarget.SizeSquared();
        if (DistToTargetSq < KINDA_SMALL_NUMBER) continue;

        const float RawTargetDot = FVector::DotProduct(CameraForward, ToTarget);
        const float CurrentDotSq = (RawTargetDot > 0.0f) ? ((RawTargetDot * RawTargetDot) / DistToTargetSq) : ActorDotSq;

        Candidates.Add({ PotentialTarget, TargetLocation, CurrentDotSq });
    }

    if (Candidates.IsEmpty()) return;

    if (Candidates.Num() > 1)
    {
        Candidates.Sort([](const FAimCandidate& A, const FAimCandidate& B)
            {
                return A.DotSq > B.DotSq;
            });
    }

    FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(AimAssistTrace), false, this);
    QueryParams.AddIgnoredActor(CurrentWeapon);
    for (const FAimCandidate& C : Candidates)
    {
        QueryParams.AddIgnoredActor(C.Zombie);
    }

    FHitResult LineHit;
    for (const FAimCandidate& Candidate : Candidates)
    {
        if (!World->LineTraceSingleByChannel(LineHit, StartLocation, Candidate.TargetLocation, ECC_Visibility, QueryParams))
        {
            SnapTarget = Candidate.Zombie;
            SnapZOffset = Candidate.TargetLocation.Z - Candidate.Zombie->GetActorLocation().Z;
            SnapElapsed = 0.0f;
            SetActorTickEnabled(true);
            break;
        }
    }
}

bool AHama::CanReloadWeapon() const
{
    if (bIsDeathMachineActive || bIsDead || IsDrinkingPerk() || IsMeleeing()
        || IsDiving() || IsBrawlerModeActive()
        || bIsCurrentlyReviving || IsRevivingSomeone())
    {
        return false;
    }

    if (IsValid(ThrowableComponent) && ThrowableComponent->IsThrowingInProcess())
    {
        return false;
    }

    if (IsValid(GobbleGumComponent) && GobbleGumComponent->IsEatingGum())
    {
        return false;
    }

    return true;
}

void AHama::ReloadActionPressed()
{
    if (!IsValid(CurrentWeapon) || !CurrentWeapon->ShouldReload() || CurrentWeapon->IsReloading())
    {
        return;
    }

    if (!CanReloadWeapon())
    {
        return;
    }

    if (IsValid(HamaComponent) && HamaComponent->IsSprinting())
    {
        HamaComponent->StopSprinting();
    }

    CurrentWeapon->Reload();
}

void AHama::Move(const FInputActionValue& Value)
{
    if (!OwnerController) return;
    FVector2D MovementVector = Value.Get<FVector2D>();
    FRotator ControllRotation = OwnerController->GetControlRotation();
    FRotator YawRotation(0.f, ControllRotation.Yaw, 0.f);

    FVector MoveForward = FRotationMatrix(YawRotation).GetUnitAxis(EAxis::X);
    FVector MoveRight = FRotationMatrix(YawRotation).GetUnitAxis(EAxis::Y);

    AddMovementInput(MoveForward, MovementVector.Y);
    AddMovementInput(MoveRight, MovementVector.X);
}

void AHama::Look(const FInputActionValue& Value)
{
    if (!OwnerController) return;

    const FVector2D LookVector = Value.Get<FVector2D>();
    const bool bIsActuallyAiming = IsAiming();
    const float ApplySensitivity = bIsActuallyAiming ? AimingSensitivity : NormalSensitivity;

    AddControllerYawInput(LookVector.X * ApplySensitivity);
    AddControllerPitchInput(LookVector.Y * ApplySensitivity);
}

void AHama::JumpActionPressed()
{
    bIsJumpButtonHold = true;

    if (HamaComponent)
    {
        if (HamaComponent->IsDowned()) return;
        if (HamaComponent->IsDiving()) return;
        if (HamaComponent->IsSlide())
        {
            bCanJumpSlide = true;
            StopSlideRoutine();
        }
        if (HamaComponent->IsSprinting()) HamaComponent->StopSprinting();
    }

    if (GetCharacterMovement()->IsCrouching()) UnCrouch();
    Jump();
}

void AHama::JumpActionReleased()
{
    bIsJumpButtonHold = false;
    StopJumping();
}

void AHama::CrouchActionPressed(const FInputActionInstance& Instance)
{
    bIsCrouchButtonHold = true;

    if (GetCharacterMovement()->IsFalling()) return;

    if (!HamaComponent || HamaComponent->IsSlide() || HamaComponent->IsDowned() || HamaComponent->IsDiving())
    {
        return;
    }

    if (IsSprinting())
    {
        if (!bHasPerformedDive && Instance.GetElapsedTime() >= 0.25f)
        {
            bHasPerformedDive = true;
            StartDiving();
        }
    }
}

void AHama::CrouchActionReleased(const FInputActionInstance& Instance)
{
    bIsCrouchButtonHold = false;

    if (bHasPerformedDive)
    {
        bHasPerformedDive = false;
        return;
    }

    if (GetCharacterMovement()->IsFalling()) return;

    if (!HamaComponent || HamaComponent->IsSlide() || HamaComponent->IsDowned() || HamaComponent->IsDiving())
    {
        return;
    }

    if (Instance.GetElapsedTime() < 0.25f)
    {
        if (IsSprinting())
        {
            StartSlideRoutine();
        }
        else
        {
            if (HamaMovementComponent)
            {
                if (HamaMovementComponent->IsCrouching())
                {
                    UnCrouch();
                }
                else
                {
                    Crouch();
                }
            }
        }
    }
}

void AHama::OnStartCrouch(float HalfHeightAdjust, float ScaledHalfHeightAdjust)
{
    Super::OnStartCrouch(HalfHeightAdjust, ScaledHalfHeightAdjust);

    if (!HasAuthority() || bIsDead || IsDowned()) return;
    if (HamaComponent && (HamaComponent->IsSlide() || HamaComponent->IsDiving())) return;

    TArray<AActor*> OverlappingPerks;
    GetOverlappingActors(OverlappingPerks, ABasePerk::StaticClass());
    for (AActor* Actor : OverlappingPerks)
    {
        if (ABasePerk* Perk = Cast<ABasePerk>(Actor))
        {
            if (Perk->TryClaimLooseChange(this))
            {
                break;
            }
        }
    }
}

void AHama::StartSlideRoutine()
{
    if (!HamaComponent) return;
    if (IsSprinting())  HamaComponent->StopSprinting();
    PlayAnimMontage(SlideMontage);
    OnAim(false);
    HamaComponent->StartSlide();

    if (GetMesh() && GetMesh()->GetAnimInstance() && SlideMontage)
    {
        FOnMontageEnded MontageEndedDelegate;
        MontageEndedDelegate.BindUObject(this, &AHama::OnMontageEnded);
        GetMesh()->GetAnimInstance()->Montage_SetEndDelegate(MontageEndedDelegate, SlideMontage);
    }
}

void AHama::StopSlideRoutine()
{
    if (!HamaComponent) return;
    HamaComponent->StopSlide();

    if (SlideMontage)
    {
        StopAnimMontage(SlideMontage);
    }
}

void AHama::StartDiving()
{
    if (!HamaComponent) return;
    if (!HamaComponent->CanDive()) return;
    if (IsSprinting())  HamaComponent->StopSprinting();
    OnAim(false);
    HamaComponent->StartDive();

    PlayAnimMontage(DiveMontage);
    if (GetMesh() && GetMesh()->GetAnimInstance() && DiveMontage)
    {
        FOnMontageEnded MontageEndedDelegate;
        MontageEndedDelegate.BindUObject(this, &AHama::OnDiveMontageEnded);
        GetMesh()->GetAnimInstance()->Montage_SetEndDelegate(MontageEndedDelegate, DiveMontage);
    }
}

void AHama::StopDiving()
{
    if (!HamaComponent) return;
    HamaComponent->StopDive();

    if (DiveMontage)
    {
        StopAnimMontage(DiveMontage);
    }
}

void AHama::OnMontageEnded(UAnimMontage* Montage, bool bInterrupted)
{
    if (Montage == SlideMontage && HamaComponent)
    {
        HamaComponent->StopSlide();
        ResetValuesAfterSprint();
    }
}

void AHama::OnDiveMontageEnded(UAnimMontage* Montage, bool bInterrupted)
{
    if (Montage == DiveMontage && HamaComponent)
    {
        HamaComponent->StopDive();
        ResetValuesAfterSprint();
    }
}

bool AHama::ShouldShowFirstPersonView() const
{
    if (IsLocallyControlled())
    {
        return bIsInFirstPerson;
    }

    if (UWorld* World = GetWorld())
    {
        for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
        {
            const APlayerController* PC = It->Get();
            if (PC && PC->IsLocalController() && PC->GetViewTarget() == this)
            {
                return bIsInFirstPerson;
            }
        }
    }

    return false;
}

void AHama::UpdateCameraAndMeshVisibility()
{
    const bool bUseFPP = ShouldShowFirstPersonView();

    if (TPCamera && FPCamera)
    {
        FPCamera->SetActive(bUseFPP);
        TPCamera->SetActive(!bUseFPP);
    }
}

void AHama::SwitchCameraPressed(const FInputActionInstance& Instance)
{
    if (Instance.GetElapsedTime() >= 0.5f)
    {
        if (!bIsHoldedTrigger)
        {
            bIsHoldedTrigger = true;
            bIsInFirstPerson = !bIsInFirstPerson;

            if (HasAuthority())
            {
                MARK_PROPERTY_DIRTY_FROM_NAME(AHama, bIsInFirstPerson, this);
            }
            else
            {
                Server_SetFirstPersonState(bIsInFirstPerson);
            }

            UpdateCameraAndMeshVisibility();
        }
    }
}

void AHama::SwitchCameraReleased()
{
    if (!bIsHoldedTrigger)
    {
        bIsInRightShoulderView = !bIsInRightShoulderView;
        if (!bIsInFirstPerson)
        {
            Switchcamera(bIsInRightShoulderView);
        }
    }

    bIsHoldedTrigger = false;
}

void AHama::Server_SetFirstPersonState_Implementation(bool bNewState)
{
    bIsInFirstPerson = bNewState;
    MARK_PROPERTY_DIRTY_FROM_NAME(AHama, bIsInFirstPerson, this);

    UpdateCameraAndMeshVisibility();
}

void AHama::OnRep_IsInFirstPerson()
{
    UpdateCameraAndMeshVisibility();
}

bool AHama::IsMovingForward() const
{
    const FVector InputVector = GetLastMovementInputVector();
    if (InputVector.IsNearlyZero()) return false;

    const FVector Forward2D = GetActorForwardVector().GetSafeNormal2D();
    const FVector Input2D = InputVector.GetSafeNormal2D();

    return FVector::DotProduct(Forward2D, Input2D) > 0.5f;
}

void AHama::SprintActionPressed()
{
    if (!IsMovingForward()) return;
    if (!HamaComponent) return;
    if (ThrowableComponent && ThrowableComponent->IsThrowingInProcess()) return;
    if (GobbleGumComponent && GobbleGumComponent->IsEatingGum()) return;
    if (bIsDead || IsDowned() || IsDrinkingPerk() || IsMeleeing()) return;
    if (IsSliding()) return;
    if (IsDiving()) return;
    if (HamaComponent->GetStamina() <= 20.f) return;
    if (GetCharacterMovement()->IsFalling()) return;
    if (CurrentWeapon) CurrentWeapon->ForceStopFire();
    if (CurrentWeapon && CurrentWeapon->bIsReloading) CurrentWeapon->CancelReload();
    if (GetCharacterMovement() && GetCharacterMovement()->IsCrouching()) UnCrouch();

    if(bIsAimButtonHold)
    {
        HamaComponent->SetAiming(false);
        OnAim(false);
    }

    HamaComponent->StartSprinting();
}

void AHama::StopSprint()
{
    if (!HamaComponent) return;

    HamaComponent->StopSprinting();
}

void AHama::ResetValuesAfterSprint()
{
    if (!IsLocallyControlled() || bIsDead) return;

    if (IsValid(HamaComponent))
    {
        if (HamaComponent->IsSlide() || HamaComponent->IsDiving() || HamaComponent->IsDowned())
        {
            return;
        }
    }

    if (!IsValid(CurrentWeapon)) return;

    const bool bActionBlocked = IsDrinkingPerk() || IsMeleeing() || IsBrawlerModeActive()
        || bIsCurrentlyReviving || IsRevivingSomeone()
        || (IsValid(ThrowableComponent) && ThrowableComponent->IsThrowingInProcess())
        || (IsValid(GobbleGumComponent) && GobbleGumComponent->IsEatingGum());

    if (bActionBlocked) return;

    if (bIsAimButtonHold && !CurrentWeapon->IsAkimbo() && !bIsDeathMachineActive
        && !CurrentWeapon->IsBoltCycling())
    {
        if (IsValid(HamaComponent))
        {
            HamaComponent->SetAiming(true);
        }
        OnAim(true);
    }

    if (CurrentWeapon->CanReload())
    {
        CurrentWeapon->Reload();
        return;
    }

    if (CurrentWeapon->IsAutomatic())
    {
        ResumeHeldFire();
    }
}

void AHama::AbilityActionPressed()
{
    if (HealthComponent && HealthComponent->IsDowned()) return;
    if (IsDrinkingPerk()) return;
    if (!HamaAbilityComponent || !HamaAbilityComponent->IsPowerFull() || HamaAbilityComponent->IsAbilityActive()) return;

    HamaAbilityComponent->Server_ActivateAbility();
}

void AHama::ApplyRoleVisuals(EHamaAbilityType NewRole)
{
    USkeletalMeshComponent* MeshComp = GetMesh();
    if (!MeshComp) return;

    const FRoleVisualData* VisualData = RoleVisuals.Find(NewRole);
    if (!VisualData) return;

    bool bNeedsAsyncLoad = false;
    TArray<FSoftObjectPath> AssetsToLoad;

    if (!VisualData->RoleMesh.IsNull())
    {
        if (USkeletalMesh* LoadedMesh = VisualData->RoleMesh.Get())
        {
            MeshComp->SetSkeletalMesh(LoadedMesh);
        }
        else
        {
            AssetsToLoad.Add(VisualData->RoleMesh.ToSoftObjectPath());
            bNeedsAsyncLoad = true;
        }
    }

    if (!VisualData->RoleAnimBP.IsNull())
    {
        if (UClass* LoadedAnimClass = VisualData->RoleAnimBP.Get())
        {
            MeshComp->SetAnimInstanceClass(LoadedAnimClass);
        }
        else
        {
            AssetsToLoad.Add(VisualData->RoleAnimBP.ToSoftObjectPath());
            bNeedsAsyncLoad = true;
        }
    }

    if (bNeedsAsyncLoad && !RoleVisualsStreamHandle.IsValid())
    {
        if (UAssetManager* AssetMgr = UAssetManager::GetIfInitialized())
        {
            TWeakObjectPtr<AHama> WeakThis(this);
            RoleVisualsStreamHandle = AssetMgr->GetStreamableManager().RequestAsyncLoad(
                AssetsToLoad,
                FStreamableDelegate::CreateLambda([WeakThis, NewRole]()
                    {
                        if (AHama* StrongThis = WeakThis.Get())
                        {
                            StrongThis->ApplyRoleVisuals(NewRole);
                        }
                    })
            );
        }
    }
}

bool AHama::Server_StartPerkDrink(ABasePerk* TargetPerk)
{
    if (!TargetPerk || bIsDead || !HasAuthority() || IsDowned()) return false;
    if (DrinkingPerkTimer()) return false;

    PendingPerkID = TargetPerk->GetPerkID();

    Multicast_PlayDrinkPerkAnimation(TargetPerk);

    float DrinkDuration = DrinkPerkMontage ? DrinkPerkMontage->GetPlayLength() : 2.0f;
    GetWorldTimerManager().SetTimer(PerkDrinkTimerHandle, this, &AHama::GivePendingPerk, DrinkDuration, false);

    return true;
}

void AHama::GivePendingPerk()
{
    if (!HasAuthority() || IsDowned() || bIsDead)
    {
        PendingPerkID = NAME_None;
        return;
    }

    if (!PendingPerkID.IsNone())
    {
        const FName CompletedPerkID = PendingPerkID;
        PendingPerkID = NAME_None;

        AddPerkByID(CompletedPerkID);

        if (UGobbleGumComponent* GumComp = GetGobbleGumComponent())
        {
            GumComp->TryTriggerHappyHourBonusPerk(CompletedPerkID);
        }
    }
}

void AHama::AddPerkByID(FName PerkID)
{
    if (PerkID.IsNone() || !HasAuthority() || OwnedPerks.Contains(PerkID)) return;

    OwnedPerks.Add(PerkID);
    MARK_PROPERTY_DIRTY_FROM_NAME(AHama, OwnedPerks, this);

    if (IsLocallyControlled())
    {
        SetEagleEyeOutlineEnabled(OwnedPerks.Contains(FName(TEXT("EagleEye"))));
        OnPerksChangedEvent.ExecuteIfBound(OwnedPerks);
    }

    if (PerkID == FName(TEXT("Juggernaut")))
    {
        if (HealthComponent)
        {
            HealthComponent->UpgradeHealth(150.f);
        }
    }
    else if (PerkID == FName(TEXT("StaminaUp")))
    {
        if (HamaComponent)
        {
            HamaComponent->UpgradeMaxStamina(250.f);
        }

        if (!IsLocallyControlled())
        {
            Client_OnStaminUpAcquired(250.f);
        }
    }

    if (UWorld* World = GetWorld())
    {
        if (ALastStandLegacyGameState* GS = World->GetGameState<ALastStandLegacyGameState>())
        {
            if (UTaskComponent* TaskComp = GS->GetTaskComponent())
            {
                TaskComp->NotifyPerkBought();
            }
        }
    }
}

void AHama::OnPlayerDowned()
{
    if (!HasAuthority()) return;

    if (ThrowableComponent)
    {
        ThrowableComponent->HandleOwnerDowned();
    }

    ForceCancelSwapOnServer(true, true);

    if (UWorld* World = GetWorld())
    {
        if (UZombieDirectorSubsystem* Director = World->GetSubsystem<UZombieDirectorSubsystem>())
        {
            Director->SetPlayerTargetable(this, false);
        }
    }

    if (AHamaPlayerState* PS = GetPlayerState<AHamaPlayerState>())
    {
        PS->AddDowns(1);
    }

    if (GobbleGumComponent)
    {
        GobbleGumComponent->Server_CancelEatingGum();
    }

    if (CurrentWeapon)
    {
        CurrentWeapon->ForceStopFire();
        CurrentWeapon->CancelBoltCycle(true);
        if (CurrentWeapon->IsReloading())
        {
            CurrentWeapon->CancelReload();
        }
    }

    GetWorldTimerManager().ClearTimer(PerkDrinkTimerHandle);
    PendingPerkID = NAME_None;

    if (PerkBottleMesh)
    {
        PerkBottleMesh->SetVisibility(false);
        PerkBottleMesh->SetStaticMesh(nullptr);
    }

    // =========================================================================
    // پشکنینی گۆبڵگەمی PerkSaver
    // =========================================================================
    const bool bPreservePerks = (GobbleGumComponent && GobbleGumComponent->ShouldPreservePerksOnDown());

    if (bPreservePerks)
    {
        if (UWorld* World = GetWorld())
        {
            if (const ALastStandLegacyGameState* GS = World->GetGameState<ALastStandLegacyGameState>())
            {
                if (GS->bIsSoloMatch)
                {
                    OwnedPerks.Remove(FName("QuickRevive"));
                }
            }
        }
    }
    else
    {
        if (HamaComponent)
        {
            HamaComponent->ResetStamina();
        }

        if (HealthComponent)
        {
            HealthComponent->SetMaxHealth(100.0f, false);
        }

        OwnedPerks.Empty();
    }

    MARK_PROPERTY_DIRTY_FROM_NAME(AHama, OwnedPerks, this);

    if (IsLocallyControlled())
    {
        SetEagleEyeOutlineEnabled(OwnedPerks.Contains(FName(TEXT("EagleEye"))));
        OnPerksChangedEvent.ExecuteIfBound(OwnedPerks);
    }

    ForceNetUpdate();
}

void AHama::HandleDownedStateClient(bool bDowned)
{
    if (!bDowned || bIsDead) return;

    if (UAnimInstance* AnimInstance = GetMesh() ? GetMesh()->GetAnimInstance() : nullptr)
    {
        AnimInstance->Montage_Stop(0.1f);
    }

    if (IsLocallyControlled())
    {
        if (IsSprinting())
        {
            StopSprint();
        }

        FireActionReleased();

        if (IsValid(CurrentWeapon))
        {
            CurrentWeapon->ForceStopFire();

            if (CurrentWeapon->IsReloading())
            {
                CurrentWeapon->StopReloadLocal();
            }
        }
    }
}

void AHama::OnPlayerRevived()
{
    if (!HasAuthority()) return;

    if (UWorld* World = GetWorld())
    {
        if (UZombieDirectorSubsystem* Director = World->GetSubsystem<UZombieDirectorSubsystem>())
        {
            Director->SetPlayerTargetable(this, true);
        }
    }

    ForceNetUpdate();
}

void AHama::HandleDeath()
{
    if (!HasAuthority() || bDeathCleanupHandled) return;
    bDeathCleanupHandled = true;

    if (!bIsDead)
    {
        bIsDead = true;
        MARK_PROPERTY_DIRTY_FROM_NAME(AHama, bIsDead, this);
    }

    ForceCancelSwapOnServer(true, true);

    if (UWorld* World = GetWorld())
    {
        FTimerManager& TimerManager = World->GetTimerManager();
        TimerManager.ClearTimer(CrossHairTimerHandle);
        TimerManager.ClearTimer(PerkDrinkTimerHandle);
        TimerManager.ClearTimer(InteractTimerHandle);
        TimerManager.ClearTimer(DeathMachineTimerHandle);
        TimerManager.ClearTimer(SwapFailSafeHandle);
        TimerManager.ClearTimer(PendingSwapCompleteTimerHandle);
        TimerManager.ClearTimer(DeferredStopSwapTimerHandle);
    }

    ClearAllReviveTimers();

    PendingPerkID = NAME_None;

    OwnedPerks.Empty();
    MARK_PROPERTY_DIRTY_FROM_NAME(AHama, OwnedPerks, this);

    if (IsLocallyControlled())
    {
        SetEagleEyeOutlineEnabled(false);
        OnPerksChangedEvent.ExecuteIfBound(OwnedPerks);
    }

    if (PerkBottleMesh)
    {
        PerkBottleMesh->SetVisibility(false);
        PerkBottleMesh->SetStaticMesh(nullptr);
    }

    ABaseWeapon* OldCurrentWeapon = CurrentWeapon;
    ABaseWeapon* DeathMachineToDestroy = ActiveDeathMachine;
    ABaseWeapon* ThirdToDestroy = ThirdWeapon;

    const bool bHadDeathMachine = bIsDeathMachineActive
        || bIsEndingDeathMachine
        || IsValid(DeathMachineToDestroy)
        || PreDeathMachineWeapon != nullptr;

    if (bHadDeathMachine)
    {
        ActiveDeathMachine = nullptr;

        bIsDeathMachineActive = false;
        bIsEndingDeathMachine = false;
        MARK_PROPERTY_DIRTY_FROM_NAME(AHama, bIsDeathMachineActive, this);

        PreDeathMachineWeapon = nullptr;
        MARK_PROPERTY_DIRTY_FROM_NAME(AHama, PreDeathMachineWeapon, this);
    }

    if (ThirdWeapon != nullptr)
    {
        ThirdWeapon = nullptr;
        MARK_PROPERTY_DIRTY_FROM_NAME(AHama, ThirdWeapon, this);
    }

    if (CurrentWeapon != nullptr)
    {
        CurrentWeapon = nullptr;
        MARK_PROPERTY_DIRTY_FROM_NAME(AHama, CurrentWeapon, this);
    }

    OnRep_CurrentWeapon(OldCurrentWeapon);

    auto PutWeaponToSleep = [this, DeathMachineToDestroy, ThirdToDestroy](ABaseWeapon* Weapon)
        {
            if (!IsValid(Weapon) || Weapon == DeathMachineToDestroy || Weapon == ThirdToDestroy)
            {
                return;
            }
            Weapon->ForceStopFire();
            Weapon->CancelBoltCycle(true);
            if (Weapon->IsReloading())
            {
                Weapon->CancelReload();
            }
            Weapon->SetActorHiddenInGame(true);
            if (Weapon->LeftWeaponMesh)
            {
                Weapon->LeftWeaponMesh->SetHiddenInGame(true);
            }
            Weapon->SetActorEnableCollision(false);
            Weapon->SetWeaponNetActive(false);
        };

    PutWeaponToSleep(OldCurrentWeapon);
    PutWeaponToSleep(PrimaryWeapon);
    PutWeaponToSleep(SecondaryWeapon);

    if (IsValid(ThirdToDestroy)
        && ThirdToDestroy != PrimaryWeapon
        && ThirdToDestroy != SecondaryWeapon
        && ThirdToDestroy != DownedWeaponInstance)
    {
        ThirdToDestroy->OnAmmoChanged.Unbind();
        ThirdToDestroy->OnWeaponDataInitialized.RemoveAll(this);
        ThirdToDestroy->ForceStopFire();
        ThirdToDestroy->CancelReload();
        ThirdToDestroy->Destroy();
    }

    if (IsValid(DeathMachineToDestroy)
        && DeathMachineToDestroy != ThirdToDestroy
        && DeathMachineToDestroy != PrimaryWeapon
        && DeathMachineToDestroy != SecondaryWeapon
        && DeathMachineToDestroy != DownedWeaponInstance)
    {
        DeathMachineToDestroy->OnAmmoChanged.Unbind();
        DeathMachineToDestroy->OnWeaponDataInitialized.RemoveAll(this);
        DeathMachineToDestroy->ForceStopFire();
        DeathMachineToDestroy->CancelReload();
        DeathMachineToDestroy->Destroy();
    }

    ForceNetUpdate();
}

void AHama::Multicast_PlayDrinkPerkAnimation_Implementation(ABasePerk* TargetPerk)
{
    if (!TargetPerk || !DrinkPerkMontage) return;

    if (CurrentWeapon)
    {
        CurrentWeapon->ForceStopFire();
        if (CurrentWeapon->IsReloading()) CurrentWeapon->CancelReload();
        CurrentWeapon->SetActorHiddenInGame(true);
    }

    if (HamaComponent)
    {
        if (HamaComponent->IsAiming())
        {
            HamaComponent->SetAiming(false);
            OnAim(false);
            SnapTarget = nullptr;
        }

        if (IsSprinting())
        {
            HamaComponent->StopSprinting();
        }
    }

    UStaticMesh* BottleMesh = TargetPerk->GetBottleMesh();

    if (BottleMesh && PerkBottleMesh)
    {
        PerkBottleMesh->SetStaticMesh(BottleMesh);
        PerkBottleMesh->SetVisibility(true);
    }

    UAnimInstance* AnimInstance = GetMesh() ? GetMesh()->GetAnimInstance() : nullptr;
    if (AnimInstance)
    {
        AnimInstance->Montage_Play(DrinkPerkMontage, 1.0f);

        FOnMontageBlendingOutStarted BlendingOutDelegate;
        BlendingOutDelegate.BindUObject(this, &AHama::OnDrinkPerkAnimationCompleteFromMontage);
        AnimInstance->Montage_SetBlendingOutDelegate(BlendingOutDelegate, DrinkPerkMontage);
    }
}

void AHama::OnDrinkPerkAnimationCompleteFromMontage(UAnimMontage* Montage, bool bInterrupted)
{
    if (PerkBottleMesh)
    {
        PerkBottleMesh->SetVisibility(false);
        PerkBottleMesh->SetStaticMesh(nullptr);
    }

    UpdateWeaponVisibility();

    if (bInterrupted)
    {
        if (HasAuthority())
        {
            GetWorldTimerManager().ClearTimer(PerkDrinkTimerHandle);
            PendingPerkID = NAME_None;
        }
        return;
    }

    if (IsLocallyControlled() && !bIsDead && !IsDowned())
    {
        ProcessBufferedInputs();
    }
}

void AHama::OnRep_OwnedPerks()
{
    if (IsLocallyControlled())
    {
        SetEagleEyeOutlineEnabled(OwnedPerks.Contains(FName(TEXT("EagleEye"))));
        OnPerksChangedEvent.ExecuteIfBound(OwnedPerks);
    }
}

float AHama::TakeDamage(float DamageAmount, FDamageEvent const& DamageEvent, AController* EventInstigator, AActor* DamageCauser)
{
    if (!HasAuthority() || bIsDead || IsDowned()) return 0.f;
    if (HealthComponent && HealthComponent->IsInvulnerable()) return 0.f;

    float AppliedDamage = Super::TakeDamage(DamageAmount, DamageEvent, EventInstigator, DamageCauser);
    if (AppliedDamage <= 0.f) return 0.f;

    if (UGobbleGumComponent* GumComp = GetGobbleGumComponent())
    {
        if (GumComp->IsMoneyShieldActive())
        {
            if (AHamaPlayerState* PS = GetPlayerState<AHamaPlayerState>())
            {
                const float PointsPerDamage = 15.0f;
                const int32 MinCostPerHit = 150;
                const int32 MaxCostPerHit = 500;
                const int32 CurrentMoney = PS->GetPoints();

                if (CurrentMoney > 0)
                {
                    const int32 RequiredMoney = FMath::Clamp(
                        FMath::CeilToInt(AppliedDamage * PointsPerDamage),
                        MinCostPerHit,
                        MaxCostPerHit
                    );

                    if (CurrentMoney >= RequiredMoney)
                    {
                        PS->RemovePoints(RequiredMoney);
                        AppliedDamage = 0.f;
                    }
                    else
                    {
                        const float AbsorbedDamage = static_cast<float>(CurrentMoney) / PointsPerDamage;
                        PS->RemovePoints(CurrentMoney);
                        AppliedDamage = FMath::Max(0.f, AppliedDamage - AbsorbedDamage);
                    }
                }
            }
        }
    }

    if (HealthComponent && AppliedDamage > 0.f)
    {
        if (HealthComponent->ApplyDamage(AppliedDamage, DamageCauser))
        {
            if (!bIsDead && !IsDowned())
            {
                OnServerDamageTaken.Broadcast(AppliedDamage, DamageCauser);
            }
        }
    }

    return AppliedDamage;
}

void AHama::Client_ShowDamageIndicator_Implementation(FVector DamageOrigin)
{
    if (!IsLocallyControlled()) return;

    FVector PlayerLocation = GetActorLocation();
    DamageOrigin.Z = PlayerLocation.Z;

    FVector DamageDirection = (DamageOrigin - PlayerLocation).GetSafeNormal();

    FVector Forward = GetActorForwardVector();
    FVector Right = GetActorRightVector();

    float ForwardDot = FVector::DotProduct(Forward, DamageDirection);
    float RightDot = FVector::DotProduct(Right, DamageDirection);
    float AngleRads = FMath::Atan2(RightDot, ForwardDot);
    float AngleDegrees = FMath::RadiansToDegrees(AngleRads);

    OnDamageIndicatorUpdate(AngleDegrees);
}

void AHama::InteractActionPressed()
{
    if (IsDrinkingPerk()) return;

    AActor* InteractActor = FocusedInteractable.Get();
    IInteractInterface* FocusedInterface = Cast<IInteractInterface>(InteractActor);
    if (FocusedInterface && FocusedInterface->CanInteract(this))
    {
        if (InteractActor)
        {
            if (AHama* DownedPlayer = Cast<AHama>(InteractActor))
            {
                if (CurrentWeapon)
                {
                    CurrentWeapon->ForceStopFire();
                    if (CurrentWeapon->IsReloading())
                    {
                        CurrentWeapon->CancelReload();
                    }
                }

                bIsCurrentlyReviving = true;
                Server_BeginRevive(DownedPlayer);
            }
            else
            {
                if (FocusedInterface->Client_PreInteract(this))
                {
                    if (FocusedInterface->ShouldCancelReloadOnInteract())
                    {
                        if (CurrentWeapon && CurrentWeapon->IsReloading())
                        {
                            CurrentWeapon->CancelReload();
                        }
                    }

                    Server_Interact(InteractActor);
                }
            }
        }
    }
}

void AHama::InteractActionReleased()
{
    if (bIsCurrentlyReviving)
    {
        bIsCurrentlyReviving = false;
        Server_CancelRevive();
    }
}

void AHama::GamepadXActionPressed(const FInputActionInstance& Instance)
{
    if (IsDrinkingPerk()) return;
  
    if (!bIsxButtonHolded && Instance.GetElapsedTime() >= 0.2f)
    {
        IInteractInterface* FocusedInterface = Cast<IInteractInterface>(FocusedInteractable.Get());
        if (FocusedInterface && FocusedInterface->CanInteract(this))
        {
            bIsxButtonHolded = true;
            InteractActionPressed();
        }
    }
}

void AHama::GamepadXActionReleased()
{
    if (bIsxButtonHolded)
    {
        bIsxButtonHolded = false;
        InteractActionReleased();
    }
    else
    {
        ReloadActionPressed();
    }
}

void AHama::Server_Interact_Implementation(AActor* InteractTarget)
{
    if (!IsValid(InteractTarget) || !SetCanInteract()) return;

    IInteractInterface* Interface = Cast<IInteractInterface>(InteractTarget);
    if (!Interface || !Interface->CanInteract(this)) return;

    const FVector MyLocation = GetActorLocation();
    const FBox Bounds = InteractTarget->GetComponentsBoundingBox();
    const double DistSq = Bounds.IsValid
        ? Bounds.ComputeSquaredDistanceToPoint(MyLocation)
        : FVector::DistSquared(MyLocation, InteractTarget->GetActorLocation());

    if (DistSq > FMath::Square(300.0)) return;

    Interface->Interact(this);
}

// -----------------------------------------------------------------------------
// Melee System Implementation
// -----------------------------------------------------------------------------

void AHama::OnMeleeMontageEnded(UAnimMontage* Montage, bool bInterrupted)
{
    if (Montage == MeleeAttackMontage || Montage == BrawlerAttackMontage)
    {
        UpdateWeaponVisibility();
        CheckAndAutoReloadWeapon();
    }
}

bool AHama::IsBrawlerModeActive() const
{
    return HamaAbilityComponent && HamaAbilityComponent->IsBrawlerActive();
}

UAnimMontage* AHama::GetActiveMeleeMontage() const
{
    if (IsBrawlerModeActive() && BrawlerAttackMontage)
    {
        return BrawlerAttackMontage;
    }
    return MeleeAttackMontage;
}

void AHama::PlayMeleeMontageByCounter(UAnimMontage* MontageToPlay)
{
    if (!MontageToPlay) return;

    const float Duration = PlayAnimMontage(MontageToPlay);
    if (Duration > 0.0f && MontageToPlay == BrawlerAttackMontage && BrawlerComboSections.Num() > 0)
    {
        if (UAnimInstance* AnimInstance = GetMesh() ? GetMesh()->GetAnimInstance() : nullptr)
        {
            const auto Counter = static_cast<decltype(MeleeCounter)>(
                IsLocallyControlled() ? MeleeCounter : MeleeCounter - 1);
            const int32 SectionIndex = Counter % BrawlerComboSections.Num();
            const FName SectionName = BrawlerComboSections[SectionIndex];
            if (MontageToPlay->IsValidSectionName(SectionName))
            {
                AnimInstance->Montage_JumpToSection(SectionName, MontageToPlay);
            }
        }
    }
}

void AHama::OnBrawlerStateChanged(bool bInBrawlerMode)
{
    UAnimInstance* AnimInstance = GetMesh() ? GetMesh()->GetAnimInstance() : nullptr;

    if (bInBrawlerMode)
    {
        PendingWeaponForSwap = nullptr;
        GetWorldTimerManager().ClearTimer(SwapFailSafeHandle);
        if (AnimInstance && SwapWeaponMontage && AnimInstance->Montage_IsPlaying(SwapWeaponMontage))
        {
            AnimInstance->Montage_Stop(0.1f, SwapWeaponMontage);
        }

        if (bIsAimButtonHold && HamaComponent)
        {
            bIsAimButtonHold = false;
            HamaComponent->SetAiming(false);
            OnAim(false);
        }

        if (IsValid(CurrentWeapon))
        {
            CurrentWeapon->ForceStopFire();
            if (CurrentWeapon->IsReloading()) CurrentWeapon->CancelReload();
            CurrentWeapon->SetActorHiddenInGame(true);
        }

        if (UHamaAnimInstance* HamaAnim = Cast<UHamaAnimInstance>(AnimInstance))
        {
            HamaAnim->SetEquippedWeapon(nullptr);
        }
    }
    else
    {
        if (IsValid(CurrentWeapon))
        {
            const bool bIsThrowing = (ThrowableComponent && ThrowableComponent->IsThrowingInProcess());
            CurrentWeapon->SetActorHiddenInGame(bIsThrowing);
            AttachWeaponToMesh(CurrentWeapon);
        }

        UpdateAnimInstanceWeapon();
        CheckAndAutoReloadWeapon();
    }
}

bool AHama::IsMeleeing() const
{
    UAnimInstance* AnimInstance = GetMesh() ? GetMesh()->GetAnimInstance() : nullptr;
    if (!AnimInstance) return false;

    return (MeleeAttackMontage && AnimInstance->Montage_IsPlaying(MeleeAttackMontage)) ||
        (BrawlerAttackMontage && AnimInstance->Montage_IsPlaying(BrawlerAttackMontage));
}

void AHama::MeleeActionPressed()
{
    if (IsMeleeing() || IsDrinkingPerk() || IsDowned()) return;
    if (bIsCurrentlyReviving || IsRevivingSomeone()) return;
    if (ThrowableComponent && ThrowableComponent->IsThrowingInProcess()) return;
    if (GobbleGumComponent && GobbleGumComponent->IsEatingGum()) return;

    UAnimMontage* TargetMontage = GetActiveMeleeMontage();
    if (!TargetMontage) return;

    if (!IsBrawlerModeActive() && IsSprinting())
    {
        StopSprint();
    }

    if (CurrentWeapon)
    {
        CurrentWeapon->ForceStopFire();
        if (CurrentWeapon->IsReloading()) CurrentWeapon->CancelReload();
    }

    if (bIsAimButtonHold && HamaComponent)
    {
        HamaComponent->SetAiming(false);
        OnAim(false);
    }

    UAnimInstance* AnimInstance = GetMesh() ? GetMesh()->GetAnimInstance() : nullptr;
    if (!AnimInstance) return;

    PlayMeleeMontageByCounter(TargetMontage);

    MeleeCounter++;

    UpdateWeaponVisibility();

    FOnMontageBlendingOutStarted BlendingOutDelegate;
    BlendingOutDelegate.BindUObject(this, &AHama::OnMeleeMontageBlendingOut);
    AnimInstance->Montage_SetBlendingOutDelegate(BlendingOutDelegate, TargetMontage);

    FOnMontageEnded MontageEndedDelegate;
    MontageEndedDelegate.BindUObject(this, &AHama::OnMeleeMontageEnded);
    AnimInstance->Montage_SetEndDelegate(MontageEndedDelegate, TargetMontage);

    Server_ExecuteMelee();
}

void AHama::OnMeleeMontageBlendingOut(UAnimMontage* Montage, bool bInterrupted)
{
    if (Montage == MeleeAttackMontage || Montage == BrawlerAttackMontage)
    {
        UpdateWeaponVisibility();
        CheckAndAutoReloadWeapon();

        if (!bInterrupted && bIsAimButtonHold && CurrentWeapon && !CurrentWeapon->IsAkimbo() && !IsBrawlerModeActive() && HamaComponent)
        {
            HamaComponent->SetAiming(true);
            OnAim(true);
        }
    }
}

void AHama::Server_ExecuteMelee_Implementation()
{
    if (IsDrinkingPerk() || IsDowned() || IsRevivingSomeone()) return;
    if (ThrowableComponent && ThrowableComponent->IsThrowingInProcess()) return;

    const bool bIsBrawler = IsBrawlerModeActive();
    const float ActiveCooldown = bIsBrawler ? HamaAbilityComponent->GetBrawlerCooldown() : MeleeCooldown;

    const float CurrentTime = GetWorld()->GetTimeSeconds();
    if (CurrentTime - LastServerMeleeTime < (ActiveCooldown * 0.8f))
    {
        return;
    }

    LastServerMeleeTime = CurrentTime;
    bServerMeleeHitWindowOpen = true;

    if (!bIsBrawler && IsSprinting()) StopSprint();
    if (CurrentWeapon)
    {
        CurrentWeapon->ForceStopFire();
        if (CurrentWeapon->IsReloading()) CurrentWeapon->CancelReload();
    }

    UpdateWeaponVisibility();

    // پێش لێدانی montage زیاد دەکرێت تا سێرڤەر و proxy هەمان section ببینن
    if (!IsLocallyControlled()) { MeleeCounter++; }
    MARK_PROPERTY_DIRTY_FROM_NAME(AHama, MeleeCounter, this);

    UAnimMontage* TargetMontage = GetActiveMeleeMontage();
    if (GetNetMode() != NM_DedicatedServer && !IsLocallyControlled() && TargetMontage)
    {
        PlayMeleeMontageByCounter(TargetMontage);

        if (UAnimInstance* AnimInstance = GetMesh() ? GetMesh()->GetAnimInstance() : nullptr)
        {
            FOnMontageEnded MontageEndedDelegate;
            MontageEndedDelegate.BindUObject(this, &AHama::OnMeleeMontageEnded);
            AnimInstance->Montage_SetEndDelegate(MontageEndedDelegate, TargetMontage);
        }
    }
}

void AHama::OnRep_MeleeCounter()
{
    if (!IsLocallyControlled())
    {
        UAnimMontage* TargetMontage = GetActiveMeleeMontage();
        if (TargetMontage)
        {
            PlayMeleeMontageByCounter(TargetMontage);

            UpdateWeaponVisibility();

            if (UAnimInstance* AnimInstance = GetMesh() ? GetMesh()->GetAnimInstance() : nullptr)
            {
                FOnMontageEnded MontageEndedDelegate;
                MontageEndedDelegate.BindUObject(this, &AHama::OnMeleeMontageEnded);
                AnimInstance->Montage_SetEndDelegate(MontageEndedDelegate, TargetMontage);
            }
        }
    }
}

void AHama::PerformMeleeHitDetection()
{
    if (!IsLocallyControlled()) return;

    const bool bIsBrawler = IsBrawlerModeActive();
    const float ActiveRange = bIsBrawler ? HamaAbilityComponent->GetBrawlerRange() : MeleeRange;
    const float ActiveRadius = bIsBrawler ? HamaAbilityComponent->GetBrawlerRadius() : MeleeRadius;

    // لەجیاتی 50.f، شوێنی ڕاستەقینەی چاو و کامێرای یاریزان وەردەگرین
    FVector EyeLocation;
    FRotator EyeRotation;
    GetActorEyesViewPoint(EyeLocation, EyeRotation);

    const FVector ForwardVector = EyeRotation.Vector();
    const FVector TraceEnd = EyeLocation + (ForwardVector * ActiveRange);

    FCollisionQueryParams Params(SCENE_QUERY_STAT(MeleeTrace), false);
    Params.AddIgnoredActor(this);
    if (CurrentWeapon) Params.AddIgnoredActor(CurrentWeapon);

    FHitResult HitResult;
    const FCollisionShape SphereShape = FCollisionShape::MakeSphere(ActiveRadius);

    const bool bHit = GetWorld()->SweepSingleByChannel(
        HitResult,
        EyeLocation,
        TraceEnd,
        FQuat::Identity,
        ECC_Melee,
        SphereShape,
        Params
    );

#if ENABLE_DRAW_DEBUG
    FColor DebugColor = bHit ? FColor::Green : FColor::Red;
    const FVector TargetEndLoc = bHit ? HitResult.ImpactPoint : TraceEnd;
    DrawDebugSphere(GetWorld(), EyeLocation, ActiveRadius, 12, DebugColor, false, 1.5f, 0, 1.0f);
    DrawDebugSphere(GetWorld(), TargetEndLoc, ActiveRadius, 12, DebugColor, false, 1.5f, 0, 1.0f);
    DrawDebugLine(GetWorld(), EyeLocation, TargetEndLoc, DebugColor, false, 1.5f, 0, 1.5f);
#endif

    if (bHit && IsValid(HitResult.GetActor()))
    {
        IDamageableInterface* DamageableActor = Cast<IDamageableInterface>(HitResult.GetActor());
        if (DamageableActor && DamageableActor->CanReceiveWeaponDamage())
        {
            if (HasAuthority())
            {
                ApplyMeleeDamageInternal(HitResult.GetActor(), HitResult.ImpactPoint);
            }
            else
            {
                Server_ValidateMeleeHit(HitResult.GetActor(), HitResult.ImpactPoint);
            }
        }
    }
}

void AHama::Server_ValidateMeleeHit_Implementation(AActor* HitActor, FVector_NetQuantize HitLocation)
{
    if (!bServerMeleeHitWindowOpen || !IsValid(HitActor))
    {
        return;
    }

    const bool bIsBrawler = IsBrawlerModeActive();
    const float ActiveCooldown = bIsBrawler ? HamaAbilityComponent->GetBrawlerCooldown() : MeleeCooldown;
    const float ActiveRange = bIsBrawler ? HamaAbilityComponent->GetBrawlerRange() : MeleeRange;
    const float ActiveRadius = bIsBrawler ? HamaAbilityComponent->GetBrawlerRadius() : MeleeRadius;

    const float CurrentTime = GetWorld()->GetTimeSeconds();
    if ((CurrentTime - LastServerMeleeTime) > (ActiveCooldown + 0.8f))
    {
        bServerMeleeHitWindowOpen = false;
        return;
    }

    IDamageableInterface* Damageable = Cast<IDamageableInterface>(HitActor);
    if (!Damageable || !Damageable->CanReceiveWeaponDamage())
    {
        return;
    }

    const FVector PlayerLoc = GetActorLocation();
    const float MaxAllowedDistanceSq = FMath::Square(ActiveRange + ActiveRadius + 100.f);
    const float ActualDistSq = FVector::DistSquared(PlayerLoc, HitLocation);

    if (ActualDistSq > MaxAllowedDistanceSq)
    {
        return;
    }

    FHitResult WallHit;
    FCollisionQueryParams TraceParams(SCENE_QUERY_STAT(MeleeLoS), false, this);
    TraceParams.AddIgnoredActor(HitActor);
    if (CurrentWeapon) TraceParams.AddIgnoredActor(CurrentWeapon);

    const FVector EyeLocation = PlayerLoc + FVector(0.f, 0.f, 50.f);

    const bool bBlockedByWall = GetWorld()->LineTraceSingleByChannel(
        WallHit,
        EyeLocation,
        HitLocation,
        ECC_WorldStatic,
        TraceParams
    );

    if (bBlockedByWall)
    {
        return;
    }

    bServerMeleeHitWindowOpen = false;

    ApplyMeleeDamageInternal(HitActor, HitLocation);
}

void AHama::ApplyMeleeDamageInternal(AActor* HitActor, const FVector& HitLocation)
{
    if (!HasAuthority() || !IsValid(HitActor)) return;

    const bool bIsBrawler = IsBrawlerModeActive();
    float FinalDamage = (bIsBrawler && HamaAbilityComponent)
        ? HamaAbilityComponent->GetBrawlerDamage()
        : MeleeDamage;

    UGobbleGumComponent* GumComp = GetGobbleGumComponent();
    if (!bIsBrawler && GumComp && GumComp->IsMeleeInstaKillActive() && HitActor->IsA<APawn>())
    {
        FinalDamage = 1000000.0f;
    }

    FPointDamageEvent PointDamageEvent;
    PointDamageEvent.Damage = FinalDamage;

    const FVector HitDir = (HitLocation - GetActorLocation()).GetSafeNormal();
    PointDamageEvent.HitInfo = FHitResult(HitActor, nullptr, HitLocation, HitDir);
    PointDamageEvent.ShotDirection = HitDir;
    PointDamageEvent.DamageTypeClass = UMeleeDamageType::StaticClass();

    HitActor->TakeDamage(FinalDamage, PointDamageEvent, GetController(), this);
}

bool AHama::CanPerformReviveState() const
{
    if (bIsDead || IsDowned() || bIsDeathMachineActive || bIsEndingDeathMachine || GetDeathMachine()
        || IsDrinkingPerk() || IsMeleeing() || IsBrawlerModeActive()
        || IsDiving() || IsSwappingWeapon())
    {
        return false;
    }

    if (IsValid(ThrowableComponent) && ThrowableComponent->IsThrowingInProcess())
    {
        return false;
    }

    if (IsValid(GobbleGumComponent) && GobbleGumComponent->IsEatingGum())
    {
        return false;
    }

    return true;
}

bool AHama::CanInteract(AHama* InteractingPlayer)
{
    if (!IsValid(InteractingPlayer) || InteractingPlayer == this)
    {
        return false;
    }

    if (!InteractingPlayer->CanPerformReviveState())
    {
        return false;
    }

    if (!IsDowned() || bIsDead)
    {
        return false;
    }

    if (IsValid(HealthComponent) && HealthComponent->IsBeingRevived())
    {
        return false;
    }

    return true;
}

bool AHama::Client_PreInteract(AHama* Player)
{
    return CanInteract(Player) && !Player->IsRevivingSomeone();
}

void AHama::Interact(AHama* InteractingPlayer)
{
}

FText AHama::GetInteractMessage(AHama* InteractingPlayer)
{
    if (!IsValid(InteractingPlayer))
    {
        return FText::GetEmpty();
    }

    AController* CurrentCtrl = InteractingPlayer->GetController();
    if (!CurrentCtrl)
    {
        return FText::GetEmpty();
    }

    if (CachedInteractingPC.Get() != CurrentCtrl)
    {
        CachedInteractingPC = Cast<AHamaPlayerController>(CurrentCtrl);
    }

    AHamaPlayerController* PC = CachedInteractingPC.Get();
    if (!PC)
    {
        return FText::GetEmpty();
    }

    const uint8 CurrentBrand = static_cast<uint8>(PC->CurrentInputBrand);

    // !CachedReviveMessage.IsEmpty() باگی 0 == 0 لە یەکەم بانگکردندا دەبڕێت
    if (CachedReviveInputBrand == CurrentBrand && !CachedReviveMessage.IsEmpty())
    {
        return CachedReviveMessage;
    }

    CachedReviveInputBrand = CurrentBrand;

    FFormatNamedArguments Args;
    Args.Add(TEXT("Key"), PC->GetInteractKeyText());

    CachedReviveMessage = FText::Format(LOCTEXT("ReviveTeammate", "Hold [{Key}] To Revive"), Args);
    return CachedReviveMessage;
}

void AHama::Server_BeginRevive_Implementation(AHama* DownedPlayer)
{
    UWorld* World = GetWorld();
    if (!World || !IsValid(DownedPlayer) || DownedPlayer == this || !IsValid(DownedPlayer->HealthComponent))
    {
        return;
    }

    // زیادکراو: بلۆککردنی دووەم Revive + Death Machine / Perk / Melee / Brawler / Dive / Swap / Throwable / Gum
    if (IsRevivingSomeone() || !CanPerformReviveState())
    {
        return;
    }

    if (DownedPlayer->bIsDead || !DownedPlayer->HealthComponent->IsDowned() || DownedPlayer->HealthComponent->IsBeingRevived())
    {
        return;
    }

    const float EffectiveInteractDist = FMath::Max(SetIntractDistance, 200.0f);
    const float MaxAllowedDistSq = FMath::Square(EffectiveInteractDist + 100.0f);
    if (FVector::DistSquared(GetActorLocation(), DownedPlayer->GetActorLocation()) > MaxAllowedDistSq)
    {
        return;
    }

    FHitResult Hit;
    FCollisionQueryParams QueryParams;
    QueryParams.AddIgnoredActor(this);
    QueryParams.AddIgnoredActor(DownedPlayer);

    if (IsValid(CurrentWeapon)) QueryParams.AddIgnoredActor(CurrentWeapon);
    if (IsValid(DownedPlayer->CurrentWeapon)) QueryParams.AddIgnoredActor(DownedPlayer->CurrentWeapon);

    const FVector TargetTraceLocation = DownedPlayer->GetActorLocation() + FVector(0.0f, 0.0f, 30.0f);
    if (World->LineTraceSingleByChannel(Hit, GetPawnViewLocation(), TargetTraceLocation, ECC_Visibility, QueryParams))
    {
        if (Hit.GetActor() && !Hit.GetActor()->IsA<APawn>())
        {
            return;
        }
    }

    ClearAllReviveTimers();

    // زیادکراو: پاککردنەوەی کردارە چالاکەکان پێش دەستپێکردنی Revive
    if (IsSprinting())
    {
        StopSprint();
    }

    if (IsValid(CurrentWeapon))
    {
        CurrentWeapon->ForceStopFire();
        CurrentWeapon->CancelBoltCycle(true);
        if (CurrentWeapon->IsReloading())
        {
            CurrentWeapon->CancelReload();
        }
    }

    // بۆ Host یان کڵایەنت پاککردنەوەی کامێرا/Snap لەناو OnRep_ReviveData() دەکرێت تا دووجار بانگ نەبن
    if (!IsLocallyControlled() && IsValid(HamaComponent) && HamaComponent->IsAiming())
    {
        HamaComponent->SetAiming(false);
    }

    float FullReviveTime = (DefaultReviveTime > 0.0f) ? DefaultReviveTime : 4.0f;

    if (HasQuickRevive())
    {
        FullReviveTime *= 0.5f;
    }

    if (IsValid(HamaAbilityComponent) && HamaAbilityComponent->GetAssignedAbility() == EHamaAbilityType::MedicalSupport)
    {
        FullReviveTime *= 0.5f;
    }

    const float ExistingProgress = DownedPlayer->HealthComponent->GetActiveRevivePercent();
    const float RemainingFraction = FMath::Clamp(1.0f - ExistingProgress, 0.02f, 1.0f);
    const float TimeToComplete = FMath::Max(0.05f, FullReviveTime * RemainingFraction);

    const AGameStateBase* GS = World->GetGameState();
    const double ServerTime = GS ? GS->GetServerWorldTimeSeconds() : World->GetTimeSeconds();

    CurrentReviveTarget = DownedPlayer;
    DownedPlayer->HealthComponent->SetBeingRevived(true, this, FullReviveTime, false);

    ReviveTotalDuration = FullReviveTime;
    // پێشنیاز: ReviveEndTime لە Hama.hدا بکە بە double تا لە یارییە درێژەکاندا وردیی کات لە دەست نەدات
    ReviveEndTime = static_cast<decltype(ReviveEndTime)>(ServerTime + TimeToComplete);

    MARK_PROPERTY_DIRTY_FROM_NAME(AHama, ReviveTotalDuration, this);
    MARK_PROPERTY_DIRTY_FROM_NAME(AHama, ReviveEndTime, this);
    ForceNetUpdate();

    if (IsLocallyControlled())
    {
        OnRep_ReviveData();
    }

    FTimerDelegate ReviveDel;
    ReviveDel.BindUObject(this, &AHama::Server_CompleteRevive);
    World->GetTimerManager().SetTimer(ReviveTimerHandle, ReviveDel, TimeToComplete, false);
    World->GetTimerManager().SetTimer(ReviveCheckTimerHandle, this, &AHama::Server_CheckReviveConditions, 0.1f, true);
}

void AHama::Server_CheckReviveConditions()
{
    if (!CanPerformReviveState())
    {
        CancelReviveInternal();
        return;
    }

    AHama* Target = CurrentReviveTarget.Get();
    if (!IsValid(Target) || Target->bIsDead || !IsValid(Target->HealthComponent)
        || !Target->HealthComponent->IsDowned() || Target->HealthComponent->GetCurrentReviver() != this)
    {
        CancelReviveInternal();
        return;
    }

    const float EffectiveInteractDist = FMath::Max(SetIntractDistance, 200.0f);
    const float MaxAllowedDistSq = FMath::Square(EffectiveInteractDist + 100.0f);
    if (FVector::DistSquared(GetActorLocation(), Target->GetActorLocation()) > MaxAllowedDistSq)
    {
        CancelReviveInternal();
        return;
    }
}

void AHama::ClearAllReviveTimers()
{
    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(ReviveTimerHandle);
        World->GetTimerManager().ClearTimer(ReviveCheckTimerHandle);
    }

    const bool bWasReviving = (ReviveTotalDuration > 0.0f || ReviveEndTime > 0.0);

    if (bWasReviving)
    {
        ReviveEndTime = 0.0;
        ReviveTotalDuration = 0.0f;
        MARK_PROPERTY_DIRTY_FROM_NAME(AHama, ReviveEndTime, this);
        MARK_PROPERTY_DIRTY_FROM_NAME(AHama, ReviveTotalDuration, this);
        ForceNetUpdate();
    }

    if (AHama* Target = CurrentReviveTarget.Get())
    {
        if (IsValid(Target->HealthComponent) && Target->HealthComponent->GetCurrentReviver() == this)
        {
            Target->HealthComponent->SetBeingRevived(false);
        }
    }

    CurrentReviveTarget = nullptr;

    if (bWasReviving && IsLocallyControlled())
    {
        OnRep_ReviveData();
    }
}

void AHama::Server_CancelRevive_Implementation()
{
    CancelReviveInternal();
}

void AHama::CancelReviveInternal()
{
    if (!HasAuthority())
    {
        return;
    }

    ClearAllReviveTimers();
}

bool AHama::IsRevivingSomeone() const
{
    return ReviveTotalDuration > 0.0f && ReviveEndTime > 0.0;
}

void AHama::OnRep_ReviveData()
{
    const bool bIsRevivingOthers = (ReviveTotalDuration > 0.0f && ReviveEndTime > 0.0);
    bIsCurrentlyReviving = bIsRevivingOthers;

    if (IsValid(HealthComponent))
    {
        HealthComponent->OnReviveStateChanged.Broadcast(HealthComponent->IsBeingRevived(), bIsRevivingOthers);
    }

    if (bIsRevivingOthers)
    {
        if (IsLocallyControlled())
        {
            if (IsSprinting())
            {
                StopSprint();
            }

            if (IsValid(CurrentWeapon))
            {
                CurrentWeapon->ForceStopFire();
                CurrentWeapon->CancelBoltCycle(true);
                if (CurrentWeapon->IsReloading())
                {
                    CurrentWeapon->CancelReload();
                }
            }

            StopSnap();
            if (IsValid(HamaComponent) && HamaComponent->IsAiming())
            {
                HamaComponent->SetAiming(false);
                OnAim(false);
            }
            SetActorTickEnabled(false);
        }
    }
    else if (IsLocallyControlled())
    {
        ProcessBufferedInputs();
    }
}

void AHama::Server_CompleteRevive()
{
    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(ReviveCheckTimerHandle);
    }

    if (!CanPerformReviveState())
    {
        ClearAllReviveTimers();
        return;
    }

    AHama* Target = CurrentReviveTarget.Get();
    if (IsValid(Target) && !Target->bIsDead && IsValid(Target->HealthComponent)
        && Target->HealthComponent->IsDowned() && Target->HealthComponent->GetCurrentReviver() == this)
    {
        Target->HealthComponent->Revive();

        if (AHamaPlayerState* PS = GetPlayerState<AHamaPlayerState>())
        {
            PS->AddRevives(1);
            PS->AddPoints(100);
        }
    }

    ClearAllReviveTimers();
}

void AHama::ProcessBufferedInputs()
{
    if (!IsLocallyControlled() || bIsDead || IsDowned() || !IsValid(CurrentWeapon)) return;

    if (bIsAimButtonHold && !CurrentWeapon->IsAkimbo())
    {
        AimActionPressed();
    }

    if ((bIsFireButtonHold || (CurrentWeapon->IsAkimbo() && bIsAimButtonHold)) && CurrentWeapon->IsAutomatic())
    {
        ResumeHeldFire();
    }
}

void AHama::SetIsDead(bool bNewIsDead)
{
    if (!HasAuthority()) return;
    if (bIsDead == bNewIsDead) return;

    bIsDead = bNewIsDead;
    MARK_PROPERTY_DIRTY_FROM_NAME(AHama, bIsDead, this);
}

void AHama::Client_OnStaminUpAcquired_Implementation(float NewMaxStamina)
{
    if (HamaComponent)
    {
        HamaComponent->UpgradeMaxStamina(NewMaxStamina);
        GEngine->AddOnScreenDebugMessage(-1, 5.f, FColor::Green, TEXT("Stamina Up Perk Acquired! Stamina Increased!"));
    }
}

void AHama::Client_OnPlayerDowned_Implementation()
{
    if (HamaComponent)
    {
        HamaComponent->ResetStamina();
    }
}

void AHama::Input_ThrowGrenadePressed()
{
    if (!ThrowableComponent) return;
    if(ThrowableComponent->IsThrowingInProcess())  return;
    if (IsDrinkingPerk()) return;
    if (IsMeleeing()) return;
    if (IsDiving()) return;
    if (IsDowned() || bIsDead) return;
    if (GobbleGumComponent && GobbleGumComponent->IsEatingGum()) return;
    if (IsSprinting()) StopSprint();
       
    ThrowableComponent->StartGrenadeCharge();
}

void AHama::Input_ThrowGrenadeReleased()
{
    if (!ThrowableComponent) return;
    if (IsDrinkingPerk()) return;
    if (IsMeleeing()) return;
    if (IsDiving()) return;
    if (IsDowned() || bIsDead) return;
    if (GobbleGumComponent && GobbleGumComponent->IsEatingGum()) return;

    ThrowableComponent->ReleaseGrenadeThrow();
}

void AHama::Input_ThrowMonkeyPressed()
{
    if (!ThrowableComponent) return;
    if (ThrowableComponent->IsThrowingInProcess())  return;
    if (IsDrinkingPerk()) return;
    if (IsMeleeing()) return;
    if (IsDiving()) return;
    if (IsDowned() || bIsDead) return;
    if (GobbleGumComponent && GobbleGumComponent->IsEatingGum()) return;
    if (IsSprinting()) StopSprint();
    
    ThrowableComponent->StartMonkeyCharge();
}

void AHama::Input_ThrowMonkeyReleased()
{
    if (!ThrowableComponent) return;
    if (IsDrinkingPerk()) return;
    if (IsMeleeing()) return;
    if (IsDiving()) return;
    if (IsDowned() || bIsDead) return;
    if (GobbleGumComponent && GobbleGumComponent->IsEatingGum()) return;
    
    ThrowableComponent->ReleaseMonkeyThrow();
}

bool AHama::SetCanInteract() const
{
   if(bIsDeathMachineActive || bIsDead || IsDowned() || IsDrinkingPerk() || IsMeleeing() || IsDiving())
   {
       return false;
   }

   if (ThrowableComponent && ThrowableComponent->IsThrowingInProcess())
   {
       return false;
   }

   if (GobbleGumComponent && GobbleGumComponent->IsEatingGum())
   {
       return false;
   }
   
   return true;
}

void AHama::Client_AnnouncePersonalPowerUp_Implementation(EPowerUpType PowerUpType)
{
    if (OnPersonalPowerUpAcquiredDelegate.IsBound())
    {
        OnPersonalPowerUpAcquiredDelegate.Broadcast(PowerUpType);
    }
}

void AHama::TriggerElectricCherry()
{
    if (!HasAuthority() || bIsDead || IsDowned()) return;

    const float CurrentTime = GetWorld()->GetTimeSeconds();
    if (CurrentTime - LastElectricCherryTime < ElectricCherryCooldown) return;
    LastElectricCherryTime = CurrentTime;

    const float FixedHighDamage = 1500.0f;
    const float FixedRadius = 150.f;

    const FVector ShockLocation = GetActorLocation();

    Multicast_PlayElectricCherryFX(ShockLocation, FixedRadius);

    if (UZombieDirectorSubsystem* Director = GetWorld()->GetSubsystem<UZombieDirectorSubsystem>())
    {
        Director->ExecuteElectricCherryBlast(this, GetController(), ShockLocation, FixedRadius, FixedHighDamage);
    }
}

void AHama::Multicast_PlayElectricCherryFX_Implementation(const FVector& ShockLocation, float Radius)
{
    if (ElectricCherryFX)
    {
        UNiagaraComponent* NiagaraComp = UNiagaraFunctionLibrary::SpawnSystemAtLocation(GetWorld(), ElectricCherryFX, ShockLocation);
        if (NiagaraComp)
        {
            NiagaraComp->SetVariableFloat(FName("User.Radius"), Radius);
        }
    }

    if (ElectricCherrySound)
    {
        UGameplayStatics::PlaySoundAtLocation(this, ElectricCherrySound, ShockLocation);
    }
}

void AHama::HandleUseGobbleGum()
{
    if (GobbleGumComponent)
    {
        GobbleGumComponent->TryActivateCurrentGum();
    }
}

void AHama::SetShoppingFreeActive(bool bActive)
{
    if (!HasAuthority()) return;

    bIsShoppingFree = bActive;
    MARK_PROPERTY_DIRTY_FROM_NAME(AHama, bIsShoppingFree, this);

    if (IsLocallyControlled())
    {
        OnRep_ShoppingFree();
    }
}

void AHama::OnRep_ShoppingFree()
{
    // لە UI نرخی کڕینی سەر دەرگا و پێرکەکان دەگۆڕێت بۆ FREE یان $0
}

void AHama::SetEagleEyeOutlineEnabled(bool bEnabled)
{
    if (!IsLocallyControlled() || !ZombieOutlineMaterial) return;

    auto ApplyToCamera = [this, bEnabled](UCameraComponent* Cam)
        {
            if (!Cam) return;

            if (bEnabled)
            {
                Cam->PostProcessSettings.AddBlendable(ZombieOutlineMaterial, 1.0f);
            }
            else
            {
                Cam->PostProcessSettings.RemoveBlendable(ZombieOutlineMaterial);
            }
        };

    ApplyToCamera(FPCamera);
    ApplyToCamera(TPCamera);
}

void AHama::Client_PlayLooseChangeSound_Implementation(USoundBase* Sound)
{
    if (Sound && IsLocallyControlled())
    {
        UGameplayStatics::PlaySound2D(this, Sound);
    }
}

#undef LOCTEXT_NAMESPACE