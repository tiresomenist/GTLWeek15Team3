#ifdef _DEBUG

#include "Engine/AbilitySystem/FGameplayTagCountContainer.h"
#include "Engine/AbilitySystem/FGameplayAbilitySpec.h"
#include "Engine/AbilitySystem/GameplayTags.h"
#include "Engine/AbilitySystem/CharacterBase/GE_CharacterBase.h"
#include "Engine/AbilitySystem/CharacterBase/UCheckCharacterAttributeSet.h"
#include "Engine/AbilitySystem/UAbilitySystemComponent.h"
#include "Engine/AbilitySystem/UGameplayAbility.h"
#include "Engine/AbilitySystem/Examples/UDemoAttributeSet.h"
#include "Engine/AbilitySystem/Examples/GE_Demo.h"
#include "CoreUObject/Reflection/UClass.h"
#include "Asset/FAssetManager.h"
#include "Engine/ATestCharacter.h"
#include "Engine/AActor.h"
#include "Engine/APawn.h"
#include "Engine/APlayerController.h"
#include "Engine/APlayerState.h"
#include "Engine/Particles/ParticleAssets.h"
#include "Engine/FWorldContext.h"
#include "Engine/UWorld.h"
#include "../FLuaRuntime.h"
#include <cmath>
#include <cstdio>

#define GAS_CHECK(Expr) do { if (!(Expr)) { std::printf("[GAS] FAIL %d: %s\n", __LINE__, #Expr); return false; } } while (false)

namespace Engine {
    bool RunGameplayTagSelfTest() {
        const FGameplayTag Parent = TAG_Demo_Ability_Attack;
        const FGameplayTag Child = TAG_Demo_Ability_Attack_Melee;
        FGameplayTagContainer OnlyChild, OnlyParent;
        OnlyChild.AddTag(Child);
        OnlyParent.AddTag(Parent);
        if (!OnlyChild.HasTag(Parent) || OnlyParent.HasTag(Child) ||
            OnlyChild.HasTagExact(Parent) || !OnlyChild.HasTagExact(Child) ||
            !Child.MatchesTag(Parent) || Parent.MatchesTag(Child) ||
            Child.MatchesTagExact(Parent)) return false;
        std::puts("[GAS] Demo tags PASS child matches parent, reverse and exact parent rejected");
        const FGameplayTag Stun = TAG_Demo_State_Stunned;
        const FGameplayTag State = FGameplayTag::Find("Demo.State");
        FGameplayTagContainer Tags;
        Tags.AddTag(Stun);
        Tags.AddTag(Stun);
        if (!Stun.MatchesTag(State) || State.MatchesTag(Stun) || !Tags.HasTag(State) ||
            Tags.HasTagExact(State) || Tags.GetTags().size() != 1 || Tags.HasAny({}) || !Tags.HasAll({}) ||
            !FGameplayTag::Find("Demo.Event.Attack.Hit").IsValid() || FGameplayTag::Find("Foo").IsValid()) return false;

        FGameplayTagCountContainer Counts;
        Core::TArray<Int32> Edges, Changes;
        Counts.RegisterGameplayTagEvent(Stun, EGameplayTagEventType::NewOrRemoved)
            .Add([&](const FGameplayTag&, Int32 Count) { Edges.push_back(Count); });
        Counts.RegisterGameplayTagEvent(State, EGameplayTagEventType::AnyCountChange)
            .Add([&](const FGameplayTag&, Int32 Count) { Changes.push_back(Count); });
        Counts.UpdateTagCount(Stun, 1);
        Counts.UpdateTagCount(Stun, 1);
        Counts.UpdateTagCount(Stun, -1);
        if (!Counts.HasMatchingTag(Stun) || Counts.GetTagCount(State) != 1 ||
            Counts.GetExplicitTagCount(State) != 0) return false;
        Counts.UpdateTagCount(Stun, -1);
        if (Edges != Core::TArray<Int32>{1, 0} || Changes != Core::TArray<Int32>{1, 2, 1, 0}) return false;
        std::puts("[GAS] Tags PASS hierarchy, lookup, counts=1,2,1,0 edges=1,0");
        return true;
    }

    static UAbilitySystemComponent* SpawnCombatant(UWorld* World) {
        auto* Actor = World->SpawnActor(AActor::StaticClass());
        if (!Actor || !Actor->AddComponent(CoreUObject::NewObject<UAbilitySystemComponent>())) return nullptr;
        auto* ASC = UAbilitySystemComponent::Find(Actor);
        if (!ASC || !ASC->InitAttributeSet<UDemoAttributeSet>()) return nullptr;
        return ASC;
    }

    class UCheckAttributeChanges final : public UDemoAttributeSet {
    public:
        using ReflectionOwner = UCheckAttributeChanges;
        static CoreUObject::UClass* StaticClass() {
            static CoreUObject::UClass Class{"UCheckAttributeChanges", sizeof(UCheckAttributeChanges),
                UDemoAttributeSet::StaticClass(), []() -> std::unique_ptr<CoreUObject::UObject> {
                    return std::make_unique<UCheckAttributeChanges>();
                }};
            return &Class;
        }
        CoreUObject::UClass* GetClass() const override { return StaticClass(); }
        mutable int BaseCalls{};
        int CurrentCalls{};
        mutable float PreviousBase{}, NewBase{};
        void PreAttributeChange(const FGameplayAttribute& Attr, float& Value) override {
            UDemoAttributeSet::PreAttributeChange(Attr, Value);
            if (Attr == GetAttackPowerAttribute() && Value > 25.f) Value = 25.f;
        }
        void PostAttributeBaseChange(const FGameplayAttribute& Attr, float Old, float Value) const override {
            if (Attr == GetAttackPowerAttribute()) {
                ++BaseCalls;
                PreviousBase = Old;
                NewBase = Value;
            }
        }
        void PostAttributeChange(const FGameplayAttribute& Attr, float, float) override {
            if (Attr == GetAttackPowerAttribute()) ++CurrentCalls;
        }
    };

    static bool CheckAttributeChanges() {
        FWorldContext Context{EWorldType::PIE};
        auto* World = Context.GetWorld();
        GAS_CHECK(World);
        auto* Actor = World->SpawnActor(AActor::StaticClass());
        GAS_CHECK(Actor && Actor->AddComponent(CoreUObject::NewObject<UAbilitySystemComponent>()));
        auto* ASC = UAbilitySystemComponent::Find(Actor);
        GAS_CHECK(ASC);
        auto* Stats = ASC->InitAttributeSet<UCheckAttributeChanges>();
        GAS_CHECK(Stats && World->BeginPlay());
        const auto Buff = ASC->ApplyGameplayEffectSpecToSelf(ASC->MakeOutgoingSpec(GE_Demo_PowerUp::StaticClass()));
        GAS_CHECK(Buff.IsValid() && Stats->GetAttackPower() == 25 && Stats->BaseCalls == 0 && Stats->CurrentCalls == 1);
        Stats->SetAttackPower(22);
        GAS_CHECK(Stats->PreviousBase == 20 && Stats->NewBase == 22 && Stats->GetAttackPower() == 25);
        Stats->SetAttackPower(22);
        GAS_CHECK(Stats->BaseCalls == 1 && Stats->CurrentCalls == 1);
        ASC->RemoveActiveGameplayEffect(Buff);
        GAS_CHECK(Stats->GetAttackPower() == 22 && Stats->BaseCalls == 1 && Stats->CurrentCalls == 2);
        Stats->SetAttackPower(18);
        GAS_CHECK(Stats->GetAttackPower() == 18 && Stats->BaseCalls == 2 && Stats->CurrentCalls == 3);
        World->EndPlay();
        std::puts("[GAS] Attribute callbacks PASS current-only, base-only, unchanged, both");
        return true;
    }

    static bool CheckInstant() {
        FWorldContext Context{EWorldType::PIE};
        auto* World = Context.GetWorld();
        GAS_CHECK(World);
        auto* ASC = SpawnCombatant(World);
        GAS_CHECK(ASC);
        auto* Stats = ASC->GetAttributeSet<UDemoAttributeSet>();
        const auto Health = UDemoAttributeSet::GetHealthAttribute();
        GAS_CHECK(Health.IsValid() && Health.GetName() == "Health");
        GAS_CHECK(Stats->DebugCheckHealthAddress());
        GAS_CHECK(Stats->GetAllAttributes().size() == 6);
        World->BeginPlay();
        GAS_CHECK(ASC->IsPlaying() && Stats->GetHealth() == 100);
        auto Damage = ASC->MakeOutgoingSpec(GE_Demo_Damage::StaticClass());
        bool Applied{};
        ASC->ApplyGameplayEffectSpecToSelf(Damage, &Applied);
        GAS_CHECK(!Applied && Stats->GetHealth() == 100);
        Damage.SetSetByCallerMagnitude(TAG_Demo_Data_Damage, 20);
        const auto Handle = ASC->ApplyGameplayEffectSpecToSelf(Damage, &Applied);
        GAS_CHECK(Applied && !Handle.IsValid());
        GAS_CHECK(Stats->GetDamage() == 0 && Stats->GetHealth() == 80 && ASC->GetNumericAttributeBase(Health) == 80);
        World->EndPlay();
        std::puts("[GAS] PIE PASS Health address=member, attributes=6, missing value rejected, Base/Current=100->80");
        return true;
    }

    static bool CheckCharacterBase() {
        UGameplayEffect Bonus;
        Bonus.DurationPolicy = EGameplayEffectDurationType::Infinite;
        const auto Health = UCharacterBaseAttributeSet::GetHealthAttribute();
        int Deaths = 0;
        bool DeadAtEvent = false;
        FWorldContext Context{EWorldType::PIE};
        auto* World = Context.GetWorld();
        auto* Actor = World->SpawnActor(AActor::StaticClass());
        GAS_CHECK(Actor && Actor->AddComponent(CoreUObject::NewObject<UAbilitySystemComponent>()));
        auto* ASC = UAbilitySystemComponent::Find(Actor);
        GAS_CHECK(ASC && World->BeginPlay());
        auto* Stats = ASC->InitAttributeSet<UCheckCharacterAttributeSet>();
        GAS_CHECK(Stats);
        ASC->AddLooseGameplayTag(TAG_Character_Boss);
        Stats->SetGroggy(7.f);
        Stats->SetMaxHealth(50.f);
        Stats->SetHealth(35.f);
        auto Init = ASC->MakeOutgoingSpec(GE_CharacterBase_Init::StaticClass());
        bool Applied = true;
        ASC->ApplyGameplayEffectSpecToSelf(Init, &Applied);
        GAS_CHECK(!Applied && Stats->GetHealth() == 35.f && Stats->GetMaxHealth() == 50.f);
        Init.SetSetByCallerMagnitude(TAG_Data_MaxHealth, 100.f);
        ASC->ApplyGameplayEffectSpecToSelf(Init, &Applied);
        GAS_CHECK(Applied);
        GAS_CHECK(Stats->GetMaxHealth() == 100.f && ASC->GetNumericAttributeBase(Stats->GetMaxHealthAttribute()) == 100.f);
        GAS_CHECK(Stats->GetHealth() == 100.f && ASC->GetNumericAttributeBase(Health) == 100.f);
        auto Damage = ASC->MakeOutgoingSpec(GE_CharacterBase_DecreaseHealth::StaticClass());
        Damage.SetSetByCallerMagnitude(TAG_Data_Damage, 20.f);
        ASC->ApplyGameplayEffectSpecToSelf(Damage);
        GAS_CHECK(Stats->GetHealth() == 80.f && ASC->GetNumericAttributeBase(Health) == 80.f);
        GAS_CHECK(Stats->GetGroggy() == 7.f && Stats->GetDamage() == 0.f);
        std::puts("[GAS] CharacterBase Init/Derived PASS Override 35->100->80 Groggy=7");

        auto Spec = ASC->MakeOutgoingSpec(GE_CharacterBase_Init::StaticClass());
        Spec.Def = &Bonus;
        for (auto Op : {EGameplayModOp::AddBase, EGameplayModOp::Override}) {
            Stats->SetHealth(0.f);
            Bonus.Modifiers.clear();
            Bonus.Modifiers.push_back({Health, Op, FGameplayEffectMagnitude::Constant(100.f)});
            const auto Handle = ASC->ApplyGameplayEffectSpecToSelf(Spec);
            GAS_CHECK(Handle.IsValid() && Stats->GetHealth() == 100.f);
            ASC->ApplyGameplayEffectSpecToSelf(Damage);
            GAS_CHECK(ASC->GetNumericAttributeBase(Health) == 0.f && Stats->GetHealth() == 100.f);
            ASC->RemoveActiveGameplayEffect(Handle);
            GAS_CHECK(Stats->GetHealth() == 0.f);
        }
        Stats->SetHealth(60.f);
        Bonus.Modifiers.clear();
        Bonus.Modifiers.push_back({Health, EGameplayModOp::AddBase, FGameplayEffectMagnitude::Constant(10.f)});
        const auto Handle = ASC->ApplyGameplayEffectSpecToSelf(Spec);
        GAS_CHECK(Handle.IsValid() && Stats->GetHealth() == 70.f);
        ASC->ApplyGameplayEffectSpecToSelf(Damage);
        GAS_CHECK(ASC->GetNumericAttributeBase(Health) == 40.f && Stats->GetHealth() == 50.f);
        ASC->RemoveActiveGameplayEffect(Handle);
        GAS_CHECK(Stats->GetHealth() == 40.f);
        std::puts("[GAS] CharacterBase Infinite PASS Add/Override 0/100; bonus Current 70->50->40");

        ASC->GetGameplayEventDelegate(TAG_Event_Death).Add([&, ASC](const FGameplayEventData& Event) {
            ++Deaths;
            DeadAtEvent = ASC->GetTagCount(TAG_State_Dead) == 1 && Event.EventMagnitude == 60.f;
        });
        Damage.SetSetByCallerMagnitude(TAG_Data_Damage, 60.f);
        ASC->ApplyGameplayEffectSpecToSelf(Damage);
        GAS_CHECK(Stats->GetHealth() == 0.f && Deaths == 1 && DeadAtEvent);
        ASC->ApplyGameplayEffectSpecToSelf(Damage);
        GAS_CHECK(Deaths == 1 && ASC->GetTagCount(TAG_State_Dead) == 1 && Stats->GetDamage() == 0.f);
        ASC->RemoveLooseGameplayTag(TAG_State_Dead);
        Init.SetSetByCallerMagnitude(TAG_Data_MaxHealth, 1000.f);
        ASC->ApplyGameplayEffectSpecToSelf(Init, &Applied);
        GAS_CHECK(Applied && Stats->GetHealth() == 1000.f && Stats->GetMaxHealth() == 1000.f);
        GAS_CHECK(ASC->GetNumericAttributeBase(Health) == 1000.f && !ASC->HasMatchingGameplayTag(TAG_State_Dead));
        Damage.SetSetByCallerMagnitude(TAG_Data_Damage, 1000.f);
        ASC->ApplyGameplayEffectSpecToSelf(Damage);
        ASC->ApplyGameplayEffectSpecToSelf(Damage);
        GAS_CHECK(Deaths == 2 && ASC->GetTagCount(TAG_State_Dead) == 1);
        World->EndPlay();
        std::puts("[GAS] CharacterBase Death PASS missing Init rejected, revive HP=1000 Death=2");
        return true;
    }

    static bool CheckDamageWithHealthModifier() {
        UGameplayEffect Bonus;
        Bonus.DurationPolicy = EGameplayEffectDurationType::Infinite;
        const auto Health = UDemoAttributeSet::GetHealthAttribute();
        Bonus.Modifiers.push_back({Health, EGameplayModOp::AddBase, FGameplayEffectMagnitude::Constant(10.f)});
        FWorldContext Context{EWorldType::PIE};
        auto* World = Context.GetWorld();
        auto* ASC = SpawnCombatant(World);
        GAS_CHECK(ASC && World->BeginPlay());
        ASC->SetNumericAttributeBase(Health, 60.f);
        auto Spec = ASC->MakeOutgoingSpec(GE_Demo_PowerUp::StaticClass());
        Spec.Def = &Bonus;
        const auto Handle = ASC->ApplyGameplayEffectSpecToSelf(Spec);
        GAS_CHECK(Handle.IsValid() && ASC->GetNumericAttribute(Health) == 70.f);
        auto Damage = ASC->MakeOutgoingSpec(GE_Demo_Damage::StaticClass());
        Damage.SetSetByCallerMagnitude(TAG_Demo_Data_Damage, 20.f);
        ASC->ApplyGameplayEffectSpecToSelf(Damage);
        GAS_CHECK(ASC->GetNumericAttributeBase(Health) == 40.f && ASC->GetNumericAttribute(Health) == 50.f);
        ASC->RemoveActiveGameplayEffect(Handle);
        GAS_CHECK(ASC->GetNumericAttribute(Health) == 40.f);
        World->EndPlay();
        std::puts("[GAS] Health bonus PASS Base 60->40 Current 70->50->40");
        return true;
    }

    static bool CheckAggregation() {
        FWorldContext Context{EWorldType::PIE};
        auto* World = Context.GetWorld();
        auto* ASC = SpawnCombatant(World);
        GAS_CHECK(ASC && World->BeginPlay());
        const auto Power = UDemoAttributeSet::GetAttackPowerAttribute();
        ASC->SetNumericAttributeBase(Power, 100);
        auto Matches = [&](float Expected) {
            return ASC->GetNumericAttribute(Power) == Expected && ASC->GetNumericAttributeBase(Power) == 100;
        };
        const auto Add = ASC->ApplyGameplayEffectSpecToSelf(ASC->MakeOutgoingSpec(GE_Demo_PowerUp::StaticClass()));
        const auto Mul = ASC->MakeOutgoingSpec(GE_Demo_PowerMul::StaticClass());
        const auto First = ASC->ApplyGameplayEffectSpecToSelf(Mul);
        const auto Second = ASC->ApplyGameplayEffectSpecToSelf(Mul);
        GAS_CHECK(Add.IsValid() && First.IsValid() && Second.IsValid() && First != Second);
        GAS_CHECK(Matches(220));
        GAS_CHECK(ASC->RemoveActiveGameplayEffect(Add) && Matches(200));
        GAS_CHECK(ASC->RemoveActiveGameplayEffect(First) && Matches(150));
        GAS_CHECK(ASC->RemoveActiveGameplayEffect(Second) && Matches(100));
        GAS_CHECK(!ASC->RemoveActiveGameplayEffect(Second));
        World->EndPlay();
        std::puts("[GAS] T6 PASS Current=220->200->150->100, Base=100");
        return true;
    }

    static bool CheckEffectClock(int Hz) {
        FWorldContext Context{EWorldType::PIE};
        auto* World = Context.GetWorld();
        auto* ASC = SpawnCombatant(World);
        GAS_CHECK(ASC && World->BeginPlay());
        const auto Dt = Core::FTime::FromBase(1.f / static_cast<float>(Hz));
        World->Tick(Dt); // Start the cooldown at a nonzero game time.
        const auto Cooldown = ASC->MakeOutgoingSpec(GE_Demo_SlashCooldown::StaticClass());
        GAS_CHECK(ASC->ApplyGameplayEffectSpecToSelf(Cooldown).IsValid());
        const auto& Tags = Cooldown.Def->GrantedTags;
        GAS_CHECK(std::abs(ASC->GetCooldownTimeRemaining(Tags) - 3.f) < 1e-4f);
        for (int Frame = 0; Frame < Hz * 2; ++Frame) World->Tick(Dt);
        const float Remaining = ASC->GetCooldownTimeRemaining(Tags);
        GAS_CHECK(std::abs(Remaining - 1.f) < 1e-4f);
        GAS_CHECK(World->SetPaused(true));
        World->Tick(Core::FTime::FromBase(1.f));
        GAS_CHECK(ASC->GetCooldownTimeRemaining(Tags) == Remaining);
        GAS_CHECK(World->Step(Core::FTime::FromBase(1.f)));
        // Check the tag before querying remaining time: Step itself must expire the GE.
        GAS_CHECK(!ASC->HasMatchingGameplayTag(TAG_Demo_Cooldown_Attack_Slash));
        GAS_CHECK(ASC->GetCooldownTimeRemaining(Tags) == 0.f);
        World->EndPlay();
        std::printf("[GAS] T7 PASS dt=1/%d start=3 paused=%f Step=0\n", Hz, Remaining);
        return true;
    }

    static bool CheckEffectPolicies() {
        // Both definitions outlive the world, including on a failed check.
        UGameplayEffect Stacked, Periodic;
        Stacked.DurationPolicy = EGameplayEffectDurationType::Infinite;
        Stacked.StackingType = EGameplayEffectStackingType::AggregateByTarget;
        Stacked.StackLimitCount = 2;
        Stacked.GrantedTags.AddTag(TAG_Demo_State_Stunned);
        Stacked.Modifiers.push_back({UDemoAttributeSet::GetAttackPowerAttribute(), EGameplayModOp::AddBase,
                                     FGameplayEffectMagnitude::Constant(5)});
        Periodic.DurationPolicy = EGameplayEffectDurationType::HasDuration;
        Periodic.DurationMagnitude = FGameplayEffectMagnitude::Constant(1);
        Periodic.Period = 0.25f;
        Periodic.Modifiers.push_back({UDemoAttributeSet::GetHealthAttribute(), EGameplayModOp::AddBase,
                                      FGameplayEffectMagnitude::Constant(-1)});

        FWorldContext Context{EWorldType::PIE};
        auto* World = Context.GetWorld();
        auto* ASC = SpawnCombatant(World);
        GAS_CHECK(ASC && World->BeginPlay());
        auto* Stats = ASC->GetAttributeSet<UDemoAttributeSet>();
        FGameplayEffectSpec Spec;
        Spec.Def = &Stacked;
        const auto Stack = ASC->ApplyGameplayEffectSpecToSelf(Spec);
        GAS_CHECK(Stack.IsValid());
        GAS_CHECK(ASC->ApplyGameplayEffectSpecToSelf(Spec) == Stack);
        GAS_CHECK(ASC->ApplyGameplayEffectSpecToSelf(Spec) == Stack);
        GAS_CHECK(Stats->GetAttackPower() == 30 && ASC->GetTagCount(TAG_Demo_State_Stunned) == 1);
        GAS_CHECK(ASC->RemoveActiveGameplayEffect(Stack, 1));
        GAS_CHECK(Stats->GetAttackPower() == 25 && ASC->GetTagCount(TAG_Demo_State_Stunned) == 1);

        Spec.Def = &Periodic;
        const auto Dot = ASC->ApplyGameplayEffectSpecToSelf(Spec);
        GAS_CHECK(Dot.IsValid() && Stats->GetHealth() == 99);
        World->Tick(Core::FTime::FromBase(1.f)); // Catch up at 0.25, 0.5 and 0.75, never at expiry.
        GAS_CHECK(Stats->GetHealth() == 96 && !ASC->RemoveActiveGameplayEffect(Dot));
        GAS_CHECK(Stats->GetAttackPower() == 25 && ASC->RemoveActiveGameplayEffect(Stack));
        GAS_CHECK(Stats->GetAttackPower() == 20 && ASC->GetTagCount(TAG_Demo_State_Stunned) == 0);
        World->EndPlay();
        std::puts("[GAS] GE PASS stack cap=2 partial removal, Infinite, periodic HP=99->96");
        return true;
    }

    // Debug-only factory: exercises GiveAbility without registering a test
    // skill in production reflection or requiring any animation assets.
    class GA_CheckInstantSlash final : public UGameplayAbility {
    public:
        static CoreUObject::UClass* StaticClass() {
            static CoreUObject::UClass Class{"GA_CheckInstantSlash", sizeof(GA_CheckInstantSlash),
                UGameplayAbility::StaticClass(), []() -> std::unique_ptr<CoreUObject::UObject> {
                    return std::make_unique<GA_CheckInstantSlash>();
                }};
            return &Class;
        }
        CoreUObject::UClass* GetClass() const override { return StaticClass(); }

        GA_CheckInstantSlash() {
            AbilityTags.AddTag(TAG_Demo_Ability_Attack_Melee);
            ActivationBlockedTags.AddTag(TAG_Demo_State_Stunned);
            ActivationOwnedTags.AddTag(TAG_Demo_State_Attacking);
            BlockAbilitiesWithTag.AddTag(TAG_Demo_Ability_Attack);
            CostGameplayEffectClass = GE_Demo_SlashCost::StaticClass();
            CooldownGameplayEffectClass = GE_Demo_SlashCooldown::StaticClass();
        }

        CoreUObject::TObjectRef<UAbilitySystemComponent> Target;
        void ActivateAbility(const FGameplayEventData*) override {
            if (CommitAbility()) {
                auto* ASC = GetAbilitySystemComponent();
                auto Spec = MakeOutgoingGameplayEffectSpec(GE_Demo_Damage::StaticClass());
                Spec.SetSetByCallerMagnitude(TAG_Demo_Data_Damage, ASC->GetAttributeSet<UDemoAttributeSet>()->GetAttackPower());
                ASC->ApplyGameplayEffectSpecToTarget(Spec, Target.Get());
            }
            EndAbility();
        }
    };

    static bool CheckAbility(int Hz) {
        using Result = EAbilityActivationResult;
        FWorldContext Context{EWorldType::PIE};
        auto* World = Context.GetWorld();
        auto* ASC = SpawnCombatant(World);
        auto* Target = SpawnCombatant(World);
        GAS_CHECK(ASC && Target && World->BeginPlay());
        auto* Stats = ASC->GetAttributeSet<UDemoAttributeSet>();
        auto* Enemy = Target->GetAttributeSet<UDemoAttributeSet>();
        const auto Handle = ASC->GiveAbility(GA_CheckInstantSlash::StaticClass());
        GAS_CHECK(Handle.IsValid() && ASC->GiveAbility(GA_CheckInstantSlash::StaticClass()).mId == Handle.mId);
        auto* Spec = ASC->FindAbilitySpecFromHandle(Handle);
        GAS_CHECK(Spec && Spec->Instance);
        auto* Skill = static_cast<GA_CheckInstantSlash*>(Spec->Instance.get());
        Skill->Target = Target;

        ASC->AddLooseGameplayTag(TAG_Demo_State_Stunned);
        GAS_CHECK(ASC->TryActivateAbility(Handle) == Result::TagsBlocked);
        ASC->RemoveLooseGameplayTag(TAG_Demo_State_Stunned);
        Stats->SetMana(9.f);
        GAS_CHECK(ASC->TryActivateAbility(Handle) == Result::CannotAffordCost);
        GAS_CHECK(Stats->GetMana() == 9 && Enemy->GetHealth() == 100 && Skill->GetCooldownTimeRemaining() == 0);
        Stats->SetMana(30.f);

        GAS_CHECK(ASC->TryActivateAbilityByTag(TAG_Demo_Ability_Attack) == Result::Success);
        GAS_CHECK(!Skill->IsActive() && !ASC->HasMatchingGameplayTag(TAG_Demo_State_Attacking));
        GAS_CHECK(Stats->GetMana() == 20 && Enemy->GetHealth() == 80);
        GAS_CHECK(ASC->TryActivateAbility(Handle) == Result::OnCooldown);
        GAS_CHECK(Stats->GetMana() == 20 && Enemy->GetHealth() == 80 && Skill->GetCooldownTimeRemaining() == 3);
        const auto Dt = Core::FTime::FromBase(1.f / static_cast<float>(Hz));
        for (int Frame = 0; Frame < 3 * Hz - 1; ++Frame) World->Tick(Dt);
        GAS_CHECK(ASC->TryActivateAbility(Handle) == Result::OnCooldown);
        World->Tick(Dt);
        GAS_CHECK(ASC->TryActivateAbility(Handle) == Result::Success);
        GAS_CHECK(Stats->GetMana() == 10 && Enemy->GetHealth() == 60);
        ASC->ClearAbility(Handle);
        GAS_CHECK(ASC->TryActivateAbility(Handle) == Result::NotGranted);
        World->EndPlay();
        std::printf("[GAS] T1/T2 PASS dt=1/%d Mana=20 HP=80 retry=3s TagsBlocked CannotAffordCost OnCooldown\n", Hz);
        return true;
    }

    static bool CheckDeath() {
        Asset::FAssetManager Assets{"Templates/ThirdPerson/Content"};
        FWorldContext Context{EWorldType::PIE};
        auto* World = Context.GetWorld();
        RegisterParticleAssetTypes(Assets);
        World->SetAssets(&Assets);
        auto* Actor = World->SpawnActor(ATestCharacter::StaticClass());
        GAS_CHECK(Actor && World->BeginPlay());
        auto* ASC = UAbilitySystemComponent::Find(Actor);
        GAS_CHECK(ASC && ASC->GetAttributeSet<UDemoAttributeSet>()->GetHealth() == 100);
        int DeathEvents{}, ParentEvents{};
        ASC->GetGameplayEventDelegate(TAG_Demo_Event_Death).Add([&](const FGameplayEventData& Event) {
            if (Event.Target == Actor && ASC->HasMatchingGameplayTag(TAG_Demo_State_Dead)) ++DeathEvents;
        });
        ASC->GetGameplayEventDelegate(FGameplayTag::Find("Demo.Event")).Add([&](const auto&) { ++ParentEvents; });
        GAS_CHECK(ASC->TryActivateAbilityByTag(TAG_Demo_Ability_Attack) == EAbilityActivationResult::Success);
        GAS_CHECK(ASC->HasMatchingGameplayTag(TAG_Demo_State_Attacking));
        auto Spec = ASC->MakeOutgoingSpec(GE_Demo_Damage::StaticClass());
        Spec.SetSetByCallerMagnitude(TAG_Demo_Data_Damage, 200);
        ASC->ApplyGameplayEffectSpecToSelf(Spec);
        ASC->ApplyGameplayEffectSpecToSelf(Spec);
        GAS_CHECK(DeathEvents == 1 && ParentEvents == 0);
        GAS_CHECK(ASC->GetAttributeSet<UDemoAttributeSet>()->GetHealth() == 0);
        GAS_CHECK(!ASC->HasMatchingGameplayTag(TAG_Demo_State_Attacking));
        GAS_CHECK(ASC->FindAbilitySpecByTag(TAG_Demo_Ability_Death)->Instance->IsActive());
        GAS_CHECK(ASC->TryActivateAbilityByTag(TAG_Demo_Ability_Attack) == EAbilityActivationResult::TagsBlocked);
        World->EndPlay();
        std::puts("[GAS] T10 PASS HP=0 Death=1 GA_Demo_Death active, attack cancelled/blocked");
        return true;
    }

    bool CheckPlayerStateAbilityTravel() {
        FWorldContext Field{EWorldType::PIE};
        auto* FieldWorld{Field.GetWorld()};
        auto* Controller{static_cast<APlayerController*>(FieldWorld->SpawnActor(APlayerController::StaticClass()))};
        auto* Pawn{static_cast<APawn*>(FieldWorld->SpawnActor(APawn::StaticClass()))};
        GAS_CHECK(Controller && Pawn && FieldWorld->BeginPlay() && Controller->Possess(Pawn));

        // 실제 빙의 경로에서 Pawn을 대상으로 찾은 ASC와 상태 액터가 소유한 ASC의 동일성 확인
        auto* State{Pawn->GetPlayerState()};
        auto* Source{UAbilitySystemComponent::Find(Pawn)};
        GAS_CHECK(State && Source && State->GetAbilitySystemComponent() == Source && Source->GetAvatarActor() == Pawn);
        auto Damage{Source->MakeOutgoingSpec(GE_CharacterBase_DecreaseHealth::StaticClass())};
        Damage.SetSetByCallerMagnitude(TAG_Data_Damage, 25.f);
        Source->ApplyGameplayEffectSpecToSelf(Damage);
        const auto Health{UCharacterBaseAttributeSet::GetHealthAttribute()};
        GAS_CHECK(Source->GetNumericAttribute(Health) == 75.f);
        GAS_CHECK(Source->GiveAbility(GA_CheckInstantSlash::StaticClass()).IsValid());
        const auto OldEffect{Source->ApplyGameplayEffectSpecToSelf(Source->MakeOutgoingSpec(GE_Demo_SlashCooldown::StaticClass()))};
        GAS_CHECK(OldEffect.IsValid());
        FieldWorld->Tick(Core::FTime::FromBase(1.f));

        // 출발 월드를 먼저 종료해 이전 ASC와 효과 핸들에 기대지 않는 복원 및 남은 2초만 재개하는지 검증
        auto Snapshot{CoreUObject::NewObject<APlayerState>()};
        GAS_CHECK(Snapshot->InitializeDefaultComponents());
        State->CopyProperties(*Snapshot);
        FieldWorld->EndPlay();
        FWorldContext Arena{EWorldType::PIE};
        auto* ArenaWorld{Arena.GetWorld()};
        auto* Restored{static_cast<APlayerState*>(ArenaWorld->SpawnActor(APlayerState::StaticClass()))};
        GAS_CHECK(Restored && ArenaWorld->BeginPlay());
        Snapshot->CopyProperties(*Restored);
        auto* Target{Restored->GetAbilitySystemComponent()};
        FGameplayTagContainer Cooldown;
        Cooldown.AddTag(TAG_Demo_Cooldown_Attack_Slash);
        GAS_CHECK(Target && Target->GetNumericAttribute(Health) == 75.f && Target->GetNumericAttributeBase(Health) == 75.f);
        GAS_CHECK(!Target->RemoveActiveGameplayEffect(OldEffect) && Target->GetCooldownTimeRemaining(Cooldown) == 2.f);
        GAS_CHECK(Target->HasAnyMatchingGameplayTags(Cooldown));
        ArenaWorld->Tick(Core::FTime::FromBase(2.f));
        GAS_CHECK(!Target->HasAnyMatchingGameplayTags(Cooldown) && Target->GetCooldownTimeRemaining(Cooldown) == 0.f);
        ArenaWorld->EndPlay();
        std::puts("[GAS] PlayerState travel PASS avatar damage 100->75, independent cooldown 3->2->0");
        return true;
    }

    bool RunGASGraphChecks();
    bool RunGASLifetimeChecks();
    bool RunGASCueChecks();
    bool RunGASAudioChecks();

    bool RunGASSelfTests() {
        return RunGameplayTagSelfTest() && CheckAttributeChanges() && CheckInstant() && CheckInstant() &&
               CheckCharacterBase() && FLuaRuntime::CheckGASBindings() && CheckDamageWithHealthModifier() && CheckAggregation() && CheckEffectClock(60) && CheckEffectClock(64) && CheckEffectPolicies() &&
               CheckAbility(60) && CheckAbility(64) && CheckDeath() && CheckPlayerStateAbilityTravel() && RunGASGraphChecks() &&
               RunGASLifetimeChecks() && RunGASCueChecks() && RunGASAudioChecks();
    }
}

#endif
