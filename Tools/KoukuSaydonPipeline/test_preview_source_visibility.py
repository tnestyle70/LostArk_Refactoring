"""Compile shared actor visibility; check the boss preview lifecycle and cleanup wiring."""
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'Tools/Build'))
from cpp_source_domains import cpp_function_body, cpp_function_definition


class PreviewSourceVisibility(unittest.TestCase):
    # unittest가 이 테스트 메서드를 실행한다. result.returncode의 기댓값은 0이다.
    def test_native_actor_visibility_and_two_body_render_submissions(self):
        text=(ROOT/'Client/Public/ActorObject.h').read_text(encoding='utf8')
        names=('Set_PresentationVisible','Acquire_CompositionPreviewSuppression',
               'Release_CompositionPreviewSuppression','Is_PresentationVisible')
        methods=[]
        for name in names:
            matches=re.findall(r'^\s*(?:void|bool) '+name+r'\([^\n]*$',text,re.M)
            self.assertEqual(len(matches),1,name)
            methods.append(matches[0].strip())
        # Execute production initialization, late update and queued draws. The renderer
        # records only the submitted part and looks up Com_Transform later, like Render_Blend.
        body = (ROOT / 'Client/Private/Body_KoukuSaydon.cpp').read_text(encoding='utf-8-sig')
        fixture = '#include <map>\n#include <memory>\n#include <set>\n#include <tuple>\nstruct Visibility { bool m_bPresentationVisible=true; unsigned m_iCompositionPreviewSuppressions=0;\n'+'\n'.join(methods)+'\n};\n'
        fixture += '''
        using f32_t = float;
        using HRESULT = int;
        constexpr HRESULT S_OK = 0, E_INVALIDARG = -1, E_FAIL = -2;
        bool FAILED(HRESULT result) { return result < 0; }
        void OutputDebugStringA(const char*) {}
        enum class RENDERGROUP { NONBLEND, BLEND, DEFERRED_OVERLAY };
        enum class STATE { POSITION };
        using std::static_pointer_cast;
        struct Transform {
            float position = 0;
            float Get_State(STATE) const { return position; }
            const float* Get_WorldMatrixPtr() const { return &position; }
        };
        constexpr int g_strTransformComTag = 1;
        struct CGameObject : std::enable_shared_from_this<CGameObject> {
            std::shared_ptr<Transform> m_pTransformCom = std::make_shared<Transform>();
            std::map<int, std::shared_ptr<Transform>> m_Components{{g_strTransformComTag, m_pTransformCom}};
            std::shared_ptr<Transform> Get_Transform() const { return m_pTransformCom; }
            std::shared_ptr<Transform> Get_Component(int tag) const { return m_Components.at(tag); }
        };
        struct CPartObject : CGameObject {
            HRESULT Initialize(void*) { return S_OK; }
        };
        using Entries = std::multiset<std::tuple<std::shared_ptr<CGameObject>, float, RENDERGROUP>>;
        struct CGameInstance {
            std::multiset<std::pair<std::shared_ptr<CGameObject>, RENDERGROUP>> queued;
            static CGameInstance& Get() { static CGameInstance game; return game; }
            void Add_RenderObject(RENDERGROUP group, std::shared_ptr<CGameObject> part) {
                queued.emplace(part, group);
            }
            Entries Read_QueuedPositions() const {
                Entries entries;
                for (const auto& item : queued) {
                    const auto transform = item.first->Get_Component(g_strTransformComTag);
                    entries.emplace(item.first, transform->Get_State(STATE::POSITION), item.second);
                }
                return entries;
            }
        };
        struct CActorObject : Visibility, CGameObject {
            unsigned overlays = 0;
            HRESULT Render_DeferredOverlay() { ++overlays; return S_OK; }
        };
        struct CKoukuSaydon : CActorObject {};
        struct SampleHistory { bool sample = false; bool Has_Samples() const { return sample; } };
        struct CKoukuSaydonPresentationPartsService {
            template<class... T> static HRESULT Prepare_SaydonHat(T&&...) { return S_OK; }
        };
        struct CBody_KoukuSaydon : CPartObject {
            struct HitState { bool isCombatHovered = false; } hit;
            struct BODY_DESC {
                const float* pParentMatrix = nullptr;
                std::weak_ptr<CKoukuSaydon> Owner;
                bool Model = true, Shader = true, Weapon = false, NativeBinaryBasePass = true;
                HitState* HitFlash = nullptr;
            };
            bool m_pModelCom = false, m_pWeaponModelCom = false, m_pShaderCom = false, m_pSaydonHatModel = false;
            void* m_pDevice = nullptr;
            void* m_pContext = nullptr;
            std::weak_ptr<CKoukuSaydon> m_Owner;
            bool m_bNativeBinaryBasePass = true;
            HitState* m_pHitFlash = nullptr;
            SampleHistory m_BodyAfterimage, m_HatAfterimage, m_WeaponAfterimage;
            void Update_Afterimages(const CKoukuSaydon&, float) {}
            void Reset_AfterimageHistory() { m_BodyAfterimage = {}; m_HatAfterimage = {}; m_WeaponAfterimage = {}; }
            unsigned blends = 0;
            HRESULT Render() { return 1; }
            void Render_Afterimages(const CKoukuSaydon&) { ++blends; }
            HRESULT Initialize(void*);
            void Update_Late(f32_t);
            HRESULT Render_Group(RENDERGROUP);
            HRESULT Render_DeferredOverlay();
        };
        '''
        for signature in ('HRESULT CBody_KoukuSaydon::Initialize(', 'void CBody_KoukuSaydon::Update_Late(',
                          'HRESULT CBody_KoukuSaydon::Render_Group(',
                          'HRESULT CBody_KoukuSaydon::Render_DeferredOverlay('):
            fixture += cpp_function_definition(body, signature) + '\n'
        fixture+='''int main() {
          Visibility v;
          if (!v.Is_PresentationVisible()) return 1;
          v.Acquire_CompositionPreviewSuppression();
          if (v.Is_PresentationVisible()) return 2;
          v.Acquire_CompositionPreviewSuppression();
          v.Release_CompositionPreviewSuppression();
          if (v.Is_PresentationVisible()) return 3;
          v.Set_PresentationVisible(false);
          v.Release_CompositionPreviewSuppression();
          if (v.Is_PresentationVisible()) return 4;
          v.Set_PresentationVisible(true);
          if (!v.Is_PresentationVisible()) return 5;
          v.Release_CompositionPreviewSuppression();
          if (!v.Is_PresentationVisible()) return 6;
          for (unsigned i=0;i<10000;++i) {
            v.Acquire_CompositionPreviewSuppression();
            v.Release_CompositionPreviewSuppression();
          }
          if (!v.Is_PresentationVisible()) return 7;
          auto owner = std::make_shared<CKoukuSaydon>(), other = std::make_shared<CKoukuSaydon>();
          auto kouku = std::make_shared<CBody_KoukuSaydon>(), big = std::make_shared<CBody_KoukuSaydon>();
          auto initialize = [](auto& part, auto& actor) {
            CBody_KoukuSaydon::BODY_DESC desc;
            desc.Owner = actor;
            desc.HitFlash = &part->hit;
            desc.pParentMatrix = actor->Get_Transform()->Get_WorldMatrixPtr();
            return part->Initialize(&desc) == S_OK && part->Get_Transform() == actor->Get_Transform();
          };
          if (!initialize(kouku, owner) || !initialize(big, other)) return 17;
          owner->Get_Transform()->position = 12;
          other->Get_Transform()->position = -8;
          auto frame = [&] {
            auto& renderer = CGameInstance::Get();
            renderer.queued.clear();
            kouku->Update_Late(0.016f);
            big->Update_Late(0.016f);
            return renderer.Read_QueuedPositions();
          };
          const auto opaque = RENDERGROUP::NONBLEND, blend = RENDERGROUP::BLEND, overlay = RENDERGROUP::DEFERRED_OVERLAY;
          if (frame() != Entries{{kouku, 12, opaque}, {big, -8, opaque}}) return 8;
          kouku->hit.isCombatHovered = true;
          if (frame() != Entries{{kouku, 12, opaque}, {kouku, 12, overlay}, {big, -8, opaque}}) return 9;
          for (auto* history : {&kouku->m_BodyAfterimage, &kouku->m_HatAfterimage, &kouku->m_WeaponAfterimage}) {
            history->sample = true;
            if (frame() != Entries{{kouku, 12, opaque}, {kouku, 12, blend}, {kouku, 12, overlay}, {big, -8, opaque}}) return 10;
            history->sample = false;
          }
          kouku->m_BodyAfterimage.sample = true;
          big->m_HatAfterimage.sample = true;
          if (frame() != Entries{{kouku, 12, opaque}, {kouku, 12, blend}, {kouku, 12, overlay},
                                 {big, -8, opaque}, {big, -8, blend}}) return 11;
          // Preview moves only Kouku after Update_Late, before the existing queue is sorted.
          owner->Get_Transform()->position = 30;
          if (CGameInstance::Get().Read_QueuedPositions() != Entries{
              {kouku, 30, opaque}, {kouku, 30, blend}, {kouku, 30, overlay}, {big, -8, opaque}, {big, -8, blend}}) return 18;
          auto draw = [&] {
            return kouku->Render_Group(blend) == S_OK && kouku->Render_DeferredOverlay() == S_OK;
          };
          owner->Acquire_CompositionPreviewSuppression();
          if (!draw() || kouku->blends || owner->overlays) return 12;
          if (frame() != Entries{{big, -8, opaque}, {big, -8, blend}} || kouku->m_BodyAfterimage.sample) return 13;
          owner->Release_CompositionPreviewSuppression();
          kouku->m_BodyAfterimage.sample = true;
          if (frame().size() != 5 || !draw() || kouku->blends != 1 || owner->overlays != 1) return 14;
          owner.reset();
          if (!draw() || kouku->blends != 1) return 15;
          big->m_bNativeBinaryBasePass = false;
          big->hit.isCombatHovered = true;
          if (frame() != Entries{{big, -8, opaque}}) return 16;
          return 0;
        }'''
        vs=Path(os.environ.get('VSINSTALLDIR','C:/Program Files/Microsoft Visual Studio/2022/Community'))
        with tempfile.TemporaryDirectory(prefix='showtime-visibility-') as temp:
            source=Path(temp)/'visibility.cpp'
            source.write_text(fixture,encoding='utf-8-sig')
            setup=vs/'Common7/Tools/VsDevCmd.bat'
            command=f'call "{setup}" -arch=x64 -host_arch=x64 >nul && cl /nologo /EHsc visibility.cpp /Fe:visibility.exe && visibility.exe'
            result=subprocess.run(command,shell=True,cwd=temp,capture_output=True,
                                  env=dict(os.environ, VSINSTALLDIR=str(vs) + os.sep))
            self.assertEqual(result.returncode,0,result.stdout.decode(errors='replace')+result.stderr.decode(errors='replace'))

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 begin.index 호출 경로를 검사한다.
    def test_production_lifecycle_wiring(self):
        text=(ROOT/'Client/Private/KoukuSaydonPresentationPlayer.cpp').read_text(encoding='utf8')
        release = cpp_function_body(text, 'CKoukuSaydonPresentationPlayer::Release_BundlePreviewMembers(')
        self.assertIn('source->Release_CompositionPreviewSuppression();',release)
        begin = cpp_function_body(text, 'CKoukuSaydonPresentationPlayer::Begin_BundlePreview(')
        self.assertLess(begin.index('Stop_Preview();'),begin.index('Sync_PreviewSourceVisibility();'))
        self.assertLess(begin.index('m_bPreviewPlaying ='),begin.index('Sync_PreviewSourceVisibility();'))
        self.assertLess(begin.index('Sync_PreviewSourceVisibility();'),begin.index('if (!externalWorldPreview) Sample_BundlePreview();'))
        overload = re.search(r'CKoukuSaydonPresentationPlayer::Sync_PreviewSourceVisibility\(\s*'
                             r'const std::vector<KOUKU_BOSS_PRESENTATION_VIEW>', text)
        self.assertIsNotNone(overload)
        sync = cpp_function_body(text, overload.group())
        for guard in ('!member.finiteActorLifetime','!boss.iOwnerBossNetEntityId','boss.strArchetypeId == member.sourceArchetypeId','previous == replacement'):
            self.assertIn(guard,sync)

    # unittest가 이 테스트 메서드를 실행한다.
    def test_server_spawn_and_composition_preview_use_boss_prototype(self):
        for filename, signature in (
                ('ClientReplication.cpp', 'CClientReplication::Apply_WorldEntitySpawn('),
                ('Level_KoukuSaydonArena.cpp', 'CLevel_KoukuSaydonArena::Create_CompositionPreviewActor(')):
            with self.subTest(entry=signature):
                source = (ROOT / 'Client/Private' / filename).read_text(encoding='utf-8-sig')
                spawn = cpp_function_body(source, signature)
                self.assertRegex(spawn, r'Add_GameObject_to_Layer\([^;]*?'
                                        r'CLoading_BossKoukuSaydon::Get_GameObjectPrototypeTag\(')
                self.assertIn('dynamic_pointer_cast<CKoukuSaydon>', spawn)

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 late.index 호출 경로를 검사한다.
    def test_hidden_boss_suppresses_body_submission_and_draw(self):
        boss = (ROOT / 'Client/Private/KoukuSaydon.cpp').read_text(encoding='utf-8-sig')
        body = (ROOT / 'Client/Private/Body_KoukuSaydon.cpp').read_text(encoding='utf-8-sig')
        late = cpp_function_body(boss, 'CKoukuSaydon::Update_Late(')
        self.assertRegex(late, r'if \(!Is_PresentationVisible\(\)\)\s*\{\s*'
                         r'm_HitFlash\.isCombatHovered = false;\s*Reset_AfterimageHistory\(\);\s*return;')
        self.assertLess(late.index('Reset_AfterimageHistory();'), late.index('m_pBody->Update_Late('))
        self.assertNotIn('Add_RenderObject(', late)
        self.assertNotIn('CActorObject::Update_Late(', late)

        opaque = cpp_function_body(body, 'CBody_KoukuSaydon::Render(')
        self.assertLess(opaque.index('!owner->Is_PresentationVisible()'), opaque.index('Bind_ShaderResources()'))


if __name__=='__main__': unittest.main()
