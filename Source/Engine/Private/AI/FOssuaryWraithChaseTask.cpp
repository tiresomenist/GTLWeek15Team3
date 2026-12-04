#include "AI/FOssuaryWraithChaseTask.h"
#include "Engine/ACharacter.h"
#include "Engine/Component/ULuaScriptComponent.h"
#include "Engine/Component/UOssuaryWraithBrainComponent.h"

namespace Engine {
    FOssuaryWraithChaseTask::FOssuaryWraithChaseTask(UOssuaryWraithBrainComponent& Brain)
        : mBrain{Brain} {}

    Asset::EBTNodeResult FOssuaryWraithChaseTask::ExecuteTask(const Asset::FBTTaskContext&) const {
        return Asset::EBTNodeResult::InProgress;
    }

    Asset::EBTNodeResult FOssuaryWraithChaseTask::TickTask(const Asset::FBTTaskContext&, float, float DeltaTime) const {
        auto* Character = mBrain.mCharacter.Get();
        auto* Script = mBrain.mChaseScript.Get();
        if (!Character || !Script) {
            return Asset::EBTNodeResult::Failed;
        }
        if (!mBrain.FinishRise(*Character)) {
            return Asset::EBTNodeResult::InProgress;
        }
        // 포위 자리에 도착한 뒤에도 표적이 다시 움직일 수 있으므로 같은 태스크를 유지해 다음 프레임 추적 계속
        return Script->TickFromDriver(DeltaTime) ? Asset::EBTNodeResult::InProgress : Asset::EBTNodeResult::Failed;
    }
}
