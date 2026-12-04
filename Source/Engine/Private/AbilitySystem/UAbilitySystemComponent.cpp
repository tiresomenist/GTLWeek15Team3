#include "Engine/AbilitySystem/UAbilitySystemComponent.h"

#include "CoreUObject/Reflection/Cast.h"
#include "Engine/AActor.h"
#include "Engine/APawn.h"
#include "Engine/APlayerState.h"
#include "Engine/AbilitySystem/UGameplayCueManager.h"
#include "Engine/Audio/UAudioSubsystem.h"
#include "Engine/UWorld.h"
#include <cmath>

namespace Engine {
    UAbilitySystemComponent::UAbilitySystemComponent() {
        SetTickGroup(ETickingGroup::PrePhysics);
        GetPrimaryComponentTick().SetTickEnabled(true);
        SetEditorTickable(false);
    }

    UAbilitySystemComponent* UAbilitySystemComponent::Find(const AActor* Actor) {
        if (!Actor || Actor->IsPendingDestroy()) return nullptr;
        // 빙의된 폰은 플레이어 상태의 ASC로 연결. 일반 적과 독립된 데모 액터는 자신의 컴포넌트 사용
        if (const auto* Pawn = CoreUObject::Cast<APawn>(Actor)) {
            if (const APlayerState* State = Pawn->GetPlayerState()) {
                return State->GetAbilitySystemComponent();
            }
        }
        return Actor->GetComponentByClass<UAbilitySystemComponent>();
    }

    AActor* UAbilitySystemComponent::GetAvatarActor() const {
        return mAvatarActor.Get();
    }

    void UAbilitySystemComponent::SetAvatarActor(AActor* Avatar) {
        AActor* Previous = GetAvatarActor();
        if (Previous == Avatar || (Avatar != nullptr && (Avatar->IsPendingDestroy() || Avatar->GetWorld() != GetWorld()))) {
            return;
        }
        UWorld::FDispatchScope Scope{GetWorld()};
        if (Previous != nullptr) {
            // 기존 폰에 걸린 공격의 애니메이션 변수와 대기 중인 타격 알림을 이전 폰에서 해제
            CancelAbilities();
            Previous->GetOnAnimNotify().RemoveAll(this);
        }
        // 이전 대상에서 지속 연출을 거두고 새 대상에 남은 효과의 루프만 재연결
        // Cue 콜백에서 효과 목록을 변경할 수 있으므로 핸들과 Spec을 값으로 복사한 뒤 전달
        const auto UpdateCues = [this](EGameplayCueEvent Event) {
            const auto Effects = mActiveEffects;
            for (const auto& Effect : Effects) {
                if (FindActiveEffect(Effect.Handle)) {
                    InvokeGameplayCues(Effect.Spec, Effect.Handle, Event);
                }
            }
        };
        if (Previous != nullptr) {
            UpdateCues(EGameplayCueEvent::Removed);
        }
        mAvatarActor = Avatar;
        if (Avatar != nullptr) {
            Avatar->GetOnAnimNotify().AddDynamic(this, &UAbilitySystemComponent::HandleAnimNotify);
            UpdateCues(EGameplayCueEvent::WhileActive);
        }
    }

    bool UAbilitySystemComponent::IsPlaying() const {
        const AActor* Owner = GetOwner();
        // 빙의 중 가려진 NPC의 로컬 ASC는 정지. PlayerState는 아바타가 잠시 없어도 효과 시간과 상태 보관 유지
        return mState == EState::Playing && Owner != nullptr && !Owner->IsPendingDestroy()
            && (GetAvatarActor() != nullptr || Owner->IsA<APlayerState>());
    }

    void UAbilitySystemComponent::BeginPlay() {
        if (mState == EState::Playing) return;
        mState = EState::Playing;
        // NPC는 소유 액터가 곧 Avatar. PlayerState는 빙의 시점에만 실제 폰의 노티파이를 구독
        if (!GetOwner()->IsA<APlayerState>() && Find(GetOwner()) == this) {
            SetAvatarActor(GetOwner());
        }
    }

    void UAbilitySystemComponent::EndPlay() {
        if (mState != EState::Playing) return;
        mState = EState::EndingPlay;
        CancelAbilities();
        {
            FScopedEffectLock Lock{*this};
            for (size_t I = 0; I < mActiveEffects.size(); ++I) {
                RemoveActiveGameplayEffect(mActiveEffects[I].Handle);
            }
        }
        if (AActor* Avatar = GetAvatarActor()) {
            Avatar->GetOnAnimNotify().RemoveAll(this);
        }
        mAvatarActor = {};
        mEventTriggeredAbilities.clear();
        mAbilitySpecs.clear();
        mAnimatingAbility.clear();
        mGameplayEventDelegates.clear();
        mOnAbilityEnded.Clear();
        OnActiveEffectAdded.Clear();
        OnActiveEffectRemoved.Clear();
        mTags.Reset();
        mBlockedAbilityTags.Reset();
        mLooseCounts.clear();
        mAttributeChangeDelegates.clear();
        mAttributeSets.clear();
        // World subsystems survive EndPlay until Shutdown. Drop presentation state on Stop too.
        if (GetWorld() && GetWorld()->GetPlayState() == EWorldPlayState::Stopping) {
            if (auto* Cues = GetWorld()->GetSubsystem<UGameplayCueManager>()) Cues->ClearActiveCues();
            if (auto* Audio = GetWorld()->GetSubsystem<UAudioSubsystem>()) Audio->StopAllSounds();
        }
        mState = EState::Inactive;
    }

    void UAbilitySystemComponent::InitializeSet(UAttributeSet& Set) {
        Set.mOwner = this;
        for (const auto& Attribute : Set.GetAllAttributes()) {
            if (auto* Data = Attribute.GetGameplayAttributeData(Set)) Data->SetCurrentValue(Data->GetBaseValue());
        }
    }

    UAttributeSet* UAbilitySystemComponent::FindAttributeSetFor(const FGameplayAttribute& Attribute) const {
        if (!Attribute.IsValid()) return nullptr;
        for (auto& Set : mAttributeSets) {
            if (Set->IsA(Attribute.GetAttributeSetClass())) return Set.get();
        }
        return nullptr;
    }

    float UAbilitySystemComponent::GetNumericAttribute(const FGameplayAttribute& Attribute) const {
        auto* Set = FindAttributeSetFor(Attribute);
        return Set ? Attribute.GetGameplayAttributeData(*Set)->GetCurrentValue() : 0;
    }

    bool UAbilitySystemComponent::HasActiveModifierFor(const FGameplayAttribute& Attribute) const {
        for (const auto& Effect : mActiveEffects) {
            if (Effect.bPendingRemove || !Effect.Spec.Def) continue;
            for (const auto& Mod : Effect.Spec.Def->Modifiers) {
                if (Mod.Attribute == Attribute) return true;
            }
        }
        return false;
    }

    float UAbilitySystemComponent::GetNumericAttributeBase(const FGameplayAttribute& Attribute) const {
        auto* Set = FindAttributeSetFor(Attribute);
        return Set ? Attribute.GetGameplayAttributeData(*Set)->GetBaseValue() : 0;
    }

    void UAbilitySystemComponent::SetNumericAttributeBase(const FGameplayAttribute& Attribute, float Value) {
        auto* Set = FindAttributeSetFor(Attribute);
        if (!Set || !IsPlaying() || !std::isfinite(Value)) return;
        UWorld::FDispatchScope Scope{GetWorld()};
        Set->PreAttributeBaseChange(Attribute, Value);
        if (!IsPlaying() || !std::isfinite(Value)) return;
        auto* Data = Attribute.GetGameplayAttributeData(*Set);
        const float Old = Data->GetBaseValue();
        Data->SetBaseValue(Value);
        if (Old != Value) Set->PostAttributeBaseChange(Attribute, Old, Value);
        if (IsPlaying()) RecalculateAttribute(Attribute);
    }

    void UAbilitySystemComponent::SetCurrentValueAndNotify(const FGameplayAttribute& Attribute, float Value) {
        auto* Set = FindAttributeSetFor(Attribute);
        if (!Set || !IsPlaying()) return;
        Set->PreAttributeChange(Attribute, Value);
        if (!IsPlaying() || !std::isfinite(Value)) return;
        auto* Data = Attribute.GetGameplayAttributeData(*Set);
        const float Old = Data->GetCurrentValue();
        if (Old == Value) return;
        Data->SetCurrentValue(Value);
        Set->PostAttributeChange(Attribute, Old, Value);
        if (auto It = mAttributeChangeDelegates.find(Attribute); IsPlaying() && It != mAttributeChangeDelegates.end()) {
            It->second->Broadcast(Attribute, Old, Value);
        }
    }

    FOnAttributeChanged& UAbilitySystemComponent::GetGameplayAttributeValueChangeDelegate(const FGameplayAttribute& Attribute) {
        auto& Delegate = mAttributeChangeDelegates[Attribute];
        if (!Delegate) Delegate = std::make_unique<FOnAttributeChanged>();
        return *Delegate;
    }

    void UAbilitySystemComponent::AddLooseGameplayTag(const FGameplayTag& Tag) {
        if (!IsPlaying() || !Tag.IsValid()) return;
        UWorld::FDispatchScope Scope{GetWorld()};
        ++mLooseCounts[Tag];
        mTags.UpdateTagCount(Tag, 1);
    }

    void UAbilitySystemComponent::RemoveLooseGameplayTag(const FGameplayTag& Tag) {
        auto It = mLooseCounts.find(Tag);
        if (!IsPlaying() || It == mLooseCounts.end()) return;
        UWorld::FDispatchScope Scope{GetWorld()};
        if (--It->second == 0) mLooseCounts.erase(It);
        mTags.UpdateTagCount(Tag, -1);
    }

    FOnGameplayTagCountChanged& UAbilitySystemComponent::RegisterGameplayTagEvent(
        const FGameplayTag& Tag, EGameplayTagEventType Type) {
        return mTags.RegisterGameplayTagEvent(Tag, Type);
    }
}
