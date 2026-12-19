using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.NetworkInformation;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Threading;
using System.Web.Script.Serialization;
using System.Windows.Forms;

internal static class PortableLauncher
{
    private static readonly string Root = AppDomain.CurrentDomain.BaseDirectory.TrimEnd(Path.DirectorySeparatorChar);
    // 두 실행기는 같은 Data/Resources/설정을 공유하고 실행 모듈과 검증 manifest만 분리한다.
    // 이름을 바꾸거나 실행 인자를 추가해 다른 구성을 임의 선택하지 못하도록 빌드 때 고정한다.
#if PORTABLE_DEBUG_RUNTIME
    private const string RuntimeConfiguration = "Debug";
    private const string ManifestFile = "bundle-debug-manifest.json";
    private const string LauncherName = "LostArk-Debug.exe";
    private static readonly string[] RuntimeLibraries = { "msvcp140d.dll", "vcruntime140d.dll", "vcruntime140_1d.dll", "ucrtbased.dll" };
#else
    private const string RuntimeConfiguration = "Release";
    private const string ManifestFile = "bundle-manifest.json";
    private const string LauncherName = "LostArk.exe";
    private static readonly string[] RuntimeLibraries = { "vcruntime140.dll" };
#endif
    private const string ClientExecutable = "Client/Bin/" + RuntimeConfiguration + "/Client.exe";
    private const string EngineLibrary = "Client/Bin/" + RuntimeConfiguration + "/Engine.dll";
    private const string ServerExecutable = "Server/Bin/" + RuntimeConfiguration + "/Server.exe";
    private static readonly JavaScriptSerializer Json = new JavaScriptSerializer { MaxJsonLength = 128 * 1024 * 1024, RecursionLimit = 200 };
    private static readonly UTF8Encoding Utf8 = new UTF8Encoding(false);
    private static readonly string[] ResourceFolders = { "Fonts", "Character", "Deploy", "Effect", "Map", "Sound", "UI" };

    // 대표 호출 위치 · ReadObject
    // relative를 배포 루트 기준 절대 경로로 풀고, 외부를 가리키는 경로면 파일 접근 전에 거절한다.
    private static string BundlePath(string relative)
    {
        if (String.IsNullOrWhiteSpace(relative) || Path.IsPathRooted(relative) || relative.Contains(":") ||
            relative.Split('/', '\\').Any(part => part == ".." || part == "." || part.Length == 0))
            throw new IOException("Unsafe package path: " + relative);
        string full = Path.GetFullPath(Path.Combine(Root, relative.Replace('/', Path.DirectorySeparatorChar)));
        if (!full.StartsWith(Root + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase))
            throw new IOException("Package path escaped the extracted folder.");
        string cursor = full;
        while (cursor.Length > Root.Length)
        {
            if ((File.Exists(cursor) || Directory.Exists(cursor)) && (File.GetAttributes(cursor) & FileAttributes.ReparsePoint) != 0)
                throw new IOException("Package paths must not redirect: " + relative);
            cursor = Path.GetDirectoryName(cursor);
        }
        return full;
    }

    // 대표 호출 위치 · Revision
    // relative의 JSON 파일 크기를 검사한 뒤 최상위 키와 값을 사전으로 돌려준다.
    private static Dictionary<string, object> ReadObject(string relative)
    {
        string path = BundlePath(relative);
        if (new FileInfo(path).Length > 128L * 1024 * 1024) throw new IOException("Package JSON is too large: " + relative);
        return Json.Deserialize<Dictionary<string, object>>(File.ReadAllText(path, Encoding.UTF8));
    }

    // 대표 호출 위치 · NumericOverrides
    // path의 파일을 스트림으로 읽고 소문자 16진 SHA-256을 돌려준다.
    private static string Hash(string path)
    {
        using (var algorithm = SHA256.Create())
        using (var stream = File.OpenRead(path))
            return BitConverter.ToString(algorithm.ComputeHash(stream)).Replace("-", "").ToLowerInvariant();
    }

    // 호출 위치 · ValidatePackage
    // 배포 JSON에서 key가 가리키는 리비전을 읽어 비교용 64비트 부호 없는 값으로 바꾼다.
    private static ulong Revision(string path, string key) { return Convert.ToUInt64(ReadObject(path)[key]); }

    private const string SaveReceipt = "Server/Bin/DataFiles/Gameplay/BalanceNumeric.save.receipt.json";
    private const string ActiveReceipt = "Server/Bin/DataFiles/Gameplay/NumericBalance.active.json";
    private const string Bootstrap = "Server/Bin/DataFiles/Gameplay/Gameplay.bootstrap";
    private static readonly HashSet<string> MutableNumericFiles = new HashSet<string>(StringComparer.Ordinal) {
        "Data/Balance/PlayerProfiles.json", "Data/Balance/PlayerSkills.json", "Data/Balance/DamageProfiles.json",
        "Data/Balance/BossProfiles.json", "Data/Balance/Profiles/Retail.balanceprofile.json",
        "Data/Balance/Reference/Official/2026-08-05.balance-provenance.receipt.json",
        "Data/Valtan/Valtan.legacy-compatibility.json", "Data/Encounters/Valtan/ValtanEncounter.json",
        "Data/Valtan/Valtan.gameplay.json",
        Bootstrap, ActiveReceipt,
        "Data/KoukuSaydon/KoukuSaydonComposition.json", "Data/Encounters/KoukuSaydon/KoukuSaydonEncounter.json",
        "Data/Balance/NumericSourceBindings.json",
        "Data/Maps/Authoring/LV_LUT_MIDNIGHTC_ED/LV_LUT_MIDNIGHTC_ED.worldsequences.json",
        "Client/Bin/DataFiles/Map/LV_LUT_MIDNIGHTC_ED.worldsequences.json"
    };
    // 호출 위치 · NumericOverrides
    // 전달된 문자열이 영수증에서 요구하는 해시 표기인지 판별한다.
    private static bool IsHash(string value) {
        return value != null && value.Length == 64 && value.All(c => (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'));
    }
    // 호출 위치 · NumericOverrides
    // value에 있는 키 집합이 해당 영수증에 허용된 keys와 일치하는지 검사한다.
    private static void ExactKeys(Dictionary<string, object> value, params string[] keys) {
        if (value == null || value.Count != keys.Length || keys.Any(key => !value.ContainsKey(key)))
            throw new IOException("Malformed numeric save receipt.");
    }
    // 대표 호출 위치 · CheckLegacyNumericMigration
    // 수치 조정 저장본과 활성 영수증을 대조해 패키지 검증에 사용할 파일별 해시를 모은다.
    private static Dictionary<string, string> NumericOverrides()
    {
        var hashes = new Dictionary<string, string>(StringComparer.Ordinal);
        if (!File.Exists(BundlePath(SaveReceipt))) return hashes;
        var saved = ReadObject(SaveReceipt);
        ExactKeys(saved, "schema", "numericRevision", "bootstrapContentSha256", "files");
        if ((string)saved["schema"] != "lostark.numeric-balance-save" || !IsHash((string)saved["numericRevision"]) || !IsHash((string)saved["bootstrapContentSha256"]))
            throw new IOException("Invalid numeric save receipt identity.");
        foreach (object item in (System.Collections.IEnumerable)saved["files"])
        {
            var row = (Dictionary<string, object>)item; ExactKeys(row, "path", "sha256");
            string relative = (string)row["path"], hash = (string)row["sha256"];
            if (!MutableNumericFiles.Contains(relative) || !IsHash(hash) || hashes.ContainsKey(relative) || Hash(BundlePath(relative)) != hash)
                throw new IOException("Numeric save hash/path mismatch: " + relative);
            hashes.Add(relative, hash);
        }
        if (!hashes.ContainsKey(Bootstrap) || !hashes.ContainsKey(ActiveReceipt))
            throw new IOException("Numeric save is missing its active Server generation.");
        var active = ReadObject(ActiveReceipt);
        ExactKeys(active, "schema", "parentGameplayRevision", "bootstrapContentSha256", "numericRevision", "nonNumericRowsSha256");
        if ((string)active["schema"] != "lostark.numeric-balance-active" ||
            !IsHash((string)active["parentGameplayRevision"]) || !IsHash((string)active["nonNumericRowsSha256"]) ||
            (string)active["numericRevision"] != (string)saved["numericRevision"] ||
            (string)active["bootstrapContentSha256"] != (string)saved["bootstrapContentSha256"] ||
            hashes[Bootstrap] != (string)active["bootstrapContentSha256"])
            throw new IOException("Numeric active/save generation mismatch.");
        hashes.Add(SaveReceipt, Hash(BundlePath(SaveReceipt)));
        return hashes;
    }

    private static string NumericMigrationState = "disabled";
    private static readonly List<string> RetiredNumericReceipts = new List<string>();

#if HP_NUMERIC_MIGRATION
    // 대표 호출 위치 · CheckLegacyNumericMigration
    // 수치 이행이 허용된 두 영수증의 배포 경로와 빌드에 고정된 이전 해시를 짝짓는다.
    private static KeyValuePair<string, string>[] LegacyNumericPins()
    {
        return new[] {
            new KeyValuePair<string, string>(SaveReceipt, BundleContract.LegacyNumericSaveSha256),
            new KeyValuePair<string, string>(ActiveReceipt, BundleContract.LegacyNumericActiveSha256)
        };
    }

    // HP 전용 빌드는 manifest 교체로 실행 파일의 출처를 바꿀 수 없도록 컴파일 시 pin을 고정한다.
    // 기존 수치 저장은 검증된 Full의 두 파일만 이행하며 사용자가 바꾼 receipt는 보존하고 거절한다.
    // 호출 위치 · ValidatePackage
    // 현재 실행 파일의 출처와 수치 영수증을 검사해 이행할 이전 영수증이 있는지 판정한다.
    private static bool CheckLegacyNumericMigration()
    {
        var binaryDetails = new List<string>();
        bool binaryMismatch = false;
        foreach (var pin in new[] {
            new KeyValuePair<string, string>(ClientExecutable, BundleContract.ClientSha256),
            new KeyValuePair<string, string>(ServerExecutable, BundleContract.ServerSha256),
            new KeyValuePair<string, string>(EngineLibrary, BundleContract.EngineSha256)
        })
        {
            string path = BundlePath(pin.Key), actual;
            try { actual = Hash(path); }
            catch (IOException error) { actual = "읽기 실패: " + error.Message; }
            catch (UnauthorizedAccessException error) { actual = "접근 실패: " + error.Message; }
            bool matches = actual == pin.Value;
            binaryMismatch |= !matches;
            binaryDetails.Add((matches ? "[일치] " : "[불일치] ") + path +
                "\r\n  기대 SHA256: " + pin.Value + "\r\n  실제 SHA256: " + actual);
        }
        // 서버 전용 실행도 같은 배포본의 세 모듈을 요구한다. 첫 실패만 표시하면 다른 폴더의
        // 이전 실행기와 새 EXE가 섞인 원인을 구분하기 어려워 실제 경로와 세 hash를 함께 남긴다.
        if (binaryMismatch)
            throw new IOException("실행 파일 버전이 이 패키지와 일치하지 않습니다 (HP Hotfix binary pin mismatch)." +
                "\r\n실행한 폴더: " + Root + "\r\n구성: " + RuntimeConfiguration +
                "\r\n새 Runtime ZIP을 빈 폴더에 전체 압축 해제하세요. 기존 폴더에서는 Resources만 선택하세요." +
                "\r\n\r\n" + String.Join("\r\n\r\n", binaryDetails));
        // 이행 뒤 사용자가 새로 저장한 정상 numeric generation은 기존 검증을 그대로 따른다.
        // 검증 성공을 생략하는 완료 marker는 만들지 않으며 malformed/부분 저장은 known pin만 허용한다.
        if (File.Exists(BundlePath(SaveReceipt)) && File.Exists(BundlePath(ActiveReceipt)))
        {
            try
            {
                if (NumericOverrides().Count != 0)
                {
                    NumericMigrationState = "valid-current-numeric";
                    return false;
                }
            }
            catch (Exception) { /* 아래의 정확한 legacy hash 검증으로만 이행을 허용한다. */ }
        }
        bool present = false;
        foreach (var pin in LegacyNumericPins())
        {
            string path = BundlePath(pin.Key);
            if (!File.Exists(path)) continue;
            present = true;
            if (Hash(path) != pin.Value)
                throw new IOException("이 패키지에서 검증할 수 없는 수치 저장 파일을 발견했습니다. 파일을 보존하고 실행을 중단했습니다." +
                    "\r\n확인 경로: " + path +
                    "\r\n새 Runtime ZIP을 빈 폴더에 전체 압축 해제하세요. 기존 Full에서는 Resources만 선택하고 수치 저장 파일은 가져오지 마세요.");
        }
        NumericMigrationState = present ? "pending-known-legacy" : "not-needed";
        return present;
    }

    // ValidatePackage가 새 payload 전체를 먼저 검증한 뒤에만 호출한다. 같은 폴더의 rename으로
    // 원본 bytes를 보존하고 실패하면 이 호출이 이동한 파일만 역순 복구한다. 게임은 실행하지 않는다.
    // 호출 위치 · ValidatePackage
    // 검증한 이전 수치 영수증을 이동한다. 일부 이동이 실패하면 이미 옮긴 항목의 복원을 시도한다.
    private static void RetireLegacyNumericReceipts()
    {
        var moved = new List<KeyValuePair<string, string>>();
        try
        {
            foreach (var pin in LegacyNumericPins())
            {
                string path = BundlePath(pin.Key);
                if (!File.Exists(path)) continue;
                if (Hash(path) != pin.Value) throw new IOException("Numeric receipt changed during HP migration: " + pin.Key);
                string backup = pin.Key + ".retired.hotfix." + Guid.NewGuid().ToString("N");
                File.Move(path, BundlePath(backup));
                moved.Add(new KeyValuePair<string, string>(pin.Key, backup));
                if (Hash(BundlePath(backup)) != pin.Value) throw new IOException("Numeric receipt changed while moving: " + pin.Key);
            }
            RetiredNumericReceipts.AddRange(moved.Select(item => item.Value));
            NumericMigrationState = "retired-known-legacy";
        }
        catch (Exception error)
        {
            var rollbackErrors = new List<string>();
            foreach (var item in moved.AsEnumerable().Reverse())
            {
                try
                {
                    if (File.Exists(BundlePath(item.Key))) throw new IOException("원본 경로에 새 파일이 생겨 덮어쓰지 않았습니다.");
                    File.Move(BundlePath(item.Value), BundlePath(item.Key));
                }
                catch (Exception rollback) { rollbackErrors.Add(item.Key + ": " + rollback.Message); }
            }
            NumericMigrationState = rollbackErrors.Count == 0 ? "rolled-back" : "rollback-incomplete";
            throw new IOException("HP 수치 receipt 이행 실패. " + error.Message +
                (rollbackErrors.Count == 0 ? " 기존 파일을 복구했습니다." : " 보존된 backup 확인 필요: " + String.Join("; ", rollbackErrors)), error);
        }
    }
#endif

    // 호출 위치 · Main
    // 파일·매니페스트·리비전의 호환성을 검사한 뒤 실행 및 검사용 영수증에서 사용할 매니페스트를 반환한다.
    private static Dictionary<string, object> ValidatePackage()
    {
        var manifest = ReadObject(ManifestFile);
        if ((string)manifest["schema"] != "lostark.portable-runtime-bundle" || Convert.ToInt32(manifest["formatVersion"]) != 1 ||
            (string)manifest["configuration"] != RuntimeConfiguration ||
            ((string)manifest["resourcePolicy"] != "external-only-no-install" && (string)manifest["resourcePolicy"] != "bundled-resources-no-install") ||
            Convert.ToInt32(manifest["protocol"]) != BundleContract.Protocol || (string)manifest["serverEndpoint"] != BundleContract.Endpoint)
            throw new IOException("Incompatible or mixed package manifest. Extract the complete latest ZIP.");
#if HP_NUMERIC_MIGRATION
        bool migrateNumericReceipts = CheckLegacyNumericMigration();
        var numeric = migrateNumericReceipts ? new Dictionary<string, string>(StringComparer.Ordinal) : NumericOverrides();
#else
        var numeric = NumericOverrides();
#endif
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (object item in (System.Collections.IEnumerable)manifest["files"])
        {
            var row = (Dictionary<string, object>)item;
            string relative = (string)row["path"];
            if (!seen.Add(relative)) throw new IOException("Duplicate package path: " + relative);
            string path = BundlePath(relative);
            if (relative.Split('/').Any(part => part.Equals("Resources", StringComparison.OrdinalIgnoreCase)))
                throw new IOException("Resources must remain external to this runtime package.");
            string savedHash;
            bool hasNumericSave = numeric.TryGetValue(relative, out savedHash);
            if (!File.Exists(path) || (!hasNumericSave && new FileInfo(path).Length != Convert.ToInt64(row["bytes"])) ||
                !String.Equals(Hash(path), hasNumericSave ? savedHash : (string)row["sha256"], StringComparison.OrdinalIgnoreCase))
                throw new IOException("Missing or damaged package file: " + relative);
        }
        foreach (string required in new[] { ClientExecutable, EngineLibrary, ServerExecutable,
            "Data/Effects/EffectCatalog.json",
            "Server/Bin/DataFiles/Gameplay/Gameplay.bootstrap" })
            if (!seen.Contains(required)) throw new IOException("Manifest omits required runtime input: " + required);
        // Debug /MDd의 app-local CRT는 Release DLL 이름으로 대체할 수 없다. 각 실행 모듈 옆 입력을 확인한다.
        foreach (string module in new[] { "Client", "Server" })
            foreach (string library in RuntimeLibraries)
            {
                string required = module + "/Bin/" + RuntimeConfiguration + "/" + library;
                if (!seen.Contains(required)) throw new IOException("Manifest omits required runtime input: " + required);
            }
        var revisions = (Dictionary<string, object>)manifest["dataRevisions"];
        ulong action = Convert.ToUInt64(revisions["sourceRevision"]), sequence = Convert.ToUInt64(revisions["sequenceRevision"]);
        if (action == 0 || sequence == 0 ||
            Revision("Data/KoukuSaydon/KoukuSaydonComposition.json", "revision") != action ||
            Revision("Data/Encounters/KoukuSaydon/KoukuSaydonEncounter.json", "sourceRevision") != action ||
            Revision("Data/Animation/Authored/KoukuSaydon/KoukuSaydon.patternbindings.json", "sourceRevision") != action ||
            Revision("Data/Compositions/Sequences/KoukuSaydonSequenceComposition.json", "revision") != sequence)
            throw new IOException("Authored and published Kouku revisions differ.");
        bool product = false; int gates = 0;
        foreach (string line in File.ReadLines(BundlePath("Server/Bin/DataFiles/Gameplay/Gameplay.bootstrap")))
        {
            string[] fields = line.Split('\t');
            if (fields.Length == 4 && fields[0] == "KOUKUSAYDONPRODUCTREVISION" && fields[1] == "ENCOUNTER_KOUKUSAYDON_G1")
            { if (Convert.ToUInt64(fields[3]) != action) throw new IOException("Server Action revision mismatch."); product = true; }
            if (fields.Length > 5 && fields[0] == "RAIDGATE" && fields[1] == "ENCOUNTER_KOUKUSAYDON_G1")
            { if (Convert.ToUInt64(fields[5]) != sequence) throw new IOException("Server Sequence revision mismatch."); ++gates; }
        }
        if (!product || gates != 4) throw new IOException("Server raid generation is incomplete.");
        foreach (string directory in new[] { "Data", "Client/Default", "Server/Default" })
            if (!Directory.Exists(BundlePath(directory))) throw new IOException("Missing package directory: " + directory);
#if HP_NUMERIC_MIGRATION
        if (seen.Contains(SaveReceipt) || seen.Contains(ActiveReceipt))
            throw new IOException("HP Hotfix manifest must exclude retired numeric receipts.");
        if (migrateNumericReceipts)
        {
            RetireLegacyNumericReceipts();
            if (NumericOverrides().Count != 0) throw new IOException("Unexpected numeric receipt after HP migration.");
        }
#endif
        return manifest;
    }

    // 대표 호출 위치 · TryResourceRoot
    // 사용자가 선택한 폴더에서 필수 하위 폴더를 갖춘 실제 Resources 경로를 확인한다.
    private static string ResourceRoot(string selected)
    {
        string full = Path.GetFullPath(selected);
        foreach (string candidate in new[] { Path.Combine(full, "Client", "Bin", "Resources"), Path.Combine(full, "Resources"), full })
            if (ResourceFolders.All(name => Directory.Exists(Path.Combine(candidate, name)))) return candidate;
        throw new IOException("Resources 폴더 또는 Resources가 들어 있는 기존 Full 폴더를 선택하세요. 필요한 하위 폴더: " + String.Join(", ", ResourceFolders));
    }

    private const string SettingsFile = "launcher-settings.json";

    // ReadSettings와 Configure가 다음 실행에 사용할 서버 호스트·리소스 경로·서버 기동 선택을 만든다.
    // SaveSettings는 같은 값을 디스크에 저장하고 Main은 검증한 값으로 자식 프로세스를 시작한다.
    private sealed class LaunchSettings
    {
        internal string ServerHost;
        internal string Resources;
        internal bool StartServer;
    }

    // 대표 호출 위치 · Configure
    // 패키지의 기본 위치에서 사용할 리소스 폴더 후보를 구한다.
    private static string DefaultResources()
    {
        foreach (string candidate in new[] { Path.Combine(Root, "Resources"), Path.Combine(Root, "Client", "Bin", "Resources") })
            if (ResourceFolders.All(name => Directory.Exists(Path.Combine(candidate, name)))) return candidate;
        if (BundleContract.Host != "configure") return Path.Combine(Root, "Resources");
        if (ResourceFolders.All(name => Directory.Exists(Path.Combine(@"./Local/Resources", name)))) return @"./Local/Resources";
        return @"D:\";
    }

    // 배포 endpoint는 저장 설정이 없는 첫 실행의 기본값이다. 명시 저장한 역할/IP를 덮어쓰지 않는다.
    // 외부 Full의 Data/설정/EXE는 탐색하지 않으며 명시적으로 저장한 Resources 경로를 우선한다.
    // 대표 호출 위치 · PresetClientSettings
    // 선택 경로에서 리소스 루트를 찾을 수 없으면 빈 결과를 돌려 상위 선택 절차를 계속할 수 있게 한다.
    private static string TryResourceRoot(string selected)
    {
        if (String.IsNullOrWhiteSpace(selected)) return null;
        try { return ResourceRoot(selected); }
        catch (IOException) { return null; }
        catch (ArgumentException) { return null; }
        catch (NotSupportedException) { return null; }
    }

    // 호출 위치 · Main
    // 이전 설정과 패키지 기본값을 바탕으로 클라이언트 실행 설정 후보를 만든다.
    private static LaunchSettings PresetClientSettings(LaunchSettings previous)
    {
        string resources = null;
        foreach (string candidate in new[] { previous == null ? null : previous.Resources,
            Path.Combine(Root, "Resources"), Path.Combine(Root, "Client", "Bin", "Resources") })
        {
            resources = TryResourceRoot(candidate);
            if (resources != null) break;
        }
        return new LaunchSettings { ServerHost = previous == null ? ServerHost(BundleContract.Host) : previous.ServerHost,
            Resources = resources ?? Path.Combine(Root, "Resources"), StartServer = previous != null && previous.StartServer };
    }

    // Main의 실제 클라이언트 시작 경로에서만 호출한다. 선택 취소/검증 실패에는 설정을 쓰지
    // 않고, 성공한 절대 Resources 경로만 새 Runtime 폴더에 CAS/원자 교체로 저장한다.
    // 호출 위치 · Main
    // 필요하면 chooseFolder로 리소스 위치를 선택하고, original 저장본과 대조해 선택 결과를 저장한다.
    private static LaunchSettings SelectPresetResources(LaunchSettings settings, byte[] original, Func<string, string> chooseFolder)
    {
        string resources = TryResourceRoot(settings.Resources);
        if (resources != null) return settings;
        string selected = chooseFolder(settings.Resources);
        if (selected == null) return null;
        var selectedSettings = new LaunchSettings { ServerHost = settings.ServerHost,
            Resources = ResourceRoot(selected), StartServer = settings.StartServer };
        SaveSettings(selectedSettings, original);
        return selectedSettings;
    }

    // SelectPresetResources가 chooseFolder에 연결된 폴더 선택 콜백을 호출한다.
    // 폴더 선택 창의 시작 위치로 initial을 사용하고 선택한 폴더를 돌려준다.
    private static string PickResources(string initial)
    {
        Application.EnableVisualStyles();
        using (var picker = new FolderBrowserDialog())
        {
            picker.Description = "기존 Full의 Resources 또는 Full 폴더를 선택하세요. 리소스만 사용하며 실행 파일과 Data는 복사하지 않습니다.";
            picker.ShowNewFolderButton = false;
            picker.SelectedPath = Directory.Exists(initial) ? initial : (Directory.Exists(@"D:\") ? @"D:\" : Root);
            while (picker.ShowDialog() == DialogResult.OK)
            {
                try { return ResourceRoot(picker.SelectedPath); }
                catch (IOException error) { MessageBox.Show(error.Message, "Resources 폴더 확인", MessageBoxButtons.OK, MessageBoxIcon.Warning); }
            }
        }
        return null;
    }

    // 호출 위치 · Configure
    // 설정 창에 표시할 이 PC의 네트워크 주소 목록을 만든다.
    private static string LocalAddresses()
    {
        try
        {
            var addresses = new List<string>();
            foreach (var adapter in NetworkInterface.GetAllNetworkInterfaces())
                if (adapter.OperationalStatus == OperationalStatus.Up && adapter.NetworkInterfaceType != NetworkInterfaceType.Loopback)
                    foreach (var unicast in adapter.GetIPProperties().UnicastAddresses)
                        if (unicast.Address.AddressFamily == AddressFamily.InterNetwork && !IPAddress.IsLoopback(unicast.Address) &&
                            !unicast.Address.ToString().StartsWith("169.254.", StringComparison.Ordinal))
                            addresses.Add(adapter.Name + ": " + unicast.Address);
            return addresses.Count == 0 ? "연결된 IPv4를 찾지 못했습니다. 네트워크 연결을 확인하세요." : String.Join("\r\n", addresses.Distinct());
        }
        catch (NetworkInformationException) { return "IPv4 조회 실패. ServerHost.cmd 또는 ipconfig에서 확인하세요."; }
    }

    // IPAddress.Parse는 축약/8진수 주소도 받으므로 사용자가 확인한 네 자리 IPv4만 저장한다.
    // localhost는 같은 PC를 명시 선택한 경우에만 쓰며 잘못된 주소의 대체값으로 사용하지 않는다.
    // 대표 호출 위치 · PresetClientSettings
    // 설정에 입력한 주소가 클라이언트 접속 대상으로 유효한지 검사한다.
    private static string ServerHost(string value)
    {
        if (String.IsNullOrWhiteSpace(value)) throw new IOException("서버 PC의 IPv4 주소를 입력하세요.");
        string[] parts = value.Split('.');
        var bytes = new byte[4];
        if (parts.Length != 4) throw new IOException("서버 주소는 192.168.1.10 형태의 IPv4여야 합니다.");
        for (int i = 0; i < parts.Length; ++i)
            if (parts[i].Length == 0 || parts[i].Length > 3 ||
                (parts[i].Length > 1 && parts[i][0] == '0') || parts[i].Any(c => c < '0' || c > '9') ||
                !Byte.TryParse(parts[i], out bytes[i]))
                throw new IOException("서버 주소는 192.168.1.10 형태의 IPv4여야 합니다.");
        if (bytes[0] == 0 || bytes[0] >= 224 || bytes[3] == 255 || (bytes[0] == 127 && value != "127.0.0.1"))
            throw new IOException("접속 가능한 서버 PC의 IPv4를 입력하세요. 0.0.0.0, broadcast, multicast는 접속 주소가 아닙니다.");
        return value;
    }

    // 대표 호출 위치 · SaveSettings
    // 저장 파일의 바이트를 읽어 설정 해석과 이후 저장 충돌 검사에 함께 사용한다.
    private static byte[] SettingsBytes()
    {
        string path = BundlePath(SettingsFile);
        if (!File.Exists(path)) return null;
        return File.ReadAllBytes(path);
    }

    // PC별 설정은 배포 manifest와 분리한다. 서버 전용 실행은 Resources나 Client 설정을 요구하지 않는다.
    // 호출 위치 · Main
    // 저장 당시의 바이트에서 리소스 경로·서버 주소·서버 시작 여부를 복원한다.
    private static LaunchSettings ReadSettings(byte[] bytes)
    {
        if (bytes == null) return null;
        if (bytes.Length > 16 * 1024) throw new IOException("Launcher settings exceed 16 KB. Use Configure.cmd to repair the settings.");
        var saved = Json.Deserialize<Dictionary<string, object>>(new UTF8Encoding(false, true).GetString(bytes).TrimStart('\uFEFF'));
        if (saved == null || !saved.ContainsKey("schema") || !saved.ContainsKey("formatVersion") ||
            !saved.ContainsKey("serverHost") || !saved.ContainsKey("resourceRoot") ||
            saved["schema"] as string != "lostark.portable-launcher-settings" || !(saved["formatVersion"] is int))
            throw new IOException("Invalid launcher-settings.json. Run Configure.cmd to repair it.");
        int version = (int)saved["formatVersion"];
        if ((version != 1 && version != 2) || saved.Count != (version == 1 ? 4 : 5) ||
            (version == 2 && (!saved.ContainsKey("startServer") || !(saved["startServer"] is bool))))
            throw new IOException("Invalid launcher-settings.json role/version. Run Configure.cmd to repair it.");
        string resources = saved["resourceRoot"] as string;
        if (String.IsNullOrWhiteSpace(resources) || !Path.IsPathRooted(resources))
            throw new IOException("Resources 설정은 절대 경로여야 합니다. Configure.cmd에서 다시 선택하세요.");
        bool startServer = version == 2 && (bool)saved["startServer"];
        string host = ServerHost(saved["serverHost"] as string);
        if (startServer && host != "127.0.0.1")
            throw new IOException("방장 설정은 자신의 Client 주소를 127.0.0.1로 명시해야 합니다. Configure.cmd에서 다시 저장하세요.");
        return new LaunchSettings { ServerHost = host, Resources = Path.GetFullPath(resources), StartServer = startServer };
    }

    // 두 설정 창의 저장이 겹치면 기존 창의 선택을 덮어쓰지 않는다. 같은 폴더의 임시 파일을
    // 원자적으로 교체하고 이전 설정을 별도 backup에 보존하므로 저장 실패 시 기존 설정이 남는다.
    // 대표 호출 위치 · SelectPresetResources
    // original과 최신 디스크 내용을 다시 대조한 뒤 새 설정을 저장한다.
    private static void SaveSettings(LaunchSettings settings, byte[] original)
    {
        string path = BundlePath(SettingsFile);
        string staged = BundlePath(SettingsFile + "." + Guid.NewGuid().ToString("N") + ".tmp");
        using (var saving = new FileStream(BundlePath(SettingsFile + ".lock"), FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None))
        {
            byte[] current = SettingsBytes();
            if ((current == null) != (original == null) || (current != null && !current.SequenceEqual(original)))
                throw new IOException("다른 실행기가 설정을 변경했습니다. 이 창을 취소하고 Configure.cmd를 다시 여세요.");
            var document = new Dictionary<string, object> {
                { "schema", "lostark.portable-launcher-settings" }, { "formatVersion", 2 },
                { "serverHost", settings.ServerHost }, { "resourceRoot", settings.Resources }, { "startServer", settings.StartServer }
            };
            try
            {
                File.WriteAllText(staged, Json.Serialize(document), Utf8);
                if (original == null) File.Move(staged, path);
                else File.Replace(staged, path, BundlePath(SettingsFile + "." + Guid.NewGuid().ToString("N") + ".bak"));
            }
            finally { if (File.Exists(staged)) File.Delete(staged); }
        }
    }

    // 설정 창이 선택한 역할만 해석한다. 방장 체크는 명시적 loopback 선택이며 참가자의 잘못된 IP를 대체하지 않는다.
    // 호출 위치 · Configure
    // resources와 host를 검증하고 startServer를 포함한 실행 설정을 묶는다.
    private static LaunchSettings ConfiguredSettings(string resources, string host, bool startServer)
    {
        if (String.IsNullOrWhiteSpace(resources) || !Path.IsPathRooted(resources))
            throw new IOException("Resources의 절대 경로를 선택하세요.");
        return new LaunchSettings { ServerHost = startServer ? "127.0.0.1" : ServerHost(host),
            Resources = ResourceRoot(resources), StartServer = startServer };
    }

    // Configuration.cmd는 모듈 경로를 직접 바꾸지 않는다. 검증한 기존 구성별 실행기의 --configure만 연다.
    // manifest의 실행기 pin을 다시 확인하고, 대상 프로세스도 자기 구성의 전체 package 검증을 수행한다.
    // 호출 위치 · Main
    // 선택한 구성 이름과 매니페스트에서 별도 구성 도구의 실행 경로와 작업 폴더를 정한다.
    private static ProcessStartInfo ConfigurationStartInfo(string configuration, Dictionary<string, object> manifest)
    {
        string target;
        if (configuration == "Release") target = "LostArk.exe";
        else if (configuration == "Debug") target = "LostArk-Debug.exe";
        else throw new IOException("Release 또는 Debug를 선택하세요.");
        Dictionary<string, object> pin = null;
        foreach (object item in (System.Collections.IEnumerable)manifest["files"])
        {
            var row = (Dictionary<string, object>)item;
            if ((string)row["path"] == target)
            {
                if (pin != null) throw new IOException("실행기 manifest 항목이 중복됐습니다: " + target);
                pin = row;
            }
        }
        string path = BundlePath(target);
        if (pin == null || !File.Exists(path) || new FileInfo(path).Length != Convert.ToInt64(pin["bytes"]) ||
            !String.Equals(Hash(path), (string)pin["sha256"], StringComparison.OrdinalIgnoreCase))
            throw new IOException("선택 구성의 실행기가 없거나 다른 버전입니다: " + path +
                "\r\n완전한 Runtime ZIP을 새 빈 폴더에 풀어 실행하세요.");
        return new ProcessStartInfo(path) { UseShellExecute = false, WorkingDirectory = Root,
            Arguments = "--configure", CreateNoWindow = false, WindowStyle = ProcessWindowStyle.Normal };
    }

    // 호출 위치 · Main
    // 사용자가 선택한 구성 도구를 돌려주고 취소하면 실행 단계로 넘어가지 않는다.
    private static string PickConfiguration()
    {
        Application.EnableVisualStyles();
        using (var form = new Form())
        {
            form.Text = "LostArk · Configuration";
            form.Width = 470; form.Height = 245;
            form.FormBorderStyle = FormBorderStyle.FixedDialog;
            form.MaximizeBox = false; form.MinimizeBox = false; form.StartPosition = FormStartPosition.CenterScreen;
            var description = new Label { Left = 18, Top = 16, Width = 420, Height = 48,
                Text = "설정할 실행 구성을 선택하세요. 다음 창에서 서버 PC 주소와 방장 역할을 저장합니다.\n서버와 클라이언트는 같은 구성을 사용하세요." };
            var selection = new ComboBox { Left = 18, Top = 76, Width = 420, DropDownStyle = ComboBoxStyle.DropDownList };
            selection.Items.AddRange(new object[] { "Release", "Debug" });
            selection.SelectedItem = RuntimeConfiguration;
            var open = new Button { Left = 224, Top = 134, Width = 104, Height = 32, Text = "설정 열기", DialogResult = DialogResult.OK };
            var cancel = new Button { Left = 338, Top = 134, Width = 100, Height = 32, Text = "취소", DialogResult = DialogResult.Cancel };
            form.Controls.AddRange(new Control[] { description, selection, open, cancel });
            form.AcceptButton = open; form.CancelButton = cancel;
            return form.ShowDialog() == DialogResult.OK ? selection.SelectedItem as string : null;
        }
    }

    // 호출 위치 · Main
    // 이전 설정·복구 안내를 창에 표시하고 사용자가 승인한 설정을 저장한다.
    private static LaunchSettings Configure(LaunchSettings previous, byte[] original, string repair)
    {
        Application.EnableVisualStyles();
        using (var form = new Form())
        {
            form.Text = "LostArk " + RuntimeConfiguration + " · PC방 실행 설정";
            form.Width = 700; form.Height = 450;
            form.FormBorderStyle = FormBorderStyle.FixedDialog;
            form.MaximizeBox = false; form.MinimizeBox = false; form.StartPosition = FormStartPosition.CenterScreen;
            var description = new Label { Left = 18, Top = 16, Width = 648, Height = 44,
                Text = repair ?? "Resources와 서버 PC 주소를 저장하세요. Release/Debug가 이 설정을 공유합니다.\n저장 후 " + LauncherName + "를 실행하세요. 방장은 서버 준비 후 클라이언트가 자동 시작됩니다." };
            var resourceLabel = new Label { Left = 18, Top = 70, Width = 640, Height = 22, Text = "Resources 폴더 또는 Resources가 들어 있는 LostArk 폴더" };
            var resource = new TextBox { Left = 18, Top = 94, Width = 546, Text = previous == null ? DefaultResources() : previous.Resources };
            var browse = new Button { Left = 574, Top = 92, Width = 92, Height = 28, Text = "폴더 선택" };
            var startServer = new CheckBox { Left = 18, Top = 132, Width = 648, Height = 26, Text = "이 PC에서 서버 + 클라이언트 실행 (방장)", Checked = previous != null && previous.StartServer };
            var hostLabel = new Label { Left = 18, Top = 170, Width = 648, Height = 22, Text = "접속할 서버 PC IPv4 (포트 7777 고정)" };
            var host = new TextBox { Left = 18, Top = 194, Width = 260, Text = previous == null ? (BundleContract.Host == "configure" ? "" : BundleContract.Host) : previous.ServerHost };
            var hint = new Label { Left = 290, Top = 194, Width = 376, Height = 42, Text = "방장은 127.0.0.1로 자신의 서버에 접속합니다.\n참가자는 방장이 알려준 IPv4를 입력하세요." };
            var addressLabel = new Label { Left = 18, Top = 246, Width = 648, Height = 22, Text = "방장 PC에서만 아래 주소를 참가자에게 전달 · 참가자는 자신의 주소를 입력하지 마세요" };
            var addresses = new TextBox { Left = 18, Top = 272, Width = 648, Height = 70, Multiline = true, ReadOnly = true, ScrollBars = ScrollBars.Vertical, Text = LocalAddresses() };
            var save = new Button { Left = 454, Top = 360, Width = 102, Height = 30, Text = "설정 저장" };
            var cancel = new Button { Left = 566, Top = 360, Width = 100, Height = 30, Text = "취소", DialogResult = DialogResult.Cancel };
            string participantHost = startServer.Checked ? "" : host.Text;
            if (startServer.Checked) { host.Text = "127.0.0.1"; host.Enabled = false; }
            startServer.CheckedChanged += delegate {
                if (startServer.Checked) { participantHost = host.Text; host.Text = "127.0.0.1"; }
                else host.Text = participantHost;
                host.Enabled = !startServer.Checked;
            };
            LaunchSettings selected = null;
            browse.Click += delegate {
                using (var picker = new FolderBrowserDialog())
                {
                    picker.Description = "최신 Resources 또는 Resources가 들어 있는 LostArk 폴더를 선택하세요.";
                    picker.ShowNewFolderButton = false;
                    picker.SelectedPath = Directory.Exists(resource.Text) ? resource.Text : (Directory.Exists(@"D:\") ? @"D:\" : Root);
                    if (picker.ShowDialog(form) == DialogResult.OK) resource.Text = picker.SelectedPath;
                }
            };
            save.Click += delegate {
                try
                {
                    string resourcePath = resource.Text.Trim();
                    if (!Path.IsPathRooted(resourcePath)) throw new IOException("Resources의 절대 경로를 선택하세요.");
                    var candidate = ConfiguredSettings(resourcePath, host.Text.Trim(), startServer.Checked);
                    SaveSettings(candidate, original);
                    selected = candidate; form.DialogResult = DialogResult.OK; form.Close();
                }
                catch (Exception error) { MessageBox.Show(form, error.Message, "실행 설정", MessageBoxButtons.OK, MessageBoxIcon.Error); }
            };
            form.Controls.AddRange(new Control[] { description, resourceLabel, resource, browse, startServer, hostLabel, host, hint, addressLabel, addresses, save, cancel });
            form.AcceptButton = save; form.CancelButton = cancel;
            return form.ShowDialog() == DialogResult.OK ? selected : null;
        }
    }

    // 대표 호출 위치 · EnsureBundleServer
    // server 여부에 맞는 실행 파일과 작업 폴더를 정하고 Client가 쓸 리소스·접속 주소를 자식 환경에 담는다.
    private static ProcessStartInfo ChildStartInfo(bool server, string resourceRoot, string serverHost)
    {
        var start = new ProcessStartInfo(BundlePath(server ? ServerExecutable : ClientExecutable)) {
                UseShellExecute = false, WorkingDirectory = BundlePath(server ? "Server/Default" : "Client/Default"),
                Arguments = server ? "--bind-address 0.0.0.0" : "", CreateNoWindow = false, WindowStyle = ProcessWindowStyle.Normal
            };
        start.EnvironmentVariables["LOSTARK_PROJECT_DATA_ROOT"] = BundlePath("Data");
        start.EnvironmentVariables["LOSTARK_SERVER_DATA_ROOT"] = BundlePath("Server/Bin/DataFiles");
        // 부모 shell의 옛 LAN 설정을 사용하지 않고 이 배포본에서 확인한 주소만 전달한다.
        start.EnvironmentVariables.Remove("LOSTARK_SERVER_HOST");
        if (serverHost != null) start.EnvironmentVariables["LOSTARK_SERVER_HOST"] = ServerHost(serverHost);
        if (resourceRoot != null) start.EnvironmentVariables["LOSTARK_RESOURCE_ROOT"] = resourceRoot;
        return start;
    }

    // ServerListeners가 Windows IP Helper API를 호출한다. bytes로 필요한 버퍼 크기를 확인한 뒤 리스너 표를 읽는다.
    [DllImport("iphlpapi.dll", SetLastError = false)]
    private static extern uint GetExtendedTcpTable(IntPtr table, ref int bytes, bool ordered, uint family, int tableClass, uint reserved);

    // ServerListeners가 TCP 7777 리스너마다 만든 조회 결과다. EnsureBundleServer가 루프백 수신 여부와 PID를
    // 이번 배포본의 서버 프로세스와 대조한 뒤에만 준비 완료로 처리한다.
    private sealed class ServerListener
    {
        internal int Pid;
        internal bool AcceptsLoopback;
    }

    // TCP 응답만으로는 다른 배포본의 서버를 구별할 수 없다. Windows listener table의 소유 PID를
    // 확인하여 정확한 Server.exe 경로와 연결하고, 새 프로세스가 포트를 잃은 경우도 실패로 남긴다.
    // 호출 위치 · EnsureBundleServer
    // TCP 7777을 듣는 IPv4 항목에서 소유 프로세스와 루프백 접속 가능 여부를 추린다.
    private static List<ServerListener> ServerListeners()
    {
        int bytes = 0;
        uint result = GetExtendedTcpTable(IntPtr.Zero, ref bytes, false, 2, 3, 0); // AF_INET, OWNER_PID_LISTENER
        for (int retry = 0; retry < 3; ++retry)
        {
            if (result != 0 && result != 122) throw new IOException("TCP listener 조회 실패: " + result);
            if (bytes < 4 || bytes > 16 * 1024 * 1024) throw new IOException("TCP listener table 크기가 올바르지 않습니다.");
            int capacity = bytes;
            IntPtr table = Marshal.AllocHGlobal(capacity);
            try
            {
                result = GetExtendedTcpTable(table, ref bytes, false, 2, 3, 0);
                if (result == 122) continue;
                if (result != 0) throw new IOException("TCP listener 조회 실패: " + result);
                int count = Marshal.ReadInt32(table);
                if (count < 0 || count > (capacity - 4) / 24) throw new IOException("TCP listener table이 올바르지 않습니다.");
                var listeners = new List<ServerListener>();
                for (int i = 0; i < count; ++i)
                {
                    int row = 4 + i * 24; // MIB_TCPROW_OWNER_PID: six DWORD fields
                    int encodedPort = Marshal.ReadInt32(table, row + 8);
                    int port = ((encodedPort & 255) << 8) | ((encodedPort >> 8) & 255);
                    if (port != 7777) continue;
                    var address = new IPAddress(BitConverter.GetBytes(Marshal.ReadInt32(table, row + 4)));
                    listeners.Add(new ServerListener { Pid = Marshal.ReadInt32(table, row + 20),
                        AcceptsLoopback = address.Equals(IPAddress.Any) || address.Equals(IPAddress.Loopback) });
                }
                return listeners;
            }
            finally { Marshal.FreeHGlobal(table); }
        }
        throw new IOException("TCP listener 목록이 계속 변경됩니다. 잠시 후 다시 실행하세요.");
    }

    // 대표 호출 위치 · ExistingBundleServer
    // 살아 있는 프로세스의 실행 파일이 이 배포본의 서버 실행 파일과 같은지 판별한다.
    private static bool IsBundleServer(Process process)
    {
        try
        {
            return !process.HasExited && String.Equals(Path.GetFullPath(process.MainModule.FileName),
                BundlePath(ServerExecutable), StringComparison.OrdinalIgnoreCase);
        }
        catch (System.ComponentModel.Win32Exception) { return false; }
        catch (InvalidOperationException) { return false; }
    }

    // 호출 위치 · EnsureBundleServer
    // 동일한 배포 경로의 실행 중인 서버를 찾아 돌려준다. 중복 후보가 있으면 상위 실행을 중단한다.
    private static Process ExistingBundleServer()
    {
        Process found = null;
        try
        {
            foreach (var candidate in Process.GetProcessesByName("Server"))
            {
                if (!IsBundleServer(candidate)) { candidate.Dispose(); continue; }
                if (found != null) { candidate.Dispose(); throw new IOException("이 배포본의 Server가 두 개 이상 실행 중입니다. 서버 창을 확인하세요."); }
                found = candidate;
            }
            return found;
        }
        catch { if (found != null) found.Dispose(); throw; }
    }

    // 호출 위치 · EnsureBundleServer
    // 루프백 TCP 7777에 최대 200ms 동안 연결을 시도해 서버가 접속을 받을 수 있는지 확인한다.
    private static bool LoopbackReady()
    {
        using (var socket = new TcpClient(AddressFamily.InterNetwork))
        {
            try
            {
                IAsyncResult connection = socket.BeginConnect(IPAddress.Loopback, 7777, null, null);
                using (var ready = connection.AsyncWaitHandle)
                {
                    if (!ready.WaitOne(200)) return false;
                    socket.EndConnect(connection);
                    return socket.Connected;
                }
            }
            catch (SocketException) { return false; }
        }
    }

    // 호출 위치 · Main
    // 시작 잠금 안에서 기존 서버를 재사용하거나 한 번 시작한다. 해당 프로세스의 소켓 준비를 확인한 뒤 Client 실행으로 돌아간다.
    private static void EnsureBundleServer()
    {
        // 같은 배포본을 연속 클릭한 두 실행기는 Server를 동시에 만들지 않는다. 실패해도 실행 중인
        // 다른 프로세스를 종료하지 않으며, 사용자가 서버 창의 오류를 확인할 수 있도록 유지한다.
        using (var starting = new FileStream(BundlePath("launcher-server-start.lock"), FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None))
        {
            Process server = ExistingBundleServer();
            try
            {
                var listeners = ServerListeners();
                if (listeners.Any(item => server == null || item.Pid != server.Id))
                    throw new IOException("TCP 7777을 다른 프로그램 또는 다른 배포본의 Server가 사용 중입니다. 해당 서버 창을 확인한 뒤 다시 실행하세요. 기존 프로세스는 종료하지 않았습니다.");
                if (server == null) server = Process.Start(ChildStartInfo(true, null, null));
                if (server == null) throw new IOException("Server를 시작하지 못했습니다.");
                var elapsed = Stopwatch.StartNew();
                while (elapsed.ElapsedMilliseconds < 10000)
                {
                    if (server.HasExited) throw new IOException("Server가 준비 중 종료되었습니다 (" + server.ExitCode + "). Server/Default 로그를 확인하세요.");
                    listeners = ServerListeners();
                    if (listeners.Any(item => item.Pid != server.Id))
                        throw new IOException("다른 프로세스가 TCP 7777을 점유했습니다. Client를 시작하지 않았습니다.");
                    if (listeners.Any(item => item.AcceptsLoopback) && LoopbackReady() && IsBundleServer(server) &&
                        ServerListeners().Any(item => item.Pid == server.Id && item.AcceptsLoopback)) return;
                    Thread.Sleep(100);
                }
                throw new IOException("10초 안에 Server의 127.0.0.1:7777 준비가 확인되지 않았습니다. 서버 창과 Server/Default 로그를 확인한 뒤 다시 실행하세요. Client는 시작하지 않았습니다.");
            }
            finally { if (server != null) server.Dispose(); }
        }
    }

    // 호출 위치 · Main
    // 확인한 배포 정보, 리소스·접속 설정과 실행 환경을 점검 결과 사전으로 만든다.
    private static Dictionary<string, object> Receipt(string resources, LaunchSettings settings, Dictionary<string, object> manifest)
    {
        var serverStart = ChildStartInfo(true, null, null);
        var clientStart = ChildStartInfo(false, resources, settings == null ? null : settings.ServerHost);
        return new Dictionary<string, object> {
            { "status", "PASS" }, { "clientStarted", false }, { "serverStarted", false }, { "bundleRoot", Root },
            { "configuration", RuntimeConfiguration }, { "manifest", ManifestFile },
            { "numericReceiptMigration", NumericMigrationState }, { "retiredNumericReceipts", RetiredNumericReceipts.ToArray() },
            { "clientExecutable", BundlePath(ClientExecutable) }, { "serverExecutable", BundlePath(ServerExecutable) },
            { "clientWorkingDirectory", BundlePath("Client/Default") }, { "serverWorkingDirectory", BundlePath("Server/Default") },
            { "projectDataRoot", BundlePath("Data") }, { "serverDataRoot", serverStart.EnvironmentVariables["LOSTARK_SERVER_DATA_ROOT"] },
            { "resourceRoot", resources }, { "configured", settings != null },
            { "resourceSelectionRequired", resources == null && (settings == null || TryResourceRoot(settings.Resources) == null) },
            { "configuredResourceRoot", settings == null ? null : settings.Resources }, { "defaultResourceRoot", DefaultResources() },
            { "startServer", settings != null && settings.StartServer },
            { "serverEndpoint", settings == null ? null : settings.ServerHost + ":7777" },
            { "clientServerHost", clientStart.EnvironmentVariables["LOSTARK_SERVER_HOST"] },
            { "bundleEndpointContract", BundleContract.Endpoint },
            { "settingsSource", settings == null ? "none" : File.Exists(BundlePath(SettingsFile)) ? "saved" : "preset" },
            { "protocol", BundleContract.Protocol }, { "resourcePolicy", manifest["resourcePolicy"] }
        };
    }

    // CLR이 실행 인자를 넘기는 진입점이다. 패키지를 검증한 뒤 점검 결과 저장, 설정 선택, Server 또는 Client 시작으로 분기한다.
    [STAThread]
    private static int Main(string[] args)
    {
        bool checking = args.Length > 0 && (args[0] == "--check" || args[0] == "--check-package");
        string receiptPath = args.Length == 3 && args[0] == "--check" ? args[2] :
            args.Length == 2 && args[0] == "--check-package" ? args[1] : null;
        try
        {
            if (args.Length > 0 && !((args.Length == 3 && args[0] == "--check") ||
                (args.Length == 2 && args[0] == "--check-package") || (args.Length == 1 && (args[0] == "--server" || args[0] == "--configure" || args[0] == "--configuration"))))
                throw new ArgumentException("Usage: " + LauncherName + " [--check <Resources-or-LostArk-folder> <receipt.json> | --check-package <receipt.json> | --server | --configure | --configuration]");
            var manifest = ValidatePackage();
            if (args.Length == 1 && args[0] == "--configuration")
            {
                string selected = PickConfiguration();
                if (selected == null) return 0;
                using (var configuration = Process.Start(ConfigurationStartInfo(selected, manifest)))
                {
                    if (configuration == null) throw new IOException("설정 창을 열지 못했습니다.");
                    configuration.WaitForExit();
                    return configuration.ExitCode;
                }
            }
            bool server = args.Length == 1 && args[0] == "--server";
            bool configure = args.Length == 1 && args[0] == "--configure";
            bool presetClient = !server && !configure && BundleContract.Host != "configure";
            byte[] original = server ? null : SettingsBytes();
            LaunchSettings settings = null;
            string repair = null;
            try { settings = ReadSettings(original); }
            catch (Exception)
            {
                if (!configure) throw new IOException("launcher-settings.json을 읽을 수 없습니다. Configuration.cmd 또는 Configure.cmd를 실행해 설정을 고치세요. 기존 파일은 유지됩니다.");
                repair = "기존 설정을 읽을 수 없습니다. Resources와 서버 IPv4를 다시 입력하세요.\n저장 시 이전 설정은 .bak 파일로 보존됩니다.";
            }
            if (presetClient) settings = PresetClientSettings(settings);
            if (checking)
            {
                string resources = args[0] == "--check" ? ResourceRoot(args[1]) : null;
                File.WriteAllText(Path.GetFullPath(receiptPath), Json.Serialize(Receipt(resources, settings, manifest)), Utf8);
                return 0;
            }
            string resourceRoot = null;
            if (!server)
            {
                if (presetClient) settings = SelectPresetResources(settings, original, PickResources);
                else if (configure || settings == null) settings = Configure(settings, original, repair);
                if (settings == null || configure) return 0;
                resourceRoot = ResourceRoot(settings.Resources);
            }
            if (server || settings.StartServer) EnsureBundleServer();
            if (server) return 0;
            var start = ChildStartInfo(false, resourceRoot, settings.ServerHost);
            using (var process = Process.Start(start))
            {
                if (process == null) throw new IOException("The game process did not start.");
                if (process.WaitForExit(10000) && process.ExitCode != 0)
                    throw new IOException("The game exited during startup (" + process.ExitCode + "). Inspect Client/Default logs or collect diagnostics.");
            }
            return 0;
        }
        catch (Exception error)
        {
            if (checking)
            {
                if (receiptPath != null) File.WriteAllText(Path.GetFullPath(receiptPath), Json.Serialize(new {
                    status = "FAIL", clientStarted = false, serverStarted = false,
                    numericReceiptMigration = NumericMigrationState, retiredNumericReceipts = RetiredNumericReceipts.ToArray(), error = error.Message }), Utf8);
            }
            else MessageBox.Show(error.Message, "LostArk", MessageBoxButtons.OK, MessageBoxIcon.Error);
            return 1;
        }
    }
}
