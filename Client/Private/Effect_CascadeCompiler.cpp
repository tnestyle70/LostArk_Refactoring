#include "Effect_CascadeCompiler.h"
#include "Shared_Macros.h"
#include "Loading_EffectDocumentCodec.h"
#include "Effect_MaterialTemplate.h"
#include <bit>
#include <charconv>
#include <cctype>

using namespace Client;

NS_BEGIN(EffectCascadeCompilerPrivate)

std::atomic_uint64_t g_iCompileAttemptCount = 0u;
std::atomic_uint64_t g_iCompileSuccessCount = 0u;
std::atomic_uint64_t g_iCompileFailureCount = 0u;
constexpr string_view UNKNOWN_EXACT_CLASS_SCHEMA_ID = "ue3.cascade.quarantine.exact-class.v1";

class STABLE_HASH final
{
public:
	// 대표 호출 위치 · STABLE_HASH::Add_U32
	// 입력 바이트를 현재 해시 값과 XOR한 뒤 FNV 소수를 곱해 다음 바이트에 이어 쓸 해시 상태를 갱신한다.
	void Add_Byte(const uint8_t Value)
	{
		m_iValue ^= Value;
		m_iValue *= 1099511628211ull;
	}

	// 대표 호출 위치 · Hash_Inspection (Value에 Inspection.strEffectAssetId 전달)
	// Add_U64로 입력 길이를 먼저 기록해 이어지는 데이터의 범위를 구분한다.
	void Add_String(const string_view Value)
	{
		Add_U64(static_cast<uint64_t>(Value.size()));

		for (const unsigned char Byte : Value)
		{
			Add_Byte(Byte);
		}
	}

	// 호출 위치 · Hash_Inspection (Value에 Emitter.SelectedLOD.bIdentityPreserved 전달)
	// 논리값을 1 또는 0 한 바이트로 고정해 안정 해시 입력에 추가한다.
	void Add_Bool(const bool_t Value)
	{
		Add_Byte(Value ? 1u : 0u);
	}

	// 대표 호출 위치 · Hash_Inspection (Value에 Inspection.iCompilerRevision 전달)
	// 32비트 정수를 낮은 바이트부터 8비트씩 나누어 해시 입력에 추가한다.
	void Add_U32(const uint32_t Value)
	{
		for (uint32_t Shift = 0u; Shift < 32u; Shift += 8u)
		{
			Add_Byte(static_cast<uint8_t>(Value >> Shift));
		}
	}

	// 대표 호출 위치 · Hash_Inspection (Value에 System.iStableSemantic 전달)
	// 64비트 정수를 낮은 바이트부터 순서대로 추가해 호스트 메모리 표현과 분리된 해시 값을 만든다.
	void Add_U64(const uint64_t Value)
	{
		for (uint32_t Shift = 0u; Shift < 64u; Shift += 8u)
		{
			Add_Byte(static_cast<uint8_t>(Value >> Shift));
		}
	}

	// 호출 위치 · Hash_Inspection (Value에 Emitter.Geometry->fGeometryPreScale 전달)
	// 실수의 비트 패턴을 uint32_t로 읽어 정수용 안정 해시 경로에 추가한다.
	void Add_F32(const f32_t Value)
	{
		Add_U32(std::bit_cast<uint32_t>(Value));
	}

	// 대표 호출 위치 · CEffectCascadeCompiler::Matches_InputIdentity
	// 누적 해시 값을 고정 버퍼에서 문자열로 변환해 실제 작성한 길이만 반환한다.
	string Finish() const
	{
		array<char, 16u> Digits{};
		const auto Result = std::to_chars(Digits.data(), Digits.data() + Digits.size(), m_iValue, 16);
		const size_t iWritten = static_cast<size_t>(Result.ptr - Digits.data());

		return "fnv1a64:" + string(16u - iWritten, '0') + string(Digits.data(), iWritten);
	}

	// 대표 호출 위치 · Build_PropertyKey
	// m_iValue에 보관한 현재 값을 호출자가 조회할 수 있도록 반환한다.
	uint64_t Value() const
	{
		return m_iValue;
	}

private:
	uint64_t m_iValue = 1469598103934665603ull;
};

// Effect_CascadeCompiler.cpp의 Find_PropertyRule에서 strCanonicalPath 값을 읽는다.
struct PROPERTY_RULE final
{
	string_view strCanonicalPath;
	EFFECT_CASCADE_PROPERTY_STORAGE eStorage = EFFECT_CASCADE_PROPERTY_STORAGE::END;
	bool_t bRequired = false;
};

// Effect_CascadeCompiler.cpp의 Find_ClassSchema에서 strReceiptClassKey 값을 읽는다.
struct CLASS_SCHEMA final
{
	string_view strReceiptClassKey;
	EFFECT_CASCADE_OPCODE eOpcode = EFFECT_CASCADE_OPCODE::END;
	string_view strOpcodeSchemaId;
	span<const PROPERTY_RULE> Rules;
};

#define L(PATH, REQUIRED)                                                                                              \
	PROPERTY_RULE                                                                                                      \
	{                                                                                                                  \
		PATH, EFFECT_CASCADE_PROPERTY_STORAGE::LITERAL, REQUIRED                                                       \
	}
#define D(PATH, REQUIRED)                                                                                              \
	PROPERTY_RULE                                                                                                      \
	{                                                                                                                  \
		PATH, EFFECT_CASCADE_PROPERTY_STORAGE::DISTRIBUTION, REQUIRED                                                  \
	}

constexpr PROPERTY_RULE g_Acceleration[] = {
	D("acceleration", true), L("balwaysinworldspace", true), L("bapplyownerscale", false), L("lodvalidity", true)};
constexpr PROPERTY_RULE g_CameraOffset[] = {D("cameraoffset", true), L("lodvalidity", true)};
constexpr PROPERTY_RULE g_Color[] = {
	L("brequiresloopingnotification", false),
	L("lodvalidity", true),
	L("randomseedinfo.properties.randomseeds[0]", false),
	L("randomseedinfo.size", false),
	D("startalpha", true),
	L("startalpha.distribution.objectpath", false),
	D("startcolor", true),
	L("startcolor.distribution.objectpath", false)};
constexpr PROPERTY_RULE g_ColorOverLife[] = {
	D("alphaoverlife", true), L("bclampalpha", false), D("coloroverlife", true), L("lodvalidity", true)};
constexpr PROPERTY_RULE g_ColorScaleOverLife[] = {
	D("alphascaleoverlife", true),
	L("alphascaleoverlife.distribution.objectpath", false),
	D("colorscaleoverlife", true),
	L("colorscaleoverlife.distribution.objectpath", false),
	L("lodvalidity", true)};
constexpr PROPERTY_RULE g_Lifetime[] = {
	D("lifetime", true),
	L("lifetime.distribution.objectpath", false),
	L("lodvalidity", true),
	L("randomseedinfo.properties.randomseeds[0]", false),
	L("randomseedinfo.size", false)};
constexpr PROPERTY_RULE g_Location[] = {
	L("benabled", false),
	L("lodvalidity", true),
	L("randomseedinfo.hex", false),
	L("randomseedinfo.size", false),
	D("startlocation", true),
	L("startlocation.distribution.objectpath", false)};
constexpr PROPERTY_RULE g_LocationDirect[] = {
	L("benabled", true),
	D("direction", true),
	D("location", true),
	D("locationoffset", true),
	L("lodvalidity", true),
	D("scalefactor", true)};
constexpr PROPERTY_RULE g_LocationOnGround[] = {
	D("adjustlocation", true),
	L("lodvalidity", true),
	D("skiplocation", true),
	L("skiplocation.distribution.objectpath", true)};
constexpr PROPERTY_RULE g_LocationPrimitiveCylinder[] = {
	L("b3ddrawmode", false),
	L("badjustforworldspace", true),
	L("heightaxis", false),
	L("lodvalidity", true),
	L("negative_x", false),
	L("negative_z", false),
	L("positive_x", false),
	L("positive_z", false),
	L("randomseedinfo.hex", false),
	L("randomseedinfo.size", false),
	D("startheight", true),
	D("startlocation", true),
	D("startradius", true),
	L("surfaceonly", false),
	L("velocity", false),
	D("velocityscale", true)};
constexpr PROPERTY_RULE g_LocationPrimitiveCylinderSpin[] = {
	L("badjustforworldspace", true),
	L("benabled", false),
	L("lodvalidity", true),
	L("negative_x", false),
	L("negative_y", false),
	L("positive_y", false),
	L("randomseedinfo.hex", false),
	L("randomseedinfo.properties.randomseeds[0]", false),
	L("randomseedinfo.size", false),
	D("spinangle", true),
	L("spinaxis", false),
	D("startcylinderrot", true),
	D("startheight", true),
	D("startlocation", true),
	D("startradius", true),
	L("surfaceonly", true),
	L("velocity", false),
	D("velocityscale", true)};
constexpr PROPERTY_RULE g_LocationPrimitiveSphere[] = {
	L("b3ddrawmode", false),
	L("benabled", false),
	L("lodvalidity", true),
	D("startlocation", true),
	D("startradius", true),
	L("surfaceonly", false),
	L("velocity", true),
	D("velocityscale", true)};
constexpr PROPERTY_RULE g_MeshRotation[] = {
	L("lodvalidity", true),
	L("randomseedinfo.hex", false),
	L("randomseedinfo.size", false),
	D("startrotation", true),
	L("startrotation.distribution.objectpath", false)};
constexpr PROPERTY_RULE g_MeshRotationRate[] = {L("lodvalidity", true), D("startrotationrate", true)};
constexpr PROPERTY_RULE g_MeshRotationRateMultiplyLife[] = {D("lifemultiplier", true), L("lodvalidity", true)};
constexpr PROPERTY_RULE g_MeshRotationRateOverLife[] = {
	L("benabled", false), L("lodvalidity", true), D("rotrate", true)};
constexpr PROPERTY_RULE g_OrientationAxisLock[] = {L("lockaxisflags", true), L("lodvalidity", true)};
constexpr PROPERTY_RULE g_ParameterDynamic[] = {
	L("dynamicparams[0].bscalevelocitybyparamvalue", true),
	L("dynamicparams[0].bspawntimeonly", true),
	L("dynamicparams[0].buseemittertime", true),
	L("dynamicparams[0].paramname", true),
	D("dynamicparams[0].paramvalue", true),
	L("dynamicparams[0].valuemethod", true),
	L("dynamicparams[1].bscalevelocitybyparamvalue", true),
	L("dynamicparams[1].bspawntimeonly", true),
	L("dynamicparams[1].buseemittertime", true),
	L("dynamicparams[1].paramname", true),
	D("dynamicparams[1].paramvalue", true),
	L("dynamicparams[1].valuemethod", true),
	L("dynamicparams[2].bscalevelocitybyparamvalue", true),
	L("dynamicparams[2].bspawntimeonly", true),
	L("dynamicparams[2].buseemittertime", true),
	L("dynamicparams[2].paramname", true),
	D("dynamicparams[2].paramvalue", true),
	L("dynamicparams[2].valuemethod", true),
	L("dynamicparams[3].bscalevelocitybyparamvalue", true),
	L("dynamicparams[3].bspawntimeonly", true),
	L("dynamicparams[3].buseemittertime", true),
	L("dynamicparams[3].paramname", true),
	D("dynamicparams[3].paramvalue", true),
	L("dynamicparams[3].valuemethod", true),
	L("lodvalidity", true),
	L("updateflags", true)};
constexpr PROPERTY_RULE g_Required[] = {
	L("ballowimageflipping", false),
	L("bdelayfirstlooponly", false),
	L("bdrawshadowrenderpass", false),
	L("bkilloncompleted", false),
	L("bkillondeactivate", false),
	L("boffsetcenter", false),
	L("bsquareimageflipping", false),
	L("buselegacyemittertime", false),
	L("buselocalspace", false),
	L("emitterdelay", false),
	L("emitterduration", false),
	L("emitterloops", true),
	L("interpolationmethod", false),
	L("lodvalidity", true),
	L("material", true),
	L("nearculldistance", false),
	L("offsetcenterx", false),
	L("offsetcentery", false),
	L("randomimagetime", true),
	L("screenalignment", false),
	L("sortmode", false),
	D("spawnrate", true),
	L("subimages_horizontal", false),
	L("subimages_vertical", false)};
constexpr PROPERTY_RULE g_Rotation[] = {L("lodvalidity", true), D("startrotation", true)};
constexpr PROPERTY_RULE g_RotationRate[] = {L("lodvalidity", true), D("startrotationrate", true)};
constexpr PROPERTY_RULE g_Size[] = {
	L("lodvalidity", true),
	L("randomseedinfo.hex", false),
	L("randomseedinfo.size", false),
	D("startsize", true),
	L("startsize.distribution.objectpath", false)};
constexpr PROPERTY_RULE g_SizeMultiplyLife[] = {
	L("benabled", false), D("lifemultiplier", true), L("lodvalidity", true)};
constexpr PROPERTY_RULE g_Spawn[] = {
	L("burstlist[0].count", false),
	L("burstlist[0].countlow", false),
	L("burstlist[0].time", false),
	L("lodvalidity", true),
	D("rate", true),
	L("rate.distribution.objectpath", false),
	D("ratescale", true)};
constexpr PROPERTY_RULE g_SpawnPerUnit[] = {L("lodvalidity", true), D("spawnperunit", true), L("unitscalar", true)};
constexpr PROPERTY_RULE g_SubUV[] = {L("lodvalidity", true), D("subimageindex", true)};
constexpr PROPERTY_RULE g_TypeDataDecal[] = {L("lodvalidity", true), L("nearplane", true)};
constexpr PROPERTY_RULE g_TypeDataLight[] = {
	L("b3ddrawmode", true),
	L("lodvalidity", true),
	L("pointlightcomponent", true),
	L("pointlightcomponent.objectpath", true)};
constexpr PROPERTY_RULE g_TypeDataMesh[] = {
	L("ballowmotionblur", false),
	L("boverridematerial", true),
	L("lodvalidity", true),
	L("mesh", true),
	L("pitch", false),
	L("roll", false),
	L("yaw", false)};
constexpr PROPERTY_RULE g_TypeDataRibbon[] = {
	L("btangentrecalculationeveryframe", true),
	L("distancetessellationstepsize", true),
	L("lodvalidity", true),
	L("tilingdistance", true)};
constexpr PROPERTY_RULE g_Velocity[] = {
	L("benabled", false),
	L("lodvalidity", true),
	L("randomseedinfo.hex", false),
	L("randomseedinfo.size", false),
	D("startvelocity", true),
	D("startvelocityradial", true)};
constexpr PROPERTY_RULE g_VelocityOverLife[] = {L("lodvalidity", true), D("veloverlife", true)};

#undef L
#undef D

const array<CLASS_SCHEMA, 32u> g_ClassSchemas = {
	{{"particlemoduleacceleration",
	  EFFECT_CASCADE_OPCODE::ACCELERATION,
	  "ue3.cascade.particlemoduleacceleration.v1",
	  g_Acceleration},
	 {"particlemodulecameraoffset",
	  EFFECT_CASCADE_OPCODE::CAMERA_OFFSET,
	  "ue3.cascade.particlemodulecameraoffset.v1",
	  g_CameraOffset},
	 {"particlemodulecolor", EFFECT_CASCADE_OPCODE::COLOR, "ue3.cascade.particlemodulecolor.v1", g_Color},
	 {"particlemodulecoloroverlife",
	  EFFECT_CASCADE_OPCODE::COLOR_OVER_LIFE,
	  "ue3.cascade.particlemodulecoloroverlife.v1",
	  g_ColorOverLife},
	 {"particlemodulecolorscaleoverlife",
	  EFFECT_CASCADE_OPCODE::COLOR_SCALE_OVER_LIFE,
	  "ue3.cascade.particlemodulecolorscaleoverlife.v1",
	  g_ColorScaleOverLife},
	 {"particlemodulelifetime", EFFECT_CASCADE_OPCODE::LIFETIME, "ue3.cascade.particlemodulelifetime.v1", g_Lifetime},
	 {"particlemodulelocation", EFFECT_CASCADE_OPCODE::LOCATION, "ue3.cascade.particlemodulelocation.v1", g_Location},
	 {"particlemodulelocationdirect",
	  EFFECT_CASCADE_OPCODE::LOCATION_DIRECT,
	  "ue3.cascade.particlemodulelocationdirect.v1",
	  g_LocationDirect},
	 {"particlemodulelocationonground",
	  EFFECT_CASCADE_OPCODE::LOCATION_ON_GROUND,
	  "ue3.cascade.particlemodulelocationonground.v1",
	  g_LocationOnGround},
	 {"particlemodulelocationprimitivecylinder",
	  EFFECT_CASCADE_OPCODE::LOCATION_PRIMITIVE_CYLINDER,
	  "ue3.cascade.particlemodulelocationprimitivecylinder.v1",
	  g_LocationPrimitiveCylinder},
	 {"particlemodulelocationprimitivecylinderspin",
	  EFFECT_CASCADE_OPCODE::LOCATION_PRIMITIVE_CYLINDER_SPIN,
	  "ue3.cascade.particlemodulelocationprimitivecylinderspin.v1",
	  g_LocationPrimitiveCylinderSpin},
	 {"particlemodulelocationprimitivesphere",
	  EFFECT_CASCADE_OPCODE::LOCATION_PRIMITIVE_SPHERE,
	  "ue3.cascade.particlemodulelocationprimitivesphere.v1",
	  g_LocationPrimitiveSphere},
	 {"particlemodulemeshrotation",
	  EFFECT_CASCADE_OPCODE::MESH_ROTATION,
	  "ue3.cascade.particlemodulemeshrotation.v1",
	  g_MeshRotation},
	 {"particlemodulemeshrotationrate",
	  EFFECT_CASCADE_OPCODE::MESH_ROTATION_RATE,
	  "ue3.cascade.particlemodulemeshrotationrate.v1",
	  g_MeshRotationRate},
	 {"particlemodulemeshrotationratemultiplylife",
	  EFFECT_CASCADE_OPCODE::MESH_ROTATION_RATE_MULTIPLY_LIFE,
	  "ue3.cascade.particlemodulemeshrotationratemultiplylife.v1",
	  g_MeshRotationRateMultiplyLife},
	 {"particlemodulemeshrotationrateoverlife",
	  EFFECT_CASCADE_OPCODE::MESH_ROTATION_RATE_OVER_LIFE,
	  "ue3.cascade.particlemodulemeshrotationrateoverlife.v1",
	  g_MeshRotationRateOverLife},
	 {"particlemoduleorientationaxislock",
	  EFFECT_CASCADE_OPCODE::ORIENTATION_AXIS_LOCK,
	  "ue3.cascade.particlemoduleorientationaxislock.v1",
	  g_OrientationAxisLock},
	 {"particlemoduleparameterdynamic",
	  EFFECT_CASCADE_OPCODE::PARAMETER_DYNAMIC,
	  "ue3.cascade.particlemoduleparameterdynamic.v1",
	  g_ParameterDynamic},
	 {"particlemodulerequired", EFFECT_CASCADE_OPCODE::REQUIRED, "ue3.cascade.particlemodulerequired.v1", g_Required},
	 {"particlemodulerotation", EFFECT_CASCADE_OPCODE::ROTATION, "ue3.cascade.particlemodulerotation.v1", g_Rotation},
	 {"particlemodulerotationrate",
	  EFFECT_CASCADE_OPCODE::ROTATION_RATE,
	  "ue3.cascade.particlemodulerotationrate.v1",
	  g_RotationRate},
	 {"particlemodulesize", EFFECT_CASCADE_OPCODE::SIZE, "ue3.cascade.particlemodulesize.v1", g_Size},
	 {"particlemodulesizemultiplylife",
	  EFFECT_CASCADE_OPCODE::SIZE_MULTIPLY_LIFE,
	  "ue3.cascade.particlemodulesizemultiplylife.v1",
	  g_SizeMultiplyLife},
	 {"particlemodulespawn", EFFECT_CASCADE_OPCODE::SPAWN, "ue3.cascade.particlemodulespawn.v1", g_Spawn},
	 {"particlemodulespawnperunit",
	  EFFECT_CASCADE_OPCODE::SPAWN_PER_UNIT,
	  "ue3.cascade.particlemodulespawnperunit.v1",
	  g_SpawnPerUnit},
	 {"particlemodulesubuv", EFFECT_CASCADE_OPCODE::SUBUV, "ue3.cascade.particlemodulesubuv.v1", g_SubUV},
	 {"particlemoduletypedatadecal",
	  EFFECT_CASCADE_OPCODE::TYPE_DATA_DECAL,
	  "ue3.cascade.particlemoduletypedatadecal.v1",
	  g_TypeDataDecal},
	 {"particlemoduletypedatalight",
	  EFFECT_CASCADE_OPCODE::TYPE_DATA_LIGHT,
	  "ue3.cascade.particlemoduletypedatalight.v1",
	  g_TypeDataLight},
	 {"particlemoduletypedatamesh",
	  EFFECT_CASCADE_OPCODE::TYPE_DATA_MESH,
	  "ue3.cascade.particlemoduletypedatamesh.v1",
	  g_TypeDataMesh},
	 {"particlemoduletypedataribbon",
	  EFFECT_CASCADE_OPCODE::TYPE_DATA_RIBBON,
	  "ue3.cascade.particlemoduletypedataribbon.v1",
	  g_TypeDataRibbon},
	 {"particlemodulevelocity", EFFECT_CASCADE_OPCODE::VELOCITY, "ue3.cascade.particlemodulevelocity.v1", g_Velocity},
	 {"particlemodulevelocityoverlifetime",
	  EFFECT_CASCADE_OPCODE::VELOCITY_OVER_LIFE,
	  "ue3.cascade.particlemodulevelocityoverlifetime.v1",
	  g_VelocityOverLife}}};

// 대표 호출 위치 · CEffectCascadeCompiler::Compile_SourceInspection (ReceiptClassKey에 Coverage.strNormalizedClass 전달)
// g_ClassSchemas에서 strReceiptClassKey 값이 ReceiptClassKey와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const CLASS_SCHEMA* Find_ClassSchema(const string_view ReceiptClassKey)
{
	const auto Iterator = std::find_if(
		g_ClassSchemas.begin(),
		g_ClassSchemas.end(),
		[ReceiptClassKey](const CLASS_SCHEMA& Schema)
		{
			return Schema.strReceiptClassKey == ReceiptClassKey;
		});

	return Iterator == g_ClassSchemas.end() ? nullptr : &*Iterator;
}

// 대표 호출 위치 · Is_Sha256
// Value의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
bool_t Is_LowerHex(const string_view Value)
{
	return !Value.empty() && std::all_of(
								 Value.begin(),
								 Value.end(),
								 [](const unsigned char Character)
								 {
									 return std::isdigit(Character) || (Character >= 'a' && Character <= 'f');
								 });
}

// 대표 호출 위치 · Build_ModuleReference (Value에 Source.strSourceRecordSha256 전달)
// Value.size() 값이 64u와 같은 경우 그리고 Is_LowerHex(Value) 검사를 통과한 경우 true를 반환한다.
bool_t Is_Sha256(const string_view Value)
{
	return Value.size() == 64u && Is_LowerHex(Value);
}

// 대표 호출 위치 · CEffectCascadeCompiler::Matches_InputIdentity (Value에 Inspection.strInspectionHash 전달)
// Value의 접두사를 "sha256:"와 비교해 문자열을 분류한다.
bool_t Is_InputIdentity(const string_view Value)
{
	return (Value.starts_with("sha256:") && Value.size() == 71u && Is_LowerHex(Value.substr(7u))) ||
		   (Value.starts_with("fnv1a64:") && Value.size() == 24u && Is_LowerHex(Value.substr(8u)));
}

// 대표 호출 위치 · CEffectCascadeCompiler::Compile_SourceInspection (Value에 SourceProperty.strPropertyPath 전달)
// Value의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
bool_t Is_CanonicalPropertyPath(const string_view Value)
{
	return !Value.empty() && Value.size() <= 256u &&
		   std::all_of(
			   Value.begin(),
			   Value.end(),
			   [](const unsigned char Character)
			   {
				   return std::islower(Character) || std::isdigit(Character) || Character == '_' || Character == '.' ||
						  Character == '[' || Character == ']';
			   });
}

// 대표 호출 위치 · Validate_ClassLineage (Value에 Out.strReceiptNormalizedClass 전달)
// Value의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
bool_t Is_CanonicalClassKey(const string_view Value)
{
	return !Value.empty() && Value.size() <= 128u &&
		   std::all_of(
			   Value.begin(),
			   Value.end(),
			   [](const unsigned char Character)
			   {
				   return std::islower(Character) || std::isdigit(Character) || Character == '_';
			   });
}

// 대표 호출 위치 · Validate_ClassLineage (Value에 Out.strAliasId 전달)
// Value의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
bool_t Is_CanonicalAliasId(const string_view Value)
{
	return !Value.empty() && Value.size() <= 192u &&
		   std::all_of(
			   Value.begin(),
			   Value.end(),
			   [](const unsigned char Character)
			   {
				   return std::islower(Character) || std::isdigit(Character) || Character == '_' || Character == '.' ||
						  Character == '-';
			   });
}

// 대표 호출 위치 · Is_ExpectedSourceIdentity
// Value의 접두사를 "sha256:"와 비교해 문자열을 분류한다.
bool_t Is_ExpectedExternalIdentityToken(const string_view Value)
{
	return Value.starts_with("sha256:") && Value.size() == 71u && Is_LowerHex(Value.substr(7u));
}

// 대표 호출 위치 · CEffectCascadeCompiler::Matches_InputIdentity
// Identity.eKind 값을 조건식에서 대조해 허용 가능한 상태인지 검사한다.
bool_t Is_ExpectedSourceIdentity(const EFFECT_CASCADE_EXPECTED_SOURCE_IDENTITY& Identity)
{
	return Identity.eKind < EFFECT_CASCADE_EXTERNAL_SOURCE_IDENTITY_KIND::END &&
		   Is_InputIdentity(Identity.strExpectedCanonicalDocumentIdentity) &&
		   Is_ExpectedExternalIdentityToken(Identity.strExpectedExternalIdentityToken);
}

// 대표 호출 위치 · Validate_InspectionStructure (Blockers에 Geometry.ChannelConsumptionBlockers 전달)
// bRequired 조건이 켜진 경우 그리고 Blockers가 비어 있는 경우 false를 반환한다. Blockers의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
bool_t Is_CanonicalBlockerSet(const vector<string>& Blockers, const bool_t bRequired)
{
	if (bRequired && Blockers.empty())
	{
		return false;
	}

	unordered_set<string> Unique;

	return std::all_of(
		Blockers.begin(),
		Blockers.end(),
		[&Unique](const string& Blocker)
		{
			return !Blocker.empty() && Blocker.size() <= 128u &&
				   std::all_of(
					   Blocker.begin(),
					   Blocker.end(),
					   [](const unsigned char Character)
					   {
						   return std::isupper(Character) || std::isdigit(Character) || Character == '_';
					   }) &&
				   Unique.insert(Blocker).second;
		});
}

// 호출 위치 · CEffectCascadeCompiler::Compile_SourceInspection (Out에 Opcode.HandlerReceipt 전달)
// pSchema의 strReceiptClassKey 값을 입력으로 사용한다.
bool_t Validate_ClassLineage(
	const EFFECT_SOURCE_MODULE_COVERAGE_DESC& Coverage,
	const CLASS_SCHEMA* pSchema,
	EFFECT_CASCADE_HANDLER_RECEIPT& Out)
{
	Out.strReceiptNormalizedClass = Coverage.strNormalizedClass;
	Out.strExactSourceClass = Coverage.strExactSourceClass;
	Out.strAliasId = Coverage.strAliasId;

	if (!Is_CanonicalClassKey(Out.strReceiptNormalizedClass) ||
		(nullptr != pSchema && Out.strReceiptNormalizedClass != pSchema->strReceiptClassKey))
	{
		return false;
	}

	if (nullptr == pSchema)
	{
		if (!Is_CanonicalClassKey(Out.strExactSourceClass) || !Out.strAliasId.empty() ||
			Out.strExactSourceClass != Out.strReceiptNormalizedClass)
		{
			return false;
		}

		Out.eClassLineageStatus = EFFECT_CASCADE_CLASS_LINEAGE_STATUS::EXACT_CLASS_HANDLER_QUARANTINED;
		Out.bExactClassLineagePreserved = true;
		return true;
	}

	if (Out.strExactSourceClass.empty() && Out.strAliasId.empty())
	{
		Out.eClassLineageStatus = EFFECT_CASCADE_CLASS_LINEAGE_STATUS::RECEIPT_NORMALIZED_ONLY;
		Out.bExactClassLineagePreserved = false;
		return true;
	}

	if (Out.strExactSourceClass.empty() || !Is_CanonicalClassKey(Out.strExactSourceClass))
	{
		return false;
	}

	Out.bExactClassLineagePreserved = true;

	if (Out.strExactSourceClass == Out.strReceiptNormalizedClass)
	{
		if (!Out.strAliasId.empty())
		{
			return false;
		}

		Out.eClassLineageStatus = EFFECT_CASCADE_CLASS_LINEAGE_STATUS::EXACT_SOURCE_CLASS;
		return true;
	}

	// 판단 1. 빈 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (Out.strAliasId.empty())
	{
		return false;
	}

	if (!Is_CanonicalAliasId(Out.strAliasId))
	{
		return false;
	}

	/* Alias execution is intentionally closed until a reviewed, explicit
		 * exact-class -> schema alias registry is added by the execution
		 * compiler owner. A well-shaped free-form alias is preserved as
		 * evidence, but never becomes an executable alias in G04. */
	Out.eClassLineageStatus = EFFECT_CASCADE_CLASS_LINEAGE_STATUS::EXPLICIT_ALIAS_EXECUTION_UNAPPROVED;

	return true;
}

// 대표 호출 위치 · Build_ModuleReference (Value에 Source.strSourceObjectId 전달)
// Marker 값이 std::string_view::npos와 같은 경우 또는 Marker 값이 0u와 같은 경우 false를 반환한다. Index의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
bool_t Is_SourceObjectId(const string_view Value)
{
	const size_t Marker = Value.rfind(":export:");

	if (Marker == string_view::npos || Marker == 0u)
	{
		return false;
	}

	const string_view Index = Value.substr(Marker + 8u);

	return !Index.empty() && std::all_of(
								 Index.begin(),
								 Index.end(),
								 [](const unsigned char Character)
								 {
									 return std::isdigit(Character);
								 });
}

// 대표 호출 위치 · CEffectCascadeCompiler::Compile_SourceInspection (EmitterPath에 Emitter.SelectedLOD.strEmitterPath 전달)
// 문자열 버퍼를 from_chars로 숫자 변환한다. 변환 오류와 입력 끝까지 소비했는지를 검사한다.
bool_t Is_SelectedLodPath(const string_view EmitterPath, const string_view SelectedPath)
{
	const string Prefix = string(EmitterPath) + ".particlelodlevel_";

	if (!SelectedPath.starts_with(Prefix))
	{
		return false;
	}

	const string_view Suffix = SelectedPath.substr(Prefix.size());

	// 판단 1. Suffix에 첫 원소가 있어야 인덱스나 끝 원소를 사용할 수 있다. 빈 목록은 이 지점에서 처리한다.
	if (Suffix.empty() || !std::all_of(
							  Suffix.begin(),
							  Suffix.end(),
							  [](const unsigned char Character)
							  {
								  return std::isdigit(Character);
							  }))
	{
		return false;
	}

	if (Suffix.size() > 1u && Suffix.front() == '0')
	{
		return false;
	}

	uint32_t ParsedObjectSuffix = 0u;
	const auto Parsed = std::from_chars(Suffix.data(), Suffix.data() + Suffix.size(), ParsedObjectSuffix);

	return Parsed.ec == std::errc{} && Parsed.ptr == Suffix.data() + Suffix.size();
}

// 호출 위치 · Is_EmitterNodeLodLineage (반환값을 SystemPackage에 저장)
// 영문 대문자를 소문자로 바꿔 이름의 대소문자 차이 없이 비교할 수 있게 한다.
string Lower_Ascii(const string_view Value)
{
	string Result(Value);
	std::transform(
		Result.begin(),
		Result.end(),
		Result.begin(),
		[](const unsigned char Character)
		{
			return static_cast<char>(std::tolower(Character));
		});

	return Result;
}

// 대표 호출 위치 · CEffectCascadeCompiler::Compile_SourceInspection (SourceSystemId에 Emitter.Identity.strSourceSystemId 전달)
// 원본 파티클 시스템 ID의 계통과 sprite emitter 이름을 대조해 해당 LOD 행이 같은 원본에 속하는지 확인한다.
bool_t Is_EmitterNodeLodLineage(
	const string_view SourceSystemId,
	const string_view EmitterPath,
	const string_view EmitterNodeId,
	const string_view LodNodeId)
{
	const size_t SystemDot = SourceSystemId.find('.');
	const size_t EmitterMarker = EmitterNodeId.rfind(":export:");
	const size_t LodMarker = LodNodeId.rfind(":export:");

	if (SystemDot == string_view::npos || SystemDot == 0u || EmitterMarker == string_view::npos ||
		EmitterMarker == 0u || LodMarker == string_view::npos || LodMarker == 0u)
	{
		return false;
	}

	const string SystemPackage = Lower_Ascii(SourceSystemId.substr(0u, SystemDot));
	const string EmitterPackage = Lower_Ascii(EmitterNodeId.substr(0u, EmitterMarker));
	const string LodPackage = Lower_Ascii(LodNodeId.substr(0u, LodMarker));
	const string LowerSystem = Lower_Ascii(SourceSystemId);
	const string LowerEmitterPath = Lower_Ascii(EmitterPath);

	return SystemPackage == EmitterPackage && SystemPackage == LodPackage && EmitterNodeId != LodNodeId &&
		   LowerEmitterPath.starts_with(LowerSystem + ".particlespriteemitter_");
}

// 대표 호출 위치 · CEffectCascadeCompiler::Compile_SourceInspection (AssetId에 Recipe.GeometryBinding.strAssetId 전달)
// AssetId에 “.wmodel”, “..” 표기를 결합해 같은 명명 규칙의 식별값을 구성한다.
bool_t Is_SafeGeometryAssetId(const string_view AssetId)
{
	if (AssetId.empty() || AssetId.size() > 260u || !AssetId.starts_with("Effect/") || !AssetId.ends_with(".wmodel") ||
		AssetId.find('\\') != string_view::npos || AssetId.find(':') != string_view::npos || AssetId.front() == '/' ||
		AssetId.back() == '/')
	{
		return false;
	}

	size_t Begin = 0u;

	while (Begin < AssetId.size())
	{
		const size_t End = AssetId.find('/', Begin);
		const string_view Component = AssetId.substr(Begin, End == string_view::npos ? string_view::npos : End - Begin);

		// 판단 1. 메시 자산 ID는 허용된 루트 아래의 개별 .wmodel을 가리켜야 한다. 빈 경로 조각과 상위 폴더 이동을 거부해 다른 파일을 같은 자산으로 해석하지 않는다.
		if (Component.empty() || Component == "." || Component == "..")
		{
			return false;
		}

		if (End == string_view::npos)
		{
			break;
		}

		Begin = End + 1u;
	}

	return true;
}

// 대표 호출 위치 · CEffectCascadeCompiler::Compile_SourceInspection (Blockers에 Geometry.ChannelConsumptionBlockers 전달)
// Blocker 항목을 Blockers 끝에 추가해 수집한 순서를 보존한다.
void Append_Blocker(vector<string>& Blockers, const string_view Blocker)
{
	if (!Blocker.empty() && std::find(Blockers.begin(), Blockers.end(), Blocker) == Blockers.end())
	{
		Blockers.emplace_back(Blocker);
	}
}

// 호출 위치 · CEffectCascadeCompiler::Compile_SourceInspection (Storage에 SourceProperty.strStorage 전달)
// Storage의 "literal" 토큰을 EFFECT_CASCADE_PROPERTY_STORAGE::LITERAL로 해석해 Out에 기록한다.
bool_t Parse_Storage(const string_view Storage, EFFECT_CASCADE_PROPERTY_STORAGE& Out)
{
	if (Storage == "literal")
	{
		Out = EFFECT_CASCADE_PROPERTY_STORAGE::LITERAL;
	}
	else if (Storage == "distribution")
	{
		Out = EFFECT_CASCADE_PROPERTY_STORAGE::DISTRIBUTION;
	}
	else
	{
		return false;
	}

	return true;
}

// 대표 호출 위치 · Build_ModuleReference (Role에 Source.strRole 전달)
// Role의 "REQUIRED" 토큰을 EFFECT_CASCADE_MODULE_ROLE::REQUIRED로 해석해 Out에 기록한다.
bool_t Parse_ModuleRole(const string_view Role, EFFECT_CASCADE_MODULE_ROLE& Out)
{
	if (Role == "REQUIRED")
	{
		Out = EFFECT_CASCADE_MODULE_ROLE::REQUIRED;
	}
	else if (Role == "MODULE")
	{
		Out = EFFECT_CASCADE_MODULE_ROLE::MODULE;
	}
	else if (Role == "SPAWN")
	{
		Out = EFFECT_CASCADE_MODULE_ROLE::SPAWN;
	}
	else if (Role == "TYPE_DATA")
	{
		Out = EFFECT_CASCADE_MODULE_ROLE::TYPE_DATA;
	}
	else
	{
		return false;
	}

	return true;
}

// 대표 호출 위치 · CEffectCascadeCompiler::Compile_SourceInspection (Provenance에 SourceProperty.strProvenance 전달)
// Provenance의 "SOURCE_TAGGED_PRIMITIVE" 토큰을 EFFECT_CASCADE_PROPERTY_PROVENANCE::SOURCE_TAGGED_PRIMITIVE로 해석해 Out에 기록한다.
bool_t Parse_Provenance(const string_view Provenance, EFFECT_CASCADE_PROPERTY_PROVENANCE& Out)
{
	// 판단 1. 태그에서 얻은 원본 값, 변환해 도출한 값, 실제 패키지와 대조한 값은 서로 다른 근거로 기록한다. 등록되지 않은 표기는 확인된 원본값으로 해석하지 않는다.
	if (Provenance == "SOURCE_TAGGED_PRIMITIVE")
	{
		Out = EFFECT_CASCADE_PROPERTY_PROVENANCE::SOURCE_TAGGED_PRIMITIVE;
	}
	else if (Provenance == "RAW_DISTRIBUTION_TO_TYPED_SOURCE_RECIPE")
	{
		Out = EFFECT_CASCADE_PROPERTY_PROVENANCE::RAW_DISTRIBUTION_TO_TYPED_SOURCE_RECIPE;
	}
	else if (Provenance == "DETERMINISTIC_REFERENCE_METADATA_JOIN")
	{
		Out = EFFECT_CASCADE_PROPERTY_PROVENANCE::DETERMINISTIC_REFERENCE_METADATA_JOIN;
	}
	else if (Provenance == "OPAQUE_HEX_METADATA_ONLY")
	{
		Out = EFFECT_CASCADE_PROPERTY_PROVENANCE::OPAQUE_HEX_METADATA_ONLY;
	}
	else if (Provenance == "OBJECT_REFERENCE_TARGET_OR_CLASS_DEFAULT_UNRESOLVED")
	{
		Out = EFFECT_CASCADE_PROPERTY_PROVENANCE::OBJECT_REFERENCE_TARGET_OR_CLASS_DEFAULT_UNRESOLVED;
	}
	else if (Provenance == "SEED_ARRAY_SOURCE_DECODED_CONSUMPTION_UNRESOLVED")
	{
		Out = EFFECT_CASCADE_PROPERTY_PROVENANCE::SEED_ARRAY_SOURCE_DECODED_CONSUMPTION_UNRESOLVED;
	}
	else if (Provenance == "MODULE_DEFAULT_OR_NATIVE_TAIL_UNRESOLVED")
	{
		Out = EFFECT_CASCADE_PROPERTY_PROVENANCE::MODULE_DEFAULT_OR_NATIVE_TAIL_UNRESOLVED;
	}
	else if (Provenance == "PINNED_SOURCE_RECORD_PHYSICAL_ABSENT")
	{
		Out = EFFECT_CASCADE_PROPERTY_PROVENANCE::PINNED_SOURCE_RECORD_PHYSICAL_ABSENT;
	}
	else if (Provenance == "RECORD_DECODED_PACKAGE_IDENTITY_UNPINNED")
	{
		Out = EFFECT_CASCADE_PROPERTY_PROVENANCE::RECORD_DECODED_PACKAGE_IDENTITY_UNPINNED;
	}
	else if (Provenance == "SOURCE_EXACT_PHYSICAL_PACKAGE")
	{
		Out = EFFECT_CASCADE_PROPERTY_PROVENANCE::SOURCE_EXACT_PHYSICAL_PACKAGE;
	}
	else
	{
		return false;
	}

	return true;
}

// 대표 호출 위치 · CEffectCascadeCompiler::Compile_SourceInspection (Status에 Property.eCoverageStatus 전달)
// 성공 경로에서 OutBlockerRequirement에 EFFECT_CASCADE_BLOCKER_REQUIREMENT::BLOCKERS_PROHIBITED를 기록한다. 호출자가 결과를 사용할 수 있는지는 반환값으로 알린다.
bool_t Validate_PropertyEvidenceMatrix(
	const EFFECT_CASCADE_PROPERTY_STORAGE Storage,
	const EFFECT_SOURCE_COVERAGE_STATUS Status,
	const EFFECT_CASCADE_PROPERTY_PROVENANCE Provenance,
	EFFECT_CASCADE_BLOCKER_REQUIREMENT& OutBlockerRequirement)
{
	OutBlockerRequirement = EFFECT_CASCADE_BLOCKER_REQUIREMENT::BLOCKERS_PROHIBITED;

	if (Storage == EFFECT_CASCADE_PROPERTY_STORAGE::LITERAL &&
		Status == EFFECT_SOURCE_COVERAGE_STATUS::SOURCE_DECODED &&
		Provenance == EFFECT_CASCADE_PROPERTY_PROVENANCE::SOURCE_TAGGED_PRIMITIVE)
	{
		return true;
	}

	if (Storage == EFFECT_CASCADE_PROPERTY_STORAGE::LITERAL && Status == EFFECT_SOURCE_COVERAGE_STATUS::METADATA_ONLY &&
		(Provenance == EFFECT_CASCADE_PROPERTY_PROVENANCE::DETERMINISTIC_REFERENCE_METADATA_JOIN ||
		 Provenance == EFFECT_CASCADE_PROPERTY_PROVENANCE::OPAQUE_HEX_METADATA_ONLY ||
		 Provenance == EFFECT_CASCADE_PROPERTY_PROVENANCE::SEED_ARRAY_SOURCE_DECODED_CONSUMPTION_UNRESOLVED))
	{
		return true;
	}

	// 판단 1-1. 저장 방식만으로 물리 원본이 입증되지는 않는다.
	// 변환된 분포와 패키지 식별이 부족한 기록은 해당 속성에 차단 사유를 남겨야 다음 검사가 통과한다.
	if (Storage == EFFECT_CASCADE_PROPERTY_STORAGE::DISTRIBUTION &&
		Status == EFFECT_SOURCE_COVERAGE_STATUS::DETERMINISTIC_CONVERSION &&
		(Provenance == EFFECT_CASCADE_PROPERTY_PROVENANCE::RAW_DISTRIBUTION_TO_TYPED_SOURCE_RECIPE ||
		 Provenance == EFFECT_CASCADE_PROPERTY_PROVENANCE::PINNED_SOURCE_RECORD_PHYSICAL_ABSENT ||
		 Provenance == EFFECT_CASCADE_PROPERTY_PROVENANCE::RECORD_DECODED_PACKAGE_IDENTITY_UNPINNED ||
		 Provenance == EFFECT_CASCADE_PROPERTY_PROVENANCE::SOURCE_EXACT_PHYSICAL_PACKAGE))
	{
		OutBlockerRequirement = EFFECT_CASCADE_BLOCKER_REQUIREMENT::PROPERTY_BLOCKERS_REQUIRED;
		return true;
	}

	if (Storage == EFFECT_CASCADE_PROPERTY_STORAGE::DISTRIBUTION &&
		Status == EFFECT_SOURCE_COVERAGE_STATUS::UNRESOLVED &&
		(Provenance == EFFECT_CASCADE_PROPERTY_PROVENANCE::OBJECT_REFERENCE_TARGET_OR_CLASS_DEFAULT_UNRESOLVED ||
		 Provenance == EFFECT_CASCADE_PROPERTY_PROVENANCE::MODULE_DEFAULT_OR_NATIVE_TAIL_UNRESOLVED))
	{
		OutBlockerRequirement = EFFECT_CASCADE_BLOCKER_REQUIREMENT::PROPERTY_BLOCKERS_REQUIRED;
		return true;
	}

	if (Storage == EFFECT_CASCADE_PROPERTY_STORAGE::LITERAL && Status == EFFECT_SOURCE_COVERAGE_STATUS::UNRESOLVED &&
		(Provenance == EFFECT_CASCADE_PROPERTY_PROVENANCE::MODULE_DEFAULT_OR_NATIVE_TAIL_UNRESOLVED ||
		 Provenance == EFFECT_CASCADE_PROPERTY_PROVENANCE::SOURCE_EXACT_PHYSICAL_PACKAGE))
	{
		OutBlockerRequirement = EFFECT_CASCADE_BLOCKER_REQUIREMENT::PROPERTY_BLOCKERS_REQUIRED;
		return true;
	}

	return false;
}

// 호출 위치 · CEffectCascadeCompiler::Compile_SourceInspection
// Coverage.Properties가 비어 있는 경우 또는 Coverage.eStatus 값이 EFFECT_SOURCE_COVERAGE_STATUS::END 이상인 경우 false를 반환한다.
bool_t Validate_ModuleEvidenceAggregate(
	const EFFECT_SOURCE_MODULE_COVERAGE_DESC& Coverage, EFFECT_CASCADE_BLOCKER_REQUIREMENT& OutBlockerRequirement)
{
	if (Coverage.Properties.empty() || Coverage.eStatus >= EFFECT_SOURCE_COVERAGE_STATUS::END)
	{
		return false;
	}

	const bool_t HasUnresolved = std::any_of(
		Coverage.Properties.begin(),
		Coverage.Properties.end(),
		[](const EFFECT_SOURCE_PROPERTY_COVERAGE_DESC& Property)
		{
			return Property.eStatus == EFFECT_SOURCE_COVERAGE_STATUS::UNRESOLVED;
		});
	const bool_t HasMetadata = std::any_of(
		Coverage.Properties.begin(),
		Coverage.Properties.end(),
		[](const EFFECT_SOURCE_PROPERTY_COVERAGE_DESC& Property)
		{
			return Property.eStatus == EFFECT_SOURCE_COVERAGE_STATUS::METADATA_ONLY;
		});
	const bool_t HasConversion = std::any_of(
		Coverage.Properties.begin(),
		Coverage.Properties.end(),
		[](const EFFECT_SOURCE_PROPERTY_COVERAGE_DESC& Property)
		{
			return Property.eStatus == EFFECT_SOURCE_COVERAGE_STATUS::DETERMINISTIC_CONVERSION;
		});

	if (Coverage.eStatus == EFFECT_SOURCE_COVERAGE_STATUS::UNRESOLVED)
	{
		OutBlockerRequirement = EFFECT_CASCADE_BLOCKER_REQUIREMENT::MODULE_BLOCKERS_REQUIRED;
		// A module can remain unresolved because its handler, selected-LOD
		// defaults, native tail, or class alias is blocked even when every
		// serialized property has source evidence.  Property evidence is
		// validated independently below; the module-level unresolved state is
		// therefore established by its canonical non-empty blocker set.
		return Is_CanonicalBlockerSet(Coverage.Blockers, true);
	}

	// 판단 1. 모듈 전체가 복원됐다는 표시와 하위 속성의 미해결 상태가 충돌하는지 확인한다. 메타데이터만 확인한 모듈은 실행 가능한 모듈과 구별한다.
	if (HasUnresolved)
	{
		return false;
	}

	if (Coverage.eStatus == EFFECT_SOURCE_COVERAGE_STATUS::METADATA_ONLY)
	{
		OutBlockerRequirement = EFFECT_CASCADE_BLOCKER_REQUIREMENT::MODULE_BLOCKERS_REQUIRED;
		return HasMetadata && Is_CanonicalBlockerSet(Coverage.Blockers, true);
	}

	if (Coverage.eStatus == EFFECT_SOURCE_COVERAGE_STATUS::DETERMINISTIC_CONVERSION)
	{
		OutBlockerRequirement = EFFECT_CASCADE_BLOCKER_REQUIREMENT::MODULE_BLOCKERS_REQUIRED;
		return !HasMetadata && HasConversion && Is_CanonicalBlockerSet(Coverage.Blockers, true);
	}

	if (Coverage.eStatus == EFFECT_SOURCE_COVERAGE_STATUS::SOURCE_DECODED)
	{
		OutBlockerRequirement = EFFECT_CASCADE_BLOCKER_REQUIREMENT::BLOCKERS_PROHIBITED;
		return !HasMetadata && !HasConversion && Coverage.Blockers.empty();
	}

	return false;
}

// 대표 호출 위치 · CEffectCascadeCompiler::Compile_SourceInspection (Role에 Opcode.Reference.eRole 전달)
// Opcode 값이 EFFECT_CASCADE_OPCODE::UNKNOWN_EXACT_CLASS_QUARANTINE와 같은 경우 Role < EFFECT_CASCADE_MODULE_ROLE::END를 반환한다.
bool_t Role_MatchesOpcode(const EFFECT_CASCADE_MODULE_ROLE Role, const EFFECT_CASCADE_OPCODE Opcode)
{
	if (Opcode == EFFECT_CASCADE_OPCODE::UNKNOWN_EXACT_CLASS_QUARANTINE)
	{
		return Role < EFFECT_CASCADE_MODULE_ROLE::END;
	}

	if (Role == EFFECT_CASCADE_MODULE_ROLE::REQUIRED)
	{
		return Opcode == EFFECT_CASCADE_OPCODE::REQUIRED;
	}

	if (Role == EFFECT_CASCADE_MODULE_ROLE::SPAWN)
	{
		return Opcode == EFFECT_CASCADE_OPCODE::SPAWN;
	}

	const bool_t bTypeData =
		Opcode == EFFECT_CASCADE_OPCODE::TYPE_DATA_DECAL || Opcode == EFFECT_CASCADE_OPCODE::TYPE_DATA_LIGHT ||
		Opcode == EFFECT_CASCADE_OPCODE::TYPE_DATA_MESH || Opcode == EFFECT_CASCADE_OPCODE::TYPE_DATA_RIBBON;

	// 판단 1. EFFECT_CASCADE_MODULE_ROLE::TYPE_DATA 상태에서는 호출자에게 bTypeData를 반환한다.
	if (Role == EFFECT_CASCADE_MODULE_ROLE::TYPE_DATA)
	{
		return bTypeData;
	}

	return Role == EFFECT_CASCADE_MODULE_ROLE::MODULE && Opcode != EFFECT_CASCADE_OPCODE::REQUIRED &&
		   Opcode != EFFECT_CASCADE_OPCODE::SPAWN && !bTypeData;
}

// 대표 호출 위치 · CEffectCascadeCompiler::Compile_SourceInspection (ElementKind에 Emitter.eElementKind 전달)
// Renderer.eType, Renderer.eSourceSpace 값을 조건식에서 대조해 허용 가능한 상태인지 검사한다.
bool_t Is_SourceRendererIdentity(
	const EFFECT_ELEMENT_KIND ElementKind, const EFFECT_CASCADE_RENDERER_EVIDENCE& Renderer)
{
	if (ElementKind == EFFECT_ELEMENT_KIND::PARTICLE)
	{
		return (Renderer.eType == EFFECT_RENDERER_TYPE::MESH_PARTICLE ||
				Renderer.eType == EFFECT_RENDERER_TYPE::SPRITE_PARTICLE) &&
			   Renderer.eSourceSpace == EFFECT_SOURCE_SPACE::UE3_CASCADE_V1;
	}

	if (ElementKind == EFFECT_ELEMENT_KIND::DECAL)
	{
		return Renderer.eType == EFFECT_RENDERER_TYPE::DECAL_PARTICLE &&
			   Renderer.eSourceSpace == EFFECT_SOURCE_SPACE::UE3_CASCADE_V1;
	}

	if (ElementKind == EFFECT_ELEMENT_KIND::TRAIL)
	{
		return Renderer.eType == EFFECT_RENDERER_TYPE::CASCADE_RIBBON &&
			   Renderer.eSourceSpace == EFFECT_SOURCE_SPACE::UE3_CASCADE_V1;
	}

	if (ElementKind == EFFECT_ELEMENT_KIND::LIGHT)
	{
		return Renderer.eType == EFFECT_RENDERER_TYPE::LIGHT_PARTICLE &&
			   Renderer.eSourceSpace == EFFECT_SOURCE_SPACE::UE3_CASCADE_V1;
	}

	return ElementKind == EFFECT_ELEMENT_KIND::SCREEN_POST && Renderer.eType == EFFECT_RENDERER_TYPE::SCREEN_POST &&
		   Renderer.eSourceSpace == EFFECT_SOURCE_SPACE::SCREEN_SPACE_V1;
}

// 호출 위치 · CEffectCascadeCompiler::Compile_SourceInspection (Out에 Emitter.Identity 전달)
// Out.strSourceSystemId에 Evidence.strSourceSystemId 값을 기록한다.
bool_t Build_EmitterIdentity(const EFFECT_ELEMENT_DESC& Element, EFFECT_CASCADE_EMITTER_IDENTITY& Out)
{
	const EFFECT_SOURCE_COMPILER_EVIDENCE_DESC& Evidence = Element.SourceRecipe.CompilerEvidence;

	if (Evidence.strSourceSystemId.empty() || Evidence.strSourceOccurrenceId.empty() || Element.strElementId.empty())
	{
		return false;
	}

	Out.strSourceSystemId = Evidence.strSourceSystemId;
	Out.strSourceOccurrenceId = Evidence.strSourceOccurrenceId;
	Out.strElementId = Element.strElementId;
	Out.strCanonicalId = Out.strSourceSystemId + "|" + Out.strSourceOccurrenceId + "|" + Out.strElementId;
	STABLE_HASH Hash;
	Hash.Add_String(Out.strCanonicalId);
	Out.iStableReference = Hash.Value();

	return 0u != Out.iStableReference;
}

// 호출 위치 · CEffectCascadeCompiler::Compile_SourceInspection (EmitterIdentity에 Emitter.Identity 전달)
// Coverage.strModuleStableId 값이 ExpectedStableId와 다른 경우 false를 반환한다. Out.iOrder에 Source.iOrder 값을 기록한다.
bool_t Build_ModuleReference(
	const EFFECT_CASCADE_EMITTER_IDENTITY& EmitterIdentity,
	const EFFECT_SOURCE_MODULE_REFERENCE_DESC& Source,
	const EFFECT_SOURCE_MODULE_COVERAGE_DESC& Coverage,
	EFFECT_CASCADE_MODULE_REFERENCE& Out)
{
	if (!Parse_ModuleRole(Source.strRole, Out.eRole) || !Is_SourceObjectId(Source.strSourceObjectId) ||
		!Is_Sha256(Source.strSourceRecordSha256))
	{
		return false;
	}

	const string ExpectedStableId = Source.strSourceObjectId + "@ref:" + std::to_string(Source.iSourceReferenceIndex);

	if (Coverage.strModuleStableId != ExpectedStableId)
	{
		return false;
	}

	Out.iOrder = Source.iOrder;
	Out.iSourceReferenceIndex = Source.iSourceReferenceIndex;
	Out.strReceiptRole = Source.strRole;
	Out.strSourceObjectId = Source.strSourceObjectId;
	Out.strSourceRecordSha256 = Source.strSourceRecordSha256;
	Out.strModuleStableId = Coverage.strModuleStableId;
	Out.strCanonicalId = EmitterIdentity.strCanonicalId + "|" + std::to_string(Out.iOrder) + "|" +
						 std::to_string(Out.iSourceReferenceIndex) + "|" +
						 std::to_string(static_cast<uint32_t>(Out.eRole)) + "|" + Out.strReceiptRole + "|" +
						 Out.strSourceObjectId + "|" + Out.strSourceRecordSha256;
	STABLE_HASH Hash;
	Hash.Add_String(Out.strCanonicalId);
	Out.iStableReference = Hash.Value();

	return 0u != Out.iStableReference;
}

// 대표 호출 위치 · CEffectCascadeCompiler::Compile_SourceInspection (EmitterIdentity에 Emitter.Identity 전달)
// Is_CanonicalPropertyPath(CanonicalPath) 검사를 통과하지 못한 경우 false를 반환한다. Out.strCanonicalPath에 CanonicalPath 값을 기록한다. SemanticHash의 Value 결과를 Out.iStableSemantic에 기록한다.
bool_t Build_PropertyKey(
	const EFFECT_CASCADE_EMITTER_IDENTITY& EmitterIdentity,
	const EFFECT_CASCADE_MODULE_REFERENCE& ModuleReference,
	const EFFECT_CASCADE_PROPERTY_STORAGE Storage,
	const string_view CanonicalPath,
	EFFECT_CASCADE_PROPERTY_KEY& Out)
{
	if (!Is_CanonicalPropertyPath(CanonicalPath))
	{
		return false;
	}

	Out.strCanonicalPath = CanonicalPath;
	Out.strCanonicalReferenceId = EmitterIdentity.strCanonicalId + "|" + ModuleReference.strCanonicalId + "|" +
								  std::to_string(static_cast<uint32_t>(Storage)) + "|" + Out.strCanonicalPath;
	STABLE_HASH SemanticHash;
	SemanticHash.Add_String(Out.strCanonicalPath);
	Out.iStableSemantic = SemanticHash.Value();
	STABLE_HASH ReferenceHash;
	ReferenceHash.Add_String(Out.strCanonicalReferenceId);
	Out.iStableReference = ReferenceHash.Value();

	return 0u != Out.iStableSemantic && 0u != Out.iStableReference;
}

// 대표 호출 위치 · CEffectCascadeCompiler::Compile_SourceInspection (CanonicalPath에 SourceProperty.strPropertyPath 전달)
// Schema.Rules에서 strCanonicalPath 값이 CanonicalPath와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const PROPERTY_RULE* Find_PropertyRule(const CLASS_SCHEMA& Schema, const string_view CanonicalPath)
{
	const auto Iterator = std::find_if(
		Schema.Rules.begin(),
		Schema.Rules.end(),
		[CanonicalPath](const PROPERTY_RULE& Rule)
		{
			return Rule.strCanonicalPath == CanonicalPath;
		});

	return Iterator == Schema.Rules.end() ? nullptr : &*Iterator;
}

// 대표 호출 위치 · CEffectCascadeCompiler::Matches_InputIdentity
// Hash.Add_String에 "lostark.effect.cascade-inspection-ir.v3"를 인자로 전달한다.
void Hash_Inspection(const EFFECT_CASCADE_INSPECTION_IR& Inspection, STABLE_HASH& Hash)
{
	Hash.Add_String("lostark.effect.cascade-inspection-ir.v3");

	const auto AddStrings = [&Hash](const vector<string>& Values)
	{
		Hash.Add_U64(static_cast<uint64_t>(Values.size()));

		for (const string& Value : Values)
		{
			Hash.Add_String(Value);
		}
	};
	const auto AddPropertyKey = [&Hash](const EFFECT_CASCADE_PROPERTY_KEY& Property)
	{
		Hash.Add_String(Property.strCanonicalPath);
		Hash.Add_String(Property.strCanonicalReferenceId);
		Hash.Add_U64(Property.iStableSemantic);
		Hash.Add_U64(Property.iStableReference);
	};

	Hash.Add_U32(Inspection.iCompilerRevision);
	Hash.Add_String(Inspection.strEffectAssetId);
	Hash.Add_String(Inspection.strCanonicalDocumentIdentity);
	Hash.Add_U32(static_cast<uint32_t>(Inspection.eExternalIdentityKind));
	Hash.Add_U32(static_cast<uint32_t>(Inspection.eExternalIdentityStatus));
	Hash.Add_String(Inspection.strExpectedExternalIdentityToken);
	Hash.Add_Bool(Inspection.bExternalIdentityAuthenticated);
	Hash.Add_U64(static_cast<uint64_t>(Inspection.Systems.size()));

	// 판단 1. 검사 결과의 해시에는 시스템·이미터 구조뿐 아니라 지원하지 못한 항목과 실행 허용 여부도 들어간다. 같은 자산에서 처리 범위가 바뀌어도 이전 검사 결과를 재사용하지 않게 한다.
	for (const EFFECT_CASCADE_INSPECTION_SYSTEM& System : Inspection.Systems)
	{
		Hash.Add_String(System.strSourceSystemId);
		Hash.Add_U64(System.iStableSemantic);
		Hash.Add_U64(static_cast<uint64_t>(System.Emitters.size()));

		for (const EFFECT_CASCADE_INSPECTION_EMITTER& Emitter : System.Emitters)
		{
			Hash.Add_String(Emitter.Identity.strSourceSystemId);
			Hash.Add_String(Emitter.Identity.strSourceOccurrenceId);
			Hash.Add_String(Emitter.Identity.strElementId);
			Hash.Add_String(Emitter.Identity.strCanonicalId);
			Hash.Add_U64(Emitter.Identity.iStableReference);
			Hash.Add_U32(static_cast<uint32_t>(Emitter.eElementKind));
			Hash.Add_U32(Emitter.SelectedLOD.iArrayIndex);
			Hash.Add_U32(static_cast<uint32_t>(Emitter.SelectedLOD.ePolicy));
			Hash.Add_String(Emitter.SelectedLOD.strEmitterPath);
			Hash.Add_String(Emitter.SelectedLOD.strEmitterNodeId);
			Hash.Add_String(Emitter.SelectedLOD.strSelectedLodPath);
			Hash.Add_String(Emitter.SelectedLOD.strSelectedLodNodeId);
			Hash.Add_String(Emitter.SelectedLOD.strCanonicalLineageId);
			Hash.Add_U64(Emitter.SelectedLOD.iStableReference);
			Hash.Add_U32(static_cast<uint32_t>(Emitter.SelectedLOD.eLevelProvenance));
			Hash.Add_U32(static_cast<uint32_t>(Emitter.SelectedLOD.eEnabledProvenance));
			Hash.Add_Bool(Emitter.SelectedLOD.bIdentityPreserved);
			Hash.Add_Bool(Emitter.SelectedLOD.bExecutionFidelityProven);
			AddStrings(Emitter.SelectedLOD.Blockers);
			Hash.Add_U32(static_cast<uint32_t>(Emitter.Renderer.eType));
			Hash.Add_U32(static_cast<uint32_t>(Emitter.Renderer.eSourceSpace));
			Hash.Add_U64(static_cast<uint64_t>(Emitter.OrderedOpcodes.size()));

			for (const EFFECT_CASCADE_INSPECTION_OPCODE& Opcode : Emitter.OrderedOpcodes)
			{
				Hash.Add_U32(static_cast<uint32_t>(Opcode.eOpcode));
				Hash.Add_U32(Opcode.Reference.iOrder);
				Hash.Add_U32(Opcode.Reference.iSourceReferenceIndex);
				Hash.Add_U32(static_cast<uint32_t>(Opcode.Reference.eRole));
				Hash.Add_String(Opcode.Reference.strReceiptRole);
				Hash.Add_String(Opcode.Reference.strSourceObjectId);
				Hash.Add_String(Opcode.Reference.strSourceRecordSha256);
				Hash.Add_String(Opcode.Reference.strModuleStableId);
				Hash.Add_String(Opcode.Reference.strCanonicalId);
				Hash.Add_U64(Opcode.Reference.iStableReference);
				Hash.Add_U64(static_cast<uint64_t>(Opcode.Properties.size()));

				for (const EFFECT_CASCADE_PROPERTY_EVIDENCE& Property : Opcode.Properties)
				{
					AddPropertyKey(Property.Property);
					Hash.Add_U32(static_cast<uint32_t>(Property.eStorage));
					Hash.Add_U32(static_cast<uint32_t>(Property.eCoverageStatus));
					Hash.Add_U32(static_cast<uint32_t>(Property.eProvenance));
					Hash.Add_U32(static_cast<uint32_t>(Property.eBlockerRequirement));
					Hash.Add_String(Property.strReceiptProvenanceToken);
					AddStrings(Property.Blockers);
				}

				Hash.Add_U64(static_cast<uint64_t>(Opcode.DistributionEvidenceIndices.size()));

				for (const uint32_t Index : Opcode.DistributionEvidenceIndices)
				{
					Hash.Add_U32(Index);
				}

				Hash.Add_U32(static_cast<uint32_t>(Opcode.HandlerReceipt.eResult));
				Hash.Add_U32(static_cast<uint32_t>(Opcode.HandlerReceipt.eModuleCoverageStatus));
				Hash.Add_U32(static_cast<uint32_t>(Opcode.HandlerReceipt.eAggregateBlockerRequirement));
				Hash.Add_String(Opcode.HandlerReceipt.strReceiptNormalizedClass);
				Hash.Add_String(Opcode.HandlerReceipt.strExactSourceClass);
				Hash.Add_String(Opcode.HandlerReceipt.strAliasId);
				Hash.Add_U32(static_cast<uint32_t>(Opcode.HandlerReceipt.eClassLineageStatus));
				Hash.Add_String(Opcode.HandlerReceipt.strOpcodeSchemaId);
				Hash.Add_Bool(Opcode.HandlerReceipt.bExactClassLineagePreserved);
				Hash.Add_Bool(Opcode.HandlerReceipt.bPayloadAccessAllowed);
				Hash.Add_U64(static_cast<uint64_t>(Opcode.HandlerReceipt.PropertyConsumption.size()));

				for (const EFFECT_CASCADE_PROPERTY_HANDLER_RECEIPT& Receipt : Opcode.HandlerReceipt.PropertyConsumption)
				{
					AddPropertyKey(Receipt.Property);
					Hash.Add_U32(static_cast<uint32_t>(Receipt.eStorage));
					Hash.Add_U32(static_cast<uint32_t>(Receipt.eResult));
					Hash.Add_String(Receipt.strHandlerFieldId);
					Hash.Add_Bool(Receipt.bRequired);
				}

				AddStrings(Opcode.HandlerReceipt.RequiredPropertyReferenceIds);
				AddStrings(Opcode.HandlerReceipt.ConsumedPropertyReferenceIds);
				AddStrings(Opcode.HandlerReceipt.Blockers);
			}

			Hash.Add_U64(static_cast<uint64_t>(Emitter.Distributions.size()));

			for (const EFFECT_CASCADE_DISTRIBUTION_EVIDENCE& Distribution : Emitter.Distributions)
			{
				AddPropertyKey(Distribution.Property);
				Hash.Add_U32(static_cast<uint32_t>(Distribution.eCoverageStatus));
				Hash.Add_U32(static_cast<uint32_t>(Distribution.eProvenance));
				Hash.Add_Bool(Distribution.bRawPayloadRead);
				Hash.Add_Bool(Distribution.bExecutionAllowed);
				AddStrings(Distribution.Blockers);
			}

			Hash.Add_Bool(Emitter.Geometry.has_value());

			if (Emitter.Geometry.has_value())
			{
				Hash.Add_String(Emitter.Geometry->strAssetId);
				Hash.Add_String(Emitter.Geometry->strReceiptFileSha256);
				Hash.Add_String(Emitter.Geometry->strReceiptSelfSha256);
				Hash.Add_F32(Emitter.Geometry->fGeometryPreScale);
				Hash.Add_String(Emitter.Geometry->strScaleSemantics);
				Hash.Add_String(Emitter.Geometry->strSourceStatus);
				Hash.Add_Bool(Emitter.Geometry->bPayloadIntegrityValid);
				Hash.Add_Bool(Emitter.Geometry->bRuntimeConsumerReady);
				AddStrings(Emitter.Geometry->EvidenceFlags);
				AddStrings(Emitter.Geometry->ChannelConsumptionBlockers);
			}

			Hash.Add_Bool(Emitter.bSourceRecipeEnabled);
			Hash.Add_Bool(Emitter.bSourceExecutionAdmission);
			AddStrings(Emitter.Blockers);
		}
	}

	Hash.Add_U32(Inspection.Consumption.iSystemCount);
	Hash.Add_U32(Inspection.Consumption.iDeclaredSourceElementCount);
	Hash.Add_U32(Inspection.Consumption.iDisabledSourceRecipeCount);
	Hash.Add_U32(Inspection.Consumption.iEmitterCount);
	Hash.Add_U32(Inspection.Consumption.iOrderedOpcodeCount);
	Hash.Add_U32(Inspection.Consumption.iDistributionEvidenceCount);
	Hash.Add_U32(Inspection.Consumption.iRequiredPropertyCount);
	Hash.Add_U32(Inspection.Consumption.iConsumedPropertyCount);
	Hash.Add_U32(Inspection.Consumption.iUnknownClassCount);
	Hash.Add_U32(Inspection.Consumption.iQuarantinedExactClassCount);
	Hash.Add_U32(Inspection.Consumption.iUnconsumedRequiredPropertyCount);
	Hash.Add_U32(Inspection.Consumption.iHandlerPropertyReceiptCount);
	Hash.Add_U32(Inspection.Consumption.iRawPayloadReadCount);
	Hash.Add_U32(Inspection.Consumption.iExecutableOpcodeCount);
	Hash.Add_U32(Inspection.Consumption.iBlockerCount);

	for (const uint32_t Count : Inspection.Consumption.RendererCounts)
	{
		Hash.Add_U32(Count);
	}

	AddStrings(Inspection.Blockers);
	Hash.Add_Bool(Inspection.bExecutable);
	Hash.Add_Bool(Inspection.bProductAdmission);
}

// 호출 위치 · Validate_InspectionStructure (Left에 Property.Property 전달)
// strCanonicalPath, strCanonicalReferenceId, iStableSemantic, iStableReference 등의 값을 대응하는 항목과 비교한다. 모두 일치해야 true다.
bool_t Same_PropertyKey(const EFFECT_CASCADE_PROPERTY_KEY& Left, const EFFECT_CASCADE_PROPERTY_KEY& Right)
{
	return Left.strCanonicalPath == Right.strCanonicalPath &&
		   Left.strCanonicalReferenceId == Right.strCanonicalReferenceId &&
		   Left.iStableSemantic == Right.iStableSemantic && Left.iStableReference == Right.iStableReference;
}

// 대표 호출 위치 · CEffectCascadeCompiler::Matches_InputIdentity
// SystemHash.Add_String에 System.strSourceSystemId를 인자로 전달한다. strSourceSystemId, eStorage 멤버를 서로 대조해 입력 상태가 일치하는지 판정한다.
bool_t Validate_InspectionStructure(const EFFECT_CASCADE_INSPECTION_IR& Inspection)
{
	// 판단 1-1. 이 문서는 검사 결과만 운반한다.
	// 문서·외부 토큰이 맞아도 인증이나 실행 권한이 켜져 있거나 미인증 차단 사유가 빠지면 시스템 목록을 읽기 전에 거절한다.
	if (Inspection.strEffectAssetId.empty() || !Is_InputIdentity(Inspection.strCanonicalDocumentIdentity) ||
		Inspection.eExternalIdentityKind >= EFFECT_CASCADE_EXTERNAL_SOURCE_IDENTITY_KIND::END ||
		Inspection.eExternalIdentityStatus !=
			EFFECT_CASCADE_EXTERNAL_IDENTITY_STATUS::SELF_CONSISTENT_UNAUTHENTICATED ||
		!Is_ExpectedExternalIdentityToken(Inspection.strExpectedExternalIdentityToken) ||
		Inspection.bExternalIdentityAuthenticated || Inspection.bExecutable || Inspection.bProductAdmission ||
		!Is_CanonicalBlockerSet(Inspection.Blockers, true) ||
		std::find(Inspection.Blockers.begin(), Inspection.Blockers.end(), "SELF_CONSISTENT_UNAUTHENTICATED") ==
			Inspection.Blockers.end() ||
		std::find(Inspection.Blockers.begin(), Inspection.Blockers.end(), "SOURCE_EXTERNAL_IDENTITY_ADAPTER_PENDING") ==
			Inspection.Blockers.end())
	{
		return false;
	}

	unordered_set<string> SystemIds;
	unordered_set<string> EmitterIds;
	uint32_t iRecountedDeclaredSourceElementCount = 0u;
	uint32_t iRecountedDisabledSourceRecipeCount = 0u;
	uint32_t iRecountedQuarantinedExactClassCount = 0u;

	for (const EFFECT_CASCADE_INSPECTION_SYSTEM& System : Inspection.Systems)
	{
		STABLE_HASH SystemHash;
		SystemHash.Add_String(System.strSourceSystemId);

		// 판단 1. SystemIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (System.strSourceSystemId.empty() || System.iStableSemantic != SystemHash.Value() ||
			!SystemIds.insert(System.strSourceSystemId).second || System.Emitters.empty())
		{
			return false;
		}

		for (const EFFECT_CASCADE_INSPECTION_EMITTER& Emitter : System.Emitters)
		{
			++iRecountedDeclaredSourceElementCount;

			if (!Emitter.bSourceRecipeEnabled)
			{
				++iRecountedDisabledSourceRecipeCount;
			}

			const bool_t bHasDisabledRecipeBlocker =
				std::find(Emitter.Blockers.begin(), Emitter.Blockers.end(), "SOURCE_RECIPE_DISABLED_QUARANTINED") !=
				Emitter.Blockers.end();
			const string ExpectedEmitterId = Emitter.Identity.strSourceSystemId + "|" +
											 Emitter.Identity.strSourceOccurrenceId + "|" +
											 Emitter.Identity.strElementId;
			STABLE_HASH EmitterHash;
			EmitterHash.Add_String(ExpectedEmitterId);

			// 판단 1-2. 시스템 안에서 발생과 요소를 다시 찾을 수 있도록 정규 ID와 해시를 대조한다.
			// 렌더러 종류·실행 금지·비활성 레시피의 차단 사유도 같은 방출기를 가리켜야 한다.
			if (Emitter.Identity.strSourceSystemId != System.strSourceSystemId ||
				Emitter.Identity.strSourceOccurrenceId.empty() || Emitter.Identity.strElementId.empty() ||
				Emitter.Identity.strCanonicalId != ExpectedEmitterId ||
				Emitter.Identity.iStableReference != EmitterHash.Value() ||
				!EmitterIds.insert(ExpectedEmitterId).second ||
				!Is_SourceRendererIdentity(Emitter.eElementKind, Emitter.Renderer) ||
				Emitter.bSourceExecutionAdmission || Emitter.bSourceRecipeEnabled == bHasDisabledRecipeBlocker ||
				!Is_CanonicalBlockerSet(Emitter.Blockers, true) || Emitter.OrderedOpcodes.empty())
			{
				return false;
			}

			const string ExpectedLodLineage =
				Emitter.Identity.strSourceSystemId + "|" + Emitter.SelectedLOD.strEmitterPath + "|" +
				Emitter.SelectedLOD.strEmitterNodeId + "|" + Emitter.SelectedLOD.strSelectedLodPath + "|" +
				Emitter.SelectedLOD.strSelectedLodNodeId + "|" + std::to_string(Emitter.SelectedLOD.iArrayIndex);
			STABLE_HASH LodHash;
			LodHash.Add_String(ExpectedLodLineage);

			// 판단 1-3. 선택한 LOD가 첫 LOD라는 규칙과 원본 경로·노드 계보를 함께 검증한다.
			// 식별을 복구한 기록이 실행 동등성까지 입증했다고 표시되면 거절한다.
			if (Emitter.SelectedLOD.ePolicy != EFFECT_CASCADE_LOD_SELECTION_POLICY::FIRST_LOD_ONLY ||
				Emitter.SelectedLOD.eLevelProvenance != EFFECT_CASCADE_LOD_FIELD_PROVENANCE::UNRESOLVED_CLASS_DEFAULT ||
				Emitter.SelectedLOD.eEnabledProvenance !=
					EFFECT_CASCADE_LOD_FIELD_PROVENANCE::UNRESOLVED_CLASS_DEFAULT ||
				!Is_SelectedLodPath(Emitter.SelectedLOD.strEmitterPath, Emitter.SelectedLOD.strSelectedLodPath) ||
				!Is_EmitterNodeLodLineage(
					System.strSourceSystemId,
					Emitter.SelectedLOD.strEmitterPath,
					Emitter.SelectedLOD.strEmitterNodeId,
					Emitter.SelectedLOD.strSelectedLodNodeId) ||
				Emitter.SelectedLOD.strCanonicalLineageId != ExpectedLodLineage ||
				Emitter.SelectedLOD.iStableReference != LodHash.Value() || !Emitter.SelectedLOD.bIdentityPreserved ||
				Emitter.SelectedLOD.bExecutionFidelityProven ||
				!Is_CanonicalBlockerSet(Emitter.SelectedLOD.Blockers, true))
			{
				return false;
			}

			if (Emitter.Geometry.has_value())
			{
				const EFFECT_CASCADE_GEOMETRY_EVIDENCE& Geometry = *Emitter.Geometry;
				const vector<string> ExpectedFlags = {"SOURCE_STATUS:" + Geometry.strSourceStatus};

				// 판단 2. Geometry.fGeometryPreScale가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
				// 판단 2-1. 메시 입자는 자산 경로·파일 해시·사전 배율의 의미와 채널별 근거를 함께 확인한다.
				// 자료 무결성과 런타임 소비 가능 여부를 서로 바꿔 기록할 수 없다.
				if (Emitter.Renderer.eType != EFFECT_RENDERER_TYPE::MESH_PARTICLE ||
					!Is_SafeGeometryAssetId(Geometry.strAssetId) || !Is_Sha256(Geometry.strReceiptFileSha256) ||
					!Is_Sha256(Geometry.strReceiptSelfSha256) || !std::isfinite(Geometry.fGeometryPreScale) ||
					Geometry.fGeometryPreScale <= 0.f || Geometry.strScaleSemantics.empty() ||
					Geometry.strSourceStatus.empty() || Geometry.EvidenceFlags != ExpectedFlags ||
					Geometry.bPayloadIntegrityValid || Geometry.bRuntimeConsumerReady ||
					!Is_CanonicalBlockerSet(Geometry.ChannelConsumptionBlockers, true))
				{
					return false;
				}
			}
			else if (Emitter.Renderer.eType == EFFECT_RENDERER_TYPE::MESH_PARTICLE)
			{
				return false;
			}

			unordered_set<uint32_t> Orders;
			unordered_set<uint32_t> SourceReferenceIndices;
			unordered_set<uint32_t> DistributionIndices;

			for (size_t iOpcode = 0u; iOpcode < Emitter.OrderedOpcodes.size(); ++iOpcode)
			{
				const EFFECT_CASCADE_INSPECTION_OPCODE& Opcode = Emitter.OrderedOpcodes[iOpcode];
				const CLASS_SCHEMA* pReceiptSchema = Find_ClassSchema(Opcode.HandlerReceipt.strReceiptNormalizedClass);
				const bool_t bUnknownExactClassQuarantine =
					Opcode.eOpcode == EFFECT_CASCADE_OPCODE::UNKNOWN_EXACT_CLASS_QUARANTINE &&
					Opcode.HandlerReceipt.strOpcodeSchemaId == UNKNOWN_EXACT_CLASS_SCHEMA_ID;
				const CLASS_SCHEMA* pSchema = bUnknownExactClassQuarantine ? nullptr : pReceiptSchema;
				const bool_t bTypedSchema = nullptr != pSchema && pSchema->eOpcode == Opcode.eOpcode &&
											pSchema->strOpcodeSchemaId == Opcode.HandlerReceipt.strOpcodeSchemaId;

				if (Opcode.HandlerReceipt.eClassLineageStatus ==
					EFFECT_CASCADE_CLASS_LINEAGE_STATUS::EXACT_CLASS_HANDLER_QUARANTINED)
				{
					++iRecountedQuarantinedExactClassCount;
				}

				EFFECT_CASCADE_MODULE_ROLE ParsedRole = EFFECT_CASCADE_MODULE_ROLE::END;

				// 판단 2-2. 모르는 클래스를 격리한 경우를 제외하면 역할과 opcode가 일치해야 한다.
				// 원본 참조 번호와 순서는 중복 없이 대응해야 하고 핸들러가 페이로드 실행을 허가해서도 안 된다.
				if ((!bTypedSchema && !bUnknownExactClassQuarantine) ||
					!Role_MatchesOpcode(Opcode.Reference.eRole, Opcode.eOpcode) ||
					!Parse_ModuleRole(Opcode.Reference.strReceiptRole, ParsedRole) ||
					ParsedRole != Opcode.Reference.eRole || !Is_SourceObjectId(Opcode.Reference.strSourceObjectId) ||
					!Is_Sha256(Opcode.Reference.strSourceRecordSha256) || Opcode.Reference.iOrder != iOpcode ||
					Opcode.Reference.iSourceReferenceIndex != iOpcode ||
					!Orders.insert(Opcode.Reference.iOrder).second ||
					!SourceReferenceIndices.insert(Opcode.Reference.iSourceReferenceIndex).second ||
					Opcode.HandlerReceipt.eResult !=
						EFFECT_CASCADE_HANDLER_RESULT::STRUCTURE_CONSUMED_EXECUTION_BLOCKED ||
					Opcode.HandlerReceipt.bPayloadAccessAllowed ||
					!Is_CanonicalBlockerSet(Opcode.HandlerReceipt.Blockers, true))
				{
					return false;
				}

				const string ExpectedModuleId =
					Emitter.Identity.strCanonicalId + "|" + std::to_string(Opcode.Reference.iOrder) + "|" +
					std::to_string(Opcode.Reference.iSourceReferenceIndex) + "|" +
					std::to_string(static_cast<uint32_t>(Opcode.Reference.eRole)) + "|" +
					Opcode.Reference.strReceiptRole + "|" + Opcode.Reference.strSourceObjectId + "|" +
					Opcode.Reference.strSourceRecordSha256;
				STABLE_HASH ModuleHash;
				ModuleHash.Add_String(ExpectedModuleId);

				if (Opcode.Reference.strCanonicalId != ExpectedModuleId ||
					Opcode.Reference.iStableReference != ModuleHash.Value() ||
					Opcode.Reference.strModuleStableId != Opcode.Reference.strSourceObjectId + "@ref:" +
															  std::to_string(Opcode.Reference.iSourceReferenceIndex))
				{
					return false;
				}

				const bool_t bPendingClass = Opcode.HandlerReceipt.eClassLineageStatus ==
												 EFFECT_CASCADE_CLASS_LINEAGE_STATUS::RECEIPT_NORMALIZED_ONLY &&
											 Opcode.HandlerReceipt.strExactSourceClass.empty() &&
											 Opcode.HandlerReceipt.strAliasId.empty() &&
											 !Opcode.HandlerReceipt.bExactClassLineagePreserved;
				const bool_t bExactClass =
					!bUnknownExactClassQuarantine &&
					Opcode.HandlerReceipt.eClassLineageStatus ==
						EFFECT_CASCADE_CLASS_LINEAGE_STATUS::EXACT_SOURCE_CLASS &&
					Is_CanonicalClassKey(Opcode.HandlerReceipt.strExactSourceClass) &&
					Opcode.HandlerReceipt.strExactSourceClass == Opcode.HandlerReceipt.strReceiptNormalizedClass &&
					Opcode.HandlerReceipt.strAliasId.empty() && Opcode.HandlerReceipt.bExactClassLineagePreserved;
				const bool_t bExactClassQuarantined =
					bUnknownExactClassQuarantine &&
					Opcode.HandlerReceipt.eClassLineageStatus ==
						EFFECT_CASCADE_CLASS_LINEAGE_STATUS::EXACT_CLASS_HANDLER_QUARANTINED &&
					Is_CanonicalClassKey(Opcode.HandlerReceipt.strExactSourceClass) &&
					Opcode.HandlerReceipt.strAliasId.empty() && Opcode.HandlerReceipt.bExactClassLineagePreserved &&
					std::find(
						Opcode.HandlerReceipt.Blockers.begin(),
						Opcode.HandlerReceipt.Blockers.end(),
						"EXACT_SOURCE_CLASS_HANDLER_UNAVAILABLE") != Opcode.HandlerReceipt.Blockers.end() &&
					std::find(
						Opcode.HandlerReceipt.Blockers.begin(),
						Opcode.HandlerReceipt.Blockers.end(),
						"UNKNOWN_EXACT_CLASS_OPCODE_QUARANTINED") != Opcode.HandlerReceipt.Blockers.end();
				const bool_t bExplicitAliasUnapproved =
					Opcode.HandlerReceipt.eClassLineageStatus ==
						EFFECT_CASCADE_CLASS_LINEAGE_STATUS::EXPLICIT_ALIAS_EXECUTION_UNAPPROVED &&
					Is_CanonicalClassKey(Opcode.HandlerReceipt.strExactSourceClass) &&
					Opcode.HandlerReceipt.strExactSourceClass != Opcode.HandlerReceipt.strReceiptNormalizedClass &&
					Is_CanonicalAliasId(Opcode.HandlerReceipt.strAliasId) &&
					Opcode.HandlerReceipt.bExactClassLineagePreserved &&
					std::find(
						Opcode.HandlerReceipt.Blockers.begin(),
						Opcode.HandlerReceipt.Blockers.end(),
						"SOURCE_CLASS_ALIAS_UNAPPROVED") != Opcode.HandlerReceipt.Blockers.end();

				if (!bPendingClass && !bExactClass && !bExactClassQuarantined && !bExplicitAliasUnapproved)
				{
					return false;
				}

				if (Opcode.Properties.size() != Opcode.HandlerReceipt.PropertyConsumption.size() ||
					Opcode.Properties.size() != Opcode.HandlerReceipt.ConsumedPropertyReferenceIds.size())
				{
					return false;
				}

				vector<string> ExpectedRequired;
				unordered_set<string> PropertyPaths;
				unordered_map<string, string> ReferenceByPath;
				unordered_map<string, const EFFECT_CASCADE_PROPERTY_EVIDENCE*> DistributionPropertyByReference;

				for (size_t iProperty = 0u; iProperty < Opcode.Properties.size(); ++iProperty)
				{
					const EFFECT_CASCADE_PROPERTY_EVIDENCE& Property = Opcode.Properties[iProperty];
					const PROPERTY_RULE* pRule =
						nullptr == pSchema ? nullptr : Find_PropertyRule(*pSchema, Property.Property.strCanonicalPath);
					EFFECT_CASCADE_PROPERTY_KEY ExpectedKey;
					EFFECT_CASCADE_BLOCKER_REQUIREMENT ExpectedRequirement = EFFECT_CASCADE_BLOCKER_REQUIREMENT::END;
					EFFECT_CASCADE_PROPERTY_PROVENANCE ParsedProvenance = EFFECT_CASCADE_PROPERTY_PROVENANCE::END;

					// 판단 2-3. 정규 속성 경로를 방출기 안에서 한 번만 받아들인다.
					// 저장 종류·출처·필요한 차단 사유를 대조한 뒤 다시 조립한 참조 키까지 같아야 같은 속성으로 인정한다.
					if ((!bUnknownExactClassQuarantine && (nullptr == pRule || pRule->eStorage != Property.eStorage)) ||
						(bUnknownExactClassQuarantine &&
						 !Is_CanonicalPropertyPath(Property.Property.strCanonicalPath)) ||
						!PropertyPaths.insert(Property.Property.strCanonicalPath).second ||
						!Validate_PropertyEvidenceMatrix(
							Property.eStorage,
							Property.eCoverageStatus,
							Property.eProvenance,
							ExpectedRequirement) ||
						!Parse_Provenance(Property.strReceiptProvenanceToken, ParsedProvenance) ||
						ParsedProvenance != Property.eProvenance ||
						ExpectedRequirement != Property.eBlockerRequirement ||
						!Is_CanonicalBlockerSet(
							Property.Blockers,
							ExpectedRequirement == EFFECT_CASCADE_BLOCKER_REQUIREMENT::PROPERTY_BLOCKERS_REQUIRED) ||
						(ExpectedRequirement == EFFECT_CASCADE_BLOCKER_REQUIREMENT::BLOCKERS_PROHIBITED &&
						 !Property.Blockers.empty()) ||
						!Build_PropertyKey(
							Emitter.Identity,
							Opcode.Reference,
							Property.eStorage,
							Property.Property.strCanonicalPath,
							ExpectedKey) ||
						!Same_PropertyKey(Property.Property, ExpectedKey))
					{
						return false;
					}

					const EFFECT_CASCADE_PROPERTY_HANDLER_RECEIPT& Receipt =
						Opcode.HandlerReceipt.PropertyConsumption[iProperty];
					const string ExpectedFieldId =
						Opcode.HandlerReceipt.strOpcodeSchemaId + ":" + ExpectedKey.strCanonicalPath;
					const EFFECT_CASCADE_PROPERTY_HANDLER_RESULT ExpectedPropertyResult =
						bUnknownExactClassQuarantine
							? EFFECT_CASCADE_PROPERTY_HANDLER_RESULT::QUARANTINED_FIELD_PRESERVED_EXECUTION_BLOCKED
							: EFFECT_CASCADE_PROPERTY_HANDLER_RESULT::SCHEMA_FIELD_CONSUMED_EXECUTION_BLOCKED;

					if (!Same_PropertyKey(Receipt.Property, ExpectedKey) || Receipt.eStorage != Property.eStorage ||
						Receipt.eResult != ExpectedPropertyResult || Receipt.strHandlerFieldId != ExpectedFieldId ||
						Receipt.bRequired != (nullptr != pRule && pRule->bRequired) ||
						Opcode.HandlerReceipt.ConsumedPropertyReferenceIds[iProperty] !=
							ExpectedKey.strCanonicalReferenceId)
					{
						return false;
					}

					ReferenceByPath.emplace(ExpectedKey.strCanonicalPath, ExpectedKey.strCanonicalReferenceId);

					// 판단 3. EFFECT_CASCADE_PROPERTY_STORAGE::DISTRIBUTION 상태에 들어온 경우의 동작은 emplace 호출로 처리한다.
					if (Property.eStorage == EFFECT_CASCADE_PROPERTY_STORAGE::DISTRIBUTION)
					{
						DistributionPropertyByReference.emplace(ExpectedKey.strCanonicalReferenceId, &Property);
					}
				}

				// 판단 4. pSchema의 참조를 얻은 경우에만 멤버 Rules에 접근한다.
				if (nullptr != pSchema)
				{
					// 판단 4-1. ExpectedRequired에 넣을 값은 pSchema->Rules의 각 항목에서 가져온다.
					for (const PROPERTY_RULE& Rule : pSchema->Rules)
					{
						if (!Rule.bRequired)
						{
							continue;
						}

						const auto Required = ReferenceByPath.find(string(Rule.strCanonicalPath));

						// 판단 4-1-1. ReferenceByPath의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
						if (Required == ReferenceByPath.end())
						{
							return false;
						}

						ExpectedRequired.push_back(Required->second);
					}
				}

				if (ExpectedRequired != Opcode.HandlerReceipt.RequiredPropertyReferenceIds)
				{
					return false;
				}

				if (Opcode.DistributionEvidenceIndices.size() != DistributionPropertyByReference.size())
				{
					return false;
				}

				for (const uint32_t DistributionIndex : Opcode.DistributionEvidenceIndices)
				{
					// 판단 5. DistributionIndex를 Emitter.Distributions의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
					if (DistributionIndex >= Emitter.Distributions.size() ||
						!DistributionIndices.insert(DistributionIndex).second)
					{
						return false;
					}

					const EFFECT_CASCADE_DISTRIBUTION_EVIDENCE& Distribution = Emitter.Distributions[DistributionIndex];
					const auto Property =
						DistributionPropertyByReference.find(Distribution.Property.strCanonicalReferenceId);
					vector<string> ExpectedBlockers;

					// 판단 6. Property가 DistributionPropertyByReference의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
					if (Property != DistributionPropertyByReference.end())
					{
						ExpectedBlockers = Property->second->Blockers;
						Append_Blocker(ExpectedBlockers, "SOURCE_TYPED_DISTRIBUTION_ADAPTER_PENDING");
					}

					// 판단 6-1. 분포를 조사한 기록으로 원시 페이로드를 읽거나 실행할 수 없다.
					// 차단 사유와 참조 키·출처가 앞에서 검증한 속성과 달라지면 검사 결과를 거절한다.
					if (Distribution.bRawPayloadRead || Distribution.bExecutionAllowed ||
						Distribution.Blockers != ExpectedBlockers ||
						!Is_CanonicalBlockerSet(Distribution.Blockers, true) ||
						Property == DistributionPropertyByReference.end() ||
						!Same_PropertyKey(Distribution.Property, Property->second->Property) ||
						Distribution.eCoverageStatus != Property->second->eCoverageStatus ||
						Distribution.eProvenance != Property->second->eProvenance)
					{
						return false;
					}
				}
			}

			if (DistributionIndices.size() != Emitter.Distributions.size())
			{
				return false;
			}
		}
	}

	return iRecountedDeclaredSourceElementCount == Inspection.Consumption.iDeclaredSourceElementCount &&
		   iRecountedDeclaredSourceElementCount == Inspection.Consumption.iEmitterCount &&
		   iRecountedDisabledSourceRecipeCount == Inspection.Consumption.iDisabledSourceRecipeCount &&
		   iRecountedQuarantinedExactClassCount == Inspection.Consumption.iQuarantinedExactClassCount;
}
NS_END

using namespace EffectCascadeCompilerPrivate;

NS_BEGIN(Client)
// 소스 검사 자료의 컴파일 시도·결과를 원자 카운터에 기록한다. 검증에 통과한 검사 결과만 성공으로 집계한다.
bool_t CEffectCascadeCompiler::Compile_SourceInspection(
	const EFFECT_DOCUMENT_DESC& Document,
	const EFFECT_CASCADE_EXPECTED_SOURCE_IDENTITY& ExpectedIdentity,
	shared_ptr<const EFFECT_CASCADE_INSPECTION_IR>& OutInspection,
	string& strOutError)
{
	g_iCompileAttemptCount.fetch_add(1u, std::memory_order_relaxed);

	const auto Fail = [&](const string& Error)
	{
		strOutError = Error;
		g_iCompileFailureCount.fetch_add(1u, std::memory_order_relaxed);
		return false;
	};
	const string CanonicalDocumentIdentity = Build_CanonicalDocumentIdentity(Document);

	if (!Document.bSourceContract || Document.iLoadedFormatVersion != EFFECT_SOURCE_CONTRACT_FORMAT_VERSION ||
		Document.strEffectAssetId.empty() || Document.Elements.empty() ||
		Document.Elements.size() > (static_cast<size_t>((numeric_limits<uint32_t>::max)())) ||
		!Is_ExpectedSourceIdentity(ExpectedIdentity) ||
		ExpectedIdentity.strExpectedCanonicalDocumentIdentity != CanonicalDocumentIdentity)
	{
		return Fail("Cascade inspection requires a fixed canonical document and external source identity expectation.");
	}

	auto Staged = std::make_shared<EFFECT_CASCADE_INSPECTION_IR>();
	Staged->strEffectAssetId = Document.strEffectAssetId;
	Staged->strCanonicalDocumentIdentity = CanonicalDocumentIdentity;
	Staged->eExternalIdentityKind = ExpectedIdentity.eKind;
	Staged->eExternalIdentityStatus = EFFECT_CASCADE_EXTERNAL_IDENTITY_STATUS::SELF_CONSISTENT_UNAUTHENTICATED;
	Staged->strExpectedExternalIdentityToken = ExpectedIdentity.strExpectedExternalIdentityToken;
	Staged->bExternalIdentityAuthenticated = false;
	Staged->Consumption.iDeclaredSourceElementCount = static_cast<uint32_t>(Document.Elements.size());
	Append_Blocker(Staged->Blockers, "COMPILER_INSPECTION_ONLY");
	Append_Blocker(Staged->Blockers, "PRODUCT_ADMISSION_DISABLED");
	Append_Blocker(Staged->Blockers, "RAW_OPCODE_EXECUTOR_UNCHANGED");
	Append_Blocker(Staged->Blockers, "SOURCE_TYPED_DISTRIBUTION_ADAPTER_PENDING");
	Append_Blocker(Staged->Blockers, "SIX_RENDERER_CONSUMERS_PENDING");
	Append_Blocker(Staged->Blockers, "GEOMETRY_SCALE_CONSUMER_PENDING");
	Append_Blocker(Staged->Blockers, "PREPARED_REVISION_PENDING");
	Append_Blocker(Staged->Blockers, "CANONICAL_DOCUMENT_CHECKSUM_NOT_AUTHENTICATION");
	Append_Blocker(Staged->Blockers, "SELF_CONSISTENT_UNAUTHENTICATED");
	Append_Blocker(Staged->Blockers, "SOURCE_EXTERNAL_IDENTITY_ADAPTER_PENDING");

	unordered_map<string, size_t> SystemIndices;
	unordered_set<string> EmitterCanonicalIds;
	unordered_map<uint64_t, string> StableReferences;

	// 판단 1. Staged->Systems에 넣을 값은 Document.Elements의 각 항목에서 가져온다.
	for (const EFFECT_ELEMENT_DESC& Element : Document.Elements)
	{
		const EFFECT_CASCADE_RECIPE_DESC& Recipe = Element.SourceRecipe;
		const EFFECT_SOURCE_COMPILER_EVIDENCE_DESC& SourceEvidence = Recipe.CompilerEvidence;
		EFFECT_CASCADE_INSPECTION_EMITTER Emitter;
		Emitter.bSourceRecipeEnabled = Recipe.bEnabled;

		if (!Emitter.bSourceRecipeEnabled)
		{
			++Staged->Consumption.iDisabledSourceRecipeCount;
			Append_Blocker(Emitter.Blockers, "SOURCE_RECIPE_DISABLED_QUARANTINED");
		}

		if (!Build_EmitterIdentity(Element, Emitter.Identity) ||
			!EmitterCanonicalIds.insert(Emitter.Identity.strCanonicalId).second)
		{
			return Fail("Cascade inspection rejected an invalid or duplicate composite emitter identity.");
		}

		const auto [EmitterHash, bNewEmitterHash] =
			StableReferences.emplace(Emitter.Identity.iStableReference, Emitter.Identity.strCanonicalId);

		if (!bNewEmitterHash && EmitterHash->second != Emitter.Identity.strCanonicalId)
		{
			return Fail("Cascade inspection rejected a stable emitter identity collision.");
		}

		auto [SystemIterator, bInsertedSystem] =
			SystemIndices.emplace(Emitter.Identity.strSourceSystemId, Staged->Systems.size());

		if (bInsertedSystem)
		{
			EFFECT_CASCADE_INSPECTION_SYSTEM System;
			System.strSourceSystemId = Emitter.Identity.strSourceSystemId;
			STABLE_HASH SystemHash;
			SystemHash.Add_String(System.strSourceSystemId);
			System.iStableSemantic = SystemHash.Value();
			Staged->Systems.push_back(std::move(System));
		}

		Emitter.eElementKind = Element.eKind;
		Emitter.Renderer.eType = Element.Renderer.eType;
		Emitter.Renderer.eSourceSpace = Element.Renderer.eSourceSpace;

		if (!Is_SourceRendererIdentity(Emitter.eElementKind, Emitter.Renderer))
		{
			return Fail("Cascade inspection rejected an invalid typed renderer identity.");
		}

		++Staged->Consumption.RendererCounts[static_cast<size_t>(Emitter.Renderer.eType)];

		Emitter.SelectedLOD.iArrayIndex = SourceEvidence.iSelectedLodArrayIndex;

		if (SourceEvidence.strLodSelectionPolicy != "FIRST_LOD_ONLY" || SourceEvidence.iSelectedLodArrayIndex != 0u)
		{
			return Fail("Cascade inspection rejected an unbound LOD selection policy.");
		}

		Emitter.SelectedLOD.ePolicy = EFFECT_CASCADE_LOD_SELECTION_POLICY::FIRST_LOD_ONLY;
		Emitter.SelectedLOD.strEmitterPath = SourceEvidence.strSourceEmitterPath;
		Emitter.SelectedLOD.strEmitterNodeId = SourceEvidence.strSourceEmitterNodeId;
		Emitter.SelectedLOD.strSelectedLodPath = SourceEvidence.strSelectedLodPath;
		Emitter.SelectedLOD.strSelectedLodNodeId = SourceEvidence.strSelectedLodNodeId;

		// 판단 1-1. LOD의 경로가 방출기에 속하고 두 노드가 같은 시스템 계보에서 이어지는지 확인한다.
		// 문자열 형식만 맞춰 다른 방출기의 LOD를 끼운 입력은 채택하지 않는다.
		if (Emitter.SelectedLOD.strEmitterPath.empty() || !Is_SourceObjectId(Emitter.SelectedLOD.strEmitterNodeId) ||
			!Is_SelectedLodPath(Emitter.SelectedLOD.strEmitterPath, Emitter.SelectedLOD.strSelectedLodPath) ||
			!Is_SourceObjectId(Emitter.SelectedLOD.strSelectedLodNodeId) ||
			!Is_EmitterNodeLodLineage(
				Emitter.Identity.strSourceSystemId,
				Emitter.SelectedLOD.strEmitterPath,
				Emitter.SelectedLOD.strEmitterNodeId,
				Emitter.SelectedLOD.strSelectedLodNodeId))
		{
			return Fail("Cascade inspection rejected a forged selected-LOD path or node identity.");
		}

		if (SourceEvidence.strSelectedLodLevelProvenance != "UNRESOLVED_CLASS_DEFAULT" ||
			SourceEvidence.strSelectedLodEnabledProvenance != "UNRESOLVED_CLASS_DEFAULT")
		{
			return Fail("Cascade inspection rejected free-form LOD provenance promotion.");
		}

		Emitter.SelectedLOD.eLevelProvenance = EFFECT_CASCADE_LOD_FIELD_PROVENANCE::UNRESOLVED_CLASS_DEFAULT;
		Emitter.SelectedLOD.eEnabledProvenance = EFFECT_CASCADE_LOD_FIELD_PROVENANCE::UNRESOLVED_CLASS_DEFAULT;
		Emitter.SelectedLOD.strCanonicalLineageId =
			Emitter.Identity.strSourceSystemId + "|" + Emitter.SelectedLOD.strEmitterPath + "|" +
			Emitter.SelectedLOD.strEmitterNodeId + "|" + Emitter.SelectedLOD.strSelectedLodPath + "|" +
			Emitter.SelectedLOD.strSelectedLodNodeId + "|" + std::to_string(Emitter.SelectedLOD.iArrayIndex);
		STABLE_HASH LodLineageHash;
		LodLineageHash.Add_String(Emitter.SelectedLOD.strCanonicalLineageId);
		Emitter.SelectedLOD.iStableReference = LodLineageHash.Value();

		if (0u == Emitter.SelectedLOD.iStableReference)
		{
			return Fail("Cascade inspection rejected an invalid selected-LOD lineage identity.");
		}

		Emitter.SelectedLOD.bIdentityPreserved = true;
		Emitter.SelectedLOD.bExecutionFidelityProven = false;
		Append_Blocker(Emitter.SelectedLOD.Blockers, "LOD_EXECUTION_FIDELITY_UNPROVEN");

		Emitter.bSourceExecutionAdmission = Recipe.CompiledExecutionAdmission.bAllowed;

		if (Emitter.bSourceExecutionAdmission || Recipe.CompiledExecutionAdmission.Blockers.empty())
		{
			return Fail(
				"Cascade inspection rejected execution admission before typed class, payload, and handler closure.");
		}

		for (const string& Blocker : Recipe.CompiledExecutionAdmission.Blockers)
		{
			Append_Blocker(Emitter.Blockers, Blocker);
		}

		Append_Blocker(Emitter.Blockers, "COMPILER_INSPECTION_ONLY");
		Append_Blocker(Emitter.Blockers, "SOURCE_EXECUTION_ADMISSION_REJECTED_BEFORE_PAYLOAD");

		if (Recipe.GeometryBinding.bEnabled)
		{
			const auto MeshBinding = std::find_if(
				Element.ResourceBindings.begin(),
				Element.ResourceBindings.end(),
				[](const EFFECT_RESOURCE_BINDING_DESC& Binding)
				{
					return Binding.strSlotId == EFFECT_MESH_SHAPE_SLOT_ID;
				});
			const size_t iMeshBindingCount = static_cast<size_t>(std::count_if(
				Element.ResourceBindings.begin(),
				Element.ResourceBindings.end(),
				[](const EFFECT_RESOURCE_BINDING_DESC& Binding)
				{
					return Binding.strSlotId == EFFECT_MESH_SHAPE_SLOT_ID;
				}));

			if (Emitter.Renderer.eType != EFFECT_RENDERER_TYPE::MESH_PARTICLE || iMeshBindingCount != 1u ||
				MeshBinding == Element.ResourceBindings.end() ||
				!Is_SafeGeometryAssetId(Recipe.GeometryBinding.strAssetId) ||
				!Is_SafeGeometryAssetId(MeshBinding->strAssetId) ||
				MeshBinding->strAssetId != Recipe.GeometryBinding.strAssetId ||
				!Is_Sha256(Recipe.GeometryBinding.strReceiptFileSha256) ||
				!Is_Sha256(Recipe.GeometryBinding.strReceiptSelfSha256) ||
				!std::isfinite(Recipe.GeometryBinding.fCarrierGeometryPreScale) ||
				Recipe.GeometryBinding.fCarrierGeometryPreScale <= 0.f)
			{
				return Fail("Cascade inspection rejected nonfinite or unbound geometry evidence.");
			}

			EFFECT_CASCADE_GEOMETRY_EVIDENCE Geometry;
			Geometry.strAssetId = Recipe.GeometryBinding.strAssetId;
			Geometry.strReceiptFileSha256 = Recipe.GeometryBinding.strReceiptFileSha256;
			Geometry.strReceiptSelfSha256 = Recipe.GeometryBinding.strReceiptSelfSha256;
			Geometry.fGeometryPreScale = Recipe.GeometryBinding.fCarrierGeometryPreScale;
			Geometry.strScaleSemantics = Recipe.GeometryBinding.strParticleScaleSemantics;
			Geometry.strSourceStatus = Recipe.GeometryBinding.strStatus;
			Geometry.EvidenceFlags.push_back("SOURCE_STATUS:" + Recipe.GeometryBinding.strStatus);
			Geometry.ChannelConsumptionBlockers = Recipe.GeometryBinding.Blockers;
			Append_Blocker(Geometry.ChannelConsumptionBlockers, "GEOMETRY_PAYLOAD_INTEGRITY_SCHEMA_PENDING");
			Append_Blocker(Geometry.ChannelConsumptionBlockers, "GEOMETRY_RUNTIME_PRESCALE_CONSUMER_PENDING");
			Append_Blocker(Geometry.ChannelConsumptionBlockers, "GEOMETRY_MODEL_CACHE_IDENTITY_PENDING");
			Append_Blocker(Geometry.ChannelConsumptionBlockers, "GEOMETRY_BOUNDS_CONSUMER_PENDING");
			Emitter.Geometry = std::move(Geometry);
		}

		if (Recipe.ModuleCoverage.size() != SourceEvidence.ModuleReferenceOrder.size())
		{
			return Fail("Cascade inspection rejected module coverage/reference cardinality drift.");
		}

		unordered_set<uint32_t> ModuleOrders;
		unordered_set<uint32_t> SourceReferenceIndices;
		unordered_set<string> ModuleStableIds;
		unordered_set<string> ModuleCanonicalIds;

		for (size_t iModule = 0u; iModule < Recipe.ModuleCoverage.size(); ++iModule)
		{
			const EFFECT_SOURCE_MODULE_COVERAGE_DESC& Coverage = Recipe.ModuleCoverage[iModule];
			const EFFECT_SOURCE_MODULE_REFERENCE_DESC& SourceReference = SourceEvidence.ModuleReferenceOrder[iModule];

			if (SourceReference.iOrder != iModule || SourceReference.iSourceReferenceIndex != iModule ||
				!ModuleOrders.insert(SourceReference.iOrder).second ||
				!SourceReferenceIndices.insert(SourceReference.iSourceReferenceIndex).second ||
				!ModuleStableIds.insert(Coverage.strModuleStableId).second)
			{
				return Fail("Cascade inspection rejected duplicate or noncanonical module order/reference identity.");
			}

			const CLASS_SCHEMA* pReceiptSchema = Find_ClassSchema(Coverage.strNormalizedClass);
			const bool_t bUnknownExactClassQuarantine = nullptr == pReceiptSchema;
			const CLASS_SCHEMA* pSchema = bUnknownExactClassQuarantine ? nullptr : pReceiptSchema;
			EFFECT_CASCADE_BLOCKER_REQUIREMENT AggregateBlockerRequirement = EFFECT_CASCADE_BLOCKER_REQUIREMENT::END;

			if (!Validate_ModuleEvidenceAggregate(Coverage, AggregateBlockerRequirement))
			{
				return Fail("Cascade inspection rejected the typed module status/property/blocker aggregate matrix.");
			}

			EFFECT_CASCADE_INSPECTION_OPCODE Opcode;
			Opcode.eOpcode =
				bUnknownExactClassQuarantine ? EFFECT_CASCADE_OPCODE::UNKNOWN_EXACT_CLASS_QUARANTINE : pSchema->eOpcode;

			if (!Build_ModuleReference(Emitter.Identity, SourceReference, Coverage, Opcode.Reference) ||
				!Role_MatchesOpcode(Opcode.Reference.eRole, Opcode.eOpcode) ||
				!ModuleCanonicalIds.insert(Opcode.Reference.strCanonicalId).second)
			{
				return Fail("Cascade inspection rejected module alias/reference lineage.");
			}

			const auto [ModuleHash, bNewModuleHash] =
				StableReferences.emplace(Opcode.Reference.iStableReference, Opcode.Reference.strCanonicalId);

			if (!bNewModuleHash && ModuleHash->second != Opcode.Reference.strCanonicalId)
			{
				return Fail("Cascade inspection rejected a stable module reference collision.");
			}

			if (!Validate_ClassLineage(Coverage, pSchema, Opcode.HandlerReceipt))
			{
				if (bUnknownExactClassQuarantine)
				{
					++Staged->Consumption.iUnknownClassCount;
				}

				return Fail("Cascade inspection rejected an unbound exact-class or alias lineage.");
			}

			if (Opcode.HandlerReceipt.eClassLineageStatus ==
				EFFECT_CASCADE_CLASS_LINEAGE_STATUS::EXACT_CLASS_HANDLER_QUARANTINED)
			{
				++Staged->Consumption.iQuarantinedExactClassCount;
			}

			Opcode.HandlerReceipt.eModuleCoverageStatus = Coverage.eStatus;
			Opcode.HandlerReceipt.eAggregateBlockerRequirement = AggregateBlockerRequirement;
			Opcode.HandlerReceipt.strOpcodeSchemaId = bUnknownExactClassQuarantine
														  ? string(UNKNOWN_EXACT_CLASS_SCHEMA_ID)
														  : string(pSchema->strOpcodeSchemaId);
			Opcode.HandlerReceipt.eResult = EFFECT_CASCADE_HANDLER_RESULT::STRUCTURE_CONSUMED_EXECUTION_BLOCKED;
			Opcode.HandlerReceipt.bPayloadAccessAllowed = false;

			for (const string& Blocker : Coverage.Blockers)
			{
				Append_Blocker(Opcode.HandlerReceipt.Blockers, Blocker);
			}

			// 판단 1-1. EFFECT_SOURCE_COVERAGE_STATUS::UNRESOLVED 상태에 들어온 경우의 동작은 Append_Blocker 호출로 처리한다.
			if (Coverage.eStatus == EFFECT_SOURCE_COVERAGE_STATUS::UNRESOLVED)
			{
				Append_Blocker(Opcode.HandlerReceipt.Blockers, "MODULE_SOURCE_UNRESOLVED");
			}
			// 판단 1-1-1. EFFECT_SOURCE_COVERAGE_STATUS::METADATA_ONLY 상태에 들어온 경우의 동작은 Append_Blocker 호출로 처리한다.
			else if (Coverage.eStatus == EFFECT_SOURCE_COVERAGE_STATUS::METADATA_ONLY)
			{
				Append_Blocker(Opcode.HandlerReceipt.Blockers, "MODULE_SOURCE_METADATA_ONLY");
			}

			Append_Blocker(Opcode.HandlerReceipt.Blockers, "SOURCE_VALUE_PAYLOAD_NOT_MATERIALIZED");

			if (Opcode.HandlerReceipt.eClassLineageStatus ==
				EFFECT_CASCADE_CLASS_LINEAGE_STATUS::RECEIPT_NORMALIZED_ONLY)
			{
				Append_Blocker(Opcode.HandlerReceipt.Blockers, "SOURCE_EXACT_CLASS_LINEAGE_ADAPTER_PENDING");
			}
			else if (
				Opcode.HandlerReceipt.eClassLineageStatus ==
				EFFECT_CASCADE_CLASS_LINEAGE_STATUS::EXACT_CLASS_HANDLER_QUARANTINED)
			{
				Append_Blocker(Opcode.HandlerReceipt.Blockers, "EXACT_SOURCE_CLASS_HANDLER_UNAVAILABLE");

				if (bUnknownExactClassQuarantine)
				{
					Append_Blocker(Opcode.HandlerReceipt.Blockers, "UNKNOWN_EXACT_CLASS_OPCODE_QUARANTINED");
				}
			}
			else if (
				Opcode.HandlerReceipt.eClassLineageStatus ==
				EFFECT_CASCADE_CLASS_LINEAGE_STATUS::EXPLICIT_ALIAS_EXECUTION_UNAPPROVED)
			{
				Append_Blocker(Opcode.HandlerReceipt.Blockers, "SOURCE_CLASS_ALIAS_UNAPPROVED");
			}

			unordered_set<string> PropertyPaths;
			unordered_set<string> PropertyReferenceIds;
			unordered_map<string, string> ReferenceIdByPath;

			for (const EFFECT_SOURCE_PROPERTY_COVERAGE_DESC& SourceProperty : Coverage.Properties)
			{
				EFFECT_CASCADE_PROPERTY_STORAGE Storage = EFFECT_CASCADE_PROPERTY_STORAGE::END;

				if (!Parse_Storage(SourceProperty.strStorage, Storage) ||
					!PropertyPaths.insert(SourceProperty.strPropertyPath).second)
				{
					return Fail("Cascade inspection rejected unknown storage or duplicate property path.");
				}

				const PROPERTY_RULE* pRule =
					nullptr == pSchema ? nullptr : Find_PropertyRule(*pSchema, SourceProperty.strPropertyPath);

				if ((!bUnknownExactClassQuarantine && (nullptr == pRule || pRule->eStorage != Storage)) ||
					(bUnknownExactClassQuarantine && !Is_CanonicalPropertyPath(SourceProperty.strPropertyPath)))
				{
					return Fail(
						"Cascade inspection rejected an unconsumed or storage-mutated opcode property: " +
						SourceProperty.strPropertyPath);
				}

				EFFECT_CASCADE_PROPERTY_EVIDENCE Property;
				Property.eStorage = Storage;
				Property.eCoverageStatus = SourceProperty.eStatus;
				Property.strReceiptProvenanceToken = SourceProperty.strProvenance;

				// 판단 1-2. 속성의 출처가 저장 방식·차단 사유와 맞는지 먼저 보고, 경로에서 만든 참조 ID가 이번 검사에 처음 등장했는지 확인한다.
				// 실패하면 해당 경로를 오류로 남긴다.
				if (Property.eCoverageStatus >= EFFECT_SOURCE_COVERAGE_STATUS::END ||
					!Parse_Provenance(SourceProperty.strProvenance, Property.eProvenance) ||
					!Validate_PropertyEvidenceMatrix(
						Storage,
						Property.eCoverageStatus,
						Property.eProvenance,
						Property.eBlockerRequirement) ||
					!Is_CanonicalBlockerSet(
						SourceProperty.Blockers,
						Property.eBlockerRequirement ==
							EFFECT_CASCADE_BLOCKER_REQUIREMENT::PROPERTY_BLOCKERS_REQUIRED) ||
					(Property.eBlockerRequirement == EFFECT_CASCADE_BLOCKER_REQUIREMENT::BLOCKERS_PROHIBITED &&
					 !SourceProperty.Blockers.empty()) ||
					!Build_PropertyKey(
						Emitter.Identity,
						Opcode.Reference,
						Storage,
						SourceProperty.strPropertyPath,
						Property.Property) ||
					!PropertyReferenceIds.insert(Property.Property.strCanonicalReferenceId).second)
				{
					return Fail(
						"Cascade inspection rejected property provenance, path, or reference identity: " +
						SourceProperty.strPropertyPath + " [" + SourceProperty.strStorage + ", " +
						SourceProperty.strProvenance + "].");
				}

				Property.Blockers = SourceProperty.Blockers;

				const auto [PropertyHash, bNewPropertyHash] = StableReferences.emplace(
					Property.Property.iStableReference,
					Property.Property.strCanonicalReferenceId);

				if (!bNewPropertyHash && PropertyHash->second != Property.Property.strCanonicalReferenceId)
				{
					return Fail("Cascade inspection rejected a stable property reference collision.");
				}

				ReferenceIdByPath.emplace(
					Property.Property.strCanonicalPath,
					Property.Property.strCanonicalReferenceId);
				Opcode.HandlerReceipt.ConsumedPropertyReferenceIds.push_back(Property.Property.strCanonicalReferenceId);
				EFFECT_CASCADE_PROPERTY_HANDLER_RECEIPT Consumption;
				Consumption.Property = Property.Property;
				Consumption.eStorage = Property.eStorage;
				Consumption.eResult =
					bUnknownExactClassQuarantine
						? EFFECT_CASCADE_PROPERTY_HANDLER_RESULT::QUARANTINED_FIELD_PRESERVED_EXECUTION_BLOCKED
						: EFFECT_CASCADE_PROPERTY_HANDLER_RESULT::SCHEMA_FIELD_CONSUMED_EXECUTION_BLOCKED;
				Consumption.strHandlerFieldId =
					Opcode.HandlerReceipt.strOpcodeSchemaId + ":" + Property.Property.strCanonicalPath;
				Consumption.bRequired = nullptr != pRule && pRule->bRequired;
				Opcode.HandlerReceipt.PropertyConsumption.push_back(std::move(Consumption));

				if (Storage == EFFECT_CASCADE_PROPERTY_STORAGE::DISTRIBUTION)
				{
					EFFECT_CASCADE_DISTRIBUTION_EVIDENCE Distribution;
					Distribution.Property = Property.Property;
					Distribution.eCoverageStatus = Property.eCoverageStatus;
					Distribution.eProvenance = Property.eProvenance;
					Distribution.Blockers = Property.Blockers;
					Append_Blocker(Distribution.Blockers, "SOURCE_TYPED_DISTRIBUTION_ADAPTER_PENDING");
					Opcode.DistributionEvidenceIndices.push_back(static_cast<uint32_t>(Emitter.Distributions.size()));
					Emitter.Distributions.push_back(std::move(Distribution));
				}

				Opcode.Properties.push_back(std::move(Property));
			}

			// 판단 1-2. pSchema의 참조를 얻은 경우에만 멤버 Rules에 접근한다.
			if (nullptr != pSchema)
			{
				for (const PROPERTY_RULE& Rule : pSchema->Rules)
				{
					if (!Rule.bRequired)
					{
						continue;
					}

					const auto Required = ReferenceIdByPath.find(string(Rule.strCanonicalPath));

					if (Required == ReferenceIdByPath.end())
					{
						++Staged->Consumption.iUnconsumedRequiredPropertyCount;
						return Fail(
							"Cascade inspection handler did not consume a required typed property: " +
							string(Rule.strCanonicalPath));
					}

					Opcode.HandlerReceipt.RequiredPropertyReferenceIds.push_back(Required->second);
				}
			}

			Staged->Consumption.iRequiredPropertyCount +=
				static_cast<uint32_t>(Opcode.HandlerReceipt.RequiredPropertyReferenceIds.size());
			Staged->Consumption.iConsumedPropertyCount +=
				static_cast<uint32_t>(Opcode.HandlerReceipt.ConsumedPropertyReferenceIds.size());
			Staged->Consumption.iHandlerPropertyReceiptCount +=
				static_cast<uint32_t>(Opcode.HandlerReceipt.PropertyConsumption.size());

			for (const string& Blocker : Opcode.HandlerReceipt.Blockers)
			{
				Append_Blocker(Emitter.Blockers, Blocker);
			}

			Emitter.OrderedOpcodes.push_back(std::move(Opcode));
		}

		for (const string& Blocker : Emitter.Blockers)
		{
			Append_Blocker(Staged->Blockers, Blocker);
		}

		Staged->Systems[SystemIterator->second].Emitters.push_back(std::move(Emitter));
	}

	Staged->Consumption.iSystemCount = static_cast<uint32_t>(Staged->Systems.size());

	for (const EFFECT_CASCADE_INSPECTION_SYSTEM& System : Staged->Systems)
	{
		Staged->Consumption.iEmitterCount += static_cast<uint32_t>(System.Emitters.size());

		for (const EFFECT_CASCADE_INSPECTION_EMITTER& Emitter : System.Emitters)
		{
			Staged->Consumption.iOrderedOpcodeCount += static_cast<uint32_t>(Emitter.OrderedOpcodes.size());
			Staged->Consumption.iDistributionEvidenceCount += static_cast<uint32_t>(Emitter.Distributions.size());
		}
	}

	// 판단 1-3. 방출기·opcode·핸들러 실적을 선언된 개수에 맞춰 결산한다.
	// 소비하지 못한 필수 속성이나 이 검사에서 허용하지 않은 원시 읽기·실행이 있으면 결과를 확정하지 않는다.
	if (Staged->Consumption.iEmitterCount == 0u ||
		Staged->Consumption.iDeclaredSourceElementCount != Staged->Consumption.iEmitterCount ||
		Staged->Consumption.iDisabledSourceRecipeCount > Staged->Consumption.iDeclaredSourceElementCount ||
		Staged->Consumption.iOrderedOpcodeCount == 0u || Staged->Consumption.iUnknownClassCount != 0u ||
		Staged->Consumption.iUnconsumedRequiredPropertyCount != 0u ||
		Staged->Consumption.iConsumedPropertyCount < Staged->Consumption.iRequiredPropertyCount ||
		Staged->Consumption.iHandlerPropertyReceiptCount != Staged->Consumption.iConsumedPropertyCount ||
		Staged->Consumption.iRawPayloadReadCount != 0u || Staged->Consumption.iExecutableOpcodeCount != 0u)
	{
		return Fail("Cascade inspection receipt is structurally incomplete.");
	}

	Staged->Consumption.iBlockerCount = static_cast<uint32_t>(Staged->Blockers.size());

	if (!Validate_InspectionStructure(*Staged))
	{
		return Fail("Cascade inspection internal typed receipt validation failed.");
	}

	STABLE_HASH InspectionHash;

	Hash_Inspection(*Staged, InspectionHash);
	Staged->strInspectionHash = InspectionHash.Finish();
	Staged->bExecutable = false;
	Staged->bProductAdmission = false;
	OutInspection = std::move(Staged);
	strOutError.clear();
	g_iCompileSuccessCount.fetch_add(1u, std::memory_order_relaxed);

	return true;
}

// 고정 스키마 식별값과 문서 필드를 안정 해시에 순서대로 넣어 정본 문서의 식별값을 만든다.
string CEffectCascadeCompiler::Build_CanonicalDocumentIdentity(const EFFECT_DOCUMENT_DESC& Document)
{
	STABLE_HASH Hash;
	Hash.Add_String("lostark.effect.source-contract.canonical-document.v1");
	Hash.Add_String(CEffectDocumentCodec::Serialize(Document));

	return Hash.Finish();
}

// 기대한 소스 식별자와 실제 입력 식별자를 검사한 뒤 검사 내용에서 계산한 해시가 저장한 검사 해시와 일치하는지 확인한다.
bool_t CEffectCascadeCompiler::Matches_InputIdentity(
	const EFFECT_CASCADE_INSPECTION_IR& Inspection, const EFFECT_CASCADE_EXPECTED_SOURCE_IDENTITY& ExpectedIdentity)
{
	// 판단 1-1. 호출자가 기대한 문서·외부 토큰과 컴파일 리비전이 현재 검사본의 것인지 확인한다.
	// 실행 권한이 생겼거나 내부 구조가 손상된 결과는 재집계에 쓰지 않는다.
	if (!Is_ExpectedSourceIdentity(ExpectedIdentity) || !Is_InputIdentity(Inspection.strInspectionHash) ||
		Inspection.iCompilerRevision != EFFECT_CASCADE_INSPECTION_COMPILER_REVISION ||
		Inspection.strCanonicalDocumentIdentity != ExpectedIdentity.strExpectedCanonicalDocumentIdentity ||
		Inspection.eExternalIdentityKind != ExpectedIdentity.eKind ||
		Inspection.strExpectedExternalIdentityToken != ExpectedIdentity.strExpectedExternalIdentityToken ||
		Inspection.Systems.empty() || Inspection.Blockers.empty() || Inspection.bExecutable ||
		Inspection.bProductAdmission || !Validate_InspectionStructure(Inspection))
	{
		return false;
	}

	EFFECT_CASCADE_CONSUMPTION_RECEIPT Recounted;
	Recounted.iSystemCount = static_cast<uint32_t>(Inspection.Systems.size());

	for (const EFFECT_CASCADE_INSPECTION_SYSTEM& System : Inspection.Systems)
	{
		Recounted.iEmitterCount += static_cast<uint32_t>(System.Emitters.size());

		for (const EFFECT_CASCADE_INSPECTION_EMITTER& Emitter : System.Emitters)
		{
			++Recounted.iDeclaredSourceElementCount;

			if (!Emitter.bSourceRecipeEnabled)
			{
				++Recounted.iDisabledSourceRecipeCount;
			}

			if (Emitter.Renderer.eType >= EFFECT_RENDERER_TYPE::END)
			{
				return false;
			}

			++Recounted.RendererCounts[static_cast<size_t>(Emitter.Renderer.eType)];
			Recounted.iOrderedOpcodeCount += static_cast<uint32_t>(Emitter.OrderedOpcodes.size());
			Recounted.iDistributionEvidenceCount += static_cast<uint32_t>(Emitter.Distributions.size());

			for (const EFFECT_CASCADE_INSPECTION_OPCODE& Opcode : Emitter.OrderedOpcodes)
			{
				if (Opcode.HandlerReceipt.eClassLineageStatus ==
					EFFECT_CASCADE_CLASS_LINEAGE_STATUS::EXACT_CLASS_HANDLER_QUARANTINED)
				{
					++Recounted.iQuarantinedExactClassCount;
				}

				Recounted.iRequiredPropertyCount +=
					static_cast<uint32_t>(Opcode.HandlerReceipt.RequiredPropertyReferenceIds.size());
				Recounted.iConsumedPropertyCount +=
					static_cast<uint32_t>(Opcode.HandlerReceipt.ConsumedPropertyReferenceIds.size());
				Recounted.iHandlerPropertyReceiptCount +=
					static_cast<uint32_t>(Opcode.HandlerReceipt.PropertyConsumption.size());

				if (Opcode.HandlerReceipt.bPayloadAccessAllowed)
				{
					++Recounted.iRawPayloadReadCount;
				}

				if (Opcode.HandlerReceipt.eResult !=
					EFFECT_CASCADE_HANDLER_RESULT::STRUCTURE_CONSUMED_EXECUTION_BLOCKED)
				{
					++Recounted.iExecutableOpcodeCount;
				}
			}

			for (const EFFECT_CASCADE_DISTRIBUTION_EVIDENCE& Distribution : Emitter.Distributions)
			{
				if (Distribution.bRawPayloadRead)
				{
					++Recounted.iRawPayloadReadCount;
				}

				if (Distribution.bExecutionAllowed)
				{
					++Recounted.iExecutableOpcodeCount;
				}
			}
		}
	}

	Recounted.iBlockerCount = static_cast<uint32_t>(Inspection.Blockers.size());

	// 판단 1. 검사 자료에 적힌 합계를 그대로 신뢰하지 않고 시스템·이미터 등 실제 소비 수를 다시 센다. 구조가 일치한 뒤 전체 해시도 대조한다.
	// 판단 1-2. 저장한 집계와 실제 순회 결과를 대조한다.
	// 방출기·속성·렌더러·차단 사유 개수가 다르거나 허용하지 않은 읽기·실행이 있으면 해시 계산에 들어가지 않는다.
	if (Recounted.iSystemCount != Inspection.Consumption.iSystemCount ||
		Recounted.iDeclaredSourceElementCount != Inspection.Consumption.iDeclaredSourceElementCount ||
		Recounted.iDisabledSourceRecipeCount != Inspection.Consumption.iDisabledSourceRecipeCount ||
		Recounted.iEmitterCount != Inspection.Consumption.iEmitterCount ||
		Recounted.iOrderedOpcodeCount != Inspection.Consumption.iOrderedOpcodeCount ||
		Recounted.iDistributionEvidenceCount != Inspection.Consumption.iDistributionEvidenceCount ||
		Recounted.iRequiredPropertyCount != Inspection.Consumption.iRequiredPropertyCount ||
		Recounted.iConsumedPropertyCount != Inspection.Consumption.iConsumedPropertyCount ||
		Recounted.iQuarantinedExactClassCount != Inspection.Consumption.iQuarantinedExactClassCount ||
		Recounted.iHandlerPropertyReceiptCount != Inspection.Consumption.iHandlerPropertyReceiptCount ||
		// 원시 읽기나 실행 수는 단순한 개수 차이를 넘어 이 검사의 허용 범위를 벗어났다는 신호다.
		Recounted.iRawPayloadReadCount != Inspection.Consumption.iRawPayloadReadCount ||
		Recounted.iExecutableOpcodeCount != Inspection.Consumption.iExecutableOpcodeCount ||
		Recounted.iBlockerCount != Inspection.Consumption.iBlockerCount ||
		Recounted.RendererCounts != Inspection.Consumption.RendererCounts ||
		Inspection.Consumption.iUnknownClassCount != 0u ||
		Inspection.Consumption.iUnconsumedRequiredPropertyCount != 0u ||
		Inspection.Consumption.iRawPayloadReadCount != 0u || Inspection.Consumption.iExecutableOpcodeCount != 0u)
	{
		return false;
	}

	STABLE_HASH Hash;

	Hash_Inspection(Inspection, Hash);

	return Hash.Finish() == Inspection.strInspectionHash;
}

// 원본 receipt의 클래스 키를 지원하는 별칭·평가기와 대조해 분류한다. 대응하는 구현이 없으면 이유 코드도 함께 돌려준다.
Client::EFFECT_CASCADE_CLASS_REPORT CEffectCascadeCompiler::Classify_ReceiptClass(const string_view ReceiptClassKey)
{
	EFFECT_CASCADE_CLASS_REPORT Result;
	Result.strReceiptClassKey = ReceiptClassKey;

	if (const CLASS_SCHEMA* pSchema = Find_ClassSchema(ReceiptClassKey))
	{
		Result.eClassification = EFFECT_CASCADE_CLASS_CLASSIFICATION::SUPPORTED_RECEIPT_OPCODE_SCHEMA;
		Result.strOpcodeSchemaId = pSchema->strOpcodeSchemaId;
		Result.strReasonCode = "EXPLICIT_OPCODE_SCHEMA";
		return Result;
	}

	static constexpr array<string_view, 5u> KnownLegacyGaps = {
		"particlemodulecollision",
		"particlemodulesizemultiplyvelocity",
		"particlemodulesubuvmovie",
		"distributionfloatsoundparameter",
		"distributionvectorconstant"};

	if (std::find(KnownLegacyGaps.begin(), KnownLegacyGaps.end(), ReceiptClassKey) != KnownLegacyGaps.end())
	{
		Result.eClassification = EFFECT_CASCADE_CLASS_CLASSIFICATION::KNOWN_LEGACY_MIGRATION_GAP;
		Result.strReasonCode = "LEGACY_CORPUS_OPCODE_SCHEMA_PENDING";
		return Result;
	}

	Result.eClassification = EFFECT_CASCADE_CLASS_CLASSIFICATION::UNKNOWN_REJECTED;
	Result.strReasonCode = "NO_EXPLICIT_ALIAS_OR_EVALUATOR";

	return Result;
}

// 이펙트 소스 검사 컴파일 시도·성공·실패 카운터를 읽어 현재 진단 값으로 반환한다.
Client::EFFECT_CASCADE_INSPECTION_COMPILER_PROBE CEffectCascadeCompiler::Get_Probe()
{
	EFFECT_CASCADE_INSPECTION_COMPILER_PROBE Result;
	Result.iCompileAttemptCount = g_iCompileAttemptCount.load(std::memory_order_relaxed);
	Result.iCompileSuccessCount = g_iCompileSuccessCount.load(std::memory_order_relaxed);
	Result.iCompileFailureCount = g_iCompileFailureCount.load(std::memory_order_relaxed);

	return Result;
}
NS_END
