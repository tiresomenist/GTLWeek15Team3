#pragma once

#include "Asset/AI/UBTTaskNode.h"

namespace Engine {
    class UOssuaryWraithBrainComponent;

    /** @brief BT가 추적 태스크를 실행하는 동안 등장 완료를 기다리고 추적 Lua에 프레임 시간을 전달하는 리프 노드 */
    class FOssuaryWraithChaseTask final : public Asset::UBTTaskNode {
    public:
        explicit FOssuaryWraithChaseTask(UOssuaryWraithBrainComponent& Brain);
        /** @brief 다음 BT 틱부터 등장과 추적을 갱신하도록 태스크 유지 */
        Asset::EBTNodeResult ExecuteTask(const Asset::FBTTaskContext&) const override;
        /**
         * @param DeltaTime 현재 BT 틱이 추적 Lua에 전달할 한 프레임의 시간(초)
         * @return 등장 대기 중이거나 추적 Lua를 구동했으면 InProgress, 캐릭터·스크립트 참조나 실행 인스턴스를 확보하지 못하면 Failed 반환
         */
        Asset::EBTNodeResult TickTask(const Asset::FBTTaskContext&, float, float DeltaTime) const override;

    private:
        UOssuaryWraithBrainComponent& mBrain;
    };
}
