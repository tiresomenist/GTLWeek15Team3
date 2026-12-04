#include "Engine/AbilitySystem/Examples/UDemoAttributeSet.h"

#include "Engine/AbilitySystem/UAbilitySystemComponent.h"
#include "Engine/AbilitySystem/GameplayTags.h"
#include "Engine/AActor.h"
#include "Core/Log/Log.h"
#include <algorithm>

namespace Engine {
    namespace {
        DEFINE_LOG_CATEGORY_STATIC(LogDemoAttributes, Log, All);
    }

    void UDemoAttributeSet::PreAttributeChange(const FGameplayAttribute& Attribute, float& NewValue) {
        PreAttributeBaseChange(Attribute, NewValue);
    }

    void UDemoAttributeSet::PreAttributeBaseChange(const FGameplayAttribute& Attribute, float& NewValue) const {
        if (Attribute == GetHealthAttribute()) {
            NewValue = std::clamp(NewValue, 0.f, std::max(0.f, GetMaxHealth()));
        } else if (Attribute == GetManaAttribute()) {
            NewValue = std::clamp(NewValue, 0.f, std::max(0.f, GetMaxMana()));
        } else if (Attribute == GetAttackPowerAttribute()) {
            NewValue = std::max(0.f, NewValue);
        }
    }

    void UDemoAttributeSet::PostAttributeBaseChange(const FGameplayAttribute& Attribute, float Old, float Value) const {
        const auto* ASC = GetOwningAbilitySystemComponent();
        if (Attribute == GetAttackPowerAttribute() && ASC && ASC->HasMatchingGameplayTag(TAG_Demo_State_Inspecting)) {
            MACAW_LOG(LogDemoAttributes, Log, "[PlayerLab][0] Base {} -> {}", Old, Value);
        }
    }

    void UDemoAttributeSet::PostAttributeChange(const FGameplayAttribute& Attribute, float Old, float Value) {
        const auto* ASC = GetOwningAbilitySystemComponent();
        if (Attribute == GetAttackPowerAttribute() && ASC && ASC->HasMatchingGameplayTag(TAG_Demo_State_Inspecting)) {
            MACAW_LOG(LogDemoAttributes, Log, "[PlayerLab][0] Current {} -> {}", Old, Value);
        }
    }

    void UDemoAttributeSet::PostGameplayEffectExecute(const FGameplayEffectModCallbackData& Data) {
        if (Data.EvaluatedAttribute != GetDamageAttribute()) {
            return;
        }
        const float Damage = GetDamage();
        InitDamage(0.f);
        const float Before = GetHealth();
        SetHealth(Data.Target.GetNumericAttributeBase(GetHealthAttribute()) - Damage);
        // A Health change delegate may itself have delivered lethal damage.
        if (Before > 0 && GetHealth() <= 0 && Data.Target.IsPlaying() &&
            !Data.Target.HasMatchingGameplayTag(TAG_Demo_State_Dead)) {
            FGameplayEventData Event;
            Event.Instigator = Data.EffectSpec.Instigator;
            Event.Target = CoreUObject::MakeObjectRef(Data.Target.GetAvatarActor());
            Event.EventMagnitude = Damage;
            Data.Target.HandleGameplayEvent(TAG_Demo_Event_Death, Event);
        }
    }
}
