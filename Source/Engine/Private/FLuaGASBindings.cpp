#include "FLuaRuntime.h"

#include "CoreUObject/Reflection/FReflectionRegistry.h"
#include "CoreUObject/Reflection/UClass.h"
#include "Engine/AbilitySystem/UAbilitySystemComponent.h"
#include "Engine/AbilitySystem/UGameplayAbility.h"
#include "Engine/UWorld.h"
#include <cmath>

namespace Engine {
namespace {
    using Name = std::string;

    FGameplayTag Tag(const Name& name) {
        auto tag = FGameplayTag::Find(name);
        if (!tag.IsValid()) throw sol::error("Unknown gameplay tag: " + name);
        return tag;
    }

    template<class T>
    const CoreUObject::UClass* Class(const Name& name) {
        auto* cls = CoreUObject::FReflectionRegistry::FindClass(name);
        if (!cls || cls == T::StaticClass() || !cls->IsChildOf(T::StaticClass()))
            throw sol::error("Invalid GAS class: " + name);
        return cls;
    }

    struct FASCRef {
        CoreUObject::TObjectRef<UAbilitySystemComponent> Component;

        UAbilitySystemComponent& Get() const {
            auto* asc = Component.Get();
            if (!asc || !asc->GetOwner() || asc->GetOwner()->IsPendingDestroy() || !asc->IsPlaying())
                throw sol::error("AbilitySystem is unavailable or not playing");
            return *asc;
        }

        FGameplayAttribute Attribute(const Name& path) const {
            const auto dot = path.find('.');
            if (dot == Name::npos) throw sol::error("Expected AttributeSet.Attribute: " + path);
            auto attr = FGameplayAttribute::Find(Class<UAttributeSet>(path.substr(0, dot)), path.substr(dot + 1));
            if (!attr.IsValid() || !Get().FindAttributeSetFor(attr))
                throw sol::error("Missing GAS attribute: " + path);
            return attr;
        }
    };

    using Values = sol::optional<sol::table>;
    auto Apply(const FASCRef& source, const FASCRef& target, const Name& name, const Values& values) {
        auto spec = source.Get().MakeOutgoingSpec(Class<UGameplayEffect>(name));
        if (values) {
            for (const auto& [key, value] : *values) {
                if (key.get_type() != sol::type::string || value.get_type() != sol::type::number ||
                    !std::isfinite(value.as<float>()))
                    throw sol::error("SetByCaller expects tag names and finite numbers");
                spec.SetSetByCallerMagnitude(Tag(key.as<Name>()), value.as<float>());
            }
        }
        bool applied = false;
        auto handle = source.Get().ApplyGameplayEffectSpecToTarget(spec, &target.Get(), &applied);
        sol::optional<FActiveGameplayEffectHandle> active;
        if (handle.IsValid()) active = handle;
        return std::make_tuple(applied, active);
    }
}

// The ASC delegate owns the connection; neither the Lua token nor the script
// registry extends its lifetime. EndPlay clearing the delegate releases Lua.
struct FLuaGASSubscription {
    FLuaScriptInstance* Instance{};
    CoreUObject::TObjectRef<UAbilitySystemComponent> Source;
    sol::main_protected_function Callback;
    std::function<void(UAbilitySystemComponent&)> Remove;

    void Disconnect() {
        if (!Instance) return;
        Instance = nullptr;
        Callback = sol::nil;
        if (auto* asc = Source.Get(); asc && asc->IsPlaying()) Remove(*asc);
    }

    inline static thread_local unsigned Depth{};

    template<class... Args>
    void Invoke(Args&&... args) {
        auto* instance = Instance;
        auto* asc = Source.Get();
        if (!instance || !instance->mRunning || !asc || !asc->IsPlaying() ||
            !asc->GetOwner() || asc->GetOwner()->IsPendingDestroy()) return;
        auto* owner = instance->mOwner.Get();
        if (!owner || owner->IsPendingDestroy()) return;
        UWorld::FDispatchScope dispatch{owner->GetWorld()};
        FLuaInstanceScope scope(instance);
        // Keep the function alive even if it disconnects itself.
        if (Depth >= 32) {
            FLuaRuntime::Report(instance->mPath, owner, "GAS", "Recursive GAS callback limit exceeded");
            instance->ContinueRunning(false);
            return;
        }
        struct FDepthScope {
            FDepthScope() { ++Depth; }
            ~FDepthScope() { --Depth; }
        } depth;
        auto fn = Callback;
        auto result = fn(std::forward<Args>(args)...);
        if (!result.valid()) {
            const sol::error error = result;
            FLuaRuntime::Report(instance->mPath, owner, "GAS", error.what());
            instance->ContinueRunning(false);
        }
    }

    template<class Lookup, class Forward>
    static auto Connect(const FASCRef& ref, sol::protected_function callback, Lookup lookup, Forward forward) {
        auto* instance = FLuaInstanceScope::Current;
        if (!instance || !instance->mRunning || !callback.valid())
            throw sol::error("GAS subscription requires a running script and a function");
        auto& delegate = lookup(ref.Get());
        auto connection = std::make_shared<FLuaGASSubscription>();
        connection->Instance = instance;
        connection->Source = ref.Component;
        connection->Callback = callback;
        auto handle = delegate.Add([connection, forward](auto&&... args) {
            if (connection->Instance) forward(*connection, args...);
        });
        connection->Remove = [lookup, handle](UAbilitySystemComponent& asc) { lookup(asc).Remove(handle); };
        std::erase_if(instance->mGAS, [](const auto& weak) { return weak.expired(); });
        instance->mGAS.emplace_back(connection);
        return std::weak_ptr<FLuaGASSubscription>(connection);
    }
};

void FLuaScriptInstance::DisconnectGAS() {
    for (const auto& weak : mGAS)
        if (auto connection = weak.lock()) connection->Disconnect();
    mGAS.clear();
}

bool FLuaScriptInstance::ContinueRunning(bool success) {
    // A nested callback may already have stopped this instance.
    mRunning = mRunning && success;
    if (!mRunning) DisconnectGAS();
    return mRunning;
}

struct FLuaGASToken {
    std::weak_ptr<FLuaGASSubscription> Connection;
    void Disconnect() const {
        if (auto connection = Connection.lock()) connection->Disconnect();
    }
};

void FLuaRuntime::RegisterGASBindings(sol::state_view Lua, sol::usertype<FActorRef>& Actor) {
    auto get = [](const FActorRef& actor) {
        auto* asc = UAbilitySystemComponent::Find(&actor.Resolve());
        if (!asc) throw sol::error("Actor has no AbilitySystem");
        return FASCRef{CoreUObject::MakeObjectRef(asc)};
    };
    Actor["GetAbilitySystem"] = get;
    Lua.new_usertype<FGameplayAbilitySpecHandle>("AbilityHandle", sol::no_constructor);
    Lua.new_usertype<FActiveGameplayEffectHandle>("EffectHandle", sol::no_constructor);
    auto asc = Lua.new_usertype<FASCRef>("AbilitySystem", sol::no_constructor);
    Lua.new_usertype<FLuaGASToken>("GASSubscription", sol::no_constructor,
        "Disconnect", &FLuaGASToken::Disconnect);
    asc["OnTagChanged"] = [](const FASCRef& a, const Name& n, sol::protected_function fn) {
        return FLuaGASToken{FLuaGASSubscription::Connect(a, fn,
            [tag = Tag(n)](auto& source) -> auto& {
                return source.RegisterGameplayTagEvent(tag, EGameplayTagEventType::AnyCountChange);
            }, [](auto& c, const FGameplayTag&, Int32 count) { c.Invoke(count); })};
    };
    asc["OnAttributeChanged"] = [](const FASCRef& a, const Name& n, sol::protected_function fn) {
        return FLuaGASToken{FLuaGASSubscription::Connect(a, fn,
            [attr = a.Attribute(n)](auto& source) -> auto& {
                return source.GetGameplayAttributeValueChangeDelegate(attr);
            }, [](auto& c, const FGameplayAttribute&, float old, float value) { c.Invoke(old, value); })};
    };
    asc["OnGameplayEvent"] = [](const FASCRef& a, const Name& n, sol::protected_function fn) {
        return FLuaGASToken{FLuaGASSubscription::Connect(a, fn,
            [tag = Tag(n)](auto& source) -> auto& { return source.GetGameplayEventDelegate(tag); },
            [](auto& c, const FGameplayEventData& event) {
                sol::state_view lua(c.Callback.lua_state());
                auto payload = lua.create_table();
                payload["Instigator"] = FActorRef{event.Instigator};
                payload["Target"] = FActorRef{event.Target};
                payload["EventMagnitude"] = event.EventMagnitude;
                c.Invoke(payload);
            })};
    };
    asc["HasTag"] = [](const FASCRef& a, const Name& n) { return a.Get().HasMatchingGameplayTag(Tag(n)); };
    asc["GetTagCount"] = [](const FASCRef& a, const Name& n) { return a.Get().GetTagCount(Tag(n)); };
    asc["AddLooseTag"] = [](const FASCRef& a, const Name& n) { a.Get().AddLooseGameplayTag(Tag(n)); };
    asc["RemoveLooseTag"] = [](const FASCRef& a, const Name& n) { a.Get().RemoveLooseGameplayTag(Tag(n)); };
    asc["HasAttribute"] = [](const FASCRef& a, const Name& path) {
        // 전투 Lua에서 대상의 공통·데모 체력 중 사용할 경로를 정하기 위한 조회. ASC 수명 검사는 기존 Get() 소관
        auto& source = a.Get();
        const auto dot = path.find('.');
        if (dot == Name::npos) {
            return false;
        }
        const auto* set = CoreUObject::FReflectionRegistry::FindClass(path.substr(0, dot));
        if (!set) {
            return false;
        }
        // 속성의 선언 클래스와 ASC에 실제 등록된 세트를 함께 확인해 상속받은 속성도 정상 인식
        const FGameplayAttribute attribute{set->FindClassProperty(path.substr(dot + 1)), set};
        return source.FindAttributeSetFor(attribute) != nullptr;
    };
    asc["GetBase"] = [](const FASCRef& a, const Name& n) { return a.Get().GetNumericAttributeBase(a.Attribute(n)); };
    asc["GetCurrent"] = [](const FASCRef& a, const Name& n) { return a.Get().GetNumericAttribute(a.Attribute(n)); };
    asc["GetCooldownTimeRemaining"] = [](const FASCRef& a, const Name& name) {
        // 능력을 막는 실제 효과의 태그를 조회해 스킬 UI와 GAS가 같은 남은 시간 사용
        FGameplayTagContainer tags;
        tags.AddTag(Tag(name));
        return a.Get().GetCooldownTimeRemaining(tags);
    };
    asc["GiveAbility"] = [](const FASCRef& a, const Name& n) {
        auto handle = a.Get().GiveAbility(Class<UGameplayAbility>(n));
        if (!handle.IsValid()) throw sol::error("Could not grant ability: " + n);
        return handle;
    };
    asc["RemoveAbility"] = [](const FASCRef& a, FGameplayAbilitySpecHandle h) { return a.Get().ClearAbility(h); };
    asc["TryActivateAbilityByTag"] = [](const FASCRef& a, const Name& n) {
        return Name(ToString(a.Get().TryActivateAbilityByTag(Tag(n))));
    };
    asc["CancelAbilitiesWithTag"] = [](const FASCRef& a, const Name& n) {
        FGameplayTagContainer tags;
        tags.AddTag(Tag(n));
        a.Get().CancelAbilities(&tags);
    };
    asc["IsAbilityActive"] = [](const FASCRef& a, const Name& n) { return a.Get().IsAbilityActive(Tag(n)); };
    asc["ApplyEffectToSelf"] = [](const FASCRef& a, const Name& n, Values v) { return Apply(a, a, n, v); };
    asc["ApplyEffectToTarget"] = [get](const FASCRef& a, const FActorRef& target, const Name& n, Values v) {
        return Apply(a, get(target), n, v);
    };
    asc["RemoveEffect"] = [](const FASCRef& a, FActiveGameplayEffectHandle h) {
        return a.Get().RemoveActiveGameplayEffect(h);
    };
}
}
