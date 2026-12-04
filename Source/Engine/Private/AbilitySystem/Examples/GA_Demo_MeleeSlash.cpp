#include "Engine/AbilitySystem/Examples/GA_Demo_MeleeSlash.h"

#include "Engine/AbilitySystem/Examples/GE_Demo.h"
#include "Engine/AbilitySystem/Examples/UDemoAttributeSet.h"
#include "Engine/AbilitySystem/GameplayTags.h"
#include "Engine/AbilitySystem/UAbilitySystemComponent.h"
#include "Engine/AActor.h"
#include "Engine/ULevel.h"
#include "Engine/UWorld.h"
#include "Core/Log/Log.h"
#include <cmath>
#include <numbers>
#include <utility>

namespace Engine {
    namespace {
        DEFINE_LOG_CATEGORY_STATIC(LogSlash, Log, All);
    }

    GA_Demo_MeleeSlash::GA_Demo_MeleeSlash() {
        AbilityTags.AddTag(TAG_Demo_Ability_Attack_Melee);
        ActivationOwnedTags.AddTag(TAG_Demo_State_Attacking);
        ActivationBlockedTags.AddTag(TAG_Demo_State_Stunned);
        ActivationBlockedTags.AddTag(TAG_Demo_State_Dead);
        BlockAbilitiesWithTag.AddTag(TAG_Demo_Ability_Attack);
        CostGameplayEffectClass = GE_Demo_SlashCost::StaticClass();
        CooldownGameplayEffectClass = GE_Demo_SlashCooldown::StaticClass();
    }

    void GA_Demo_MeleeSlash::ActivateAbility(const FGameplayEventData*) {
        mStarted = false;
        mHitDone = false;
        const Uint64 Serial = GetActivationSerial();
        if (!CommitAbility()) {
            if (GetActivationSerial() == Serial) EndAbility();
            return;
        }
        const auto Window = ApplyGameplayEffectToOwner(GE_Demo_AttackWindow::StaticClass());
        // An effect callback may already have cancelled or restarted this skill.
        if (!IsActive() || GetActivationSerial() != Serial) {
            GetAbilitySystemComponent()->RemoveActiveGameplayEffect(Window);
            return;
        }
        if (!Window.IsValid() || !GetAbilitySystemComponent()->HasMatchingGameplayTag(TAG_Demo_State_AttackWindow)) {
            CancelAbility();
            return;
        }
        mAttackWindow = Window;
        ListenForGameplayTagChanged(TAG_Demo_State_AttackWindow, EGameplayTagEventType::NewOrRemoved,
                                    &GA_Demo_MeleeSlash::OnAttackWindowChanged);
        // 그래프에 재생을 요청하기 전에 세 알림을 먼저 구독. 클립은 달라도 시작·타격·종료는 같은 GAS 이벤트로 수신
        ListenForGameplayEvent(TAG_Demo_Event_Attack_Start, &GA_Demo_MeleeSlash::OnAttackStart);
        ListenForGameplayEvent(TAG_Demo_Event_Attack_Hit, &GA_Demo_MeleeSlash::OnAttackHit);
        ListenForGameplayEvent(TAG_Demo_Event_Attack_End, &GA_Demo_MeleeSlash::OnAttackEnd);
        if (!SetAnimationStateBool(mAttackVariable, true)) {
            MACAW_LOG(LogSlash, Warning, "Melee attack requires animation graph Bool '{}'.", mAttackVariable);
            EndAbility();
        }
    }

    void GA_Demo_MeleeSlash::OnAttackStart(const FGameplayEventData&) {
        mStarted = true;
        // Start는 클립이 이미 시작됐다는 신호. 다음 상태 전환에서 같은 공격을 다시 고르지 않도록 일회성 재생 요청 해제
        SetAnimationStateBool(mAttackVariable, false);
    }

    void GA_Demo_MeleeSlash::OnAttackHit(const FGameplayEventData&) {
        if (!mStarted || mHitDone) {
            return;
        }
        // 피해 적용 중 구독자 코드가 동기적으로 다시 실행될 수 있으므로 대상 조회보다 먼저 이번 활성화의 Hit를 소비. 빗맞은 뒤의 중복 알림도 차단
        mHitDone = true;
        const Uint64 Serial = GetActivationSerial();
        ApplyMeleeHit();
        // 피해 콜백이 능력을 취소하거나 같은 능력을 새로 시작할 수 있으므로 원래 활성화가 살아 있을 때만 판정 완료 통지
        // Resolved는 타격 시도의 처리 완료를 뜻하므로 적중 대상이 없는 휘두르기도 포함
        if (IsActive() && GetActivationSerial() == Serial && GetAbilitySystemComponent()->IsPlaying()) {
            SendGameplayEvent(TAG_Demo_Event_Attack_Resolved, {});
        }
    }

    void GA_Demo_MeleeSlash::ApplyMeleeHit() {
        // 기본 베기는 부채꼴 안 각 대상에 데모 공격력 기반 효과 적용. 잽은 이 함수만 재정의해 단일 대상에 공통 캐릭터 피해 적용
        auto* ASC = GetAbilitySystemComponent();
        const Uint64 Serial = GetActivationSerial();
        const float Power = ASC->GetNumericAttribute(UDemoAttributeSet::GetAttackPowerAttribute());
        for (const auto& Ref : FindMeleeTargets(mRange, mHalfAngleDegrees)) {
            // A target's damage callbacks may cancel us or destroy another target.
            if (!IsActive() || !ASC->IsPlaying() || GetActivationSerial() != Serial) break;
            auto* Target = Ref.Get();
            auto* TargetASC = UAbilitySystemComponent::Find(Target);
            if (!TargetASC || !TargetASC->IsPlaying()) continue;
            auto Spec = MakeOutgoingGameplayEffectSpec(GE_Demo_Damage::StaticClass());
            Spec.SetSetByCallerMagnitude(TAG_Demo_Data_Damage, Power * mDamageMultiplier);
            Spec.HitLocation = Target->GetActorLocation();
            Spec.bHasHitLocation = true;
            ASC->ApplyGameplayEffectSpecToTarget(Spec, TargetASC);
        }
    }

    void GA_Demo_MeleeSlash::OnAttackEnd(const FGameplayEventData&) {
        if (!mStarted) return;
        const Uint64 Serial = GetActivationSerial();
        RemoveAttackWindow();
        if (IsActive() && GetActivationSerial() == Serial) EndAbility();
    }

    void GA_Demo_MeleeSlash::OnAttackWindowChanged(const FGameplayTag&, Int32 Count) {
        if (Count == 0 && IsActive() && mAttackWindow.IsValid()) CancelAbility();
    }

    void GA_Demo_MeleeSlash::RemoveAttackWindow() {
        // Removing the GE can broadcast Count == 0 synchronously. Disarm first.
        const auto Window = std::exchange(mAttackWindow, {});
        if (Window.IsValid()) GetAbilitySystemComponent()->RemoveActiveGameplayEffect(Window);
    }

    void GA_Demo_MeleeSlash::OnEndAbility(bool) {
        RemoveAttackWindow();
    }

    Core::TArray<CoreUObject::TObjectRef<AActor>> GA_Demo_MeleeSlash::FindMeleeTargets(
        float Range, float HalfAngleDegrees) const {
        Core::TArray<CoreUObject::TObjectRef<AActor>> Targets;
        const auto* Actor = GetAvatarActor();
        if (!Actor || !Actor->GetWorld()) return Targets;
        const FVector Origin = Actor->GetActorLocation();
        const FVector Forward = Actor->GetActorTransform().mRotation.ForwardVector();
        const float MinDot = std::cos(HalfAngleDegrees * std::numbers::pi_v<float> / 180.f);
        for (const auto* Level : Actor->GetWorld()->GetActiveLevels()) {
            if (!Level) continue;
            for (const auto& Other : Level->GetActors()) {
                // 상태 액터와 폰이 같은 ASC를 반환하므로 실제 아바타 위치만 부채꼴 판정에 포함
                const auto* Target = UAbilitySystemComponent::Find(Other.get());
                if (Other.get() == Actor || !Target || Target->GetAvatarActor() != Other.get()) {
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
    }
}
