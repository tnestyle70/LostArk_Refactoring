#pragma once

#include "Client_StdDefines.h"
#include "DataJsonFwd.h"

NS_BEGIN(Client)

NS_END

NS_BEGIN(Client::SequencerMovieTransform)

// 화면의 m/degree/배율 입력을 기존 Movie 모델 key의 quaternion·offset 필드에 적용한다.
// 변경 대상으로 지정한 필드만 검증 후 교체하며 실패하면 원본 행과 출력 후보를 보존한다.
// ClassSelectionWorkbenchSession.cpp의 CClassSelectionWorkbenchSession::Render_ModelTransform에서 entirePhase·positionChanged 필드에 값을 기록한다.
// ClassSelectionWorkbenchSession.cpp의 CClassSelectionWorkbenchSession::Render_ModelTransform에서 position·rotationDegrees 값을 읽는다.
struct MOVIE_MODEL_TRANSFORM_EDIT
{
	array<double, 3> position{}, rotationDegrees{}, scale{1., 1., 1.};
	bool positionChanged = false, rotationChanged = false, scaleChanged = false;
	bool entirePhase = true;
};

// 읽으려는 key의 축 수·유한값 및 quaternion 회전의 단위 길이와 부호를 확인한다.
NS_BEGIN(Validation)
bool Read_KeyNumbers(const DATA_JSON_VALUE& key, const char* name, span<double> out);
bool Is_NormalizedQuaternion(const array<double, 4>& value);
NS_END

// 호출 위치 · ClassSelectionWorkbenchSession.cpp의 CClassSelectionWorkbenchSession::Render_ModelTransform
bool ReadMovieModelTransform(const DATA_JSON_VALUE& key, MOVIE_MODEL_TRANSFORM_EDIT& edit, array<double, 4>& rotation);
// 호출 위치 · ClassSelectionWorkbenchSession.cpp의 CClassSelectionWorkbenchSession::Render_ModelTransform
array<double, 3> MovieModelRotationDegrees(const array<double, 4>& quaternion);
// 호출 위치 · ClassSelectionWorkbenchSession.cpp의 CClassSelectionWorkbenchSession::Render_ModelTransform (degrees에 edit.rotationDegrees 전달)
array<double, 4> MovieModelRotationQuaternion(const array<double, 3>& degrees);
// 호출 위치 · ClassSelectionWorkbenchSession.cpp의 CClassSelectionWorkbenchSession::Render_ModelTransformTools
bool EditMovieModelPosition(
	const DATA_JSON_VALUE& row,
	size_t keyIndex,
	const array<double, 3>& position,
	bool translatePhase,
	DATA_JSON_VALUE& out,
	string& status);
// 호출 위치 · ClassSelectionWorkbenchSession.cpp의 CClassSelectionWorkbenchSession::Render_ModelTransform
bool EditMovieModelTransform(
	const DATA_JSON_VALUE& row,
	size_t keyIndex,
	const MOVIE_MODEL_TRANSFORM_EDIT& edit,
	DATA_JSON_VALUE& out,
	string& status);
NS_END
