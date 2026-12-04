-- 망령 한 기의 공격·피격 상태 관리. 추적 Lua는 시도 시점을 제공하고, 실제 체력 변경과 사망 확정은 GAS 담당
local Health = "UCharacterBaseAttributeSet.Health"
local MaxHealth = "UCharacterBaseAttributeSet.MaxHealth"
-- 예고는 좁은 정면(2.05m·좌우 30도)에서만 시작. 팔이 닿는 타격 시점에는 2.10m·좌우 55도로 재검사
local StartRange, HitRange = 2.05, 2.10
local StartDot, HitDot = math.cos(math.rad(30)), math.cos(math.rad(55))
local Damage, Rest = 8, 0.75
local Id, ASC, Mesh, Capsule, Path, TargetId, Cooldown
local Combat = { State = "Ready" }

local function InArc(Pawn, Range, MinDot)
    -- 캡슐 하단 높이 차가 0.8m를 넘으면 위아래 층으로 판정. 계단의 작은 단차는 허용
    local TargetCapsule = Pawn:GetComponentByClass("UCapsuleComponent")
    if not TargetCapsule then return false end
    local Feet, TargetFeet = Capsule:GetWorldBounds(), TargetCapsule:GetWorldBounds()
    local Offset = Pawn:GetActorLocation() - Actor:GetActorLocation()
    local Distance = math.sqrt(Offset.x ^ 2 + Offset.y ^ 2)
    if math.abs(Feet.z - TargetFeet.z) > 0.8 or Distance > Range then return false end
    -- 액터 정면과 표적까지의 수평 변위 내적을 거리 × 허용 각도의 코사인과 비교
    local Yaw = math.rad(Actor:GetActorTransform():GetRotator().Yaw)
    return Offset.x * math.cos(Yaw) + Offset.y * math.sin(Yaw) >= Distance * MinDot
end

local function DamageEffect(Pawn)
    if not Pawn:GetPlayerState() then return end
    local Target = Pawn:GetAbilitySystem()
    -- 체력 세트마다 피해 효과·입력 태그가 한 쌍. 두 세트를 모두 가진 Pawn은 공용 체력에만 피해 적용
    -- 사망 태그와 현재 체력을 함께 검사해 사망 이벤트 처리 중에도 새 타격 차단
    if Target:HasAttribute(Health) then
        if not Target:HasTag("State.Dead") and Target:GetCurrent(Health) > 0 then
            return "GE_CharacterBase_DecreaseHealth", "Data.Damage"
        end
    elseif Target:HasAttribute("UDemoAttributeSet.Health") and not Target:HasTag("Demo.State.Dead")
        and Target:GetCurrent("UDemoAttributeSet.Health") > 0 then
        return "GE_Demo_Damage", "Demo.Data.Damage"
    end
end

function Combat.TryAttack(Pawn)
    if Combat.State ~= "Ready" or Cooldown > 0 or not InArc(Pawn, StartRange, StartDot) then return end
    if not DamageEffect(Pawn) then return end
    -- 예고를 시작한 Pawn의 UUID 저장. 타격 전에 빙의가 바뀌면 새 Pawn에 이전 휘두름이 맞는 현상 방지
    -- 경로의 대기 입력·속도 해제. 추적 Lua는 Windup 동안 선회를 건너뛰어 플레이어가 본 공격 방향 유지
    Combat.State, TargetId = "Windup", Pawn.UUID
    Path:CancelPathMove(true)
    Mesh:RestartAnimGraphPlayer("Wraith Attack")
    Mesh:SetAnimGraphBool("Attacking", true)
end

function Combat.CancelSwing()
    if Combat.State == "Windup" then
        -- BT 중단·표적 교체는 첫 그래프 평가 전에도 발생 가능. 대기 중인 타격권 폐기 후 1초간 다음 예고 유예
        Combat.State, TargetId, Cooldown = "Ready", nil, 1.0
        Mesh:SetAnimGraphBool("Attacking", false)
    end
end

local function Die()
    -- 먼저 Dead로 전환해 이미 대기열에 들어온 타격 알림 차단. 사망 클립 재생 중에도 통행할 수 있도록 캡슐 즉시 해제
    Combat.State, TargetId = "Dead", nil
    Path:CancelPathMove(true)
    Capsule:SetCollisionEnabled(CollisionEnabled.NoCollision)
    Mesh:SetAnimGraphBool("Attacking", false)
    Mesh:SetAnimGraphBool("HitReacting", false)
    Mesh:SetAnimGraphBool("Dead", true)

    -- GAS 사망 이벤트와 리로드 때 발견한 기존 사망 태그 모두 같은 UUID로 필드에 통보
    -- 중복 여부와 점수는 석관 목록을 가진 필드에서 판정. 망령 한 기의 전투 상태는 이 스크립트 소관
    local Encounter = World.OssuaryEncounter
    if Encounter then
        Encounter.RecordDeath(Id)
    end
end

local function OnHealthChanged(Old, New)
    -- 체력 회복과 등장 중에는 경직 생략. 체력이 0인 치명타는 GAS의 Event.Death로 처리해 피격·사망 모션 중복 방지
    if New >= Old or New <= 0 or Combat.State == "Dead" or not Mesh:IsAnimGraphPlayerFinished("Wraith Rise") then return end
    -- 피격이 이전 공격의 표적 예약을 취소하므로, 남아 있는 타격 알림만으로 공격을 재개할 수 없는 상태
    Combat.State, TargetId = "Hit", nil
    Path:CancelPathMove(true)
    Mesh:SetAnimGraphBool("Attacking", false)
    Mesh:RestartAnimGraphPlayer("Wraith Hit")
    Mesh:SetAnimGraphBool("HitReacting", true)
end

function BeginPlay()
    Id, ASC = Actor.UUID, Actor:GetAbilitySystem()
    Mesh, Capsule = Actor:GetSkeletalMeshComponent(), Actor:GetComponentByClass("UCapsuleComponent")
    Path = Actor:GetComponentByClass("UPathFollowingComponent")
    World.OssuaryCombat = World.OssuaryCombat or {}
    local Previous = World.OssuaryCombat[Id]
    -- 액터 UUID로 같은 망령의 이전 인스턴스 조회. 예고 도중에는 잠근 표적을, 타격 이후에는 이미 소비한 Recover 상태를 인계
    if Previous then
        Combat.State, TargetId, Cooldown = Previous.State, Previous.TargetId, Previous.Cooldown
    else
        Cooldown = 1.0
    end
    World.OssuaryCombat[Id] = Combat
    -- 최대 체력이 0인 첫 시작에만 40으로 초기화. 스크립트 교체 시 살아 있는 망령의 남은 체력과 사망 태그 보존
    if ASC:GetBase(MaxHealth) == 0 then
        ASC:ApplyEffectToSelf("GE_CharacterBase_Init", { ["Data.MaxHealth"] = 40 })
    end
    if not ASC:HasTag("Character.Monster") then ASC:AddLooseTag("Character.Monster") end
    ASC:OnAttributeChanged(Health, OnHealthChanged)
    ASC:OnGameplayEvent("Event.Death", Die)
    -- 구독을 새로 건 시점에는 과거 이벤트가 재전달되지 않으므로 이미 확정된 사망 태그로 상태 동기화
    if ASC:HasTag("State.Dead") then Die() end
end

function OnAnimNotify(Name)
    if Name ~= "WraithMeleeHit" or Combat.State ~= "Windup" then return end
    -- 한 휘두름에 타격권 하나. 거리 검사와 GAS 호출보다 먼저 Recover로 전환해 빗나감·중복 알림·동기 콜백 모두에서 재타격 차단
    local LockedTarget = TargetId
    Combat.State, TargetId = "Recover", nil
    Mesh:SetAnimGraphBool("Attacking", false)
    local Pawn = World.GetPlayerPawn()
    -- 예고 때 잠근 Pawn이 타격 순간에도 사거리와 정면 범위 안에 있어야 적중. 예고 후 회피한 경우 피해 없이 회복 진행
    if not Pawn or Pawn.UUID ~= LockedTarget or not InArc(Pawn, HitRange, HitDot) then return end
    local Effect, Key = DamageEffect(Pawn)
    if Effect then ASC:ApplyEffectToTarget(Pawn, Effect, { [Key] = Damage }) end
end

function Tick(DeltaTime)
    -- 경직·공격 클립 종료 시점부터 0.75초 재공격 대기. Ready 동안만 시간을 차감해 모션 재생 시간과 분리
    if Combat.State == "Ready" then
        Cooldown = math.max(0, Cooldown - DeltaTime)
    elseif Combat.State == "Hit" and Mesh:IsAnimGraphPlayerFinished("Wraith Hit") then
        Mesh:SetAnimGraphBool("HitReacting", false)
        Combat.State, Cooldown = "Ready", Rest
    elseif (Combat.State == "Windup" or Combat.State == "Recover") and Mesh:IsAnimGraphPlayerFinished("Wraith Attack") then
        -- 타격 알림을 받지 못한 공격도 클립이 끝나면 표적 해제. 별도 타이머로 피해를 보충하지 않고 다음 공격 허용
        Mesh:SetAnimGraphBool("Attacking", false)
        Combat.State, TargetId, Cooldown = "Ready", nil, Rest
    end
end

function EndPlay(Reloading)
    if Reloading then
        -- 같은 월드의 새 인스턴스가 표적과 남은 대기 시간을 복원할 수 있도록 기존 전투 표에 기록
        Combat.TargetId, Combat.Cooldown = TargetId, Cooldown
        return
    end
    -- 실제 종료 시 월드 참조 반납. GAS 구독은 Lua 런타임이 함께 해제
    if Id then World.OssuaryCombat[Id] = nil end
    if Mesh and Mesh:IsValid() then
        Mesh:SetAnimGraphBool("Attacking", false)
        Mesh:SetAnimGraphBool("HitReacting", false)
    end
end
