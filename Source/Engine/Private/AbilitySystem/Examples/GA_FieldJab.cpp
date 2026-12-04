#include "Engine/AbilitySystem/Examples/GA_FieldJab.h"

#include "CoreUObject/Reflection/Cast.h"
#include "Engine/ACharacter.h"
#include "Engine/AbilitySystem/CharacterBase/GE_CharacterBase.h"
#include "Engine/AbilitySystem/GameplayTags.h"
#include "Engine/AbilitySystem/UAbilitySystemComponent.h"
#include "Engine/Component/USkeletalMeshComponent.h"

namespace Engine {
    GA_FieldJab::GA_FieldJab() {
        // 필드 그래프에 잽 재생 요청. 부모의 공격 중 재활성화 차단과 클립의 End 알림이 다음 입력의 허용 시점을 결정
        mAttackVariable = "WantsJab";
        // 연속 기본 공격을 시험할 수 있도록 베기에서 상속한 마나 비용과 별도 쿨다운 효과 해제
        CostGameplayEffectClass = nullptr;
        CooldownGameplayEffectClass = nullptr;
        // 부모가 검사하는 데모 사망 태그에 더해 공통 캐릭터 사망 상태에서도 잽 시작 차단
        ActivationBlockedTags.AddTag(TAG_State_Dead);
    }

    void GA_FieldJab::ApplyMeleeHit() {
        // Hit 알림 시점의 액터 중심 간 거리(미터)와 캐릭터 정면 기준 반각. 체력 40인 필드 망령은 두 번 적중 시 처치
        constexpr float Reach = 2.05f;
        constexpr float HalfAngleDegrees = 55.f;
        constexpr float Damage = 20.f;
        const FVector Origin = GetAvatarActor()->GetActorLocation();
        float NearestDistanceSquared = Reach * Reach;
        UAbilitySystemComponent* Nearest = nullptr;

        // 입력 당시의 표적을 고정하지 않고 손이 뻗은 프레임에 부채꼴 재조회. 한 번의 잽으로 앞뒤로 겹친 망령 여럿이 맞는 상황 방지
        for (const auto& Ref : FindMeleeTargets(Reach, HalfAngleDegrees)) {
            auto* Target = CoreUObject::Cast<ACharacter>(Ref.Get());
            auto* TargetASC = UAbilitySystemComponent::Find(Target);
            // 석관에서 대기 중인 망령도 ASC와 몬스터 태그를 보유. 등장 전에는 메시 숨김, 쓰러지는 중에는 사망 태그로 후보에서 제외
            if (!TargetASC || !TargetASC->IsPlaying() || !TargetASC->HasMatchingGameplayTag(TAG_Character_Monster)
                || TargetASC->HasMatchingGameplayTag(TAG_State_Dead) || !Target->GetMesh() || Target->GetMesh()->IsHiddenInGame()) {
                continue;
            }
            const float DistanceSquared = Origin.DistanceSquared(Target->GetActorLocation());
            if (DistanceSquared <= NearestDistanceSquared) {
                NearestDistanceSquared = DistanceSquared;
                Nearest = TargetASC;
            }
        }

        if (Nearest) {
            // 가장 가까운 한 대상에만 Data.Damage를 담은 공통 효과 전달. HitLocation은 피격 액터의 월드 위치
            // 체력 감소와 사망 이벤트 확정은 대상 GAS, 피격 모션과 처치 집계는 기존 망령·필드 스크립트의 책임
            auto Spec = MakeOutgoingGameplayEffectSpec(GE_CharacterBase_DecreaseHealth::StaticClass());
            Spec.SetSetByCallerMagnitude(TAG_Data_Damage, Damage);
            Spec.HitLocation = Nearest->GetAvatarActor()->GetActorLocation();
            Spec.bHasHitLocation = true;
            GetAbilitySystemComponent()->ApplyGameplayEffectSpecToTarget(Spec, Nearest);
        }
    }
}
