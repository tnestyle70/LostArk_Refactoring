# 호출 위치 · Write-PublishTextCatalog
# 본문에서 [BitConverter]의 문자열 표현을 얻는다.
function Get-PublishFileSha256([string]$Path) {
	$stream = [IO.File]::Open(
		$Path,
		[IO.FileMode]::Open,
		[IO.FileAccess]::Read,
		([IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete))
	$sha256 = [Security.Cryptography.SHA256]::Create()
	try {
		return [BitConverter]::ToString(
			$sha256.ComputeHash($stream)).Replace('-', '')
	}
	finally {
		$sha256.Dispose()
		$stream.Dispose()
	}
}

# 호출 위치 · Write-PublishTextCatalog
# 본문에서 [IO.Path]로 절대 경로를 구한다.
function Get-PublishDestinationMutexName([string]$Destination) {
	$identity = [IO.Path]::GetFullPath($Destination).ToUpperInvariant()
	$sha256 = [Security.Cryptography.SHA256]::Create()
	try {
		$hash = [BitConverter]::ToString(
			$sha256.ComputeHash([Text.Encoding]::UTF8.GetBytes($identity))).Replace('-', '')
		return "Local\LostArk.PublishDestination.$hash"
	}
	finally {
		$sha256.Dispose()
	}
}

# 호출 위치 · Write-PublishTextCatalog
# 호출자에게 $mutex 값을 돌려준다.
function Enter-PublishDestinationMutex(
	[string]$Name,
	[int]$TimeoutMilliseconds = 30000) {
	$mutex = [Threading.Mutex]::new($false, $Name)
	$acquired = $false
	try {
		try {
			$acquired = $mutex.WaitOne($TimeoutMilliseconds)
		}
		catch [Threading.AbandonedMutexException] {
			# Windows는 버려진 뮤텍스의 소유권을 현재 프로세스에 넘긴 다음 예외를 발생시키므로 예외 처리에서도 획득 상태를 기록한다.
			$acquired = $true
		}
		if (-not $acquired) {
			throw "Timed out waiting for publish destination lock: $Name"
		}
		return $mutex
	}
	catch {
		if (-not $acquired) { $mutex.Dispose() }
		throw
	}
}

# 대표 호출 위치 · Test-PublishFileHash
# 전달받은 Operation을 실행하고 공유·잠금 위반은 제한 시간 안에서 재시도한다.
function Invoke-PublishFileOperation(
	[scriptblock]$Operation,
	[string]$Context,
	[int]$TimeoutMilliseconds = 5000) {
	$sharingViolation = -2147024864 # HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION)
	$lockViolation = -2147024863 # HRESULT_FROM_WIN32(ERROR_LOCK_VIOLATION)
	$timer = [Diagnostics.Stopwatch]::StartNew()
	while ($true) {
		try {
			return & $Operation
		}
		catch [IO.IOException] {
			if ($_.Exception.HResult -notin @($sharingViolation, $lockViolation) -or
				$timer.ElapsedMilliseconds -ge $TimeoutMilliseconds) {
				throw "$Context failed: $($_.Exception.Message)"
			}
			Start-Sleep -Milliseconds 100
		}
	}
}

# 호출 위치 · Write-PublishTextCatalog
# 이 단계에서 Invoke-PublishFileOperation 명령을 호출해 하위 처리를 수행한다.
function Test-PublishFileHash(
	[string]$Path,
	[string]$ExpectedHash,
	[string]$Context) {
	if (-not [IO.File]::Exists($Path)) { return $false }
	$actualHash = Invoke-PublishFileOperation {
		Get-PublishFileSha256 $Path
	} $Context
	return $actualHash -ceq $ExpectedHash
}

# 호출 위치 · Write-PublishTextCatalog
# 게시 대상의 잠금 사용이 끝나면 해당 뮤텍스를 풀고 보유한 핸들을 정리한다.
function Close-PublishDestinationMutex(
	[Threading.Mutex]$Mutex,
	[string]$Context) {
	if ($null -eq $Mutex) { return }
	try {
		$Mutex.ReleaseMutex()
	}
	catch {
		Write-Warning "$Context release failed: $($_.Exception.Message)"
	}
	finally {
		try { $Mutex.Dispose() }
		catch {
			Write-Warning "$Context dispose failed: $($_.Exception.Message)"
		}
	}
}

# 작은 텍스트 카탈로그는 같은 읽기 전용 최신본 검사와 원자적 쓰기 경로를 사용한다.
# LF/CRLF 체크아웃은 같은 내용으로 취급하며 BOM, 행과 스키마의 차이는 변경으로 판정한다.
# 대표 외부 호출 위치 · Tools/GameplayPipeline/Publish-ItemCatalog.ps1의 Read-JsonDocument (dot-source 후 호출)
function Read-PublishJsonSnapshot([string]$Path, [hashtable]$Sources) {
	$bytes = [IO.File]::ReadAllBytes($Path)
	$Sources[$Path] = [Convert]::ToBase64String($bytes)
	return [Text.UTF8Encoding]::new($false, $true).GetString($bytes).TrimStart([char]0xFEFF) | ConvertFrom-Json
}

# 호출 위치 · Write-PublishTextCatalog
# 본문에서 [IO.File]로 파일의 바이트를 읽는다.
function Assert-PublishSourceSnapshots([hashtable]$Sources) {
	foreach ($path in $Sources.Keys) {
		if (-not [IO.File]::Exists($path) -or
			[Convert]::ToBase64String([IO.File]::ReadAllBytes($path)) -cne $Sources[$path]) {
			throw "Publish input changed during validation: $path. Retry with the latest saved source."
		}
	}
}

# -not (Test-PublishFileHash $Destination $previousHash $Context) 조건에서 예외를 발생시켜 이 입력으로 진행하는 것을 막는다.
# 대표 외부 호출 위치 · Tools/GameplayPipeline/Publish-ItemCatalog.ps1의 스크립트 본문 (dot-source 후 호출)
function Write-PublishTextCatalog(
	[ValidateSet('Publish', 'CheckPublished')][string]$Mode,
	[string]$Destination,
	[string[]]$Lines,
	[hashtable]$Sources,
	[string]$Context,
	[string]$RepairCommand) {
	$expectedText = [string]::Join("`n", $Lines) + "`n"
	$mutex = $null
	$staged = ''
	$rollback = ''
	try {
		if ($Mode -eq 'Publish') {
			$mutex = Enter-PublishDestinationMutex (Get-PublishDestinationMutexName $Destination)
		}
		$previousHash = $null
		$currentText = ''
		$actualHeader = '<missing>'
		if ([IO.File]::Exists($Destination)) {
			$previousHash = Get-PublishFileSha256 $Destination
			try {
				$currentText = [Text.UTF8Encoding]::new($false, $true).GetString(
					[IO.File]::ReadAllBytes($Destination)).Replace("`r`n", "`n")
				$actualHeader = ($currentText -split "`n", 2)[0]
			}
			catch [Text.DecoderFallbackException] {
				# 명시적으로 Publish를 실행하면 손상된 출력도 복구할 수 있어야 하므로 잘못된 인코딩을 기존 파일 상태로 기록한다.
				$actualHeader = '<invalid UTF-8>'
			}
		}
		Assert-PublishSourceSnapshots $Sources
		if ([string]::Equals($currentText, $expectedText, [StringComparison]::Ordinal)) {
			Write-Output "$Context $Mode succeeded: unchanged -> $Destination"
			return
		}
		if ($Mode -eq 'CheckPublished') {
			throw "$Context published data is stale or invalid: $Destination. Expected header '$($Lines[0])'; actual '$actualHeader'. Run: $RepairCommand"
		}
		[IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($Destination)) | Out-Null
		$transactionId = [Guid]::NewGuid().ToString('N')
		$staged = "$Destination.staging.$transactionId"
		$rollback = "$Destination.rollback.$transactionId"
		[IO.File]::WriteAllLines($staged, $Lines, [Text.UTF8Encoding]::new($false))
		Assert-PublishSourceSnapshots $Sources
		if ($null -ne $previousHash) {
			if (-not (Test-PublishFileHash $Destination $previousHash $Context)) {
				throw "$Context destination changed during publish: $Destination"
			}
			Invoke-PublishFileOperation {
				Assert-PublishSourceSnapshots $Sources
				if (-not (Test-PublishFileHash $Destination $previousHash $Context)) {
					throw "$Context destination changed during publish: $Destination"
				}
				[IO.File]::Replace($staged, $Destination, $rollback)
			} $Context
		}
		else {
			# Move는 다른 쓰기 작업이 먼저 만든 대상을 덮어쓰지 않는다.
			[IO.File]::Move($staged, $Destination)
		}
		Write-Output "$Context Publish succeeded: $($Lines.Length - 1) items -> $Destination"
	}
	finally {
		try {
			foreach ($temporary in @($staged, $rollback)) {
				if ($temporary -and [IO.File]::Exists($temporary)) {
					try { [IO.File]::Delete($temporary) }
					catch { Write-Warning "$Context temporary cleanup failed; retained $temporary`: $($_.Exception.Message)" }
				}
			}
		}
		finally {
			Close-PublishDestinationMutex $mutex $Context
		}
	}
}
