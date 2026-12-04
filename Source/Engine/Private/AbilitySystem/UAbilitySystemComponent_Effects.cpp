#include "Engine/AbilitySystem/UAbilitySystemComponent.h"

#include "Engine/AbilitySystem/UGameplayEffect.h"
#include "Engine/AbilitySystem/UGameplayEffectExecutionCalculation.h"
#include "Engine/AbilitySystem/GameplayTags.h"
#include "Engine/AActor.h"
#include "Engine/UWorld.h"
#include <algorithm>
#include <cmath>

namespace Engine {
    FGameplayEffectSpec UAbilitySystemComponent::MakeOutgoingSpec(const CoreUObject::UClass* Class, float Level) const {
        FGameplayEffectSpec Spec;
        Spec.Def = UGameplayEffect::GetDefault(Class);
        Spec.Level = Level;
        Spec.Instigator = CoreUObject::MakeObjectRef(GetOwner());
        // 상태를 소유하는 Instigator와 실제 타격·공간 연출의 출처인 Avatar 구분
        Spec.EffectCauser = CoreUObject::MakeObjectRef(GetAvatarActor());
        return Spec;
    }

    FActiveGameplayEffectHandle UAbilitySystemComponent::ApplyGameplayEffectSpecToTarget(
        const FGameplayEffectSpec& Spec, UAbilitySystemComponent* Target, bool* OutApplied) {
        if (OutApplied) *OutApplied = false;
        if (!IsPlaying() || !Target || GetWorld() != Target->GetWorld()) return {};
        return Target->ApplyGameplayEffectSpecToSelf(Spec, OutApplied);
    }

    FActiveGameplayEffectHandle UAbilitySystemComponent::ApplyGameplayEffectSpecToSelf(
        const FGameplayEffectSpec& Spec, bool* OutApplied) {
        if (OutApplied) *OutApplied = false;
        if (!IsPlaying() || !Spec.IsValid() || !Spec.Def->ApplicationTagRequirements.RequirementsMet(mTags)) return {};
        UWorld::FDispatchScope Scope{GetWorld()};
        FScopedEffectLock Lock{*this};
        const auto& Def = *Spec.Def;
        for (const auto& Mod : Def.Modifiers) {
            float Magnitude{};
            if (!FindAttributeSetFor(Mod.Attribute) || !Mod.ModifierMagnitude.Evaluate(Spec, Magnitude)) return {};
        }
        if (Def.DurationPolicy == EGameplayEffectDurationType::Instant) {
            const bool Applied = ExecuteSpec(Spec);
            if (OutApplied) *OutApplied = Applied;
            return {};
        }

        const float Now = GetWorld()->GetTimeSeconds();
        float Duration = -1;
        if (Def.DurationPolicy == EGameplayEffectDurationType::HasDuration &&
            (!Def.DurationMagnitude.Evaluate(Spec, Duration) || Duration <= 0 || !std::isfinite(Now + Duration))) return {};
        if (Def.Period > 0 && (Now + Def.Period <= Now || !std::isfinite(Now + Def.Period))) return {};

        if (Def.StackingType == EGameplayEffectStackingType::AggregateByTarget) {
            for (auto& Active : mActiveEffects) {
                if (Active.bPendingRemove || Active.Spec.Def != &Def) continue;
                const auto Handle = Active.Handle;
                if (Active.StackCount < Def.StackLimitCount) ++Active.StackCount;
                Active.StartTime = Now;
                if (OutApplied) *OutApplied = true;
                RecalculateModifiedAttributes(Def);
                return Handle;
            }
        }

        const auto Handle = FActiveGameplayEffectHandle::New();
        mActiveEffects.push_back({Handle, Spec, Now, Duration, Now + Def.Period});
        mActiveEffects.back().bIsAbilityCooldown = GrantsAbilityCooldown(Def);
        if (OutApplied) *OutApplied = true;
        mTags.UpdateTagCountDeferred(Def.GrantedTags, +1);
        mBlockedAbilityTags.UpdateTagCountDeferred(Def.BlockAbilityTags, +1);
        RecalculateModifiedAttributes(Def);
        mTags.BroadcastPendingEvents();
        mBlockedAbilityTags.BroadcastPendingEvents();
        if (IsPlaying() && FindActiveEffect(Handle)) CancelAbilities(&Def.CancelAbilityTags);
        if (IsPlaying() && FindActiveEffect(Handle) && Def.Period > 0 && Def.bExecutePeriodicEffectOnApplication) {
            ExecuteSpec(Spec, Handle);
        }
        if (IsPlaying() && FindActiveEffect(Handle)) InvokeGameplayCues(Spec, Handle, EGameplayCueEvent::OnActive);
        if (IsPlaying() && FindActiveEffect(Handle)) InvokeGameplayCues(Spec, Handle, EGameplayCueEvent::WhileActive);
        if (IsPlaying() && FindActiveEffect(Handle)) OnActiveEffectAdded.Broadcast(Handle);
        return Handle;
    }

    bool UAbilitySystemComponent::ExecuteSpec(const FGameplayEffectSpec& Spec, FActiveGameplayEffectHandle Handle) {
        auto Mods = Spec.Def->Modifiers;
        if (Spec.Def->Execution) {
            auto Object = Spec.Def->Execution->CreateInstance();
            if (!Object || !Object->IsA<UGameplayEffectExecutionCalculation>()) return false;
            UGameplayEffectExecutionCalculation::FOutput Output;
            static_cast<UGameplayEffectExecutionCalculation*>(Object.get())->Execute(
                Spec, Find(Spec.Instigator.Get()), *this, Output);
            if (!IsPlaying()) return false;
            Mods.insert(Mods.end(), Output.Modifiers.begin(), Output.Modifiers.end());
        }
        Core::TArray<float> Magnitudes(Mods.size());
        for (size_t I = 0; I < Mods.size(); ++I) {
            if (!FindAttributeSetFor(Mods[I].Attribute) ||
                !Mods[I].ModifierMagnitude.Evaluate(Spec, Magnitudes[I])) return false;
        }
        for (size_t I = 0; I < Mods.size() && IsPlaying(); ++I) {
            const auto& Mod = Mods[I];
            const auto& Attr = Mod.Attribute;
            const float Old = GetNumericAttributeBase(Attr);
            const float M = Magnitudes[I];
            float Value = Old;
            switch (Mod.ModifierOp) {
            case EGameplayModOp::AddBase:
            case EGameplayModOp::AddFinal: Value += M; break;
            case EGameplayModOp::MultiplyAdditive:
            case EGameplayModOp::MultiplyCompound: Value *= M; break;
            case EGameplayModOp::DivideAdditive:
                if (M == 0) continue;
                Value /= M;
                break;
            case EGameplayModOp::Override: Value = M; break;
            }
            if (!std::isfinite(Value)) continue;
            SetNumericAttributeBase(Attr, Value);
            if (IsPlaying()) FindAttributeSetFor(Attr)->PostGameplayEffectExecute({Spec, Attr, M, Old, *this});
        }
        if (IsPlaying()) InvokeGameplayCues(Spec, Handle, EGameplayCueEvent::Executed);
        return true;
    }

    UAbilitySystemComponent::FScopedEffectLock::~FScopedEffectLock() {
        if (--Owner.mScopeLockCount != 0) return;
        std::erase_if(Owner.mAbilitySpecs, [](const auto& Spec) { return Spec.bPendingRemove; });
        std::erase_if(Owner.mActiveEffects, [](const auto& Effect) { return Effect.bPendingRemove; });
    }

    FActiveGameplayEffect* UAbilitySystemComponent::FindActiveEffect(FActiveGameplayEffectHandle Handle) {
        for (auto& Effect : mActiveEffects) {
            if (Effect.Handle == Handle && !Effect.bPendingRemove) return &Effect;
        }
        return nullptr;
    }

    void UAbilitySystemComponent::RecalculateModifiedAttributes(const UGameplayEffect& Def) {
        if (Def.Period > 0) return; // Periodic modifiers execute on Base.
        for (const auto& Mod : Def.Modifiers) {
            if (!IsPlaying()) break;
            RecalculateAttribute(Mod.Attribute);
        }
    }

    bool UAbilitySystemComponent::RemoveActiveGameplayEffect(FActiveGameplayEffectHandle Handle, Int32 Stacks) {
        auto* Effect = FindActiveEffect(Handle);
        if (!Effect) return false;
        UWorld::FDispatchScope Scope{GetWorld()};
        FScopedEffectLock Lock{*this};
        const auto& Def = *Effect->Spec.Def;
        if (Stacks > 0 && Stacks < Effect->StackCount) {
            Effect->StackCount -= Stacks;
            RecalculateModifiedAttributes(Def);
            return true;
        }
        const auto RemovedSpec = Effect->Spec;
        Effect->bPendingRemove = true;
        mTags.UpdateTagCountDeferred(Def.GrantedTags, -1);
        mBlockedAbilityTags.UpdateTagCountDeferred(Def.BlockAbilityTags, -1);
        RecalculateModifiedAttributes(Def);
        mTags.BroadcastPendingEvents();
        mBlockedAbilityTags.BroadcastPendingEvents();
        InvokeGameplayCues(RemovedSpec, Handle, EGameplayCueEvent::Removed);
        OnActiveEffectRemoved.Broadcast(Handle);
        return true;
    }

    Int32 UAbilitySystemComponent::RemoveActiveEffectsWithGrantedTags(const FGameplayTagContainer& Tags) {
        UWorld::FDispatchScope Scope{GetWorld()};
        Core::TArray<FActiveGameplayEffectHandle> Handles;
        for (const auto& Effect : mActiveEffects) {
            if (!Effect.bPendingRemove && Effect.Spec.Def->GrantedTags.HasAny(Tags)) Handles.push_back(Effect.Handle);
        }
        Int32 Count{};
        for (const auto Handle : Handles) {
            if (RemoveActiveGameplayEffect(Handle)) ++Count;
        }
        return Count;
    }

    bool UAbilitySystemComponent::GrantsAbilityCooldown(const UGameplayEffect& Effect) const {
        // CheckCooldown과 같은 태그 관계로 판정. 프로젝트마다 다른 태그 이름·계층을 허용
        return std::ranges::any_of(mAbilitySpecs, [&Effect](const FGameplayAbilitySpec& Grant) {
            const auto* Tags{Grant.bPendingRemove ? nullptr : Grant.Instance->GetCooldownTags()};
            return Tags != nullptr && Effect.GrantedTags.HasAny(*Tags);
        });
    }

    void UAbilitySystemComponent::CopyTravelStateTo(UAbilitySystemComponent& Target) const {
        if (this == &Target) {
            return;
        }
        // 각 맵과 중간 사본은 별도의 Set을 소유. 반사 정보로 파생 Set의 속성만 복사해 델리게이트와 이전 소유자 참조 제외
        for (const auto& SourceSet : mAttributeSets) {
            const auto* Class{SourceSet->GetClass()};
            const auto Existing{std::ranges::find_if(Target.mAttributeSets, [Class](const auto& Set) {
                return Set->GetClass() == Class;
            })};
            UAttributeSet* Destination{};
            if (Existing != Target.mAttributeSets.end()) {
                Destination = Existing->get();
            } else {
                auto Object{Class->CreateInstance()};
                if (!Object) {
                    continue;
                }
                Destination = static_cast<UAttributeSet*>(Object.release());
                Destination->mOwner = &Target;
                Target.mAttributeSets.emplace_back(Destination);
            }
            for (const auto& Attribute : SourceSet->GetAllAttributes()) {
                *Attribute.GetGameplayAttributeData(*Destination) = *Attribute.GetGameplayAttributeData(*SourceSet);
            }
        }

        const float SourceTime{GetWorld() != nullptr ? GetWorld()->GetTimeSeconds() : 0.0f};
        const float TargetTime{Target.GetWorld() != nullptr ? Target.GetWorld()->GetTimeSeconds() : 0.0f};
        Core::TArray<FGameplayAttribute> Recalculate;
        for (const auto& Effect : mActiveEffects) {
            const auto& Def{*Effect.Spec.Def};
            // 쿨다운 효과가 스킬보다 먼저 부여된 경우도 현재 부여 목록에서 확인. 공격 중 태그와 전투 버프는 출발 월드에서 종료
            // 직접 만든 일시적 효과 정의는 생성자의 수명을 따르므로 월드를 넘길 수 있는 엔진의 클래스 기본 정의만 허용
            const bool CarryCooldown{!Effect.bPendingRemove && !Effect.IsExpired(SourceTime) &&
                (Effect.bIsAbilityCooldown || GrantsAbilityCooldown(Def)) && UGameplayEffect::GetDefault(Def.GetClass()) == &Def};
            if (!CarryCooldown) {
                if (Def.Period == 0.0f) {
                    for (const auto& Modifier : Def.Modifiers) {
                        if (std::ranges::find(Recalculate, Modifier.Attribute) == Recalculate.end()) {
                            Recalculate.push_back(Modifier.Attribute);
                        }
                    }
                }
                continue;
            }

            // 현재 위치·가해자 및 출발 핸들 제거. 로딩 중에는 월드 시간이 흐르지 않으며 목적지에서 남은 시간과 다음 펄스 간격을 이어서 사용
            FActiveGameplayEffect Restored{Effect};
            Restored.Handle = FActiveGameplayEffectHandle::New();
            Restored.bIsAbilityCooldown = true;
            Restored.StartTime = TargetTime + (Effect.StartTime - SourceTime);
            Restored.NextPeriodTime = TargetTime + (Effect.NextPeriodTime - SourceTime);
            Restored.Spec.Instigator = CoreUObject::MakeObjectRef(Target.GetWorld() != nullptr ? Target.GetOwner() : nullptr);
            Restored.Spec.EffectCauser = Restored.Spec.Instigator;
            Restored.Spec.bHasHitLocation = false;
            Restored.Spec.HitLocation = {};
            Target.mActiveEffects.push_back(std::move(Restored));
            // 스택 수가 아니라 활성 효과 하나당 태그 기여 한 번. 비용·첫 펄스·발동 연출을 재생하지 않고 기존 차단만 복원
            Target.mTags.UpdateTagCountDeferred(Def.GrantedTags, 1);
            Target.mBlockedAbilityTags.UpdateTagCountDeferred(Def.BlockAbilityTags, 1);
        }

        for (const auto& Attribute : Recalculate) {
            // 출발 버프가 보정한 Current를 영구 수치로 만들지 않도록 목적지에 남은 효과와 Base로 다시 산출
            Target.RecalculateAttribute(Attribute, false);
        }
        if (!Recalculate.empty()) {
            // 최대 체력처럼 다른 속성의 한도를 바꾸는 버프가 빠졌다면, 새 한도에 맞게 종속 속성의 기존 Base와 Current도 제한
            for (const auto& Set : Target.mAttributeSets) {
                for (const auto& Attribute : Set->GetAllAttributes()) {
                    auto* Data{Attribute.GetGameplayAttributeData(*Set)};
                    float Base{Data->GetBaseValue()};
                    float Current{Data->GetCurrentValue()};
                    Set->PreAttributeBaseChange(Attribute, Base);
                    Set->PreAttributeChange(Attribute, Current);
                    if (std::isfinite(Base) && std::isfinite(Current)) {
                        Data->SetBaseValue(Base);
                        Data->SetCurrentValue(Current);
                    }
                }
            }
        }
        if (HasMatchingGameplayTag(TAG_State_Dead) && !Target.HasMatchingGameplayTag(TAG_State_Dead)) {
            Target.mLooseCounts[TAG_State_Dead] = 1;
            Target.mTags.UpdateTagCount(TAG_State_Dead, 1);
        }
        Target.mTags.BroadcastPendingEvents();
        Target.mBlockedAbilityTags.BroadcastPendingEvents();
    }
}
