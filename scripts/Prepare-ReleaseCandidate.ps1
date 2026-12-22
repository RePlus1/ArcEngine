param([Parameter(Mandatory=$true)][string]$PackageResult)
$ErrorActionPreference='Stop'
$repo=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$package=Get-Content -LiteralPath $PackageResult -Raw | ConvertFrom-Json
if(!$package.candidate -or (Get-FileHash -LiteralPath $package.installer).Hash -ne $package.sha256){throw 'Verified candidate installer required'}
$payloadManifest=Get-Content -LiteralPath (Join-Path $package.payload 'package-manifest.json') -Raw | ConvertFrom-Json
$version=[string]$payloadManifest.engineVersion
if($version -notmatch '^\d+\.\d+\.\d+$' -or $payloadManifest.releaseStatus -ne 'candidate' -or
    [IO.Path]::GetFileName($package.installer) -ne "ArcEditor-${version}-windows-x64-setup.exe"){
    throw 'Candidate manifest version and installer name must match'
}
$root=Join-Path (Split-Path -Parent $package.payload) ("ArcEngine-${version}-validation-"+[guid]::NewGuid().ToString('N'))
$delivery=Join-Path $root 'delivery'
New-Item -ItemType Directory -Path $delivery | Out-Null
$installerName=[IO.Path]::GetFileName($package.installer)
Copy-Item -LiteralPath $package.installer,($package.installer+'.sha256') -Destination $delivery
Copy-Item -LiteralPath (Join-Path $repo 'tests/Run-ReleaseTargetAcceptance.ps1') -Destination $delivery
if($version -eq '1.0.0'){
    Copy-Item -LiteralPath (Join-Path $repo 'docs/release/RELEASE_NOTES_1_0.md') -Destination $delivery
}
Copy-Item -LiteralPath (Join-Path $repo 'docs/release/RELEASE_TARGET_ACCEPTANCE.md'),(Join-Path $repo 'LICENSE') -Destination $delivery
$notice = Get-Content -LiteralPath (Join-Path $package.payload 'NOTICE.md') -Raw -Encoding UTF8
$notice.Replace('](docs/THIRD_PARTY_NOTICES.md)', '](THIRD_PARTY_NOTICES.md)') | Set-Content -LiteralPath (Join-Path $delivery 'NOTICE.md') -Encoding utf8
Copy-Item -LiteralPath (Join-Path $package.payload 'docs/THIRD_PARTY_NOTICES.md'),(Join-Path $package.payload 'docs/DEPENDENCY_LICENSE_INVENTORY.json') -Destination $delivery
@"
@echo off
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0Run-ReleaseTargetAcceptance.ps1" -Installer "%~dp0$installerName" -ExpectedSha256 "$($package.sha256)" -ExpectedVersion "$version" %*
echo.
echo Target results remain under %LOCALAPPDATA%\ArcEngineAcceptance by default, or your selected WorkRoot. Return target-results.json and install/uninstall logs.
pause
"@ | Set-Content -LiteralPath (Join-Path $delivery 'Run-Target-Acceptance.cmd') -Encoding ascii
@"
ArcEngine $version candidate validation bundle - NOT AN OFFICIAL RELEASE

1. Copy/extract this whole folder to any writable path on a clean Windows 11 x64 23H2 build 22631 machine.
2. Run Run-Target-Acceptance.cmd using the built-in 64-bit Windows PowerShell; no developer tools are required.
3. Confirm CLEAN only for an independent clean target. The installer is unsigned.
4. Follow the editor checks, create projects outside the validation installation, then close the editor and enter PASS.
5. The script exports and runs Key Escape with only system directories in PATH.
6. Before uninstall, it prints the exact installation path, purpose and estimated reclaimable bytes.
   Enter UNINSTALL only after checking that exact deletion. Any other reply skips uninstall and leaves the gate pending.
7. Preserve and return target-results.json plus install.log/uninstall.log from the printed run directory.

The default validation root is LocalAppData\ArcEngineAcceptance. Use -WorkRoot "E:\Validation" to select another writable volume/path.
Projects, exports, temporary extraction and logs use that root and are retained.
No cache/fixture cleanup occurs. Do not run this script over an existing ArcEditor installation.
The report records a self-declared clean machine and detected developer commands; build 22631 is the frozen required target.
Performance and final candidate regression must pass before publication. This target script covers installation and functional acceptance, not performance or release authorization.

Installer SHA-256: $($package.sha256)
"@ | Set-Content -LiteralPath (Join-Path $delivery 'VALIDATION.txt') -Encoding utf8
@{version=$version;releaseStatus='candidate';releasePublished=$false;performance='separate performance gate required before formal release; not established by this bundle';targetMachine='manual acceptance pending';installerSha256=$package.sha256} | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $delivery 'CANDIDATE_STATUS.json') -Encoding utf8
$files=@(Get-ChildItem -LiteralPath $delivery -File | ForEach-Object {@{path=$_.Name;bytes=$_.Length;sha256=(Get-FileHash -LiteralPath $_.FullName).Hash}})
@{version=$version;files=$files} | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $delivery 'validation-manifest.json') -Encoding utf8
$zip=Join-Path $root "ArcEngine-${version}-target-validation.zip"
Add-Type -AssemblyName System.IO.Compression.FileSystem
[IO.Compression.ZipFile]::CreateFromDirectory($delivery,$zip)
$hash=(Get-FileHash -LiteralPath $zip).Hash
($hash+'  '+[IO.Path]::GetFileName($zip)) | Set-Content -LiteralPath ($zip+'.sha256') -Encoding ascii
$result=@{directory=$root;delivery=$delivery;zip=$zip;zipBytes=(Get-Item -LiteralPath $zip).Length;sha256=$hash;releasePublished=$false}
$result | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $root 'candidate-delivery.json') -Encoding utf8
Write-Output ($result | ConvertTo-Json)
