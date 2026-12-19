#pragma once

#include "Client_Defines.h"
#include "Effect_RuntimeAuthority.h"

NS_BEGIN(Client)

inline constexpr size_t EFFECT_ARTIST31470_SHADER_REGISTRY_ROW_COUNT = 35u;
inline constexpr uint32_t EFFECT_ARTIST31470_NO_PASS = ~uint32_t{0u};

enum class EFFECT_ARTIST31470_SHADER_FIDELITY : uint8_t
{
	EXACT_CACHE_DXBC_SEMANTIC_REPLAY,
	BOUNDED_EXPLICIT,
	UNRESOLVED_FAIL_CLOSED,
	NON_CORE_FORBIDDEN,
};

enum class EFFECT_ARTIST31470_SHADER_BACKEND : uint8_t
{
	NONE,
	RUNTIME_V2,
	ARTIST_V4,
	FINITE_COMMON,
};

enum class EFFECT_ARTIST31470_SHADER_OUTPUT_ROLE : uint8_t
{
	NONE,
	SCENE_COLOR_RT0,
	DISTORTION_RT1,
};

// Effect_DocumentRenderer_PreparedDocument.cpp의 CEffectDocumentRenderer::Build_PreparedDocument에서 bDrawAdmitted·eBackend 값을 읽는다.
struct EFFECT_ARTIST31470_SHADER_REGISTRY_ROW final
{
	uint32_t iOrder = 0u;
	string_view strOccurrenceId;
	string_view strRuntimeElementId;
	EFFECT_RUNTIME_RENDERER_KIND eRenderer = EFFECT_RUNTIME_RENDERER_KIND::SPRITE_PARTICLE;
	string_view strRecipeId;
	string_view strFamilyId;
	EFFECT_ARTIST31470_SHADER_FIDELITY eFidelity = EFFECT_ARTIST31470_SHADER_FIDELITY::UNRESOLVED_FAIL_CLOSED;
	EFFECT_ARTIST31470_SHADER_BACKEND eBackend = EFFECT_ARTIST31470_SHADER_BACKEND::NONE;
	uint32_t iOpcode = 0u;
	uint32_t iCurrentPassIndex = EFFECT_ARTIST31470_NO_PASS;
	string_view strSourceVertexFactoryCandidate;
	bool_t bNativeSelectionAdmitted = false;
	bool_t bDrawAdmitted = false;
	EFFECT_ARTIST31470_SHADER_OUTPUT_ROLE eSceneColorOutput = EFFECT_ARTIST31470_SHADER_OUTPUT_ROLE::NONE;
	EFFECT_ARTIST31470_SHADER_OUTPUT_ROLE eDistortionOutput = EFFECT_ARTIST31470_SHADER_OUTPUT_ROLE::NONE;
	string_view strEngineEqualityStaticSetSha256;
	string_view strRecoveredPixelShaderId;
	string_view strRecoveredPixelDxbcSha256;
	uint32_t iExpectedArtistVisualV4TextureMask = 0u;
	string_view strRecoveredVertexShaderId;
	string_view strRecoveredVertexDxbcSha256;
};

span<const EFFECT_ARTIST31470_SHADER_REGISTRY_ROW> Get_Artist31470ShaderRegistry() noexcept;

// 대표 호출 위치 · Effect_DocumentRenderer_PreparedDocument.cpp의 CEffectDocumentRenderer::Build_PreparedDocument (strOccurrenceId에 pProgramEmitter->strEvidenceId 전달)
optional<EFFECT_ARTIST31470_SHADER_REGISTRY_ROW> Find_Artist31470ShaderRegistry(
	uint32_t iOrder, string_view strOccurrenceId) noexcept;

// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_ApplyArtistFTrackASeedData (strRuntimeElementId에 Emitter.strSourceElementId 전달)
bool_t Validate_Artist31470ShaderRegistryEmitterIdentity(
	uint32_t iOrder,
	string_view strOccurrenceId,
	string_view strRuntimeElementId,
	string_view strSourceEmitterPath) noexcept;

// 호출 위치 · Effect_DocumentRenderer_PreparedDocument.cpp의 CEffectDocumentRenderer::Build_PreparedDocument 내부 람다 (strRuntimeElementId에 Emitter.strSourceElementId 전달)
bool_t Validate_Artist31470ShaderRegistryOccurrence(
	uint32_t iOrder,
	string_view strOccurrenceId,
	string_view strRuntimeElementId,
	string_view strSourceEmitterPath,
	const EFFECT_RUNTIME_PROGRAM_MATERIAL_OCCURRENCE& Occurrence) noexcept;

// 호출 위치 · Effect_DocumentRenderer_PreparedDocument.cpp의 CEffectDocumentRenderer::Build_PreparedDocument
bool_t Validate_Artist31470ShaderRegistry() noexcept;

NS_END
