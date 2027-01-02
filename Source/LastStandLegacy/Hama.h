#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "HamaComponent.h"
#include "HealthComponent.h"
#include "HamaAbilityComponent.h"
#include "ThrowableComponent.h"
#include "BaseWeapon.h"
#include "InteractInterface.h"
#include "Hama.generated.h"

#define ECC_Bullet ECC_GameTraceChannel1
#define ECC_CrossHair ECC_GameTraceChannel2
#define ECC_Intract ECC_GameTraceChannel3
#define ECC_Melee ECC_GameTraceChannel4

// -----------------------------------------------------------------------------
// Forward Declarations
// -----------------------------------------------------------------------------
class UHamaMovementComponent;
class USpringArmComponent;
class UCameraComponent;
class UInputMappingContext;
class UInputAction;
class APlayerController;
class AZombie;
class ABasePerk;
class USphereComponent;
class UStaticMeshComponent;
class URecoilComponent;
class IInteractInterface;
class AHamaPlayerController;
class UGobbleGumComponent;
class AStaticMeshActor;

struct FInputActionValue;
struct FInputActionInstance;
struct FLegacySavedWeapon;

//DECLARE_MULTICAST_DELEGATE_OneParam(FOnWeaponChanged, ABaseWeapon*);
DECLARE_DELEGATE_ThreeParams(FOnAmmoUpdateDelegate, int32, int32, int32);
DECLARE_DELEGATE_OneParam(FOnInteractUpdateDelegate, const FText&);
DECLARE_DELEGATE_OneParam(FOnCrosshairUpdateDelegate, bool);
DECLARE_DELEGATE_OneParam(FOnPerksChangedSignature, const TArray<FName>& /*CurrentPerks*/);
DECLARE_MULTICAST_DELEGATE_OneParam(FOnPersonalPowerUpAcquired, EPowerUpType);
DECLARE_MULTICAST_DELEGATE_TwoParams(FOnServerDamageTaken, float /*ActualDamage*/, AActor* /*DamageCauser*/);
DECLARE_MULTICAST_DELEGATE_OneParam(FOnServerZombieKilled, AZombie* /*DeadZombie*/);

USTRUCT(BlueprintType)
struct FRoleVisualData
{
    GENERATED_BODY()

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Role Visuals")
    TSoftObjectPtr<USkeletalMesh> RoleMesh;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Role Visuals")
    TSoftClassPtr<UAnimInstance> RoleAnimBP;
};

UCLASS()
class LASTSTANDLEGACY_API AHama : public ACharacter, public IInteractInterface
{
    GENERATED_BODY()

public:
    AHama(const FObjectInitializer& ObjectInitializer);
    virtual void Tick(float DeltaTime) override;
    virtual void SetupPlayerInputComponent(class UInputComponent* PlayerInputComponent) override;

public:
    // -----------------------------------------------------------------------------
    // Components & References
    // -----------------------------------------------------------------------------
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Hama|Components")
    TObjectPtr<UHamaComponent> HamaComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Hama|Components")
    TObjectPtr<UHealthComponent> HealthComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Hama|Components")
    TObjectPtr<UHamaMovementComponent> HamaMovementComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Hama|Components")
    TObjectPtr<UHamaAbilityComponent> HamaAbilityComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components|Equipment", meta = (AllowPrivateAccess = "true"))
    TObjectPtr<UThrowableComponent> ThrowableComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Hama|Components")
    TObjectPtr<USpringArmComponent> SpringArm;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Hama|Components")
    TObjectPtr<UCameraComponent> TPCamera;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Hama|Components")
    TObjectPtr<UCameraComponent> FPCamera;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Hama|Components")
    TObjectPtr<UStaticMeshComponent> PerkBottleMesh;

    UPROPERTY(BlueprintReadOnly, Category = "Hama|References")
    TObjectPtr<AHamaPlayerController> OwnerController;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Interaction")
    TObjectPtr<USphereComponent> InteractSphere;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Hama|Components")
    TObjectPtr<UStaticMeshComponent> GrenadeHandMesh = nullptr;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Hama|Components")
    TObjectPtr<UStaticMeshComponent> MonkeyHandMesh = nullptr;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components|GobbleGum", meta = (AllowPrivateAccess = "true"))
    TObjectPtr<UGobbleGumComponent> GobbleGumComponent;

public:
    // -----------------------------------------------------------------------------
    // Weapons & Inventory
    // -----------------------------------------------------------------------------
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hama|Weapons")
    TSubclassOf<ABaseWeapon> DefaultWeapon;

    UPROPERTY(ReplicatedUsing = OnRep_CurrentWeapon, BlueprintReadOnly, Category = "Hama|Weapons")
    TObjectPtr<ABaseWeapon> CurrentWeapon;

    UPROPERTY(Replicated, BlueprintReadOnly, Category = "Hama|Weapons")
    TObjectPtr<ABaseWeapon> PrimaryWeapon;

    UPROPERTY(Replicated, BlueprintReadOnly, Category = "Hama|Weapons")
    TObjectPtr<ABaseWeapon> SecondaryWeapon;

    UPROPERTY(Replicated, BlueprintReadOnly, Category = "Hama|Weapons")
    TObjectPtr<ABaseWeapon> ThirdWeapon;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hama|Weapons")
    FName SocketName;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Hama|Weapons")
    TSubclassOf<ABaseWeapon> DownedPistolClass;

    UPROPERTY()
    TObjectPtr<ABaseWeapon> PreDownWeapon;

    UPROPERTY()
    TObjectPtr<ABaseWeapon> DownedWeaponInstance;

    void InitializeDownedWeapon();

public:
    void RefillSpecificWeaponAmmo(TSubclassOf<ABaseWeapon> WeaponClassToRefill);
    ABaseWeapon* GetWeaponByClass(TSubclassOf<ABaseWeapon> WeaponClassToCheck) const;
protected:
    UPROPERTY(Replicated)
    TObjectPtr<ABaseWeapon> PreDeathMachineWeapon;

    FTimerHandle DeathMachineTimerHandle;

public:
    FOnAmmoUpdateDelegate OnAmmoUpdateEvent;
    FOnInteractUpdateDelegate OnInteractUpdateEvent;
    FOnCrosshairUpdateDelegate OnCrosshairUpdateEvent;
    FOnPerksChangedSignature OnPerksChangedEvent;
    FOnPersonalPowerUpAcquired OnPersonalPowerUpAcquiredDelegate;
    FOnServerDamageTaken OnServerDamageTaken;
    FOnServerZombieKilled OnServerZombieKilled;

    UFUNCTION(Client, Reliable)
    void Client_AnnouncePersonalPowerUp(EPowerUpType PowerUpType);

public:
    UPROPERTY(Transient)
    TObjectPtr<ABaseWeapon> ActiveDeathMachine;

    void GiveDeathMachine(TSubclassOf<ABaseWeapon> WeaponClass, float Duration);

    void RemoveDeathMachine();

    void CompleteWeaponSwap();
    
    UFUNCTION(Client, Reliable)
    void Client_EndDeathMachineAndSwap(ABaseWeapon* WeaponToEquip);

    UFUNCTION(BlueprintCallable, Category = "Hama|Weapons")
    void GiveWeapon(TSubclassOf<ABaseWeapon> WeaponClassToGive);

    ABaseWeapon* GetWeaponOrUpgradedInstance(TSubclassOf<ABaseWeapon> TargetWeaponClass);
    void SetCurrentlyUpgradingWeaponClass(TSubclassOf<class ABaseWeapon> InWeaponClass);
    bool IsWeaponCurrentlyUpgrading(TSubclassOf<ABaseWeapon> WeaponClassToCheck) const;

    UPROPERTY(Replicated)
    TSubclassOf<ABaseWeapon> CurrentlyUpgradingWeaponClass;

    void HandleWeaponSwapNotify();

    UFUNCTION(Server, Reliable)
    void Server_CompleteWeaponSwap();

    private:
        FTimerHandle SwapFailSafeHandle;
        float PendingSwapStartTime = 0.0f;

        float GetSwapPlayRate() const;

        UFUNCTION(Server, Reliable)
        void Server_CancelSwap();

private:

    FTimerHandle ForceSwapTimerHandle;
protected:
    UPROPERTY()
    TObjectPtr<ABaseWeapon> PendingWeaponForSwap;

    void Input_SwapWeapon();

    UFUNCTION(BlueprintCallable, Category = "Hama|Weapons")
    void SwapWeapon(ABaseWeapon* TargetWeapon = nullptr);

    UFUNCTION(Server, Reliable)
    void Server_SwapWeapon(ABaseWeapon* NewWeapon);

    UFUNCTION(NetMulticast, Unreliable)
    void Multicast_PlaySwapMontage(float PlayRate);

    UFUNCTION(NetMulticast, Unreliable)
    void Multicast_StopSwapMontage(bool bIncludeOwner);

    UFUNCTION()
    void OnSwapWeaponMontageEnded(UAnimMontage* Montage, bool bInterrupted);

public:
    ABaseWeapon* GetNextWeaponWithAmmo() const;
    void AutoSwapToAvailableWeapon();

    protected:

        void HandleDownStateChanged(bool bIsDown);
        void EquipDownedWeapon();
        void RestorePreDownWeapon();

    // -----------------------------------------------------------------------------
    // Input Mapping & Actions
    // -----------------------------------------------------------------------------

public:
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hama|Input")
    TObjectPtr<UInputMappingContext> DefaultMappingContext;

protected:
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hama|Input")
    TObjectPtr<UInputAction> MoveAction;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hama|Input")
    TObjectPtr<UInputAction> LookAction;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hama|Input")
    TObjectPtr<UInputAction> JumpAction;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hama|Input")
    TObjectPtr<UInputAction> SwitchCameraAction;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hama|Input")
    TObjectPtr<UInputAction> SprintAction;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hama|Input")
    TObjectPtr<UInputAction> CrouchAction;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hama|Input")
    TObjectPtr<UInputAction> AimAction;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hama|Input")
    TObjectPtr<UInputAction> FireAction;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hama|Input")
    TObjectPtr<UInputAction> ReloadAction;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hama|Input")
    TObjectPtr<UInputAction> AbilityAction;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hama|Input")
    TObjectPtr<UInputAction> SwapWeaponAction;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hama|Input")
    TObjectPtr<UInputAction> InteractAction;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hama|Input")
    TObjectPtr<UInputAction> GamepadXAction;

    UPROPERTY(EditDefaultsOnly, Category = "Hama|Input")
    TObjectPtr<UInputAction> MeleeAction;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hama|Input")
    TObjectPtr<UInputAction> IA_ThrowGrenade;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hama|Input")
    TObjectPtr<UInputAction> IA_ThrowMonkey;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Hama|Input")
    TObjectPtr<UInputAction> IA_UseGobbleGum;

    // -----------------------------------------------------------------------------
    // UI & HUD (MainWidgetRef Removed)
    // -----------------------------------------------------------------------------

protected:
    virtual void OnPlayerStateChanged(APlayerState* NewPlayerState, APlayerState* OldPlayerState) override;

public:
    // -----------------------------------------------------------------------------
    // State Checking & Logic Functions
    // -----------------------------------------------------------------------------
    UPROPERTY(BlueprintReadOnly, Category = "Hama|State")
    bool bIsCrouchButtonHold = false;

    UPROPERTY(BlueprintReadOnly, Category = "Hama|State")
    bool bCanJumpSlide = false;

    bool IsAimButtonHold() const { return bIsAimButtonHold; }
    bool IsFireButtonHolded() const { return bIsFireButtonHold; }

public:
    // -----------------------------------------------------------------------------
    // Animations
    // -----------------------------------------------------------------------------
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hama|Animations")
    UAnimMontage* SlideMontage;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hama|Animations")
    UAnimMontage* DiveMontage;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hama|Animations")
    UAnimMontage* DrinkPerkMontage;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hama|Animations")
    UAnimMontage* SwapWeaponMontage;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hama|Animations")
    UAnimMontage* RevivingAnimationMontage;

    UPROPERTY(EditDefaultsOnly, Category = "Hama | Melee")
    UAnimMontage* MeleeAttackMontage;

public:
    // -----------------------------------------------------------------------------
    // Blueprint Events
    // -----------------------------------------------------------------------------

    UFUNCTION(BlueprintImplementableEvent, Category = "Hama|Events")
    void OnAim(bool InAiming);

protected:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
    virtual void Landed(const FHitResult& Hit) override;
    virtual void PossessedBy(AController* NewController) override;
    virtual void UnPossessed() override;
    virtual void OnRep_Controller() override;
    virtual float TakeDamage(float DamageAmount, struct FDamageEvent const& DamageEvent, class AController* EventInstigator, class AActor* DamageCauser) override;
    virtual void OnMovementModeChanged(EMovementMode PrevMovementMode, uint8 PrevCustomMode) override;
    virtual void NotifyControllerChanged() override;
    virtual void OnStartCrouch(float HalfHeightAdjust, float ScaledHalfHeightAdjust);

    UFUNCTION()
    void OnRep_CurrentWeapon(ABaseWeapon* PreviousWeapon = nullptr);

public:
    virtual void PawnClientRestart() override;

protected:
    UPROPERTY(ReplicatedUsing = OnRep_IsInFirstPerson)
    bool bIsInFirstPerson = false;

    UPROPERTY(BlueprintReadOnly, Category = "Hama|Camera")
    bool bIsInRightShoulderView = false;

    UFUNCTION(BlueprintImplementableEvent, Category = "Hama|Events")
    void Switchcamera(bool bIsRightShoulderViewChanged);

    UFUNCTION(Server, Reliable)
    void Server_SetFirstPersonState(bool bNewState);

    UFUNCTION()
    void OnRep_IsInFirstPerson();


public:
    void UpdateCameraAndMeshVisibility();

    bool ShouldShowFirstPersonView() const;
    // -----------------------------------------------------------------------------
    // Input Callbacks & Network RPCs
    // -----------------------------------------------------------------------------

    void FireActionPressed();
protected:
    void FireActionReleased();
    void AimActionPressed();
    void AimActionReleased();
    void Move(const FInputActionValue& Value);
    void Look(const FInputActionValue& Value);
    void JumpActionPressed();
    void JumpActionReleased();
    void CrouchActionPressed(const FInputActionInstance& Instance);
    void CrouchActionReleased(const FInputActionInstance& Instance);
    void StartSlideRoutine();
    void StopSlideRoutine();
    void StartDiving();
    void StopDiving();
    void SwitchCameraPressed(const FInputActionInstance& Instance);
    void SwitchCameraReleased();
    void SprintActionPressed();
    void StartCrossHairTimer();
    void CrossHairTrace();
    void OnCrossHairTraceCompleted(const FTraceHandle& TraceHandle, FTraceDatum& TraceDatum);
    void OnMontageEnded(UAnimMontage* Montage, bool bInterrupted);
    void OnDiveMontageEnded(UAnimMontage* Montage, bool bInterrupted);
    void CreateDefaultWeapon();
    void AttachWeaponToMesh(ABaseWeapon* WeaponToAttach);
    void ReloadActionPressed();
    void AimPressedSitck();
    void AbilityActionPressed();
    void MeleeActionPressed();
    void InteractActionReleased();
    void Input_ThrowGrenadePressed();
    void Input_ThrowGrenadeReleased();
    void Input_ThrowMonkeyPressed();
    void Input_ThrowMonkeyReleased();
    void HandleUseGobbleGum();

    UFUNCTION()
    void OnMeleeMontageBlendingOut(UAnimMontage* Montage, bool bInterrupted);

    UPROPERTY(ReplicatedUsing = OnRep_MeleeCounter)
    uint8 MeleeCounter = 0;

    UFUNCTION()
    void OnRep_MeleeCounter();

protected:
    static const float CrossHairTimer;

    bool bIsHoldedTrigger = false;
    bool bIsAimSnapping = false;
    bool bHasPerformedDive = false;
    FRotator TargetSnapRotation;

    FName SnapSocketName = FName("spine_03");

    float SnapInterpSpeed = 45.f;
    float SnapStopThreshold = 1.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hama|Targeting")
    float StickySlowdownMultiplier = 0.5f;

public:
    bool bIsFireButtonHold = false;
    bool bIsAimButtonHold = false;
    void ResetValuesAfterSprint();

private:
    FTimerHandle CrossHairTimerHandle;
    bool bLastCrossHairState = false;
    bool bFireActionUsedLeft = false;
    bool bAimActionUsedRight = false;

public:
    void StopSprint();
    bool IsSprinting() const { return HamaComponent && HamaComponent->IsSprinting(); }
    FORCEINLINE bool IsAiming() const { return HamaComponent && HamaComponent->IsAiming(); }
    FORCEINLINE ABaseWeapon* GetCurrentWeapon() const { return CurrentWeapon; }
    FORCEINLINE bool GetDeathMachine() const { return bIsDeathMachineActive; }
    FORCEINLINE UThrowableComponent* GetThrowableComponent() const { return ThrowableComponent; }
    UHamaAbilityComponent* GetAbilityComponent() const { return HamaAbilityComponent; }
    const TArray<FName>& GetOwnedPerks() const { return OwnedPerks; }
    bool DrinkingPerkTimer() const { return GetWorldTimerManager().IsTimerActive(PerkDrinkTimerHandle); }
    FORCEINLINE bool IsDowned() const { return HamaComponent && HamaComponent->IsDowned(); }
    FORCEINLINE bool IsDrinkingPerk() const {return PerkBottleMesh && PerkBottleMesh->IsVisible(); }
    bool IsMovingForward() const;
    bool IsSliding() const { return HamaComponent->IsSlide(); }
    bool IsDiving() const { return HamaComponent->IsDiving(); }
    bool IsSwappingWeapon() const;
    FORCEINLINE UGobbleGumComponent* GetGobbleGumComponent() const { return GobbleGumComponent; }
    protected:
        UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hama|Sensitivity")
        float NormalSensitivity = 1.f;

        UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hama|Sensitivity")
        float AimingSensitivity = 0.5f;

    public:
        UPROPERTY(EditDefaultsOnly, Category = "Hama|Roles Visuals")
        TMap<EHamaAbilityType, FRoleVisualData> RoleVisuals;

        void ApplyRoleVisuals(EHamaAbilityType NewRole);

    public:
        void RefillAllWeapons();

        UFUNCTION(BlueprintCallable, Category = "Weapon System")
        void RemoveCurrentWeapon();

    protected:
        void HandleAmmoChanged(int32 NewCurrentAmmo, int32 NewLeftCurrentAmmo, int32 NewReserveAmmo);

        // -----------------------------------------------------------------------------
        // AAA Dynamic Perk System
        // -----------------------------------------------------------------------------
    protected:
        UPROPERTY(ReplicatedUsing = OnRep_OwnedPerks, BlueprintReadOnly, Category = "Hama|Perks")
        TArray<FName> OwnedPerks;

        UFUNCTION()
        void OnRep_OwnedPerks();

        FName PendingPerkID;

        UPROPERTY()
        TObjectPtr<AStaticMeshActor> CurrentSpawnedBottle = nullptr;

public:
        UPROPERTY(Replicated)
        bool bIsDeathMachineActive;

        UFUNCTION(NetMulticast, Reliable)
        void Multicast_PlayDrinkPerkAnimation(ABasePerk * TargetPerk);

        UFUNCTION()
        void OnDrinkPerkAnimationCompleteFromMontage(UAnimMontage * Montage, bool bInterrupted);

        void AddPerkByID(FName PerkID);
        bool Server_StartPerkDrink(ABasePerk * TargetPerk);

        bool HasPerkID(FName PerkIDToCheck) const { return OwnedPerks.Contains(PerkIDToCheck); }
        FName GetPendingPerkID() const { return PendingPerkID; }

        void HandleDeath();
        void OnPlayerDowned();
        void OnPlayerRevived();

        FORCEINLINE bool HasFastHands() const { static const FName Name(TEXT("FastHands"));        return OwnedPerks.Contains(Name); }
        FORCEINLINE bool HasDoubleTap() const { static const FName Name(TEXT("DoubleTap"));        return OwnedPerks.Contains(Name); }
        FORCEINLINE bool HasMuleKick() const { static const FName Name(TEXT("MuleKick"));         return OwnedPerks.Contains(Name); }
        FORCEINLINE bool HasQuickRevive() const { static const FName Name(TEXT("QuickRevive"));      return OwnedPerks.Contains(Name); }
        FORCEINLINE bool HasVampireMelee() const { static const FName Name(TEXT("VampireMelee")); return OwnedPerks.Contains(Name); }
        FORCEINLINE bool HasSteadyHand() const { static const FName Name(TEXT("SteadyHand"));       return OwnedPerks.Contains(Name); }
        FORCEINLINE bool HasElectricCherry() const { static const FName Name(TEXT("ElectricCherry"));   return OwnedPerks.Contains(Name); }

protected:
        FTimerHandle PerkDrinkTimerHandle;
        void GivePendingPerk();

public:
        UFUNCTION(Client, Unreliable)
        void Client_ShowDamageIndicator(FVector DamageOrigin);

        UFUNCTION(BlueprintImplementableEvent, Category = "UI")
        void OnDamageIndicatorUpdate(float Angle);

    protected:
        void CheckForInteractables();

        void OnInteractTraceCompleted(const FTraceHandle & Handle, FTraceDatum & Datum);

        UPROPERTY()
        FTimerHandle InteractTimerHandle;

        TWeakObjectPtr<AActor> FocusedInteractable;

        void InteractActionPressed();
        void GamepadXActionPressed(const FInputActionInstance & Instance);
        void GamepadXActionReleased();

        bool bIsxButtonHolded = false;

        UFUNCTION(Server, Reliable)
        void Server_Interact(AActor * InteractTarget);

    public:
        UPROPERTY(Replicated, BlueprintReadOnly)
        bool bIsDead = false;

    protected:
        UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hama|Setting")
        float SetIntractDistance = 100.f;

        UFUNCTION(Server, Reliable)
        void Server_ExecuteMelee();

        UFUNCTION(Server, Reliable)
        void Server_ValidateMeleeHit(AActor * HitActor, FVector_NetQuantize HitLocation);

        UPROPERTY(EditDefaultsOnly, Category = "Hama|Melee")
        float MeleeDamage = 150.0f;

        UPROPERTY(EditDefaultsOnly, Category = "Hama|Melee")
        float MeleeRange = 150.0f;

        UPROPERTY(EditDefaultsOnly, Category = "Hama|Melee")
        float MeleeRadius = 40.0f;

        UPROPERTY(EditDefaultsOnly, Category = "Hama|Melee")
        float MeleeCooldown = 0.8f;

        UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Hama|Melee")
        FName MeleeSocketName = TEXT("Hand_R");

        float LastServerMeleeTime = 0.f;

        void ApplyMeleeDamageInternal(AActor* HitActor, const FVector& HitLocation);

    public:
        void PerformMeleeHitDetection();
        bool IsMeleeing() const;

    public:
        UFUNCTION(Server, Reliable)
        void Server_BeginRevive(AHama * DownedPlayer);

        UFUNCTION(Server, Reliable)
        void Server_CancelRevive();


        UPROPERTY(ReplicatedUsing = OnRep_ReviveData)
        double ReviveEndTime = 0.0;

        UPROPERTY(Replicated)
        float ReviveTotalDuration = 0.0f;

        UFUNCTION()
        void OnRep_ReviveData();

        UFUNCTION()
        void Server_CompleteRevive();

        void Server_CheckReviveConditions();
        void CancelReviveInternal();
        void ClearAllReviveTimers();
        bool IsRevivingSomeone() const;
        void ProcessBufferedInputs();

        UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Hama | Revive")
        float DefaultReviveTime = 5.0f;

        void SetIsDead(bool bNewIsDead);

    private:
        FTimerHandle ReviveTimerHandle;
        FTimerHandle ReviveCheckTimerHandle;

        UPROPERTY()
        TWeakObjectPtr<AHama> CurrentReviveTarget;

        bool bIsCurrentlyReviving = false;

        virtual bool CanInteract(AHama * InteractingPlayer) override;
        virtual FText GetInteractMessage(AHama * InteractingPlayer) override;
        virtual void Interact(AHama * InteractingPlayer) override;
        virtual bool Client_PreInteract(AHama * Player) override;

        UFUNCTION()
        void OnInteractSphereBeginOverlap(UPrimitiveComponent * OverlappedComponent, AActor * OtherActor, UPrimitiveComponent * OtherComp, int32 OtherBodyIndex, bool bFromSweep, const FHitResult & SweepResult);

        UFUNCTION()
        void OnInteractSphereEndOverlap(UPrimitiveComponent * OverlappedComponent, AActor * OtherActor, UPrimitiveComponent * OtherComp, int32 OtherBodyIndex);

        TSet<TWeakObjectPtr<AActor>> NearbyInteractables;

        UFUNCTION(Client, Reliable)
        void Client_OnStaminUpAcquired(float NewMaxStamina);

        UFUNCTION(Client, Reliable)
        void Client_OnPlayerDowned();

    public:
        UFUNCTION(BlueprintCallable, Category = "Weapons")
        TArray<TSubclassOf<class ABaseWeapon>> GetOwnedWeaponClasses() const;

    protected:
        UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Weapons|Inventory")
        TArray<TObjectPtr<ABaseWeapon>> EquippedWeapons;
public:
    bool SetCanInteract() const;
    void ClearInteractFocus();

    void HandleDownedStateClient(bool bDowned);

protected:
    void UpdateAnimInstanceWeapon();

public:
    void OnBrawlerStateChanged(bool bInBrawlerMode);
    bool IsBrawlerModeActive() const;
    void UpdateWeaponVisibility();

protected:
    UPROPERTY(EditDefaultsOnly, Category = "Combat|Melee")
    TObjectPtr<UAnimMontage> BrawlerAttackMontage;

    UPROPERTY(EditDefaultsOnly, Category = "Combat|Melee")
    TArray<FName> BrawlerComboSections = { FName("Attack1"), FName("Attack2"), FName("Attack3") };

    bool bServerMeleeHitWindowOpen = false;

    UAnimMontage* GetActiveMeleeMontage() const;
    void PlayMeleeMontageByCounter(UAnimMontage* MontageToPlay);

    void OnMeleeMontageEnded(UAnimMontage* Montage, bool bInterrupted);

    void CheckAndAutoReloadWeapon();

public:
    void TriggerElectricCherry();

protected:
    float LastElectricCherryTime = -100.0f;

    UPROPERTY(EditDefaultsOnly, Category = "Perks|ElectricCherry")
    float ElectricCherryCooldown = 3.5f;

    UPROPERTY(EditDefaultsOnly, Category = "Perks|ElectricCherry")
    TObjectPtr<class UNiagaraSystem> ElectricCherryFX;

    UPROPERTY(EditDefaultsOnly, Category = "Perks|ElectricCherry")
    TObjectPtr<USoundBase> ElectricCherrySound;

    UFUNCTION(NetMulticast, Unreliable)
    void Multicast_PlayElectricCherryFX(const FVector& ShockLocation, float Radius);


public:
    void SetShoppingFreeActive(bool bActive);
    bool IsShoppingFreeActive() const { return bIsShoppingFree; }

protected:
    UPROPERTY(ReplicatedUsing = OnRep_ShoppingFree, BlueprintReadOnly, Category = "Gameplay|Economy")
    bool bIsShoppingFree = false;

    UFUNCTION()
    void OnRep_ShoppingFree();

public:
    TArray<TSubclassOf<ABaseWeapon>> GetWeaponsForLegacyKeeper() const;
    bool TryRestoreLegacyKeeperWeapons();
    
protected:
    UPROPERTY(EditDefaultsOnly, Category = "Perks|EagleEye")
    UMaterialInterface* ZombieOutlineMaterial;

    void SetEagleEyeOutlineEnabled(bool bEnabled);

    void UpdateAimSnap(float DeltaTime);

    UPROPERTY(Transient)
    TArray<FKey> CachedGamepadAimKeys;

    UFUNCTION()
    void CacheGamepadAimKeys();

    UPROPERTY(EditDefaultsOnly, Category = "Aim|Assist")
    float AimAssistMinDot = 0.99f;

    UPROPERTY(EditDefaultsOnly, Category = "Aim|Assist")
    float SnapMaxTime = 0.3f;

    TWeakObjectPtr<AZombie> SnapTarget;
    float SnapElapsed = 0.0f;
    float SnapZOffset = 0.0f;

public:
    void StopSnap();

private:
    FText CachedReviveMessage;
    uint8 CachedReviveInputBrand = 255;
    TWeakObjectPtr<AHamaPlayerController> CachedInteractingPC;

    bool bIsJumpButtonHold = false;

    FTraceDelegate CrossHairTraceDelegate;
    FTraceDelegate InteractTraceDelegate;

    TSharedPtr<struct FStreamableHandle> RoleVisualsStreamHandle;

public:
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Movement|Jump")
    bool bAutoJumpOnHold = false;

protected:
    // لە بەشی protected یان private:
// PendingWeaponForSwap وەک پێشبینیی لۆکاڵ/کلاینت دەمێنێتەوە تا کۆدەکانی تر تێکنەچن
    UPROPERTY(Transient)
    TObjectPtr<ABaseWeapon> ServerPendingWeapon = nullptr;

    double ServerPendingSwapStartTime = -1.0;
    double LastServerSwapRequestTime = -1.0;
    double LastServerCancelSwapTime = -1.0;

    bool bIsEndingDeathMachine = false;
    FTimerHandle PendingSwapCompleteTimerHandle;
    FTimerHandle DeferredStopSwapTimerHandle;

    // دەبێت بەپێی شوێنی AnimNotifyـی ناو SwapWeaponMontage ڕێکی بخەیت (بۆ نموونە کاتی Notify دابەش کاتی گشتی Montage)
    UPROPERTY(EditDefaultsOnly, Category = "Weapon|Swap", meta = (ClampMin = "0.05", ClampMax = "0.95"))
    float MinSwapNotifyNormalizedTime = 0.40f;

    bool ShouldHideCurrentWeapon() const;
    ABaseWeapon* GetBestAvailableWeapon() const;
    void ForceCancelSwapOnServer(bool bIncludeOwner, bool bAllowClearDMEndTimers = false);
    float GetMinSwapNotifyDuration() const;

    UFUNCTION(Client, Reliable)
    void Client_RollbackSwap(ABaseWeapon* AuthoritativeWeapon);

    bool bPendingPostSwapActions = false;
    TWeakObjectPtr<ABaseWeapon> ExpectedPostSwapWeapon;

    double LastServerRollbackSentTime = -1.0;
    double LastMulticastStopTime = -1.0;

    void ExecutePostSwapActions();
    void RejectSwapRequest(bool bCancelActiveServerSwap);
    void ForceRemoveDeathMachineImmediate();

public:
    UFUNCTION(Client, Unreliable)
    void Client_PlayLooseChangeSound(USoundBase* Sound);

    void ResumeHeldFire();

    bool CanReloadWeapon() const;
    bool CanPerformReviveState() const;

    TWeakObjectPtr<ABaseWeapon> AwaitingConfirmWeapon;

private:
    bool bDeathCleanupHandled = false;
    double SwapBurstWindowStart = -1.0;
    int32 SwapRequestBurstCount = 0;
};