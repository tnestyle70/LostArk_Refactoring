#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"

NS_BEGIN(Client)

/* Loads Data/Sound/CharacterSoundCatalog.json once and answers "given this
   class and this SOUND cue's event name, which wav files (Resources-relative
   asset IDs) can play for it". Multiple entries are equally-weighted
   variations (the same hit/vox line recorded several times) -- the caller
   picks one, this catalog does not. A missing class or event name is not an
   error: the caller silently skips that cue (Client-only presentation, no
   gameplay authority depends on sound actually playing). */
class CSoundCueCatalog final
{
public:
	using EVENT_VARIANTS = unordered_map<string, vector<string>>;

	// 호출 위치 · MainApp.cpp의 CMainApp::Ready_Catalogs (반환값을 soundCatalogLoaded에 저장)
	static bool_t Load(string& strOutStatus);
	/* Reads one class from the current physical catalog without mutating the
	   process-global startup cache. Exact boss presentation loaders use this
	   while holding their generation admission, then pin the returned asset
	   IDs into the admitted cue rows. */
	// 대표 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Load_Class (strClassName에 entry.asset 전달)
	static bool_t Load_ClassSnapshot(const string& strClassName, EVENT_VARIANTS& InOutEvents, string& strOutStatus);

	/* Empty return means "no match" -- not a failure. strClassName is the
	   same Data/Animation/Authored/<Class> folder name Character already
	   uses for CHARACTER_SPEC::pAssetName (e.g. "LanceMaster"). */
	static const vector<string>& Find_Variants(const string& strClassName, const string& strEventName);
	/* The subset of Find_Variants recorded for one character-creation voice
	   type (1..8) in Data/Sound/CharacterVoiceTypes.json. iVoiceType 0 means
	   the class's selectedVoiceType from that document. Empty when the event
	   is not a voice line, the type is not recorded or the document is
	   absent: callers then use Find_Variants unchanged. */
	static const vector<string>& Find_VoiceVariants(
		const string& strClassName, const string& strEventName, uint8_t iVoiceType = 0u);
	/* Voice types (1..8) the document records for the class, ascending. */
	// 대표 호출 위치 · CustomizingView.cpp의 CCustomizingView::Render_Text
	static vector<uint8_t> Collect_VoiceTypes(const string& strClassName);
	/* Sorted voice-line event names the document records for the class. */
	// 호출 위치 · CustomizingView.cpp의 CCustomizingView::Play_VoicePreview (반환값을 Events에 저장)
	static vector<string> Collect_VoiceEventNames(const string& strClassName);
	/* Sorted copy for authoring UI. Runtime lookup remains Find_Variants;
	   callers never retain references into the mutable load cache. */
	// 대표 호출 위치 · Animation_Tool_ValtanInspector.cpp의 CAnimation_Tool::Render_ValtanPresentationLanes (반환값을 ValtanSoundEventNames에 저장)
	static vector<string> Collect_EventNames(const string& strClassName);

private:
	static unordered_map<string, EVENT_VARIANTS> s_ClassEvents;
	/* class -> voice type -> event -> assets, plus each class's default type. */
	static unordered_map<string, unordered_map<uint8_t, EVENT_VARIANTS>> s_ClassVoiceEvents;
	static unordered_map<string, uint8_t> s_ClassDefaultVoiceType;
	static bool_t s_bLoaded;
};

NS_END
