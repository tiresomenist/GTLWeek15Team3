#include "Engine/AbilitySystem/UAbilitySystemComponent.h"

#include "Core/Log/Log.h"
#include "Engine/AActor.h"
#include "Engine/UWorld.h"

namespace Engine {
    namespace {
        DEFINE_LOG_CATEGORY_STATIC(LogGameplayEvent, Log, All);
    }

    Int32 UAbilitySystemComponent::HandleGameplayEvent(const FGameplayTag& Tag, const FGameplayEventData& Payload) {
        if (!IsPlaying() || !Tag.IsValid()) return 0;
        UWorld::FDispatchScope Scope{GetWorld()};
        FScopedEffectLock Lock{*this};
        FGameplayEventData Data = Payload;
        Data.EventTag = Tag;
        if (!Data.Target.Get()) Data.Target = CoreUObject::MakeObjectRef(GetAvatarActor());
        Int32 Activated{};
        for (auto Trigger = Data.EventTag; Trigger.IsValid() && IsPlaying(); Trigger = Trigger.RequestDirectParent()) {
            auto It = mEventTriggeredAbilities.find(Trigger);
            if (It == mEventTriggeredAbilities.end()) continue;
            const auto Handles = It->second;
            for (auto Handle : Handles) {
                const auto Result = TryActivateAbility(Handle, &Data);
                if (Result == EAbilityActivationResult::Success) ++Activated;
                else MACAW_LOG(LogGameplayEvent, Verbose, "Trigger {}: {}", Trigger.GetTagName().ToString(), ToString(Result));
            }
        }
        // Exact subscribers, including those installed by a trigger above.
        auto It = mGameplayEventDelegates.find(Data.EventTag);
        if (IsPlaying() && It != mGameplayEventDelegates.end()) It->second->Broadcast(Data);
        return Activated;
    }

    void UAbilitySystemComponent::HandleAnimNotify(const Core::FString& NotifyName) {
        const auto Tag = FGameplayTag::Find(NotifyName);
        if (!Tag.IsValid()) return;
        FGameplayEventData Data;
        Data.Instigator = CoreUObject::MakeObjectRef(GetAvatarActor());
        Data.Target = Data.Instigator;
        HandleGameplayEvent(Tag, Data);
    }

    bool SendGameplayEventToActor(AActor* Actor, const FGameplayTag& Tag, FGameplayEventData Payload) {
        auto* ASC = UAbilitySystemComponent::Find(Actor);
        if (!ASC || !ASC->IsPlaying() || !Tag.IsValid()) return false;
        ASC->HandleGameplayEvent(Tag, Payload);
        return true;
    }

    void UGameplayAbility::SendGameplayEvent(const FGameplayTag& Tag, FGameplayEventData Data) {
        if (!Data.Instigator.Get()) Data.Instigator = CoreUObject::MakeObjectRef(GetAvatarActor());
        SendGameplayEventToActor(GetAvatarActor(), Tag, std::move(Data));
    }

    FOnGameplayEvent& UAbilitySystemComponent::GetGameplayEventDelegate(const FGameplayTag& Tag) {
        auto& Delegate = mGameplayEventDelegates[Tag];
        if (!Delegate) Delegate = std::make_unique<FOnGameplayEvent>();
        return *Delegate;
    }
}
