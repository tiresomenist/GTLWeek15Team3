#include "Engine/AbilitySystem/GA_MeleeAttack.h"
#include "Core/Log/Log.h"
#include "Engine/AbilitySystem/CharacterBase/UCharacterBaseAttributeSet.h"
#include "Engine/AActor.h"
#include "Engine/ACharacter.h"
#include "CoreUObject/Reflection/Cast.h"
#include "Engine/UWorld.h"
#include "Engine/ULevel.h"
#include "Engine/AbilitySystem/UAbilitySystemComponent.h"
#include "Engine/AbilitySystem/GameplayTags.h"

#include <cmath>
#include <iterator>
#include <limits>

namespace Engine {
    DEFINE_LOG_CATEGORY_STATIC(LogMeleeAttack, Log, All);

    void GA_MeleeAttack::SetTrackSlashMinimumDistances(float TrackSlashDistance, float TrackSlash1Distance) {
        mTrackSlashMinimumDistance = TrackSlashDistance;
        mTrackSlash1MinimumDistance = TrackSlash1Distance;
    }

    float GA_MeleeAttack::GetTargetDistance() const {
        const Engine::AActor* Avatar = GetAvatarActor();
        const Engine::UWorld* World = Avatar != nullptr ? Avatar->GetWorld() : nullptr;
        const Engine::AActor* Target = World != nullptr ? World->GetInputTarget() : nullptr;
        if (Target == nullptr || Target == Avatar) {
            return 0.0f;
        }

        const FVector Offset = Target->GetActorLocation() - Avatar->GetActorLocation();
        return FVector{Offset.x, Offset.y, 0.0f}.Length();
    }

    float GA_MeleeAttack::PrepareAttack(float DefaultApproachDistance) {
        enum class ETargetMovement {
            Neutral,
            Approaching,
            Retreating,
            Strafing
        };

        struct FAttackDefinition {
            float ApproachDistance;
            float PreferredDistance;
            float Cooldown;
            ETargetMovement PreferredMovement;
            float MinimumDistance = 0.0f;
        };

        const FAttackDefinition Attacks[] = {
            {4.0f, 3.2f, 4.0f, ETargetMovement::Neutral}, // Swing
            {2.8f, 2.1f, 5.0f, ETargetMovement::Approaching}, // LeftUpwardSlash
            {3.5f, 2.8f, 5.0f, ETargetMovement::Strafing}, // SideSlash
            {4.2f, 3.8f, 7.0f, ETargetMovement::Neutral}, // DownwardSlash
            {1.9f, 1.5f, 5.0f, ETargetMovement::Strafing}, // LeftSpinningSlash
            {27.0f, 25.0f, 15.0f, ETargetMovement::Retreating, mTrackSlashMinimumDistance},
            {1.5f, 0.9f, 7.0f, ETargetMovement::Approaching}, // BackStepSlash
            {12.8f, 11.5f, 11.0f, ETargetMovement::Retreating, mTrackSlash1MinimumDistance},
            {3.9f, 3.4f, 6.0f, ETargetMovement::Strafing}, // RightSpinningSlash
            {2.1f, 1.5f, 4.0f, ETargetMovement::Approaching}, // UpwardSlash
        };
        static_assert(std::size(Attacks) == std::tuple_size_v<decltype(mAttackReadyTimes)>);

        mPreparedAttackIndex = -1;
        const Engine::AActor* Avatar = GetAvatarActor();
        const Engine::UWorld* World = Avatar != nullptr ? Avatar->GetWorld() : nullptr;
        const Engine::AActor* Target = World != nullptr ? World->GetInputTarget() : nullptr;
        if (Target == nullptr || Target == Avatar) {
            return 0.0f;
        }

        const FVector Offset = Target->GetActorLocation() - Avatar->GetActorLocation();
        const FVector HorizontalOffset = FVector{Offset.x, Offset.y, 0.0f};
        const float Distance = HorizontalOffset.Length();
        ETargetMovement Movement = ETargetMovement::Neutral;
        const Engine::ACharacter* TargetCharacter = CoreUObject::Cast<Engine::ACharacter>(Target);
        const Engine::UCharacterMovementComponent* TargetMovement = TargetCharacter != nullptr ? TargetCharacter->GetCharacterMovement() : nullptr;
        if (TargetMovement != nullptr && Distance > 0.001f) {
            const FVector Velocity = TargetMovement->GetVelocity();
            const FVector Direction = HorizontalOffset / Distance;
            const float RadialSpeed = Velocity.Dot(Direction);
            const float LateralSpeed = Velocity.Dot(FVector{-Direction.y, Direction.x, 0.0f});
            if (std::abs(LateralSpeed) >= 0.7f && std::abs(LateralSpeed) > std::abs(RadialSpeed)) {
                Movement = ETargetMovement::Strafing;
            } else if (RadialSpeed >= 0.7f) {
                Movement = ETargetMovement::Retreating;
            } else if (RadialSpeed <= -0.7f) {
                Movement = ETargetMovement::Approaching;
            }
        }

        const float Now = World->GetTimeSeconds();
        float BestScore = -std::numeric_limits<float>::infinity();
        for (Int32 Index = 0; Index < static_cast<Int32>(std::size(Attacks)); ++Index) {
            const FAttackDefinition& Attack = Attacks[Index];
            if (Now < mAttackReadyTimes[Index] || Distance < Attack.MinimumDistance || Attack.MinimumDistance > Attack.ApproachDistance) {
                continue;
            }

            float Score = -std::abs(Distance - Attack.PreferredDistance);
            if (Movement == Attack.PreferredMovement) {
                Score += 1.5f;
            }
            if (Index == mLastAttackIndex) {
                Score -= 1.5f;
            }

            if (Score > BestScore) {
                BestScore = Score;
                mPreparedAttackIndex = Index;
            }
        }

        if (mPreparedAttackIndex < 0) {
            return 0.0f;
        }

        const FAttackDefinition& Attack = Attacks[mPreparedAttackIndex];
        mPreparedMinimumDistance = Attack.MinimumDistance;
        mPreparedCooldown = Attack.Cooldown;
        return Attack.ApproachDistance > 0.0f ? Attack.ApproachDistance : DefaultApproachDistance;
    }


    GA_MeleeAttack::GA_MeleeAttack() {
        AbilityTags.AddTag(TAG_Character_Ability_Attack_Melee);
        ActivationOwnedTags.AddTag(TAG_Character_State_Attacking);
        ActivationBlockedTags.AddTag(TAG_Character_State_Stunned);
        ActivationBlockedTags.AddTag(TAG_Character_State_Dead);
        ActivationBlockedTags.AddTag(TAG_State_Dead);
        BlockAbilitiesWithTag.AddTag(TAG_Character_Ability_Attack);
    }

    void GA_MeleeAttack::ActivateAbility(const FGameplayEventData*) {
        if (mPreparedAttackIndex < 0) {
            if (PrepareAttack(0.0f) <= 0.0f) {
                CancelAbility();
                return;
            }
        }

        const Int32 AttackIndex = mPreparedAttackIndex;
        mPreparedAttackIndex = -1;
        if (GetTargetDistance() < mPreparedMinimumDistance) {
            MACAW_LOG(LogMeleeAttack, Log, "Attack cancelled: index={}, target inside minimum distance={}", AttackIndex, mPreparedMinimumDistance);
            CancelAbility();
            return;
        }

        if (!CommitAbility()) {
            MACAW_LOG(LogMeleeAttack, Warning, "Melee attack commit failed.");
            CancelAbility();
            return;
        }

        ListenForGameplayEvent(TAG_Character_Event_Attack_Hit, &GA_MeleeAttack::OnAttackHit);
        ListenForGameplayEvent(TAG_Character_Event_Attack_End, &GA_MeleeAttack::OnAttackEnd);
        ListenForGameplayEvent(TAG_Character_Event_Backstep_End, &GA_MeleeAttack::OnBackstepEnd);

        const bool IndexSet = SetAnimationStateInt("AttackIndex", AttackIndex);

        if (!SetAnimationStateBool("Attacking", true)) {
            MACAW_LOG(LogMeleeAttack, Warning, "Melee attack could not set the Attacking animation variable.");
            CancelAbility();
            return;
        }

        mAttackReadyTimes[AttackIndex] = GetAvatarActor()->GetWorld()->GetTimeSeconds() + mPreparedCooldown;
        mLastAttackIndex = AttackIndex;
        MACAW_LOG(LogMeleeAttack, Log, "Melee attack requested: serial={}, index={}, index set={}", GetActivationSerial(), AttackIndex, IndexSet);
    }

    Core::TArray<CoreUObject::TObjectRef<AActor>> GA_MeleeAttack::FindMeleeTargets(float Range, float HalfAngleDegrees) const {
#if 1
        Core::TArray<CoreUObject::TObjectRef<AActor>> Targets;

        const auto* Actor = GetAvatarActor();
        if (!Actor || !Actor->GetWorld())
        {
            return Targets;
        }

        const FVector Origin = Actor->GetActorLocation();
        const FVector Forward = Actor->GetActorTransform().mRotation.ForwardVector();
        const float MinDot = std::cos(HalfAngleDegrees * std::numbers::pi_v<float> / 180.f);
        for (const auto* Level : Actor->GetWorld()->GetActiveLevels()) {
            if (!Level)
            {
                continue;
            }

            for (const auto& Other : Level->GetActors()) {
                const auto* Target = UAbilitySystemComponent::Find(Other.get());
                if (Other.get() == Actor || !Target || Target->GetAvatarActor() != Other.get())
                {
                    continue;
                }

                const FVector Delta = Other->GetActorLocation() - Origin;

                const float Distance = Delta.Length();
                if (Distance <= Range && Forward.Dot(Delta) >= MinDot * Distance) {
                    Targets.push_back(CoreUObject::MakeObjectRef(Other.get()));
                }
            }
        }

        return Targets;
#else
        // TODO: Collision 체크로 교체 필요함
#endif
    }

    void GA_MeleeAttack::OnAttackHit(const FGameplayEventData& EventData)
    {
        auto* ASC = GetAbilitySystemComponent();

        const Uint64 Serial = GetActivationSerial();

        const float Power = 10.f;
        for (const auto& Ref : FindMeleeTargets(mRange, mHalfAngleDegrees)) {
            auto* Target = Ref.Get();
            auto* TargetASC = UAbilitySystemComponent::Find(Target);
            if (!TargetASC || !TargetASC->IsPlaying())
            {
                continue;
            }

#if 0
            auto Spec = MakeOutgoingGameplayEffectSpec(GE_Damage::StaticClass());
			// Set the damage amount based on the ability's power and any other relevant factors
            Spec.HitLocation = Target->GetActorLocation();
            Spec.bHasHitLocation = true;

            ASC->ApplyGameplayEffectSpecToTarget(Spec, TargetASC);
#endif
        }

        if (IsActive() && GetActivationSerial() == Serial && ASC->IsPlaying()) {
            // SendGameplayEvent(TAG_Demo_Event_Attack_Resolved, {});
        }
    }

    void GA_MeleeAttack::OnAttackEnd(const FGameplayEventData&) {
        MACAW_LOG(LogMeleeAttack, Log, "Melee attack end notify received: serial={}", GetActivationSerial());
        SetAnimationStateBool("Attacking", false);
        if (!SetAnimationStateBool("Backstepping", true)) {
            EndAbility();
        }
    }

    void GA_MeleeAttack::OnBackstepEnd(const FGameplayEventData&) {
        SetAnimationStateBool("Backstepping", false);
        EndAbility();
    }


}
