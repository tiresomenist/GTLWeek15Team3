#include "Engine/AbilitySystem/UAbilitySystemComponent.h"

#include "Core/Log/Log.h"
#include "Engine/UWorld.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace Engine {
    namespace {
        DEFINE_LOG_CATEGORY_STATIC(LogActiveEffect, Log, All);
    }

    void UAbilitySystemComponent::RecalculateAttribute(const FGameplayAttribute& Attribute, bool Notify) {
        double Base = GetNumericAttributeBase(Attribute);
        double Multiply = 1.0, Divide = 1.0, Compound = 1.0, Final = 0.0;
        Uint64 OverrideId = 0;
        float OverrideValue = 0.f;

        for (const auto& Effect : mActiveEffects) {
            // Periodic effects modify Base on execution, never Current on aggregation.
            if (Effect.bPendingRemove || Effect.Spec.Def->Period > 0.f) continue;
            const double Count = Effect.StackCount;
            for (const auto& Mod : Effect.Spec.Def->Modifiers) {
                if (Mod.Attribute != Attribute) continue;
                float Value{};
                if (!Mod.ModifierMagnitude.Evaluate(Effect.Spec, Value)) continue;
                switch (Mod.ModifierOp) {
                case EGameplayModOp::AddBase:          Base += Count * Value; break;
                case EGameplayModOp::MultiplyAdditive: Multiply += Count * (Value - 1.0); break;
                case EGameplayModOp::DivideAdditive:   Divide += Count * (Value - 1.0); break;
                case EGameplayModOp::MultiplyCompound: Compound *= std::pow(Value, Count); break;
                case EGameplayModOp::AddFinal:         Final += Count * Value; break;
                case EGameplayModOp::Override:
                    if (Effect.Handle.mId >= OverrideId) {
                        OverrideId = Effect.Handle.mId;
                        OverrideValue = Value;
                    }
                    break;
                }
            }
        }

        if (Divide <= 0.0) {
            MACAW_LOG(LogActiveEffect, Warning, "Non-positive divisor for '{}', using 1.", Attribute.GetName());
            Divide = 1.0;
        }
        const double Result = OverrideId ? OverrideValue : Base * Multiply / Divide * Compound + Final;
        if (!std::isfinite(Result) || std::abs(Result) > std::numeric_limits<float>::max()) {
            MACAW_LOG(LogActiveEffect, Error, "Aggregation overflow for '{}'.", Attribute.GetName());
            return;
        }
        const float Value{static_cast<float>(Result)};
        if (Notify) {
            SetCurrentValueAndNotify(Attribute, Value);
        } else if (auto* Set{FindAttributeSetFor(Attribute)}) {
            // 전환 중에는 다른 속성의 최대치도 함께 변할 수 있으므로 모든 합산값을 기록한 뒤 CopyTravelStateTo에서 제한 적용
            Attribute.GetGameplayAttributeData(*Set)->SetCurrentValue(Value);
        }
    }

    void UAbilitySystemComponent::Tick(float) {
        if (IsPlaying() && GetWorld()) ProcessActiveEffectTime(GetWorld()->GetTimeSeconds());
    }

    void UAbilitySystemComponent::ProcessActiveEffectTime(float Now) {
        if (!IsPlaying() || mProcessingTime || mActiveEffects.empty() || !std::isfinite(Now)) return;
        UWorld::FDispatchScope Scope{GetWorld()};
        FScopedEffectLock Lock{*this};
        mProcessingTime = true;

        Core::TArray<FActiveGameplayEffectHandle> Handles;
        const float Deadline = Now + FActiveGameplayEffect::TimeEpsilon;
        for (const auto& Effect : mActiveEffects) {
            if (Effect.bPendingRemove) continue;
            if (Effect.IsExpired(Now) || (Effect.Spec.Def->Period > 0.f && Effect.NextPeriodTime <= Deadline)) {
                Handles.push_back(Effect.Handle);
            }
        }
        for (const auto Handle : Handles) {
            while (IsPlaying()) {
                auto* Effect = FindActiveEffect(Handle);
                if (!Effect) break;

                const float Period = Effect->Spec.Def->Period;
                const float Due = Effect->NextPeriodTime;
                // Catch up after a long frame, excluding the expiry instant itself.
                if (Period > 0.f && Due <= Deadline && !Effect->IsExpired(Due)) {
                    const float Next = Due + Period;
                    if (Next <= Due) {
                        MACAW_LOG(LogActiveEffect, Warning, "Effect {} period cannot advance world time.", Handle.mId);
                        Effect->NextPeriodTime = std::numeric_limits<float>::infinity();
                    } else {
                        Effect->NextPeriodTime = Next;
                    }
                    // A callback may remove this effect or grow the active array.
                    const FGameplayEffectSpec Spec = Effect->Spec;
                    ExecuteSpec(Spec, Handle);
                    continue;
                }
                if (Effect->IsExpired(Now)) RemoveActiveGameplayEffect(Handle);
                break;
            }
        }
        mProcessingTime = false;
    }

    float UAbilitySystemComponent::GetCooldownTimeRemaining(const FGameplayTagContainer& Tags) {
        if (!IsPlaying() || !GetWorld()) return 0.f;
        UWorld::FDispatchScope Scope{GetWorld()};
        const float Now = GetWorld()->GetTimeSeconds();
        ProcessActiveEffectTime(Now);
        if (!IsPlaying()) return 0.f;
        float Remaining = 0.f;
        for (const auto& Effect : mActiveEffects) {
            if (!Effect.bPendingRemove && Effect.Spec.Def->GrantedTags.HasAny(Tags)) {
                Remaining = std::max(Remaining, Effect.GetEndTime() - Now);
            }
        }
        return Remaining;
    }
}
