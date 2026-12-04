#include "Engine/AbilitySystem/UGameplayAbility.h"

#include "CoreUObject/Reflection/Cast.h"
#include "Engine/AbilitySystem/UAbilitySystemComponent.h"
#include "Engine/ACharacter.h"
#include "Engine/Component/USkeletalMeshComponent.h"
#include "Engine/UWorld.h"

#include <algorithm>

namespace Engine {
    FGameplayAbilitySpecHandle FGameplayAbilitySpecHandle::New() {
        static Uint64 LastId{};
        return {++LastId};
    }

    const char* ToString(EAbilityActivationResult Result) {
        switch (Result) {
        case EAbilityActivationResult::Success:          return "Success";
        case EAbilityActivationResult::NotGranted:       return "NotGranted";
        case EAbilityActivationResult::AlreadyActive:    return "AlreadyActive";
        case EAbilityActivationResult::InvalidOwner:     return "InvalidOwner";
        case EAbilityActivationResult::TagsBlocked:      return "TagsBlocked";
        case EAbilityActivationResult::TagsMissing:      return "TagsMissing";
        case EAbilityActivationResult::OnCooldown:       return "OnCooldown";
        case EAbilityActivationResult::CannotAffordCost: return "CannotAffordCost";
        default: return "Failed";
        }
    }

    EAbilityActivationResult UGameplayAbility::CanActivateAbility() const {
        using Result = EAbilityActivationResult;
        if (!mOwner || !mOwner->IsPlaying() || !GetAvatarActor() || GetAvatarActor()->IsPendingDestroy()) {
            return Result::InvalidOwner;
        }
        if (mOwner->HasAnyMatchingGameplayTags(ActivationBlockedTags)
            || mOwner->AreAbilityTagsBlocked(AbilityTags)) return Result::TagsBlocked;
        if (!mOwner->HasAllMatchingGameplayTags(ActivationRequiredTags)) return Result::TagsMissing;
        if (!CheckCooldown()) return Result::OnCooldown;
        if (!CheckCost()) return Result::CannotAffordCost;
        return Result::Success;
    }

    const FGameplayTagContainer* UGameplayAbility::GetCooldownTags() const {
        if (!CooldownGameplayEffectClass) return nullptr;
        const auto* Def = UGameplayEffect::GetDefault(CooldownGameplayEffectClass);
        return Def ? &Def->GrantedTags : nullptr;
    }

    bool UGameplayAbility::CheckCooldown() const {
        const auto* Tags = GetCooldownTags();
        return !Tags || (mOwner && !mOwner->HasAnyMatchingGameplayTags(*Tags));
    }

    float UGameplayAbility::GetCooldownTimeRemaining() const {
        const auto* Tags = GetCooldownTags();
        return mOwner && Tags ? mOwner->GetCooldownTimeRemaining(*Tags) : 0.f;
    }

    bool UGameplayAbility::CheckCost() const {
        if (!CostGameplayEffectClass) return true;
        const auto* Grant = mOwner ? mOwner->FindAbilitySpecFromHandle(mHandle) : nullptr;
        if (!Grant) return false;
        const auto Cost = MakeOutgoingGameplayEffectSpec(CostGameplayEffectClass, Grant->Level);
        if (!Cost.IsValid()) return false;
        // As in UE, each AddBase modifier checks Current independently.
        for (const auto& Mod : Cost.Def->Modifiers) {
            if (Mod.ModifierOp != EGameplayModOp::AddBase) continue;
            float Value{};
            if (!mOwner->FindAttributeSetFor(Mod.Attribute)
                || !Mod.ModifierMagnitude.Evaluate(Cost, Value)
                || mOwner->GetNumericAttribute(Mod.Attribute) + Value < 0) return false;
        }
        return true;
    }

    bool UGameplayAbility::CommitAbility() {
        if (!mActive || !mOwner || !mOwner->IsPlaying() || !CheckCooldown() || !CheckCost()) return false;
        UWorld::FDispatchScope Scope{mOwner->GetWorld()};
        UAbilitySystemComponent::FScopedEffectLock Lock{*mOwner};
        const auto* Grant = mOwner->FindAbilitySpecFromHandle(mHandle);
        if (!Grant) return false;
        const float Level = Grant->Level;
        const Uint64 Serial = mActivationSerial;
        for (const auto* Class : {CooldownGameplayEffectClass, CostGameplayEffectClass}) {
            if (!Class) continue;
            bool Applied = false;
            mOwner->ApplyGameplayEffectSpecToSelf(MakeOutgoingGameplayEffectSpec(Class, Level), &Applied);
            // An effect or its callbacks may cancel this activation.
            if (!Applied || !mActive || !mOwner->IsPlaying() || mActivationSerial != Serial) return false;
        }
        return true;
    }

    AActor* UGameplayAbility::GetAvatarActor() const {
        return mOwner ? mOwner->GetAvatarActor() : nullptr;
    }

    FGameplayEffectSpec UGameplayAbility::MakeOutgoingGameplayEffectSpec(const CoreUObject::UClass* Class, float Level) const {
        return mOwner ? mOwner->MakeOutgoingSpec(Class, Level) : FGameplayEffectSpec{};
    }

    FActiveGameplayEffectHandle UGameplayAbility::ApplyGameplayEffectToOwner(const CoreUObject::UClass* Class, float Level) {
        if (!mOwner) return {};
        return mOwner->ApplyGameplayEffectSpecToSelf(MakeOutgoingGameplayEffectSpec(Class, Level));
    }

    FOnGameplayEvent& UGameplayAbility::EventDelegate(const FGameplayTag& Tag) {
        return mOwner->GetGameplayEventDelegate(Tag);
    }

    FOnGameplayTagCountChanged& UGameplayAbility::TagDelegate(const FGameplayTag& Tag, EGameplayTagEventType Type) {
        return mOwner->RegisterGameplayTagEvent(Tag, Type);
    }

    namespace {
        USkeletalMeshComponent* FindMesh(AActor* Actor) {
            if (!Actor) return nullptr;
            if (auto* Character = CoreUObject::Cast<ACharacter>(Actor)) return Character->GetMesh();
            for (const auto& Component : Actor->GetComponents()) {
                if (auto* Mesh = CoreUObject::Cast<USkeletalMeshComponent>(Component.get())) return Mesh;
            }
            return nullptr;
        }
    }

    bool UGameplayAbility::SetAnimationStateInt(const Core::FString& Variable, Int32 Value) {
        if (!mActive || !mOwner || !mOwner->IsPlaying()) {
            return false;
        }

        Engine::USkeletalMeshComponent* Mesh = FindMesh(GetAvatarActor());
        return Mesh != nullptr && Mesh->SetAnimGraphInt(Variable, Value);
    }

    bool UGameplayAbility::SetAnimationStateBool(const Core::FString& Variable, bool Value) {
        if (!mActive || !mOwner || !mOwner->IsPlaying()) return false;
        auto& Owners = mOwner->mAnimatingAbility;
        const auto Owner = Owners.find(Variable);
        if (!Value && Owner != Owners.end() && Owner->second != mHandle) return false;
        auto* Mesh = FindMesh(GetAvatarActor());
        if (!Mesh || !Mesh->SetAnimGraphBool(Variable, Value)) return false;
        if (Value) {
            Owners.insert_or_assign(Variable, mHandle);
            if (std::ranges::find(mOwnedAnimationBools, Variable) == mOwnedAnimationBools.end()) {
                mOwnedAnimationBools.push_back(Variable);
            }
        } else {
            Owners.erase(Variable);
            std::erase(mOwnedAnimationBools, Variable);
        }
        return true;
    }

    void UGameplayAbility::EndInternal(bool bWasCancelled) {
        if (!mActive || mEnding) return;
        UWorld::FDispatchScope Scope{mOwner->GetWorld()};
        UAbilitySystemComponent::FScopedEffectLock Lock{*mOwner};
        mEnding = true;
        mActive = false;
        for (auto* Delegate : mEventSubscriptions) Delegate->RemoveAll(this);
        for (auto* Delegate : mTagSubscriptions) Delegate->RemoveAll(this);
        mEventSubscriptions.clear();
        mTagSubscriptions.clear();

        for (const auto& Variable : mOwnedAnimationBools) {
            auto& Owners = mOwner->mAnimatingAbility;
            const auto Owner = Owners.find(Variable);
            if (Owner == Owners.end() || Owner->second != mHandle) continue;
            if (auto* Mesh = FindMesh(GetAvatarActor())) Mesh->SetAnimGraphBool(Variable, false);
            Owners.erase(Owner);
        }
        mOwnedAnimationBools.clear();
        mOwner->mTags.UpdateTagCountDeferred(ActivationOwnedTags, -1);
        mOwner->mBlockedAbilityTags.UpdateTagCountDeferred(BlockAbilitiesWithTag, -1);
        mOwner->mTags.BroadcastPendingEvents();
        mOwner->mBlockedAbilityTags.BroadcastPendingEvents();
        OnEndAbility(bWasCancelled);
        mOwner->mOnAbilityEnded.Broadcast(mHandle, bWasCancelled);
        mEnding = false;
    }
}
