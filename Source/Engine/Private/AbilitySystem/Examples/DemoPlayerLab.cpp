#include "Engine/AbilitySystem/Examples/DemoPlayerLab.h"
#include "Engine/AbilitySystem/Examples/UDemoAttributeSet.h"
#include "Engine/AbilitySystem/GameplayTags.h"
#include "Engine/AbilitySystem/UAbilitySystemComponent.h"
#include "Engine/AbilitySystem/Examples/GE_Demo.h"
#include "Engine/ATestCharacter.h"
#include "Engine/ULevel.h"
#include "Engine/UWorld.h"
#include "CoreUObject/Reflection/Cast.h"
#include "Core/Input.h"
#include "Core/Log/Log.h"
#include <algorithm>

namespace Engine {
    namespace {
        DEFINE_LOG_CATEGORY_STATIC(LogPlayerLab, Log, All);

        void ConfigurePower(UGameplayEffect& GE, EGameplayModOp Op, float Magnitude) {
            GE.DurationPolicy = EGameplayEffectDurationType::Infinite;
            GE.Modifiers.push_back({UDemoAttributeSet::GetAttackPowerAttribute(), Op,
                                    FGameplayEffectMagnitude::Constant(Magnitude)});
        }

        bool CanInspectPower(const UAbilitySystemComponent& ASC, char Key) {
            const auto Power = UDemoAttributeSet::GetAttackPowerAttribute();
            if (ASC.HasActiveModifierFor(Power) || ASC.GetNumericAttributeBase(Power) != 20.f) {
                MACAW_LOG(LogPlayerLab, Log, "[PlayerLab][{}] Requires Base 20 and no active AttackPower GE. Wait or restart PIE.", Key);
                return false;
            }
            return true;
        }

        void InspectChanges(UAbilitySystemComponent& ASC) {
            if (ASC.HasMatchingGameplayTag(TAG_Demo_State_Focus) || ASC.HasMatchingGameplayTag(TAG_Demo_State_Sealed) ||
                ASC.HasMatchingGameplayTag(TAG_Demo_State_Dead)) {
                MACAW_LOG(LogPlayerLab, Log, "[PlayerLab][0] Requires no Focus, Seal or Death");
                return;
            }
            const auto Power = UDemoAttributeSet::GetAttackPowerAttribute();
            const float Base = ASC.GetNumericAttributeBase(Power);
            ASC.AddLooseGameplayTag(TAG_Demo_State_Inspecting);
            const auto Added = ASC.OnActiveEffectAdded.Add([](FActiveGameplayEffectHandle) {
                MACAW_LOG(LogPlayerLab, Log, "[PlayerLab][0] Active GE added");
            });
            const auto Removed = ASC.OnActiveEffectRemoved.Add([](FActiveGameplayEffectHandle) {
                MACAW_LOG(LogPlayerLab, Log, "[PlayerLab][0] Active GE removed");
            });
            const auto Spec = ASC.MakeOutgoingSpec(GE_Demo_Focus::StaticClass());
            const auto Handle = ASC.ApplyGameplayEffectSpecToSelf(Spec);
            if (Handle.IsValid()) {
                ASC.ApplyGameplayEffectSpecToSelf(Spec);
                ASC.RemoveActiveGameplayEffect(Handle, 1);
                ASC.SetNumericAttributeBase(Power, Base + 1.f);
                ASC.SetNumericAttributeBase(Power, Base);
                ASC.RemoveActiveGameplayEffect(Handle);
            }
            ASC.OnActiveEffectRemoved.Remove(Removed);
            ASC.OnActiveEffectAdded.Remove(Added);
            ASC.RemoveLooseGameplayTag(TAG_Demo_State_Inspecting);
        }

        void CompareModifiers(UAbilitySystemComponent& ASC) {
            const auto Power = UDemoAttributeSet::GetAttackPowerAttribute();
            auto Sample = [&](const char* Name, const CoreUObject::UClass* First, const CoreUObject::UClass* Second) {
                const auto A = ASC.ApplyGameplayEffectSpecToSelf(ASC.MakeOutgoingSpec(First));
                const auto B = ASC.ApplyGameplayEffectSpecToSelf(ASC.MakeOutgoingSpec(Second));
                MACAW_LOG(LogPlayerLab, Log, "[PlayerLab][3] {} Base={} Current={}",
                    Name, ASC.GetNumericAttributeBase(Power), ASC.GetNumericAttribute(Power));
                ASC.RemoveActiveGameplayEffect(B);
                ASC.RemoveActiveGameplayEffect(A);
            };
            Sample("AddBase", GE_Demo_AddBase::StaticClass(), GE_Demo_MultiplyAdditive::StaticClass());
            Sample("MultiplyAdditive", GE_Demo_MultiplyAdditive::StaticClass(), GE_Demo_MultiplyAdditive::StaticClass());
            Sample("DivideAdditive", GE_Demo_DivideAdditive::StaticClass(), GE_Demo_DivideAdditive::StaticClass());
            Sample("MultiplyCompound", GE_Demo_MultiplyCompound::StaticClass(), GE_Demo_MultiplyCompound::StaticClass());
            Sample("AddFinal", GE_Demo_AddFinal::StaticClass(), GE_Demo_MultiplyAdditive::StaticClass());
            Sample("Override", GE_Demo_Override::StaticClass(), GE_Demo_MultiplyAdditive::StaticClass());
            MACAW_LOG(LogPlayerLab, Log, "[PlayerLab][3] Restored={}", ASC.GetNumericAttribute(Power));
        }
    }

    GE_Demo_AddBase::GE_Demo_AddBase() {
        ConfigurePower(*this, EGameplayModOp::AddBase, 10.f);
    }
    GE_Demo_MultiplyAdditive::GE_Demo_MultiplyAdditive() {
        ConfigurePower(*this, EGameplayModOp::MultiplyAdditive, 1.5f);
    }
    GE_Demo_DivideAdditive::GE_Demo_DivideAdditive() {
        ConfigurePower(*this, EGameplayModOp::DivideAdditive, 1.5f);
    }
    GE_Demo_MultiplyCompound::GE_Demo_MultiplyCompound() {
        ConfigurePower(*this, EGameplayModOp::MultiplyCompound, 1.5f);
    }
    GE_Demo_AddFinal::GE_Demo_AddFinal() {
        ConfigurePower(*this, EGameplayModOp::AddFinal, 10.f);
    }
    GE_Demo_Override::GE_Demo_Override() {
        ConfigurePower(*this, EGameplayModOp::Override, 50.f);
    }

    GE_Demo_Focus::GE_Demo_Focus() {
        ConfigurePower(*this, EGameplayModOp::AddBase, 5.f);
        StackingType = EGameplayEffectStackingType::AggregateByTarget;
        StackLimitCount = 3;
        GrantedTags.AddTag(TAG_Demo_State_Focus);
        ApplicationTagRequirements.IgnoreTags.AddTag(TAG_Demo_State_Sealed);
        ApplicationTagRequirements.IgnoreTags.AddTag(TAG_Demo_State_Dead);
    }

    GE_Demo_Recovery::GE_Demo_Recovery() {
        DurationPolicy = EGameplayEffectDurationType::HasDuration;
        DurationMagnitude = FGameplayEffectMagnitude::Constant(3.25f);
        Period = 1.f;
        bExecutePeriodicEffectOnApplication = false;
        Execution = UDemoManaExecution::StaticClass();
        AssetTags.AddTag(TAG_Demo_Effect_Recovery);
        ApplicationTagRequirements.RequireTags.AddTag(TAG_Demo_State_Focus);
        GrantedTags.AddTag(TAG_Demo_State_Recovering);
        BlockAbilityTags.AddTag(TAG_Demo_Ability_Attack);
        GameplayCues.push_back(TAG_Demo_GameplayCue_Recovery);
    }

    void UDemoManaExecution::Execute(const FGameplayEffectSpec&, UAbilitySystemComponent*,
                                     UAbilitySystemComponent& Target, FOutput& Out) const {
        const auto* Stats = Target.GetAttributeSet<UDemoAttributeSet>();
        if (!Stats || Target.HasMatchingGameplayTag(TAG_Demo_State_Dead)) return;
        const float Gain = std::clamp(Stats->GetMaxMana() - Stats->GetMana(), 0.f, 5.f);
        Out.Modifiers.push_back({UDemoAttributeSet::GetManaAttribute(), EGameplayModOp::AddBase,
                                 FGameplayEffectMagnitude::Constant(Gain)});
        MACAW_LOG(LogPlayerLab, Log, "[PlayerLab][Recovery] Gain={}", Gain);
    }

    GC_Demo_Recovery::GC_Demo_Recovery() {
        GameplayCueTag = TAG_Demo_GameplayCue_Recovery;
        ApplicationEffects.SoundPath = "Audio/HitSlash.wav";
        LoopingEffects.ParticleTemplatePath = "Particles/P_Stun.masset";
        LoopingEffects.bAttachToTarget = true;
        RemovalEffects.SoundPath = "Audio/HitSlash.wav";
    }

    GA_Demo_Recover::GA_Demo_Recover() {
        AbilityTags.AddTag(TAG_Demo_Ability_Recover);
        ActivationRequiredTags.AddTag(TAG_Demo_State_Focus);
        ActivationBlockedTags.AddTag(TAG_Demo_State_Dead);
        ActivationBlockedTags.AddTag(TAG_Demo_State_Stunned);
        ActivationBlockedTags.AddTag(TAG_Demo_State_Recovering);
        CancelAbilitiesWithTag.AddTag(TAG_Demo_Ability_Attack);
    }

    void GA_Demo_Recover::ActivateAbility(const FGameplayEventData*) {
        const auto Serial = GetActivationSerial();
        const bool Applied = CommitAbility() && IsActive() && GetActivationSerial() == Serial &&
            ApplyGameplayEffectToOwner(GE_Demo_Recovery::StaticClass()).IsValid();
        if (!IsActive() || GetActivationSerial() != Serial) return;
        if (Applied) EndAbility();
        else CancelAbility();
    }

    void LogDemoPlayerLabStats(UAbilitySystemComponent* ASC, const char* Phase) {
        if (!ASC || !ASC->IsPlaying()) return;
        auto* Caster = CoreUObject::Cast<ATestCharacter>(ASC->GetAvatarActor());
        if (!Caster || !Caster->mEnableGASPlayerLab) return;
        auto* Stats = ASC->GetAttributeSet<UDemoAttributeSet>();
        if (!Stats || !Caster || !Caster->GetWorld()) return;
        MACAW_LOG(LogPlayerLab, Log, "[PlayerLab][{}] {} HP={} Mana={}",
            Phase, Caster->GetName(), Stats->GetHealth(), Stats->GetMana());
        for (const auto* Level : Caster->GetWorld()->GetActiveLevels()) {
            if (!Level) continue;
            for (const auto& Actor : Level->GetActors()) {
                if (!Actor || Actor.get() == Caster) continue;
                auto* Target = UAbilitySystemComponent::Find(Actor.get());
                if (Target && Target->GetAvatarActor() != Actor.get()) {
                    continue;
                }
                auto* Set = Target ? Target->GetAttributeSet<UDemoAttributeSet>() : nullptr;
                if (Set) {
                    MACAW_LOG(LogPlayerLab, Log, "[PlayerLab][{}] {} HP={}",
                        Phase, Actor->GetName(), Set->GetHealth());
                }
            }
        }
    }

    void SetupDemoPlayerLab(UAbilitySystemComponent& ASC) {
        auto* Stats = ASC.GetAttributeSet<UDemoAttributeSet>();
        if (Stats == nullptr || Stats->mPlayerLabBound) {
            return;
        }
        Stats->mPlayerLabBound = true;
        ASC.GiveAbility(GA_Demo_Recover::StaticClass());
        ASC.GetGameplayEventDelegate(TAG_Demo_Event_Attack_Resolved).Add([&ASC](const FGameplayEventData&) {
            LogDemoPlayerLabStats(&ASC, "Hit");
        });
        ASC.mOnAbilityEnded.Add([](FGameplayAbilitySpecHandle Handle, bool Cancelled) {
            MACAW_LOG(LogPlayerLab, Log, "[PlayerLab] Ability {} {}", Handle.mId, Cancelled ? "Cancelled" : "Ended");
        });
        ASC.GetGameplayAttributeValueChangeDelegate(UDemoAttributeSet::GetManaAttribute()).Add(
            [](const FGameplayAttribute&, float Old, float Value) {
                MACAW_LOG(LogPlayerLab, Log, "[PlayerLab] Mana {} -> {}", Old, Value);
            });
        ASC.RegisterGameplayTagEvent(TAG_Demo_State_Recovering, EGameplayTagEventType::NewOrRemoved).Add(
            [](const FGameplayTag&, Int32 Count) {
                MACAW_LOG(LogPlayerLab, Log, "[PlayerLab] Recovering count={}", Count);
            });
        ASC.RegisterGameplayTagEvent(TAG_Demo_State_Sealed, EGameplayTagEventType::AnyCountChange).Add(
            [](const FGameplayTag&, Int32 Count) {
                MACAW_LOG(LogPlayerLab, Log, "[PlayerLab] Sealed count={}", Count);
            });
        MACAW_LOG(LogPlayerLab, Log, "[PlayerLab] F Attack | 1 Power | 2 Stun | 3 Compare | 4 Focus | 5 Recover");
        MACAW_LOG(LogPlayerLab, Log, "[PlayerLab] 6 Stop Recovery | 7 Toggle Recover Ability | 8 Cue only | 9 Seal | 0 Inspect");
    }

    void InputDemoPlayerLab(UAbilitySystemComponent& ASC, const Core::FInput& Input) {
        auto Pressed = [&](char Key) {
            return Input.WasPressed(static_cast<Core::EKey>(Key), Core::EInputRoute::Game);
        };
        if (Pressed('1')) {
            const auto Buff = ASC.ApplyGameplayEffectSpecToSelf(ASC.MakeOutgoingSpec(GE_Demo_PowerUp::StaticClass()));
            MACAW_LOG(LogPlayerLab, Log, "[PlayerLab][1] PowerUp={} AttackPower={}",
                Buff.IsValid() ? "Applied" : "Failed", ASC.GetNumericAttribute(UDemoAttributeSet::GetAttackPowerAttribute()));
        }
        if (Pressed('2')) {
            const auto Stun = ASC.ApplyGameplayEffectSpecToSelf(ASC.MakeOutgoingSpec(GE_Demo_Stun::StaticClass()));
            MACAW_LOG(LogPlayerLab, Log, "[PlayerLab][2] Stun={}", Stun.IsValid() ? "Applied" : "Failed");
        }
        if (Pressed('0') && CanInspectPower(ASC, '0')) InspectChanges(ASC);
        if (Pressed('3') && CanInspectPower(ASC, '3')) CompareModifiers(ASC);
        if (Pressed('4')) {
            const auto Handle = ASC.ApplyGameplayEffectSpecToSelf(ASC.MakeOutgoingSpec(GE_Demo_Focus::StaticClass()));
            MACAW_LOG(LogPlayerLab, Log, "[PlayerLab][4] Focus={} Count={} Power={}",
                Handle.IsValid() ? "Applied" : "Rejected", ASC.GetTagCount(TAG_Demo_State_Focus),
                ASC.GetNumericAttribute(UDemoAttributeSet::GetAttackPowerAttribute()));
        }
        if (Pressed('5')) {
            const auto Result = ASC.TryActivateAbilityByTag(TAG_Demo_Ability_Recover);
            MACAW_LOG(LogPlayerLab, Log, "[PlayerLab][5] Recover={}", ToString(Result));
        }
        if (Pressed('6')) {
            FGameplayTagContainer Tags;
            Tags.AddTag(TAG_Demo_State_Recovering);
            const auto Removed = ASC.RemoveActiveEffectsWithGrantedTags(Tags);
            MACAW_LOG(LogPlayerLab, Log, "[PlayerLab][6] Removed={} Power={}", Removed,
                ASC.GetNumericAttribute(UDemoAttributeSet::GetAttackPowerAttribute()));
        }
        if (Pressed('7')) {
            if (auto* Spec = ASC.FindAbilitySpecByTag(TAG_Demo_Ability_Recover)) ASC.ClearAbility(Spec->Handle);
            else ASC.GiveAbility(GA_Demo_Recover::StaticClass());
            MACAW_LOG(LogPlayerLab, Log, "[PlayerLab][7] Recover granted={}",
                ASC.FindAbilitySpecByTag(TAG_Demo_Ability_Recover) != nullptr);
        }
        if (Pressed('8')) {
            ASC.ExecuteGameplayCue(TAG_Demo_GameplayCue_Hit_Slash);
            MACAW_LOG(LogPlayerLab, Log, "[PlayerLab][8] Cue only");
        }
        if (Pressed('9')) {
            if (ASC.GetTagCount(TAG_Demo_State_Sealed) < 2) ASC.AddLooseGameplayTag(TAG_Demo_State_Sealed);
            else {
                ASC.RemoveLooseGameplayTag(TAG_Demo_State_Sealed);
                ASC.RemoveLooseGameplayTag(TAG_Demo_State_Sealed);
            }
        }
    }
}
