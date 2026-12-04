#include "Engine/AbilitySystem/CharacterBase/UCharacterBaseAttributeSet.h"

#include "Engine/AbilitySystem/UAbilitySystemComponent.h"
#include "Engine/AbilitySystem/GameplayTags.h"
#include "Engine/AActor.h"
#include <algorithm>

namespace Engine {
    void UCharacterBaseAttributeSet::PreAttributeChange(const FGameplayAttribute& Attribute, float& NewValue) {
        PreAttributeBaseChange(Attribute, NewValue);
    }

    void UCharacterBaseAttributeSet::PreAttributeBaseChange(const FGameplayAttribute& Attribute, float& NewValue) const {
        if (Attribute == GetHealthAttribute()) {
            NewValue = std::clamp(NewValue, 0.f, std::max(0.f, GetMaxHealth()));
        } else if (Attribute == GetMaxHealthAttribute()) {
            NewValue = std::max(0.f, NewValue);
        }
    }

    void UCharacterBaseAttributeSet::PostGameplayEffectExecute(const FGameplayEffectModCallbackData& Data) {
        if (Data.EvaluatedAttribute != GetDamageAttribute()) {
            return;
        }
        const float Damage = GetDamage();
        InitDamage(0.f);
        if (Damage <= 0.f) return;
        // Apply future defense mitigation here or in the GE execution, never both.
        const float Before = GetHealth();
        SetHealth(Data.Target.GetNumericAttributeBase(GetHealthAttribute()) - Damage);
        // A Health change delegate may itself have delivered lethal damage.
        if (Before > 0 && GetHealth() <= 0 && Data.Target.IsPlaying() &&
            !Data.Target.HasMatchingGameplayTag(TAG_State_Dead)) {
            FGameplayEventData Event;
            Event.Instigator = Data.EffectSpec.Instigator;
            Event.Target = CoreUObject::MakeObjectRef(Data.Target.GetAvatarActor());
            Event.EventMagnitude = Damage;
            Data.Target.AddLooseGameplayTag(TAG_State_Dead);
            Data.Target.HandleGameplayEvent(TAG_Event_Death, Event);
        }
    }
}
