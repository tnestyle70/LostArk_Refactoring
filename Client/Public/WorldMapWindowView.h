#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "ClientReplication.h"
#include "UIWindowDrag.h"

NS_BEGIN(Client)

class CUILayoutRuntime;

/* Retail world map window (worldmap2.gfx worldMapWnd2, DefaultUIWindow_V2 at stage (230,103),
1440x768 content) reduced to its zone stage, rebuilt as CUI_Sprite slots
(Data/UI/WorldMap/WorldMap_Layout.json, written by Tools/LpkPipeline/build_worldmap_ui.py) under
LEVEL::STATIC, the same construction as CVehicleWindowView.

Retail draws the zone map into a host render target; here the map is one sprite whose UV window
scrolls, zooms and turns (camera forward = up) the area image CMinimapView already uses
(Data/UI/Minimap/MinimapAreas.json: image + retail world bounds in cm). Markers: the local player's
pin (minimaplibrary icon_worldmap_pc), party members and live BOSS entities from
CClientReplication::MINIMAP_MARKER_SNAPSHOT; area-name labels from WorldMapLabels.json
(EFTable_MapString, portal labels blue with the portal symbol); square holes from
WorldMapSquareHoles.json (retail symbol 73); NPC function symbols from WorldMapNpcSymbols.json keyed
by the replicated placement id (EFTable_Npc.MapSymbolIndex). Chrome per the in-game captures:
title band, zone name centred on top (titleTF), continent name top-left (continentNameTF), search
box (display only), the square-hole / legend toggles and their tree panel (WorldMapPanels.json:
ZoneBase rows in SortOrder with the current zone expanded to its square holes, MapLegend
categories), the voyage / memo bottom buttons and the square-hole confirm dialog (dialog.gfx
DialogWindow strings). The Set Sail button and a confirmed square hole are only handed out as
requests; the level controller owns the Server round trip and this view never moves a player.

Controls: M toggles (CPlayerWindowSet), Esc / close X closes (Esc closes the dialog first), left-drag
pans, wheel zooms about the view center, bottom-left buttons = retail theWholeWorld_btn (fit the
whole area), myLocation_btn (center on the player), playerMark_btn (toggle markers). The
continent / world stages, memo, live search and voyage of the retail window are not placed. */
class CWorldMapWindowView final
{
public:
	/* Cancel transient gestures without closing or moving the window. */
public:
	CWorldMapWindowView(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
	~CWorldMapWindowView();

	// 호출 위치 · PlayerWindowInput.cpp의 CPlayerWindowSet::Sync_CinematicUI
	// m_bPanning를 false로 되돌린다.
	void Cancel_Interaction();

public:
	// 대표 호출 위치 · WorldMapWindowView.cpp의 CWorldMapWindowView::Get_ScreenRect
	// 현재 m_bOpen 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Open() const
	{
		return m_bOpen;
	}
	/* Screen-pixel rect of the panel while open: CUITextOcclusion clips the labels of the windows drawn
	underneath out of it, so no text ever shows through a window on top. */
	// 호출 위치 · PlayerWindowPresentation.cpp의 CPlayerWindowSet::Register_UITextOccluders
	bool_t Get_ScreenRect(f32_t& fX, f32_t& fY, f32_t& fWidth, f32_t& fHeight) const;
	/* Opening recenters on the local player at the default zoom. */
	// 호출 위치 · PlayerWindowInput.cpp의 CPlayerWindowSet::Update_RuntimeWindowShortcuts
	void Toggle();
	// 대표 호출 위치 · WorldMapWindowView.cpp의 CWorldMapWindowView::Update
	// m_iDialogHoleId를 0u로 되돌린다.
	void Close();
	/* One Esc press routed here by CPlayerWindowSet: closes the hole dialog first, then the window. */
	// 호출 위치 · PlayerWindowInput.cpp의 CPlayerWindowSet::Close_TopEscapeWindow
	void Handle_EscapeEdge();

	/* Per frame. pSnapshot == nullptr (no minimap-capable level / no local character yet) or an
	unknown eLevel hides the window. Colosseum browses the existing Bern destinations without
	drawing its local-world markers or enabling Bern-only ship travel. Hover / click / drag /
	wheel / Esc. No-op (hides) while closed. */
	// 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::Update_Minimap
	// pSnapshot의 Bosses·Npcs·Players 값을 입력으로 사용한다.
	void Update(f32_t fTimeDelta, LEVEL eLevel, const CClientReplication::MINIMAP_MARKER_SNAPSHOT* pSnapshot);
	/* LOA-font text pass -- after CImGuiLayer::EndFrame() like the other runtime windows. */
	// 호출 위치 · PlayerWindowPresentation.cpp의 CPlayerWindowSet::Render_TitleAndMapText
	void Render_Text();
	/* Forces every owned sprite invisible without touching m_bOpen. */
	// 대표 호출 위치 · WorldMapWindowView.cpp의 CWorldMapWindowView::Toggle
	void Hide();
	/* One confirmed square hole since the last call (1-based id of WorldMapSquareHoles.json);
	the window closes itself on the confirm. */
	// 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::Update_Minimap
	bool_t Take_SquareHoleRequest(uint16_t& outHoleId);
	/* One Set Sail click since the last call. The map closes before the controller starts the
	Server-owned song, blackout, and ship-trigger landing flow. */
	// 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::Update_Minimap
	bool_t Take_ShipTravelRequest();

private:
	// WorldMapWindowView.cpp의 CWorldMapWindowView::Load_Areas에서 bDefault·eLevel 필드에 값을 기록한다.
	// WorldMapWindowView.cpp의 CWorldMapWindowView::Update에서 fWorldMaxX·fWorldMaxY 값을 읽는다.
	struct AREA
	{
		LEVEL eLevel = LEVEL::END;
		wstring_t strAreaName;
		string strImage;
		f32_t fWorldMinX = 0.f, fWorldMinY = 0.f; /* retail cm */
		f32_t fWorldMaxX = 0.f, fWorldMaxY = 0.f;
		/* Optional selection box (retail cm): which positions pick this area. Defaults to the map box.
		A harbour that shares a wide image with unrelated ground selects by a narrower box. */
		f32_t fSelectMinX = 0.f, fSelectMinY = 0.f;
		f32_t fSelectMaxX = 0.f, fSelectMaxY = 0.f;
		bool_t bDefault = false; /* Data "default": fallback when no box holds the position. */
		/* Optional extra boxes (retail cm) that also pick this area, for ground that is not one rectangle
		(the open sea around a harbour town). Data "extraSelectBoxesCm": [[minX, minY, maxX, maxY], ...]. */
		// WorldMapWindowView.cpp의 CWorldMapWindowView::Load_Areas에서 fMaxX·fMaxY 필드에 값을 기록한다.
		struct SELECT_BOX
		{
			f32_t fMinX = 0.f, fMinY = 0.f, fMaxX = 0.f, fMaxY = 0.f;
		};
		vector<SELECT_BOX> ExtraSelect;
	};
	// WorldMapWindowView.cpp의 CWorldMapWindowView::Load_Labels에서 bPortal·strName 필드에 값을 기록한다.
	struct LABEL
	{
		wstring_t strName;
		f32_t fWorldX = 0.f; /* retail cm */
		f32_t fWorldY = 0.f;
		float4_t vColor{1.f, 1.f, 1.f, 1.f}; /* MapString <FONT COLOR>, else white */
		bool_t bPortal = false;              /* coloured names are zone transfers */
	};
	// WorldMapWindowView.cpp의 CWorldMapWindowView::Load_Labels에서 eLevel 필드에 값을 기록한다.
	struct LABEL_SET
	{
		LEVEL eLevel = LEVEL::END;
		vector<LABEL> Labels;
	};
	// WorldMapWindowView.cpp의 CWorldMapWindowView::Load_SquareHoles에서 iFare·iId 필드에 값을 기록한다.
	// WorldMapWindowView.cpp의 CWorldMapWindowView::Build_PanelRows에서 iId·strName 값을 읽는다.
	struct SQUARE_HOLE
	{
		uint16_t iId = 0;
		wstring_t strName;
		f32_t fWorldX = 0.f; /* retail cm */
		f32_t fWorldY = 0.f;
		int32_t iFare = 0; /* shilling, display only */
	};
	// WorldMapWindowView.cpp의 CWorldMapWindowView::Load_SquareHoles에서 eLevel 필드에 값을 기록한다.
	// WorldMapWindowView.cpp의 CWorldMapWindowView::Update에서 Holes 값을 읽는다.
	struct HOLE_SET
	{
		LEVEL eLevel = LEVEL::END;
		vector<SQUARE_HOLE> Holes;
	};
	// WorldMapWindowView.cpp의 CWorldMapWindowView::Load_Panels에서 strIcon·strKey 필드에 값을 기록한다.
	// WorldMapWindowView.cpp의 CWorldMapWindowView::Build_PanelRows에서 bChecked·strIcon 값을 읽는다.
	struct LEGEND_ROW
	{
		string strKey;
		wstring_t strName;
		string strIcon;
		bool_t bChecked = true;
	};
	// WorldMapWindowView.cpp의 CWorldMapWindowView::Load_Panels에서 bPort·iZoneId 필드에 값을 기록한다.
	// WorldMapWindowView.cpp의 CWorldMapWindowView::Build_PanelRows에서 bPort·iZoneId 값을 읽는다.
	struct ZONE_ROW
	{
		int32_t iZoneId = 0;
		wstring_t strName;
		bool_t bPort = false;
	};
	// WorldMapWindowView.cpp의 CWorldMapWindowView::Load_Panels에서 eLevel·iCurrentZoneId 필드에 값을 기록한다.
	// WorldMapWindowView.cpp의 CWorldMapWindowView::Build_PanelRows에서 iCurrentZoneId 값을 읽는다.
	struct ZONE_SET
	{
		LEVEL eLevel = LEVEL::END;
		int32_t iCurrentZoneId = 0;
		wstring_t strContinentName;
		vector<ZONE_ROW> Rows;
	};
	/* One visible tree row this frame (the zone list expands the current zone to its holes). */
	// WorldMapWindowView.cpp의 CWorldMapWindowView::Build_PanelRows에서 bAnchor·bArrow 필드에 값을 기록한다.
	// WorldMapWindowView.cpp의 CWorldMapWindowView::Update에서 iHoleId 값을 읽는다.
	struct PANEL_ROW
	{
		wstring_t strName;
		float4_t vColor{1.f, 1.f, 1.f, 1.f};
		f32_t fTextX = 11.f; /* canvas px from the row's left edge */
		bool_t bArrow = false;
		bool_t bArrowUp = false;
		bool_t bAnchor = false;
		bool_t bHighlight = false;
		bool_t bCheck = false; /* legend check box */
		bool_t bChecked = false;
		string strIcon;            /* legend category icon */
		int32_t iLegendIndex = -1; /* click: toggle this legend row */
		uint16_t iHoleId = 0;      /* click: open the confirm dialog for this hole */
	};
	// WorldMapWindowView.cpp의 CWorldMapWindowView::Update에서 bDialog·strText2 필드에 값을 기록한다.
	// WorldMapWindowView.cpp의 CWorldMapWindowView::Render_Text에서 fRefPx·fRefX 값을 읽는다.
	struct TEXT_ITEM
	{
		wstring_t strFont;
		wstring_t strText;
		f32_t fRefX = 0.f; /* layout reference px: center, left edge (iAlign < 0) or right edge (> 0) */
		f32_t fRefY = 0.f; /* text center */
		f32_t fRefPx = 12.f;
		float4_t vColor{1.f, 1.f, 1.f, 1.f};
		int32_t iAlign = 0;
		/* Optional second segment drawn right after strText in its own colour (dialog body). */
		wstring_t strText2;
		float4_t vColor2{1.f, 1.f, 1.f, 1.f};
		/* The confirm dialog's own text. Everything else is the map underneath it, which the text
		pass would otherwise draw straight over the plate -- sprites and LOA-font text are two
		passes, so draw order inside this list cannot put the map behind the dialog. */
		bool_t bDialog = false;
	};
	enum class PANEL
	{
		NONE,
		SQUARE_HOLE,
		LEGEND
	};

	// 호출 위치 · WorldMapWindowView.cpp의 CWorldMapWindowView::CWorldMapWindowView
	void Load_Areas();
	// 호출 위치 · WorldMapWindowView.cpp의 CWorldMapWindowView::CWorldMapWindowView
	void Load_Labels();
	// 호출 위치 · WorldMapWindowView.cpp의 CWorldMapWindowView::CWorldMapWindowView
	void Load_SquareHoles();
	// 호출 위치 · WorldMapWindowView.cpp의 CWorldMapWindowView::CWorldMapWindowView
	void Load_NpcSymbols();
	// 호출 위치 · WorldMapWindowView.cpp의 CWorldMapWindowView::CWorldMapWindowView
	void Load_Panels();
	// 호출 위치 · WorldMapWindowView.cpp의 CWorldMapWindowView::Update (fClientX에 pSnapshot->fLocalX 전달)
	const AREA* Find_Area(LEVEL eLevel, f32_t fClientX, f32_t fClientZ) const;
	// 호출 위치 · WorldMapWindowView.cpp의 CWorldMapWindowView::Update
	const LABEL_SET* Find_Labels(LEVEL eLevel) const;
	// 대표 호출 위치 · WorldMapWindowView.cpp의 CWorldMapWindowView::Update (반환값을 pHoles에 저장)
	const HOLE_SET* Find_Holes(LEVEL eLevel) const;
	// 대표 호출 위치 · WorldMapWindowView.cpp의 CWorldMapWindowView::Update
	const ZONE_SET* Find_Zones(LEVEL eLevel) const;
	// 호출 위치 · WorldMapWindowView.cpp의 CWorldMapWindowView::Update
	const SQUARE_HOLE* Find_Hole(LEVEL eLevel, uint16_t iHoleId) const;
	// 호출 위치 · WorldMapWindowView.cpp의 CWorldMapWindowView::Update (반환값을 bShowHoles에 저장)
	bool_t Is_LegendChecked(const char* pKey) const;
	// 호출 위치 · WorldMapWindowView.cpp의 CWorldMapWindowView::Update
	// 출력 outRows의 기존 원소를 비우고 이번 호출에서 수집한 항목을 담는다.
	void Build_PanelRows(LEVEL eLevel, vector<PANEL_ROW>& outRows) const;
	// 호출 위치 · WorldMapWindowView.cpp의 CWorldMapWindowView::Update (fClientX에 pSnapshot->fLocalX 전달)
	void Center_On(f32_t fClientX, f32_t fClientZ);
	// 호출 위치 · WorldMapWindowView.cpp의 CWorldMapWindowView::Update
	void Clamp_Center();
	// 호출 위치 · WorldMapWindowView.cpp의 CWorldMapWindowView::Update
	void Register_TopWindow() const;

private:
	ComPtr<ID3D11Device> m_pDevice;
	ComPtr<ID3D11DeviceContext> m_pContext;
	unique_ptr<CUILayoutRuntime> m_pView;
	vector<string> m_SlotIds;
	/* m_SlotIds minus the marker / symbol slots. CUIWindowDrag keeps the union of the slots it
	is given inside the screen every frame; those are parked off screen while hidden and are
	re-placed from the map rect each frame anyway, so they must not take part in that clamp. */
	vector<string> m_DragSlotIds;
	CUIWindowDrag m_Drag;
	vector<AREA> m_Areas;
	vector<LABEL_SET> m_LabelSets;
	vector<HOLE_SET> m_HoleSets;
	map<string, string> m_NpcSymbols; /* placement id -> UI/... icon */
	vector<LEGEND_ROW> m_LegendRows;
	vector<ZONE_SET> m_ZoneSets;
	wstring_t m_strWindowTitle;
	wstring_t m_strSearchHint;
	wstring_t m_strDialogTitle;
	wstring_t m_strConfirmFormat;
	wstring_t m_strConfirmOk;
	wstring_t m_strConfirmCancel;
	/* Bottom bar captions (sys.voyage.ui_worldmap_liner_btn,
	sys.squarehole.direct_departure_btn_worldmap, sys.map.memo_btn). */
	wstring_t m_strLinerButton;
	wstring_t m_strOceanButton;
	wstring_t m_strMemoButton;
	vector<TEXT_ITEM> m_Texts;

	const AREA* m_pActiveArea = nullptr;
	bool_t m_bOpen = false;
	bool_t m_bShowMarkers = true;
	bool_t m_bRecenterOnUpdate = false;
	int32_t m_iZoomLevel = 0;
	PANEL m_ePanel = PANEL::NONE;
	uint16_t m_iDialogHoleId = 0; /* confirm dialog open for this hole (0 = closed) */
	/* Reference-resolution rect of the open dialog; Render_Text drops map text inside it. */
	f32_t m_fDialogX = 0.f, m_fDialogY = 0.f, m_fDialogW = 0.f, m_fDialogH = 0.f;
	uint16_t m_iPendingHoleId = 0;
	bool_t m_bPendingShipTravel = false;
	/* Map point (uv of the area image) shown at the view center. */
	f32_t m_fCenterU = 0.5f;
	f32_t m_fCenterV = 0.5f;
	/* Visible uv extents of the last frame (Clamp_Center / marker placement). */
	f32_t m_fScaleU = 1.f;
	f32_t m_fScaleV = 1.f;
	bool_t m_bPanning = false;
	f32_t m_fLastMouseX = 0.f;
	f32_t m_fLastMouseY = 0.f;

};

NS_END
