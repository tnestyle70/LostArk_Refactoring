#pragma once
#include "MapTool.h"
#include "DirectXTK/PrimitiveBatch.h"
#include "DirectXTK/VertexTypes.h"
#include "DirectXTK/Effects.h"

// CMapTool이 내비게이션 도형을 그릴 때 사용하는 PrimitiveBatch, BasicEffect와 입력 레이아웃을 함께 보유한다.
struct Client::CMapTool::NAVIGATION_RENDER_RESOURCES final
{
	shared_ptr<PrimitiveBatch<VertexPositionColor>> pBatch;
	shared_ptr<BasicEffect> pEffect;
	ComPtr<ID3D11InputLayout> pInputLayout;
};
