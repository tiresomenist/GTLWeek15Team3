#pragma once

#include "Engine/AbilitySystem/FGameplayEffectSpec.h"

namespace Engine {
    struct FActiveGameplayEffectHandle {
        Uint64 mId{};
        bool IsValid() const { return mId != 0; }
        bool operator==(const FActiveGameplayEffectHandle&) const = default;
        static FActiveGameplayEffectHandle New();
    };

    struct FActiveGameplayEffect {
        static constexpr float TimeEpsilon = 1e-4f;

        FActiveGameplayEffectHandle Handle;
        FGameplayEffectSpec Spec;
        float StartTime{};
        float Duration{-1.0f};
        float NextPeriodTime{};
        Int32 StackCount{1};
        bool bPendingRemove{};
        // 능력 회수·무기 교체 이후에도 기존 쿨다운을 맵 전환 대상으로 식별하기 위한 부여 시점 기록
        bool bIsAbilityCooldown{};

        float GetEndTime() const;
        bool IsExpired(float Now) const;
    };
}
