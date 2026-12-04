#pragma once

#include "Engine/Component/UActorComponent.h"
#include "Engine/AbilitySystem/FActiveGameplayEffect.h"
#include "Engine/AbilitySystem/FGameplayCueTypes.h"
#include "Engine/AbilitySystem/FGameplayTagCountContainer.h"
#include "Engine/AbilitySystem/UAttributeSet.h"
#include "Engine/AbilitySystem/UGameplayAbility.h"
#include "Engine/AbilitySystem/FGameplayAbilitySpec.h"
#include "Engine/AbilitySystem/FGameplayEventData.h"
#include "CoreUObject/Reflection/NewObject.h"
#include "UAbilitySystemComponent.generated.h"

namespace Engine {
    using FOnAttributeChanged = CoreUObject::TDelegate<const FGameplayAttribute&, float, float>;

    UCLASS()
    class UAbilitySystemComponent : public UActorComponent {
        GENERATED_BODY()
    public:
        UAbilitySystemComponent();
        void BeginPlay() override;
        void EndPlay() override;
        void Tick(float DeltaTime) override;
        bool IsPlaying() const;
        // ASC 소유자는 상태를 보관하는 액터, Avatar는 실제 애니메이션과 공간 효과의 대상
        AActor* GetAvatarActor() const;
        void SetAvatarActor(AActor* Avatar);
        static UAbilitySystemComponent* Find(const AActor* Actor);

        bool HasAttributeSets() const { return !mAttributeSets.empty(); }

        template<class T> T* GetAttributeSet() const {
            for (const auto& Set : mAttributeSets) {
                if (Set->GetClass() == T::StaticClass()) return static_cast<T*>(Set.get());
            }
            return nullptr;
        }
        template<class T> T* InitAttributeSet() {
            if (mState == EState::EndingPlay) return nullptr;
            if (auto* Existing = GetAttributeSet<T>()) return Existing;
            auto Set = CoreUObject::NewObject<T>();
            if (!Set) return nullptr;
            auto* Result = Set.get();
            InitializeSet(*Set);
            mAttributeSets.push_back(std::move(Set));
            return Result;
        }

        UAttributeSet* FindAttributeSetFor(const FGameplayAttribute& Attribute) const;
        float GetNumericAttribute(const FGameplayAttribute& Attribute) const;
        bool HasActiveModifierFor(const FGameplayAttribute& Attribute) const;
        float GetNumericAttributeBase(const FGameplayAttribute& Attribute) const;
        void SetNumericAttributeBase(const FGameplayAttribute& Attribute, float Value);
        FOnAttributeChanged& GetGameplayAttributeValueChangeDelegate(const FGameplayAttribute& Attribute);

        // 새 PlayerState의 ASC로 속성과 남은 쿨다운을 한 번 복원. 월드 없는 중간 ASC에서는 시간 정지
        void CopyTravelStateTo(UAbilitySystemComponent& Target) const;

        bool HasMatchingGameplayTag(const FGameplayTag& Tag) const { return mTags.HasMatchingTag(Tag); }
        bool HasAnyMatchingGameplayTags(const FGameplayTagContainer& Tags) const { return mTags.HasAnyMatchingTags(Tags); }
        bool HasAllMatchingGameplayTags(const FGameplayTagContainer& Tags) const { return mTags.HasAllMatchingTags(Tags); }
        Int32 GetTagCount(const FGameplayTag& Tag) const { return mTags.GetTagCount(Tag); }
        void AddLooseGameplayTag(const FGameplayTag& Tag);
        void RemoveLooseGameplayTag(const FGameplayTag& Tag);
        FOnGameplayTagCountChanged& RegisterGameplayTagEvent(const FGameplayTag& Tag,
            EGameplayTagEventType Type = EGameplayTagEventType::NewOrRemoved);

        FGameplayEffectSpec MakeOutgoingSpec(const CoreUObject::UClass* EffectClass, float Level = 1) const;
        FActiveGameplayEffectHandle ApplyGameplayEffectSpecToSelf(const FGameplayEffectSpec& Spec, bool* OutApplied = nullptr);
        FActiveGameplayEffectHandle ApplyGameplayEffectSpecToTarget(const FGameplayEffectSpec& Spec,
            UAbilitySystemComponent* Target, bool* OutApplied = nullptr);

        bool RemoveActiveGameplayEffect(FActiveGameplayEffectHandle Handle, Int32 Stacks = -1);
        Int32 RemoveActiveEffectsWithGrantedTags(const FGameplayTagContainer& Tags);
        float GetCooldownTimeRemaining(const FGameplayTagContainer& Tags);

        CoreUObject::TDelegate<FActiveGameplayEffectHandle> OnActiveEffectAdded, OnActiveEffectRemoved;

        FGameplayAbilitySpecHandle GiveAbility(const CoreUObject::UClass* Class, float Level = 1);
        bool ClearAbility(FGameplayAbilitySpecHandle Handle);
        // Borrowed views. Store the handle across callbacks.
        FGameplayAbilitySpec* FindAbilitySpecFromHandle(FGameplayAbilitySpecHandle Handle);
        FGameplayAbilitySpec* FindAbilitySpecByTag(const FGameplayTag& Tag);
        EAbilityActivationResult TryActivateAbility(FGameplayAbilitySpecHandle Handle,
            const FGameplayEventData* TriggerEventData = nullptr);
        EAbilityActivationResult TryActivateAbilityByTag(const FGameplayTag& Tag);
        void CancelAbilities(const FGameplayTagContainer* WithTags = nullptr, UGameplayAbility* Ignore = nullptr);
        bool IsAbilityActive(const FGameplayTag& Tag) const;
        bool AreAbilityTagsBlocked(const FGameplayTagContainer& AbilityTags) const;
        CoreUObject::TDelegate<FGameplayAbilitySpecHandle, bool> mOnAbilityEnded;
        FOnGameplayEvent& GetGameplayEventDelegate(const FGameplayTag& Tag);
        Int32 HandleGameplayEvent(const FGameplayTag& Tag, const FGameplayEventData& Payload);
        void HandleAnimNotify(const Core::FString& NotifyName);
        void ExecuteGameplayCue(const FGameplayTag& Tag, const FGameplayCueParameters& Params = {});

    private:
        friend class UGameplayAbility;
        Core::TArray<FGameplayAbilitySpec> mAbilitySpecs;
        std::unordered_map<FGameplayTag, Core::TArray<FGameplayAbilitySpecHandle>> mEventTriggeredAbilities;
        std::unordered_map<Core::FString, FGameplayAbilitySpecHandle> mAnimatingAbility;
        std::unordered_map<FGameplayTag, std::unique_ptr<FOnGameplayEvent>> mGameplayEventDelegates;
        // Reentrant calls may append to arrays. Keep handles, never array references across callbacks.
        struct FScopedEffectLock {
            UAbilitySystemComponent& Owner;
            explicit FScopedEffectLock(UAbilitySystemComponent& ASC) : Owner{ASC} { ++Owner.mScopeLockCount; }
            ~FScopedEffectLock();
            FScopedEffectLock(const FScopedEffectLock&) = delete;
        };
        FActiveGameplayEffect* FindActiveEffect(FActiveGameplayEffectHandle Handle);
        bool GrantsAbilityCooldown(const UGameplayEffect& Effect) const;
        void ProcessActiveEffectTime(float Now);
        void RecalculateModifiedAttributes(const UGameplayEffect& Def);
        Core::TArray<FActiveGameplayEffect> mActiveEffects;
        Int32 mScopeLockCount{};
        bool mProcessingTime{};
        void InitializeSet(UAttributeSet& Set);
        void SetCurrentValueAndNotify(const FGameplayAttribute& Attribute, float Value);
        void RecalculateAttribute(const FGameplayAttribute& Attribute, bool Notify = true);
        bool ExecuteSpec(const FGameplayEffectSpec& Spec, FActiveGameplayEffectHandle Handle = {});
        void InvokeGameplayCues(const FGameplayEffectSpec& Spec, FActiveGameplayEffectHandle Handle,
            EGameplayCueEvent Event);

        enum class EState { Inactive, Playing, EndingPlay };
        EState mState{EState::Inactive};
        CoreUObject::TObjectRef<AActor> mAvatarActor{};
        Core::TArray<std::unique_ptr<UAttributeSet>> mAttributeSets;
        FGameplayTagCountContainer mTags, mBlockedAbilityTags;
        std::unordered_map<FGameplayTag, Int32> mLooseCounts;
        std::unordered_map<FGameplayAttribute, std::unique_ptr<FOnAttributeChanged>> mAttributeChangeDelegates;
    };
}
