/**
 * @file Engine.cpp
 * @brief 현재 월드 컨텍스트와 렌더러 연결을 관리합니다.
 * @ingroup Engine
 */

#include "Core/Types.h"
#include "Engine/Engine.h"
#include "Core/FilePath.h"
#include "Core/Log/Log.h"
#include "Engine/SceneSerializer.h"
#include "Engine/EngineStats.h"
#include "Engine/ULevel.h"
#include "Engine/FProject.h"
#include "Asset/FAssetFile.h"
#include "Asset/FAssetManager.h"
#include "Engine/FSceneInterface.h"
#include "Engine/Subsystem/ULoadingScreenSubsystem.h"
#include "Engine/UGameInstance.h"
#include "Engine/UWorld.h"
#include "Engine/UWorldSettings.h"
#include "Engine/WorldPartition/FCellSerializer.h"
#include "Engine/Subsystem/UEngineSubsystem.h"
#include "Engine/FWorldContext.h"
#include "Engine/FSceneLoadJob.h"
#include "Engine/FWorldCloner.h"
#include "Engine/EPrimitiveType.h"
#include "CoreUObject/FObjectDuplicationContext.h"
#include "RenderCore/IRendererModule.h"
#include "Engine/Reflection/RegisterEngine.h"
#include "Engine/PrimitiveMesh.h"
#include "Engine/AActor.h"
#include "Engine/Landscape/ULandscapeComponent.h"
#include "CoreUObject/FObjectRegistry.h"
#include "CoreUObject/Reflection/Cast.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace Engine {

    /**
     * @brief 엔진 인스턴스 사이에서 공유하는 월드 세대 발급 상태입니다.
     */
    namespace {
        /**
         * @brief 프로세스 내 엔진 및 월드 슬롯 재사용을 구분하는 다음 세대입니다.
         */
        Uint64 NextWorldGeneration{1};

        DEFINE_LOG_CATEGORY_STATIC(LogEngine, Log, All);
    }

    /**
     * @brief UEngine의 초기 상태와 전달받은 의존성을 구성합니다.
     */
    Engine::UEngine::UEngine() = default;

    /**
     * @brief 객체의 수명을 끝내고 소유한 리소스를 정리합니다.
     */
    Engine::UEngine::~UEngine() {
        Shutdown();
    }

    /**
     * @brief 현재 월드에서 사용할 프로젝트와 에셋 관리자를 연결합니다.
     */
    void Engine::UEngine::SetProject(Engine::FProject* Project) {
        if (!mInitialized && !IsDispatching()) {
            mProject = Project;
        }
    }

    /**
     * @brief 현재 연결된 프로젝트의 비소유 주소를 반환합니다.
     */
    Engine::FProject* Engine::UEngine::GetProject() const {
        return mProject;
    }

    /**
     * @brief 렌더러 없이 초기 편집 월드와 리플렉션 기반을 준비합니다.
     */
    bool Engine::UEngine::Initialize() {
        if (mInitialized || IsDispatching()) {
            MACAW_LOG(LogEngine, Warning, "Cannot initialize the engine while it is initialized or dispatching events.");

            return false;
        }

        Engine::ReflectionModules::RegisterEngine();
        StaticClass();

        MACAW_LOG(LogEngine, Log, "Engine reflection types registered.");

        if (!mPhysicsRuntime.Initialize()) {
            return false;
        }

        if (!mClothingSystem.StartupModule()) {
            mPhysicsRuntime.Shutdown();

            return false;
        }

        mInitialized = true;
        mShutdownRequested = false;
        mEngineSubsystems.Initialize(*this, Engine::UEngineSubsystem::StaticClass());
        mCurrentWorld = CreateWorld(Engine::EWorldType::Editor);

        if (!mCurrentWorld.IsValid()) {
            MACAW_LOG(LogEngine, Error, "Cannot create the default editor world.");
            Shutdown();

            return false;
        }

        ++mWorldGeneration;
        MACAW_LOG(LogEngine, Log, "Engine initialized with a default editor world.");

        return true;
    }

    /**
     * @brief 렌더러를 연결하고 초기 월드 컨텍스트와 장면을 준비합니다.
     */
    bool Engine::UEngine::Initialize(RenderCore::IRendererModule* Renderer) {
        if (Renderer == nullptr || mInitialized) {
            MACAW_LOG(LogEngine, Warning, "Cannot initialize the engine with a renderer (renderer provided {}, engine initialized {}).", Renderer != nullptr, mInitialized);

            return false;
        }

        for (Index_t Index{}; Index < static_cast<Uint32>(Engine::EPrimitiveType::Count); ++Index) {
            if (!Renderer->UploadMesh(static_cast<Engine::EPrimitiveType>(Index), Engine::GetPrimitiveMesh(static_cast<Engine::EPrimitiveType>(Index)))) {
                MACAW_LOG(LogEngine, Error, "Cannot upload shared primitive mesh {}.", Index);

                return false;
            }
        }

        mRenderer = Renderer;

        std::size_t GeometryBytes{};

        for (Index_t Index{}; Index < static_cast<Uint32>(Engine::EPrimitiveType::Count); ++Index) {
            GeometryBytes += Engine::GetPrimitiveMesh(static_cast<Engine::EPrimitiveType>(Index)).GetAllocatedBytes();
        }

        Engine::EngineStats::SharedGeometry.Set(static_cast<double>(GeometryBytes));
        MACAW_LOG(LogEngine, Log, "Uploaded {} shared primitive meshes ({} bytes of geometry).", static_cast<Uint32>(Engine::EPrimitiveType::Count), GeometryBytes);

        if (!Initialize()) {
            mRenderer = nullptr;

            return false;
        }

        return true;
    }

    /**
     * @brief 종속 객체를 역순으로 정리하고 여러 번 호출해도 안전한 종료 상태로 만듭니다.
     */
    void Engine::UEngine::Shutdown() {
        if (IsDispatching()) {
            mShutdownRequested = true;

            return;
        }

        mInitialized = false;
        mShutdownRequested = false;
        mUpdating = true;

        for (const auto& Context : mWorldContexts) {
            if (Context != nullptr) {
				Context->CancelSceneLoadJob();

				if (Context->GetWorld() != nullptr) {
                	Context->GetWorld()->Shutdown();
				}

				Context->ShutdownGameInstance();
            }
        }

        mWorldContexts.clear();
        mEngineSubsystems.Deinitialize();

        // 프로젝트의 에셋 관리자는 엔진보다 오래 남으므로 런타임을 해제하기 전에 연결을 끊습니다.
        if (Asset::FAssetManager* Assets{mProject != nullptr ? mProject->GetAssets() : nullptr}) {
            Assets->SetPhysicsRuntime(nullptr);
        }

        mClothingSystem.ShutdownModule();
        mPhysicsRuntime.Shutdown();

        mUpdating = false;
        mCurrentWorld = {};
        mRenderer = nullptr;
    }

    /**
     * @brief 등록된 월드의 핸들 스냅샷을 순회하여 실행을 갱신합니다.
     */
    void Engine::UEngine::Tick(Core::FTime DeltaTime, bool TickEditorWorlds) {
        if (!mInitialized || IsDispatching() || !DeltaTime.IsFinite() || DeltaTime < Core::FTime{}) {
            return;
        }

        if (mShutdownRequested) {
            Shutdown();

            return;
        }

        const Core::FScopedStatTimer StatTimer{Engine::EngineStats::EngineTick};

		++mFrameStepCounter;
        mUpdating = true;

        const Core::TArray<Engine::FWorldHandle> Handles{GetWorldHandles()};

        for (const Engine::FWorldHandle Handle : Handles) {
            if (mShutdownRequested) {
                break;
            }

			Engine::FWorldContext* Context{FindContext(Handle)};

			if (Context == nullptr) {
				continue;
			}

			const Engine::EWorldType WorldType{Context->GetWorldType()};

			if (!TickEditorWorlds && (WorldType == Engine::EWorldType::Editor || WorldType == Engine::EWorldType::EditorPreview)) {
				continue;
			}

            if (Engine::UWorld* World{Context->GetWorld()}) {
                World->Tick(DeltaTime);
            }

			if (Engine::UGameInstance* GameInstance{Context->GetGameInstance()}) {
				GameInstance->Tick(DeltaTime.GetBase());
			}
        }

        mUpdating = false;

        std::size_t WorldCount{};
        std::size_t ActorCount{};
        std::size_t ComponentCount{};

        for (const Engine::FWorldHandle Handle : GetWorldHandles()) {
            const Engine::UWorld* World{GetWorld(Handle)};

            if (World == nullptr) {
                continue;
            }

            ++WorldCount;

			for (const Engine::ULevel* Level : World->GetActiveLevels()) {
				if (Level == nullptr) {
					continue;
				}

				for (const auto& Actor : Level->GetActors()) {
					++ActorCount;
					ComponentCount += Actor->GetComponents().size();
				}
			}
        }

        Engine::EngineStats::Worlds.Set(static_cast<double>(WorldCount));
        Engine::EngineStats::Actors.Set(static_cast<double>(ActorCount));
        Engine::EngineStats::Components.Set(static_cast<double>(ComponentCount));

        if (mShutdownRequested) {
            Shutdown();
        }
    }

    /**
     * @brief 지정한 용도의 월드 컨텍스트를 생성하여 엔진이 소유합니다.
     */
    Engine::FWorldHandle Engine::UEngine::CreateWorld(Engine::EWorldType Type) {
        if (!mInitialized || IsDispatching() || Type > Engine::EWorldType::EditorPreview) {
            return {};
        }

        return AdoptWorld(std::make_unique<Engine::FWorldContext>(Type));
    }

    /**
     * @brief 현재 월드 선택을 유지하면서 준비한 컨텍스트의 소유권을 인수합니다.
     */
    Engine::FWorldHandle Engine::UEngine::RegisterWorld(std::unique_ptr<Engine::FWorldContext> Context) {
        return IsDispatching() ? Engine::FWorldHandle{} : AdoptWorld(std::move(Context));
    }

    /**
     * @brief 명시적인 세대 핸들로 엔진 소유 컨텍스트를 조회합니다.
     */
    Engine::FWorldContext* Engine::UEngine::GetWorldContext(Engine::FWorldHandle Handle) const {
        return FindContext(Handle);
    }

    /**
     * @brief 필요한 렌더 장면을 준비하고 컨텍스트를 빈 슬롯에 인수합니다.
     */
    Engine::FWorldHandle Engine::UEngine::AdoptWorld(std::unique_ptr<Engine::FWorldContext> Context) {
        if (!mInitialized || Context == nullptr || Context->GetWorld() == nullptr || Context->GetHandle().IsValid() || Context->GetWorld()->IsDispatching()) {
            return {};
        }

        Asset::FAssetManager* Assets{mProject != nullptr ? mProject->GetAssets() : nullptr};

        // 메시를 임포트할 때 볼록 충돌 형상을 계산하도록 에셋 관리자에도 런타임을 연결합니다.
        if (Assets != nullptr) {
            Assets->SetPhysicsRuntime(&mPhysicsRuntime);
        }

        // 에셋을 연결하면 스켈레탈 메시가 메시를 해석하며 천을 만들므로 천 시스템을 먼저 연결합니다.
        Context->GetWorld()->SetClothingSystem(&mClothingSystem);
		Context->GetWorld()->SetProject(mProject);
        Context->GetWorld()->SetAssets(Assets);
        Context->GetWorld()->SetPhysicsRuntime(&mPhysicsRuntime);

        if (mRenderer != nullptr && !Context->GetWorld()->AttachScene(mRenderer->AllocateScene())) {
            return {};
        }

        Index_t Index{};

        while (Index < mWorldContexts.size() && mWorldContexts[Index] != nullptr) {
            ++Index;
        }

        const Uint64 Generation{NextWorldGeneration++};
        const Engine::FWorldHandle Handle{static_cast<Int32>(Index), Generation};

        Context->SetHandle(Handle);

		const Engine::EWorldType AdoptedType{Context->GetWorld()->GetWorldType()};

		if (AdoptedType == Engine::EWorldType::Game || AdoptedType == Engine::EWorldType::PIE) {
			Context->InitializeGameInstance();
		}

        if (Index == mWorldContexts.size()) {
            mWorldContexts.push_back(std::move(Context));
        } else {
            mWorldContexts[Index] = std::move(Context);
        }

        return Handle;
    }

    /**
     * @brief 핸들을 검증하고 해당 월드의 실행과 소유 리소스를 종료합니다.
     */
    bool Engine::UEngine::DestroyWorld(Engine::FWorldHandle Handle) {
        Engine::FWorldContext* Context{FindContext(Handle)};

        if (Context == nullptr || IsDispatching()) {
            return false;
        }

        mUpdating = true;

		Context->CancelSceneLoadJob();

		if (Context->GetWorld() != nullptr) {
        	Context->GetWorld()->Shutdown();
		}

		Context->ShutdownGameInstance();
        mWorldContexts[Handle.GetIndex()].reset();
        mUpdating = false;

        if (mCurrentWorld == Handle) {
            mCurrentWorld = {};
            ++mWorldGeneration;
        }

        return true;
    }

    /**
     * @brief 원본과 독립된 정지 상태의 월드를 복제하여 엔진에 등록합니다.
     */
    Engine::FWorldHandle Engine::UEngine::DuplicateWorld(Engine::FWorldHandle Source, Engine::EWorldType Type, Core::FString& Error, CoreUObject::FObjectDuplicationContext* Duplication) {
        Error.clear();

        if (Duplication != nullptr) {
            Duplication->Clear();
        }

        const Engine::FWorldContext* Context{FindContext(Source)};

        if (Context == nullptr || IsDispatching()) {
            Error = "Source world is invalid or dispatching";

            return {};
        }

        CoreUObject::FObjectDuplicationContext Objects{};

        mUpdating = true;

        auto Duplicate{Engine::FWorldCloner::Clone(Context, Type, &Objects, Error)};

        mUpdating = false;

        if (mShutdownRequested) {
            Shutdown();

            Error = "World duplication was cancelled by shutdown";

            return {};
        }

        if (Duplicate == nullptr) {
            return {};
        }

        const Engine::FWorldHandle Handle{AdoptWorld(std::move(Duplicate))};

        if (!Handle.IsValid()) {
            Error = "Could not attach the duplicated world";

            return {};
        }

        if (Duplication != nullptr) {
            *Duplication = std::move(Objects);
        }

        return Handle;
    }

    /**
     * @brief 슬롯 범위와 세대가 일치하는 소유 컨텍스트를 찾습니다.
     */
    Engine::FWorldContext* Engine::UEngine::FindContext(Engine::FWorldHandle Handle) const {
        if (!Handle.IsValid() || Handle.GetIndex() >= mWorldContexts.size()) {
            return nullptr;
        }

        Engine::FWorldContext* Context{mWorldContexts[Handle.GetIndex()].get()};

        return Context != nullptr && Context->GetHandle() == Handle ? Context : nullptr;
    }

    /**
     * @brief 현재 소속되거나 관리하는 월드의 비소유 주소를 반환합니다.
     */
    Engine::UWorld* Engine::UEngine::GetWorld(Engine::FWorldHandle Handle) const {
        const Engine::FWorldContext* Context{FindContext(Handle)};

        return Context != nullptr ? Context->GetWorld() : nullptr;
    }

    /**
     * @brief 현재 등록된 모든 월드의 핸들 스냅샷을 반환합니다.
     */
    Core::TArray<Engine::FWorldHandle> Engine::UEngine::GetWorldHandles() const {
        Core::TArray<Engine::FWorldHandle> Handles{};

        for (const auto& Context : mWorldContexts) {
            if (Context != nullptr) {
                Handles.push_back(Context->GetHandle());
            }
        }

        return Handles;
    }

    /**
     * @brief 월드 경계를 검증한 뒤 해당 월드에 액터 삭제를 요청합니다.
     */
    bool Engine::UEngine::DestroyActor(CoreUObject::TObjectRef<Engine::AActor> Handle) {
        Engine::AActor* Actor{CoreUObject::Cast<Engine::AActor>(Handle.Get())};
        Engine::UWorld* World{Actor != nullptr ? Actor->GetWorld() : nullptr};

        return World != nullptr && GetWorld(World->GetWorldHandle()) == World && World->DestroyActor(Handle);
    }

    /**
     * @brief 기존 편집 경로에서 사용하는 현재 월드 선택을 반환합니다.
     */
    Engine::FWorldHandle Engine::UEngine::GetWorldHandle() const {
        return mCurrentWorld;
    }

    /**
     * @brief 이 엔진이 소유한 월드를 현재 월드로 선택합니다.
     */
    bool Engine::UEngine::SetCurrentWorld(Engine::FWorldHandle Handle) {
        if (FindContext(Handle) == nullptr || IsDispatching()) {
            return false;
        }

        if (!(mCurrentWorld == Handle)) {
            mCurrentWorld = Handle;
            ++mWorldGeneration;
        }

        return true;
    }

    /**
     * @brief 현재 소속되거나 관리하는 월드의 비소유 주소를 반환합니다.
     */
    Engine::UWorld* Engine::UEngine::GetWorld() const {
        return GetWorld(mCurrentWorld);
    }

    /**
     * @brief 현재 월드를 소유한 컨텍스트를 반환합니다.
     */
    Engine::FWorldContext* Engine::UEngine::GetWorldContext() const {
        return FindContext(mCurrentWorld);
    }

    /**
     * @brief 연결된 렌더러의 비소유 주소를 반환합니다.
     */
    RenderCore::IRendererModule* Engine::UEngine::GetRenderer() const {
        return mRenderer;
    }

    /**
     * @brief 엔진이 소유한 PhysX 런타임을 반환합니다.
     */
    PhysicsRuntime::FPhysicsRuntime& Engine::UEngine::GetPhysicsRuntime() {
        return mPhysicsRuntime;
    }

    /**
     * @brief 엔진이 소유한 천 시스템 모듈을 반환합니다.
     */
    PhysicsRuntime::FClothingSystemRuntimeModuleNv& Engine::UEngine::GetClothingSystem() {
        return mClothingSystem;
    }

    /**
     * @brief 새 월드 컨텍스트를 검증하고 장면을 연결한 뒤 현재 월드를 교체합니다.
     */
    bool Engine::UEngine::ReplaceWorld(std::unique_ptr<Engine::FWorldContext> Context) {
        if (IsDispatching()) {
            return false;
        }

        const Engine::FWorldHandle Previous{mCurrentWorld};
        const Engine::FWorldHandle Replacement{AdoptWorld(std::move(Context))};

        if (!Replacement.IsValid()) {
            return false;
        }

        if (Previous.IsValid()) {
            DestroyWorld(Previous);
        }

        mCurrentWorld = Replacement;
        ++mWorldGeneration;

        return true;
    }

	void Engine::UEngine::RecordLevelTransitionError(const Engine::FWorldContext& Context, const Core::FString& Error) {
		if (Engine::UGameInstance* GameInstance{Context.GetGameInstance()}) {
			GameInstance->SetLastLevelTransitionError(Error);
		}
	}

	bool Engine::UEngine::TransitionContextToScene(Engine::FWorldContext& Context, const Core::FString& ScenePath, const Core::FString& PlayerStartTag, bool RequireActiveCamera, bool RestorePaused, Core::FString& Error) {
		Engine::UWorld* SourceWorld{Context.GetWorld()};

		if (SourceWorld == nullptr) {
			Error = "Scene transition requires a valid source world";
			RecordLevelTransitionError(Context, Error);

			return false;
		}

		Asset::FAssetManager* Assets{SourceWorld->GetAssets()};
		const std::filesystem::path ResolvedPath{Assets != nullptr ? Assets->ResolvePath(Core::FilePath::FromUtf8(ScenePath), Error) : std::filesystem::path{}};

		if (ResolvedPath.empty()) {
			if (Error.empty()) {
				Error = "Scene transition requires project assets";
			}

			RecordLevelTransitionError(Context, Error);
			return false;
		}

		// 이전 월드를 건드리기 전에 헤더만 읽어 씬 파일 유효성을 선검증
		Asset::EAssetType AssetType{};

		if (!Asset::FAssetFile::GetType(ResolvedPath, AssetType, Error) || AssetType != Asset::EAssetType::Scene) {
			if (Error.empty()) {
				Error = "The transition target is not a valid scene asset";
			}

			RecordLevelTransitionError(Context, Error);
			return false;
		}

		const Engine::EWorldType WorldType{SourceWorld->GetWorldType()};
		Engine::FLevelTransitionState& TransitionState{Context.GetTransitionState()};
		const Core::FString PreviousScenePath{TransitionState.mCurrentScenePath};
		Engine::UGameInstance* GameInstance{Context.GetGameInstance()};
		Engine::ULoadingScreenSubsystem* LoadingScreen{GameInstance != nullptr ? GameInstance->GetSubsystem<Engine::ULoadingScreenSubsystem>() : nullptr};

		if (LoadingScreen != nullptr && LoadingScreen->IsLoadingScreenVisible()) {
			LoadingScreen->SetLoadingProgress(0.25f, "Unloading previous scene", true);
		}

		Index_t OldActorCount{};
		Index_t OldLandscapeTiles{};

		if (const Engine::ULevel* OldLevel{SourceWorld->GetPersistentLevel()}) {
			OldActorCount = OldLevel->GetActors().size();

			for (const auto& Actor : OldLevel->GetActors()) {
				for (const auto& Component : Actor->GetComponents()) {
					if (CoreUObject::Cast<Engine::ULandscapeComponent>(Component.get()) != nullptr) {
						++OldLandscapeTiles;
					}
				}
			}
		}

		// 출발 컨트롤러가 아직 살아 있는 마지막 시점에 전환용 상태 보관
		if (GameInstance != nullptr) {
			GameInstance->CapturePlayerStateForTravel();
		}
		// 피크 메모리를 막기 위해 새 씬 로드 전에 이전 월드의 CPU, GPU, 물리 자원을 먼저 완전히 해제
		std::unique_ptr<Engine::UWorld> PreviousWorld{Context.DetachWorld()};

		mUpdating = true;

		if (PreviousWorld != nullptr) {
			PreviousWorld->Shutdown();
			PreviousWorld.reset();
		}

		mUpdating = false;

		// 단독 게임 월드만 존재할 때는 이전 맵의 에셋 캐시도 함께 정리
		if (WorldType == Engine::EWorldType::Game && Assets != nullptr) {
			bool HasOtherActiveWorld{};

			for (const auto& OtherContext : mWorldContexts) {
				if (OtherContext != nullptr && OtherContext.get() != &Context && OtherContext->GetWorld() != nullptr) {
					HasOtherActiveWorld = true;
					break;
				}
			}

			if (!HasOtherActiveWorld) {
				Assets->ReleaseLevelCaches();
			}
		}

		if (LoadingScreen != nullptr && LoadingScreen->IsLoadingScreenVisible()) {
			LoadingScreen->SetLoadingProgress(0.40f, "Loading destination scene", true);
			LoadingScreen->SetProgressRange(0.40f, 0.90f);
			LoadingScreen->AttachLoadingStatusSink();
		}

		mUpdating = true;

		std::unique_ptr<Engine::FWorldContext> LoadedContext{};
		bool HandledPartition{};

		if (!Engine::FCellSerializer::TryLoadPartitionedScene(ResolvedPath, Assets, WorldType, WorldType == Engine::EWorldType::PIE, LoadedContext, HandledPartition, Error)) {
			if (!HandledPartition) {
				LoadedContext = Engine::FSceneSerializer::Load(ResolvedPath, Error, Assets, WorldType);
			}
		}

		mUpdating = false;

		if (LoadingScreen != nullptr) {
			LoadingScreen->DetachLoadingStatusSink();
		}

		if (mShutdownRequested || LoadedContext == nullptr || LoadedContext->GetWorld() == nullptr) {
			if (LoadingScreen != nullptr) {
				LoadingScreen->HideLoadingImmediate();
			}

			if (Error.empty()) {
				Error = "Scene transition was cancelled by shutdown";
			}

			// 복구 월드의 BeginPlay에서도 원인을 읽을 수 있도록 복구 시작 전에 기록
			RecordLevelTransitionError(Context, Error);

			// 새 씬 로드에 실패하면 직전 씬으로 안전하게 복구 시도
			const bool RolledBack{TryRestorePreviousScene(Context, WorldType, PreviousScenePath)};

			if (!RolledBack && Context.GetWorld() == nullptr) {
				++mWorldGeneration;

				return true;
			}

			return false;
		}

		if (LoadingScreen != nullptr && LoadingScreen->IsLoadingScreenVisible()) {
			LoadingScreen->SetLoadingProgress(0.92f, "Starting destination level", true);
		}

		Context.AttachWorld(std::move(LoadedContext->mWorld));

		Engine::UWorld* NextWorld{Context.GetWorld()};

		if (Assets != nullptr) {
			Assets->SetPhysicsRuntime(&mPhysicsRuntime);
		}

		NextWorld->SetClothingSystem(&mClothingSystem);
		NextWorld->SetProject(mProject);
		NextWorld->SetAssets(Assets);
		NextWorld->SetPhysicsRuntime(&mPhysicsRuntime);

		if (mRenderer != nullptr && !NextWorld->AttachScene(mRenderer->AllocateScene())) {
			if (LoadingScreen != nullptr) {
				LoadingScreen->HideLoadingImmediate();
			}

			Error = "Could not attach the destination scene";
			RecordLevelTransitionError(Context, Error);

			return true;
		}

		NextWorld->mIncomingPlayerStartTag = PlayerStartTag;
		TransitionState.mLastScenePath = PreviousScenePath;
		TransitionState.mCurrentScenePath = ScenePath;
		++mWorldGeneration;

		if (GameInstance != nullptr) {
			GameInstance->OnWorldChanged(nullptr, NextWorld);
		}

		mUpdating = true;

		const bool Started{!mShutdownRequested && NextWorld->BeginPlay() && NextWorld->GetPlayState() == Engine::EWorldPlayState::Playing && (!RequireActiveCamera || NextWorld->GetActiveCamera() != nullptr) && !mShutdownRequested};

		mUpdating = false;

		if (!Started) {
			Error = (RequireActiveCamera && NextWorld->GetActiveCamera() == nullptr) ? "Scene transition requires an active camera in the destination scene" : "The destination scene could not start";
			RecordLevelTransitionError(Context, Error);
		} else if (RestorePaused) {
			NextWorld->SetPaused(true);
		}
		if (GameInstance != nullptr) {
			GameInstance->ClearPlayerStateForTravel();
		}

		Index_t NewActorCount{};
		Index_t NewLandscapeTiles{};

		if (const Engine::ULevel* NewLevel{NextWorld->GetPersistentLevel()}) {
			NewActorCount = NewLevel->GetActors().size();

			for (const auto& Actor : NewLevel->GetActors()) {
				for (const auto& Component : Actor->GetComponents()) {
					if (CoreUObject::Cast<Engine::ULandscapeComponent>(Component.get()) != nullptr) {
						++NewLandscapeTiles;
					}
				}
			}
		}

		MACAW_LOG(LogEngine, Log, "Level transition '{}' (actors={}, landscapeTiles={}) -> '{}' (actors={}, landscapeTiles={}, playerStart='{}')",
			TransitionState.mLastScenePath, OldActorCount, OldLandscapeTiles, ScenePath, NewActorCount, NewLandscapeTiles, PlayerStartTag);

		return true;
	}

	bool Engine::UEngine::CompleteLoadedSceneContext(Engine::FWorldContext& Context, std::unique_ptr<Engine::FWorldContext> LoadedContext, const Core::FString& ScenePath, const Core::FString& PlayerStartTag, bool RequireActiveCamera, bool RestorePaused, Core::FString& Error) {
		if (LoadedContext == nullptr || LoadedContext->GetWorld() == nullptr) {
			Error = "Loaded scene context is invalid";

			return false;
		}

		Engine::FLevelTransitionState& TransitionState{Context.GetTransitionState()};
		const Core::FString PreviousScenePath{TransitionState.mCurrentScenePath};
		Engine::UGameInstance* GameInstance{Context.GetGameInstance()};
		Asset::FAssetManager* Assets{mProject != nullptr ? mProject->GetAssets() : nullptr};

		std::unique_ptr<Engine::UWorld> PreviousWorld{Context.DetachWorld()};

		mUpdating = true;

		if (PreviousWorld != nullptr) {
			PreviousWorld->Shutdown();
			PreviousWorld.reset();
		}

		mUpdating = false;

		Context.AttachWorld(std::move(LoadedContext->mWorld));
		MACAW_LOG(LogEngine, Log, "[SceneTransition] Destination World Attached");

		Engine::UWorld* NextWorld{Context.GetWorld()};

		if (Assets != nullptr) {
			Assets->SetPhysicsRuntime(&mPhysicsRuntime);
		}

		NextWorld->SetClothingSystem(&mClothingSystem);
		NextWorld->SetProject(mProject);
		NextWorld->SetAssets(Assets);
		NextWorld->SetPhysicsRuntime(&mPhysicsRuntime);

		if (mRenderer != nullptr && !NextWorld->AttachScene(mRenderer->AllocateScene())) {
			Error = "Could not attach the destination scene";

			return false;
		}

		NextWorld->mIncomingPlayerStartTag = PlayerStartTag;
		++mWorldGeneration;

		if (GameInstance != nullptr) {
			GameInstance->OnWorldChanged(nullptr, NextWorld);
		}

		mUpdating = true;

		const bool Started{!mShutdownRequested && NextWorld->BeginPlay() && NextWorld->GetPlayState() == Engine::EWorldPlayState::Playing && (!RequireActiveCamera || NextWorld->GetActiveCamera() != nullptr) && !mShutdownRequested};

		mUpdating = false;

		if (!Started) {
			Error = (RequireActiveCamera && NextWorld->GetActiveCamera() == nullptr) ? "Scene transition requires an active camera in the destination scene" : "The destination scene could not start";

			return false;
		}

		// 목적지 월드를 붙인 뒤에도 BeginPlay 또는 요청된 활성 카메라 검사에서 실패 가능
		// Playing 상태와 카메라 조건을 통과한 뒤 경로를 확정해 실패 시 출발 씬 경로 보존
		TransitionState.mLastScenePath = PreviousScenePath;
		TransitionState.mCurrentScenePath = ScenePath;
		MACAW_LOG(LogEngine, Log, "[SceneTransition] Destination BeginPlay");
		if (GameInstance != nullptr) {
			GameInstance->ClearPlayerStateForTravel();
		}

		if (RestorePaused) {
			NextWorld->SetPaused(true);
		}

		return true;
	}

	// 전환 실패 후 이전 씬 경로가 남아 있으면 복구를 시도
	bool Engine::UEngine::TryRestorePreviousScene(Engine::FWorldContext& Context, Engine::EWorldType WorldType, const Core::FString& PreviousScenePath) {
		Asset::FAssetManager* Assets{mProject != nullptr ? mProject->GetAssets() : nullptr};

		if (mShutdownRequested || PreviousScenePath.empty() || Assets == nullptr) {
			return false;
		}

		Core::FString RollbackError{};
		const std::filesystem::path RollbackPath{Assets->ResolvePath(Core::FilePath::FromUtf8(PreviousScenePath), RollbackError)};

		if (RollbackPath.empty()) {
			return false;
		}

		mUpdating = true;
		std::unique_ptr<Engine::FWorldContext> RollbackContext{Engine::FSceneSerializer::Load(RollbackPath, RollbackError, Assets, WorldType)};
		mUpdating = false;

		if (RollbackContext == nullptr || RollbackContext->GetWorld() == nullptr) {
			return false;
		}

		Context.AttachWorld(std::move(RollbackContext->mWorld));
		Engine::UWorld* RestoredWorld{Context.GetWorld()};
		Assets->SetPhysicsRuntime(&mPhysicsRuntime);
		RestoredWorld->SetClothingSystem(&mClothingSystem);
		RestoredWorld->SetProject(mProject);
		RestoredWorld->SetAssets(Assets);
		RestoredWorld->SetPhysicsRuntime(&mPhysicsRuntime);

		if (mRenderer != nullptr && !RestoredWorld->AttachScene(mRenderer->AllocateScene())) {
			std::unique_ptr<Engine::UWorld> FailedWorld{Context.DetachWorld()};

			if (FailedWorld != nullptr) {
				FailedWorld->Shutdown();
			}

			return false;
		}

		if (Engine::UGameInstance* GameInstance{Context.GetGameInstance()}) {
			GameInstance->OnWorldChanged(nullptr, RestoredWorld);
		}

		mUpdating = true;
		RestoredWorld->BeginPlay();
		mUpdating = false;
		if (Engine::UGameInstance* GameInstance{Context.GetGameInstance()}) {
			GameInstance->ClearPlayerStateForTravel();
		}
		++mWorldGeneration;

		return true;
	}

    bool Engine::UEngine::ProcessSceneTransition(Engine::FWorldHandle Source, Engine::FWorldHandle& Replacement, Core::FString& Error, bool RequireActiveCamera) {
        Replacement = {};
        Error.clear();

		Engine::FWorldContext* Context{FindContext(Source)};
		Engine::UWorld* World{Context != nullptr ? Context->GetWorld() : nullptr};

        if (!mInitialized || mShutdownRequested || IsDispatching() || Context == nullptr) {
            return false;
        }

		const bool LoadingInProgress{Context->IsLoadingScene()};

		if (!LoadingInProgress && (World == nullptr || !World->CanBeginActor())) {
			return false;
		}

		const bool Paused{World != nullptr && World->GetPlayState() == Engine::EWorldPlayState::Paused};
		Engine::FLevelTransitionState& State{Context->GetTransitionState()};
		Engine::UGameInstance* GameInstance{Context->GetGameInstance()};
		Engine::ULoadingScreenSubsystem* LoadingScreen{GameInstance != nullptr ? GameInstance->GetSubsystem<Engine::ULoadingScreenSubsystem>() : nullptr};
		Asset::FAssetManager* Assets{mProject != nullptr ? mProject->GetAssets() : (World != nullptr ? World->GetAssets() : nullptr)};

		// 새 전환 요청이 들어온 경우 선택된 모드에 따라 즉시 이동 또는 로딩창 예약
		if (!LoadingInProgress && World != nullptr && (World->mHasPendingTransitionRequest || !World->mPendingScenePath.empty())) {
			Engine::FLevelTransitionRequest Request{std::exchange(World->mPendingTransitionRequest, Engine::FLevelTransitionRequest{})};
			const Core::FString FallbackPath{std::exchange(World->mPendingScenePath, Core::FString{})};
			World->mHasPendingTransitionRequest = false;

			if (Request.mTargetScenePath.empty()) {
				Request.mTargetScenePath = FallbackPath;
			}

			if (Request.mTargetScenePath.empty()) {
				return false;
			}

			// 볼륨에 비어 있는 대상 맵과 로딩 UI 경로는 월드 설정 기본값으로 보완
			if (const Engine::UWorldSettings* WorldSettings{World->GetWorldSettings()}) {
				if (Request.mTargetScenePath.empty()) {
					Request.mTargetScenePath = WorldSettings->GetDefaultTargetMap();
				}

				if (Request.mLoadingWidgetAssetPath.empty()) {
					Request.mLoadingWidgetAssetPath = WorldSettings->GetDefaultLoadingWidget();
				}
			}

			if (Request.mMode == Engine::ELevelTransitionMode::LoadingScreen) {
				State.mPhase = Engine::ELevelTransitionPhase::PendingLoadingScreen;
				State.mPendingRequest = Request;
				State.mLoadingTitle = Request.mLoadingTitle;
				State.mLoadingSubtitle = Request.mLoadingSubtitle;
				State.mLoadingWidgetAssetPath = Request.mLoadingWidgetAssetPath;
				State.mTransitionFramesRendered = 0u;
				State.mLastStepTick = mFrameStepCounter;
				State.mRestorePaused = Paused;

				if (LoadingScreen != nullptr) {
					LoadingScreen->BeginLoadingWithAsset(Assets, Request.mLoadingWidgetAssetPath, Request.mLoadingTitle, Request.mLoadingSubtitle);
				}

				return false;
			}

			if (LoadingScreen != nullptr) {
				LoadingScreen->HideLoadingImmediate();
			}

			Context->ResetTransitionState();

			if (!TransitionContextToScene(*Context, Request.mTargetScenePath, Request.mTargetPlayerStartTag, RequireActiveCamera, Paused, Error)) {
				return false;
			}

			Replacement = Source;

			return true;
		}

		// 한 프레임에 여러 번 호출되어도 실제 렌더 프레임마다 한 번만 상태 전이
		if (State.mPhase != Engine::ELevelTransitionPhase::Idle && State.mLastStepTick == mFrameStepCounter) {
			return false;
		}

		// 로딩창 모드는 첫 프레임에 로딩 UI를 그린 뒤 이전 월드를 선해제하고 점진적 로드 작업 시작
		if (State.mPhase == Engine::ELevelTransitionPhase::PendingLoadingScreen) {
			State.mLastStepTick = mFrameStepCounter;
			++State.mTransitionFramesRendered;

			if (State.mTransitionFramesRendered < 1u) {
				return false;
			}

			const Engine::FLevelTransitionRequest PendingRequest{State.mPendingRequest};
			const Engine::EWorldType TargetWorldType{Context->GetWorldType()};
			const Core::FString PreviousScenePath{State.mCurrentScenePath};
			const std::filesystem::path ResolvedPath{Assets != nullptr ? Assets->ResolvePath(Core::FilePath::FromUtf8(PendingRequest.mTargetScenePath), Error) : std::filesystem::path{}};
			Asset::EAssetType AssetType{};

			if (ResolvedPath.empty() || !Asset::FAssetFile::GetType(ResolvedPath, AssetType, Error) || AssetType != Asset::EAssetType::Scene) {
				if (Error.empty()) {
					Error = "The transition target is not a valid scene asset";
				}

				RecordLevelTransitionError(*Context, Error);
				if (LoadingScreen != nullptr) {
					LoadingScreen->HideLoadingImmediate();
				}

				Context->ResetTransitionState();

				return false;
			}

			// 비동기 전환에서도 출발 상태는 여기서 한 번만 복사. 실패한 목적지를 분리할 때는 원본 보존
			if (GameInstance != nullptr) {
				GameInstance->CapturePlayerStateForTravel();
			}
			// 피크 메모리를 막기 위해 기존 월드를 완전히 해제하고 월드가 없는 상태에서 로딩 UI를 유지
			std::unique_ptr<Engine::UWorld> PreviousWorld{Context->DetachWorld()};
			MACAW_LOG(LogEngine, Log, "[SceneTransition] Previous World Detached");

			mUpdating = true;

			if (PreviousWorld != nullptr) {
				PreviousWorld->Shutdown();
				PreviousWorld.reset();
			}

			mUpdating = false;
			MACAW_LOG(LogEngine, Log, "[SceneTransition] Previous World Released");
			MACAW_LOG(LogEngine, Log, "[SceneTransition] Active World = nullptr");

			if (TargetWorldType == Engine::EWorldType::Game && Assets != nullptr) {
				bool HasOtherActiveWorld{};

				for (const auto& OtherContext : mWorldContexts) {
					if (OtherContext != nullptr && OtherContext.get() != Context && OtherContext->GetWorld() != nullptr) {
						HasOtherActiveWorld = true;
						break;
					}
				}

				if (!HasOtherActiveWorld) {
					Assets->ReleaseLevelCaches();

					// 캐시 정리 이후 커스텀 로딩 위젯 텍스처 참조를 즉시 복원
					if (LoadingScreen != nullptr && LoadingScreen->IsLoadingScreenVisible() && !PendingRequest.mLoadingWidgetAssetPath.empty()) {
						LoadingScreen->BeginLoadingWithAsset(Assets, PendingRequest.mLoadingWidgetAssetPath, PendingRequest.mLoadingTitle, PendingRequest.mLoadingSubtitle);
					}
				}
			}

			++mWorldGeneration;

			std::unique_ptr<Engine::FSceneLoadJob> Job{std::make_unique<Engine::FSceneLoadJob>()};

			if (!Job->Start(ResolvedPath, mProject, Assets, &mPhysicsRuntime, &mClothingSystem, TargetWorldType)) {
				Error = Job->GetError();
				RecordLevelTransitionError(*Context, Error);

				if (LoadingScreen != nullptr) {
					LoadingScreen->HideLoadingImmediate();
				}

				Context->ResetTransitionState();
				TryRestorePreviousScene(*Context, TargetWorldType, PreviousScenePath);
				Replacement = Source;

				return true;
			}

			Context->SetSceneLoadJob(std::move(Job));
			State.mPhase = Engine::ELevelTransitionPhase::LoadingSceneAsync;
			MACAW_LOG(LogEngine, Log, "[SceneTransition] Loading Job Started");

			if (LoadingScreen != nullptr) {
				LoadingScreen->SetLoadingProgress(0.08f, "Reading destination scene...", false);
			}

			Replacement = Source;

			return true;
		}

		// 점진적 맵 로드 진행 중이면 매 프레임 일정 시간 예산만큼 실제 로드하고 진행률 갱신
		if (State.mPhase == Engine::ELevelTransitionPhase::LoadingSceneAsync) {
			State.mLastStepTick = mFrameStepCounter;
			Engine::FSceneLoadJob* Job{Context->GetSceneLoadJob()};

			if (Job == nullptr) {
				if (LoadingScreen != nullptr) {
					LoadingScreen->HideLoadingImmediate();
				}

				Context->ResetTransitionState();

				return false;
			}

			Job->Step(8.0f);

			if (LoadingScreen != nullptr) {
				LoadingScreen->SetLoadingProgress(Job->GetProgress(), Job->GetStatusText(), false);
			}

			if (Job->HasFailed()) {
				Error = Job->GetError();
				RecordLevelTransitionError(*Context, Error);
				const Engine::EWorldType TargetWorldType{Context->GetWorldType()};
				const Core::FString PreviousScenePath{State.mCurrentScenePath};

				if (LoadingScreen != nullptr) {
					LoadingScreen->HideLoadingImmediate();
				}

				Context->ResetTransitionState();
				TryRestorePreviousScene(*Context, TargetWorldType, PreviousScenePath);
				Replacement = Source;

				return true;
			}

			if (!Job->IsReady()) {
				return false;
			}

			MACAW_LOG(LogEngine, Log, "[SceneTransition] Destination World Ready");

			const Engine::EWorldType TargetWorldType{Context->GetWorldType()};
			const Core::FString PreviousScenePath{State.mCurrentScenePath};
			const Core::FString TargetPath{State.mPendingRequest.mTargetScenePath};
			const Core::FString TargetTag{State.mPendingRequest.mTargetPlayerStartTag};
			const bool RestorePaused{State.mRestorePaused};
			std::unique_ptr<Engine::FWorldContext> LoadedContext{Job->TakeContext()};
			Context->ResetTransitionState();

			if (!CompleteLoadedSceneContext(*Context, std::move(LoadedContext), TargetPath, TargetTag, RequireActiveCamera, RestorePaused, Error)) {
				RecordLevelTransitionError(*Context, Error);
				if (LoadingScreen != nullptr) {
					LoadingScreen->HideLoadingImmediate();
				}

				// 목적지 월드가 이미 붙었다면 비어 있는 컨텍스트를 사용하는 출발 씬 복구 전에 먼저 분리
				// 복구 경로가 있고 엔진이 종료 중이 아닐 때만 실패한 월드를 종료한 뒤 같은 컨텍스트에서 출발 씬 재로딩
				if (Context->GetWorld() != nullptr && !PreviousScenePath.empty() && !mShutdownRequested) {
					auto FailedWorld{Context->DetachWorld()};
					// 분리된 월드의 종료 콜백도 엔진이 처리 중임을 IsDispatching에 알리기 위한 갱신 상태 유지
					mUpdating = true;
					FailedWorld->Shutdown();
					FailedWorld.reset();
					mUpdating = false;
				}
				if (Context->GetWorld() == nullptr) {
					TryRestorePreviousScene(*Context, TargetWorldType, PreviousScenePath);
				}

				Replacement = Source;

				return true;
			}

			if (LoadingScreen != nullptr) {
				LoadingScreen->FinishLoadingWithFade(0.25f);
			}

			MACAW_LOG(LogEngine, Log, "[SceneTransition] Completed");

			Replacement = Source;

			return true;
		}

		return false;
    }

    /**
     * @brief 월드 교체 시 증가하는 컨텍스트 세대를 반환합니다.
     */
    Uint64 Engine::UEngine::GetWorldGeneration() const {
        return mWorldGeneration;
    }

    /**
     * @brief 월드의 프레임 말 렌더 갱신을 모두 반영합니다.
     */
    void Engine::UEngine::SynchronizeWorld() {
        const Core::FScopedStatTimer StatTimer{Engine::EngineStats::Synchronize};

        for (const Engine::FWorldHandle Handle : GetWorldHandles()) {
            if (Engine::UWorld* World{GetWorld(Handle)}) {
                World->SendAllEndOfFrameUpdates();
            }
        }
    }

    /**
     * @brief 엔진 갱신 또는 소유 월드의 콜백 처리가 진행 중인지 검사합니다.
     */
    bool Engine::UEngine::IsDispatching() const {
        if (mUpdating) {
            return true;
        }

        for (const auto& Context : mWorldContexts) {
            if (Context != nullptr && Context->GetWorld() != nullptr && Context->GetWorld()->IsDispatching()) {
                return true;
            }
        }

        return false;
    }

}
